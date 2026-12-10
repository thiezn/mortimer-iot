ALTER TABLE weather_measurements ADD COLUMN rainfall_mm REAL CHECK (rainfall_mm >= 0);
ALTER TABLE weather_measurements ADD COLUMN rainfall_24h_mm REAL CHECK (rainfall_24h_mm >= 0);
ALTER TABLE weather_measurements ADD COLUMN rainfall_interval_mm REAL CHECK (rainfall_interval_mm >= 0);
