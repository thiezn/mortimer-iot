use std::path::Path;
use std::str::FromStr;
use std::time::{SystemTime, UNIX_EPOCH};

use mortimeriot_core::{WeatherMeasurement, WeatherReading};
use sqlx::{
    Pool, QueryBuilder, Row, Sqlite,
    migrate::Migrator,
    sqlite::{SqliteConnectOptions, SqlitePoolOptions},
};
use time::OffsetDateTime;
use time::format_description::well_known::Rfc3339;
use tracing::{debug, info};

use crate::{Error, Result};

static MIGRATOR: Migrator = sqlx::migrate!("./migrations");

/// Database client that encapsulates all SQLite interactions.
#[derive(Clone)]
pub struct DbClient {
    pool: Pool<Sqlite>,
}

impl DbClient {
    /// Connects to a SQLite database file and creates it when missing.
    ///
    /// Arguments:
    /// - `path`: Filesystem path to the SQLite file.
    pub async fn connect_sqlite_file(path: &Path) -> Result<Self> {
        info!(path = %path.display(), "connecting to sqlite database");
        let sqlite_url = format!("sqlite://{}", path.display());
        let options = SqliteConnectOptions::from_str(&sqlite_url)?
            .create_if_missing(true)
            .foreign_keys(true);

        let pool = SqlitePoolOptions::new()
            .max_connections(5)
            .connect_with(options)
            .await?;

        Ok(Self { pool })
    }

    pub async fn run_migrations(&self) -> Result {
        info!("running database migrations");
        MIGRATOR.run(&self.pool).await?;
        Ok(())
    }

    /// Stores one weather measurement with a server-side timestamp.
    pub async fn store_weather_data(&self, data: &WeatherMeasurement) -> Result<WeatherReading> {
        let now = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .map_err(|_| Error::InvalidTimestamp)?;
        let recorded_at_ms = i64::try_from(now.as_millis()).map_err(|_| Error::InvalidTimestamp)?;
        debug!(payload = ?data, recorded_at_ms = recorded_at_ms, "received weather measurement");

        let row = sqlx::query(
            "INSERT INTO weather_measurements (temperature_c, humidity_percent, wind_speed, rainfall_mm, rainfall_24h_mm, rainfall_interval_mm, recorded_at_ms)
             VALUES (?, ?, ?, ?, ?, ?, ?)
             RETURNING id, temperature_c, humidity_percent, wind_speed, rainfall_mm, rainfall_24h_mm, rainfall_interval_mm, recorded_at_ms",
        )
        .bind(data.temperature)
        .bind(data.humidity)
        .bind(data.wind_speed)
        .bind(data.rainfall_mm)
        .bind(data.rainfall_24h_mm)
        .bind(data.rainfall_interval_mm)
        .bind(recorded_at_ms)
        .fetch_one(&self.pool)
        .await?;

        self.row_to_reading(&row)
    }

    pub async fn list_weather_data(
        &self,
        from_ms: Option<i64>,
        to_ms: Option<i64>,
        cursor: Option<i64>,
        limit: u32,
    ) -> Result<(Vec<WeatherReading>, Option<i64>)> {
        let fetch_limit = limit.saturating_add(1);
        let mut qb = QueryBuilder::<Sqlite>::new(
            "SELECT id, temperature_c, humidity_percent, wind_speed, rainfall_mm, rainfall_24h_mm, rainfall_interval_mm, recorded_at_ms FROM weather_measurements WHERE 1=1",
        );

        if let Some(from_ms) = from_ms {
            qb.push(" AND recorded_at_ms >= ").push_bind(from_ms);
        }
        if let Some(to_ms) = to_ms {
            qb.push(" AND recorded_at_ms < ").push_bind(to_ms);
        }
        if let Some(cursor) = cursor {
            qb.push(" AND id < ").push_bind(cursor);
        }

        qb.push(" ORDER BY id DESC LIMIT ")
            .push_bind(i64::from(fetch_limit));

        let rows = qb.build().fetch_all(&self.pool).await?;
        let mut items = Vec::with_capacity(rows.len().min(limit as usize));
        for row in rows {
            items.push(self.row_to_reading(&row)?);
        }

        let next_cursor = if items.len() > limit as usize {
            let _ = items.pop();
            items.last().map(|item| item.id)
        } else {
            None
        };

        Ok((items, next_cursor))
    }

    pub async fn latest_weather_data(&self) -> Result<Option<WeatherReading>> {
        let row = sqlx::query(
            "SELECT id, temperature_c, humidity_percent, wind_speed, rainfall_mm, rainfall_24h_mm, rainfall_interval_mm, recorded_at_ms
             FROM weather_measurements
             ORDER BY id DESC
             LIMIT 1",
        )
        .fetch_optional(&self.pool)
        .await?;

        row.map(|row| self.row_to_reading(&row)).transpose()
    }

    pub async fn weather_summary(
        &self,
        from_ms: Option<i64>,
        to_ms: Option<i64>,
    ) -> Result<Vec<WeatherReading>> {
        let mut bounds = QueryBuilder::<Sqlite>::new(
            "SELECT MIN(recorded_at_ms), MAX(recorded_at_ms) FROM weather_measurements WHERE 1=1",
        );
        if let Some(from_ms) = from_ms {
            bounds.push(" AND recorded_at_ms >= ").push_bind(from_ms);
        }
        if let Some(to_ms) = to_ms {
            bounds.push(" AND recorded_at_ms < ").push_bind(to_ms);
        }
        let (first, last): (Option<i64>, Option<i64>) =
            bounds.build_query_as().fetch_one(&self.pool).await?;
        let (Some(first), Some(last)) = (first, last) else {
            return Ok(Vec::new());
        };
        let bucket_ms = ((last.saturating_sub(first)) / 400 + 1).max(1);
        let mut query = QueryBuilder::<Sqlite>::new(
            "SELECT MAX(id) AS id, AVG(temperature_c) AS temperature_c, AVG(humidity_percent) AS humidity_percent, AVG(wind_speed) AS wind_speed, NULL AS rainfall_mm, NULL AS rainfall_24h_mm, SUM(rainfall_interval_mm) AS rainfall_interval_mm, MAX(recorded_at_ms) AS recorded_at_ms FROM weather_measurements WHERE 1=1",
        );
        if let Some(from_ms) = from_ms {
            query.push(" AND recorded_at_ms >= ").push_bind(from_ms);
        }
        if let Some(to_ms) = to_ms {
            query.push(" AND recorded_at_ms < ").push_bind(to_ms);
        }
        query
            .push(" GROUP BY (recorded_at_ms - ")
            .push_bind(first)
            .push(") / ")
            .push_bind(bucket_ms)
            .push(" ORDER BY recorded_at_ms ASC");
        let rows = query.build().fetch_all(&self.pool).await?;
        rows.iter().map(|row| self.row_to_reading(row)).collect()
    }

    pub async fn health_ping(&self) -> Result {
        let _: (i64,) = sqlx::query_as("SELECT 1").fetch_one(&self.pool).await?;
        Ok(())
    }

    fn row_to_reading(&self, row: &sqlx::sqlite::SqliteRow) -> Result<WeatherReading> {
        let recorded_at_ms: i64 = row.try_get("recorded_at_ms")?;
        let datetime =
            OffsetDateTime::from_unix_timestamp_nanos((recorded_at_ms as i128) * 1_000_000)
                .map_err(|_| Error::InvalidTimestamp)?;
        let recorded_at = datetime
            .format(&Rfc3339)
            .map_err(|_| Error::InvalidTimestamp)?;

        Ok(WeatherReading {
            id: row.try_get("id")?,
            temperature: row.try_get("temperature_c")?,
            humidity: row.try_get("humidity_percent")?,
            wind_speed: row.try_get("wind_speed")?,
            rainfall_mm: row.try_get("rainfall_mm")?,
            rainfall_24h_mm: row.try_get("rainfall_24h_mm")?,
            rainfall_interval_mm: row.try_get("rainfall_interval_mm")?,
            recorded_at,
        })
    }
}

#[cfg(test)]
mod tests {
    use std::borrow::Cow;
    use std::path::PathBuf;
    use std::time::{SystemTime, UNIX_EPOCH};

    use mortimeriot_core::WeatherMeasurement;

    use super::{DbClient, MIGRATOR};

    #[tokio::test]
    async fn upgrades_existing_database_without_inventing_rainfall() {
        let db_path = temp_db_path("upgrade");
        let db = DbClient::connect_sqlite_file(&db_path)
            .await
            .expect("database created");
        let old_migrator = sqlx::migrate::Migrator {
            migrations: Cow::Borrowed(&MIGRATOR.migrations[..2]),
            ..sqlx::migrate::Migrator::DEFAULT
        };
        old_migrator
            .run(&db.pool)
            .await
            .expect("old migrations applied");
        sqlx::query("INSERT INTO weather_measurements (temperature_c, humidity_percent, wind_speed, recorded_at_ms) VALUES (20, 50, 5, 1700000000000)")
            .execute(&db.pool).await.expect("old reading inserted");
        db.run_migrations().await.expect("database upgraded");
        db.run_migrations().await.expect("migration is repeatable");
        let latest = db
            .latest_weather_data()
            .await
            .expect("query succeeds")
            .expect("reading exists");
        assert_eq!(latest.rainfall_mm, None);
        assert_eq!(latest.rainfall_24h_mm, None);
        assert_eq!(latest.rainfall_interval_mm, None);
        let _ = std::fs::remove_file(db_path);
    }

    #[tokio::test]
    async fn summary_averages_conditions_and_sums_rain_within_range() {
        let db_path = temp_db_path("summary");
        let db = DbClient::connect_sqlite_file(&db_path)
            .await
            .expect("database created");
        db.run_migrations().await.expect("migrations applied");
        sqlx::query("INSERT INTO weather_measurements (temperature_c, humidity_percent, wind_speed, rainfall_interval_mm, recorded_at_ms) VALUES (10, 40, 2, 0.64, 1000), (20, 60, 4, 1.28, 1000), (30, 80, 6, 9.0, 2000)")
            .execute(&db.pool).await.expect("readings inserted");
        let summary = db
            .weather_summary(Some(1000), Some(2000))
            .await
            .expect("summary succeeds");
        assert_eq!(summary.len(), 1);
        assert_eq!(summary[0].temperature, 15.0);
        assert_eq!(summary[0].humidity, 50.0);
        assert_eq!(summary[0].wind_speed, 3.0);
        assert!((summary[0].rainfall_interval_mm.expect("rain present") - 1.92).abs() < 1e-10);
        let _ = std::fs::remove_file(db_path);
    }

    fn temp_db_path(name: &str) -> PathBuf {
        let unique = SystemTime::now()
            .duration_since(UNIX_EPOCH)
            .expect("system time after epoch")
            .as_nanos();
        std::env::temp_dir().join(format!("mortimeriot-{name}-{unique}.db"))
    }

    #[tokio::test]
    async fn migration_and_insert_round_trip() {
        let db_path = temp_db_path("insert-roundtrip");
        let db = DbClient::connect_sqlite_file(&db_path)
            .await
            .expect("database created");
        db.run_migrations().await.expect("migrations applied");

        let stored = db
            .store_weather_data(&WeatherMeasurement {
                temperature: 21.5,
                humidity: 47.25,
                wind_speed: 0.0,
                rainfall_mm: Some(3.84),
                rainfall_24h_mm: Some(1.28),
                rainfall_interval_mm: Some(0.64),
            })
            .await
            .expect("measurement stored");

        assert!(stored.id > 0);
        assert_eq!(stored.temperature, 21.5);
        assert_eq!(stored.humidity, 47.25);
        assert_eq!(stored.rainfall_mm, Some(3.84));
        assert_eq!(stored.rainfall_24h_mm, Some(1.28));
        assert_eq!(stored.rainfall_interval_mm, Some(0.64));

        let latest = db
            .latest_weather_data()
            .await
            .expect("latest query succeeds")
            .expect("latest reading exists");
        assert_eq!(latest.id, stored.id);
        assert_eq!(latest.rainfall_interval_mm, Some(0.64));
        let summary = db
            .weather_summary(None, None)
            .await
            .expect("summary query succeeds");
        assert_eq!(summary.len(), 1);
        assert_eq!(summary[0].rainfall_interval_mm, Some(0.64));

        let _ = std::fs::remove_file(db_path);
    }

    #[tokio::test]
    async fn list_weather_data_returns_descending_results() {
        let db_path = temp_db_path("history-list");
        let db = DbClient::connect_sqlite_file(&db_path)
            .await
            .expect("database created");
        db.run_migrations().await.expect("migrations applied");

        let first = db
            .store_weather_data(&WeatherMeasurement {
                temperature: 18.0,
                humidity: 40.0,
                wind_speed: 0.0,
                rainfall_mm: None,
                rainfall_24h_mm: None,
                rainfall_interval_mm: None,
            })
            .await
            .expect("first insert succeeds");
        let second = db
            .store_weather_data(&WeatherMeasurement {
                temperature: 19.0,
                humidity: 41.0,
                wind_speed: 0.0,
                rainfall_mm: None,
                rainfall_24h_mm: None,
                rainfall_interval_mm: None,
            })
            .await
            .expect("second insert succeeds");

        let (items, next_cursor) = db
            .list_weather_data(None, None, None, 10)
            .await
            .expect("history query succeeds");

        assert_eq!(items.len(), 2);
        assert_eq!(items[0].id, second.id);
        assert_eq!(items[0].rainfall_mm, None);
        assert_eq!(items[1].id, first.id);
        assert!(next_cursor.is_none());

        let _ = std::fs::remove_file(db_path);
    }
}
