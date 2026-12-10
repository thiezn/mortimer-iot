# Rainfall update on the VPS

The new backend stores `rainfall_mm`, `rainfall_24h_mm`, and `rainfall_interval_mm`. It applies migration `0003` automatically when the service starts. **Do not run the migration SQL manually**: SQLx tracks applied migrations and checksums. Existing rows remain intact and have `NULL` rainfall, not zero. Older stations can continue to omit rainfall fields.

Push the changes, including `frontend/package-lock.json`, to `main` before deploying. The VPS needs Node.js `20.19` or later in the 20.x series, or `22.12` or later, and access to the configured npm registry (the lockfile uses the public npm registry). Check with `node --version` before taking the service offline. The following commands assume the standard paths from the setup script; check `sqlite_db_path` in `/var/www/pap.mortimer.nl/runtime/mortimeriot.toml` and adjust the backup command if yours differs.

## Back up and deploy

1. Temporarily comment out the `/root/update_pap.sh` cron entry with `sudo crontab -e` to prevent an overlapping deployment. Become root with `sudo -i` for the remaining commands.
2. Stop the service and make a SQLite-consistent backup. This causes downtime until the deployment finishes:

   ```bash
   systemctl stop mortimeriot
   sqlite3 /var/www/pap.mortimer.nl/runtime/mortimeriot.db ".backup '/root/mortimeriot-before-rainfall.db'"
   sqlite3 /root/mortimeriot-before-rainfall.db 'PRAGMA integrity_check;'
   ```

   Confirm the last command prints `ok` and keep the backup somewhere safe. Choose a different backup filename if it already exists.
3. Update the checkout and replace the separately installed cron script, then deploy:

   ```bash
   cd /root/pap.mortimer.nl
   git pull --ff-only origin main
   install -m 0755 scripts/update_pap.sh /root/update_pap.sh
   /root/update_pap.sh
   ```

   The updater builds from the committed npm lockfile, deploys the frontend and backend, and restarts the enabled service. The new server applies the migration during startup. If the service is not enabled, start it with `systemctl start mortimeriot`.
4. Verify the service and migration:

   ```bash
   systemctl status mortimeriot --no-pager
   journalctl -u mortimeriot -n 100 --no-pager
   curl -fsS http://127.0.0.1:2111/api/v1/health
   curl -fsS http://127.0.0.1:2111/api/v1/weather/latest
   sqlite3 /var/www/pap.mortimer.nl/runtime/mortimeriot.db 'SELECT version, description, success FROM _sqlx_migrations ORDER BY version;'
   ```

   Confirm migration `3` has `success` equal to `1`, and check the public dashboard at `https://pap.mortimer.nl/`. Re-enable the cron entry with `crontab -e` once the deployment is healthy.

If startup fails, inspect the journal before retrying. Do not initialize a new database over the existing one. For rollback, stop the service and restore both the previous binary and the pre-migration database backup; the old binary may refuse a database with a newer SQLx migration. Restoring the backup discards any readings written after it was taken.

## Rainfall interpretation

- `rainfall_mm` is the counter since the station last restarted, not an all-time total. `rainfall_interval_mm` is rain since its previous reporting attempt. The graph sums the intervals actually received in each time bucket; missing readings cannot be reconstructed.
- Despite its name, `rainfall_24h_mm` is a daily counter, not a rolling 24-hour total. The supplied sketch uses a fixed UTC+1 offset, does not account for daylight saving time, and checks midnight only when Wi-Fi time is available. The first report after rollover can contain the previous daily value. A restart also resets the counters.
- The sketch advances its interval counter before confirming the POST succeeded, so a failed transmission can lose rainfall from interval totals. These firmware limitations are not corrected by the server migration.
- Historical records and readings from older firmware show a dash where rainfall is unavailable. The dashboard plots temperature, humidity, and wind as bucket averages and rainfall as the sum of reported intervals, over the complete selected range.

For local development, the same migration runs automatically when starting the backend against the test database. Back it up first if its contents matter.
