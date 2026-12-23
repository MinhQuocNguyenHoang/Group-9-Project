#include "database.h"
#include "sqlite3.h"
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

static sqlite3         *s_db        = NULL;
static CRITICAL_SECTION s_db_lock;
static bool             s_lock_init = false;
static uint32_t         s_rej_invalid = 0;
static uint32_t         s_rej_dup     = 0;
static uint32_t         s_evt_seq     = 0;

static bool validate_sample_physics(const sensor_sample_t *s)
{
    if (s == NULL) return false;
    if ((s->sample_period_ms < 200U) || (s->sample_period_ms > 60000U)) return false;
    if ((s->ble_adv_interval_ms < 20U) || (s->ble_adv_interval_ms > 10240U)) return false;
    if (s->aht_ok) {
        if (!((s->aht_temp >= -40.0f) && (s->aht_temp <= 85.0f))) return false;
        if (!((s->aht_hum  >= 0.0f)   && (s->aht_hum  <= 100.0f))) return false;
    }
    if (s->bmp_ok) {
        if (!((s->bmp_press >= 300.0f) && (s->bmp_press <= 1100.0f))) return false;
        if (!((s->bmp_temp  >= -40.0f) && (s->bmp_temp  <= 85.0f))) return false;
    }
    return true;
}

static bool table_has_column(sqlite3 *db, const char *table_name, const char *col_name)
{
    char sql[128];
    snprintf(sql, sizeof(sql), "PRAGMA table_info(%s);", table_name);
    sqlite3_stmt *stmt = NULL;
    bool found = false;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            const unsigned char *name = sqlite3_column_text(stmt, 1);
            if ((name != NULL) && (strcmp((const char *)name, col_name) == 0)) {
                found = true;
                break;
            }
        }
        sqlite3_finalize(stmt);
    }
    return found;
}

static void migrate_sensor_readings_columns(sqlite3 *db)
{
    if (!table_has_column(db, "sensor_readings", "payload_hex")) {
        sqlite3_exec(db,
                     "ALTER TABLE sensor_readings ADD COLUMN payload_hex TEXT NOT NULL DEFAULT '';",
                     NULL, NULL, NULL);
    }
    if (!table_has_column(db, "sensor_readings", "payload_dec")) {
        sqlite3_exec(db,
                     "ALTER TABLE sensor_readings ADD COLUMN payload_dec TEXT NOT NULL DEFAULT '';",
                     NULL, NULL, NULL);
    }
}

bool db_init(const char *db_path)
{
    if (!s_lock_init) {
        InitializeCriticalSection(&s_db_lock);
        s_lock_init = true;
    }

    EnterCriticalSection(&s_db_lock);
    if (s_db != NULL) {
        LeaveCriticalSection(&s_db_lock);
        return true;
    }

    int rc = sqlite3_open(db_path ? db_path : "env_data.db", &s_db);
    if (rc != SQLITE_OK) {
        if (s_db != NULL) {
            sqlite3_close(s_db);
            s_db = NULL;
        }
        LeaveCriticalSection(&s_db_lock);
        return false;
    }

    sqlite3_busy_timeout(s_db, 3000);

    const char *schema_sql =
        "PRAGMA journal_mode=WAL;"
        "PRAGMA synchronous=NORMAL;"
        "CREATE TABLE IF NOT EXISTS sensor_readings ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  record_uid TEXT UNIQUE NOT NULL,"
        "  device_id TEXT NOT NULL,"
        "  recorded_at TEXT NOT NULL,"
        "  sample_id INTEGER NOT NULL,"
        "  aht_temp REAL,"
        "  aht_hum REAL,"
        "  bmp_press REAL,"
        "  bmp_temp REAL,"
        "  bmp_alt REAL,"
        "  sample_period_ms INTEGER NOT NULL,"
        "  ble_adv_interval_ms INTEGER NOT NULL,"
        "  filter_mode INTEGER NOT NULL,"
        "  sensor_mask INTEGER NOT NULL,"
        "  temp_alert INTEGER NOT NULL,"
        "  aht_ok INTEGER NOT NULL,"
        "  bmp_ok INTEGER NOT NULL,"
        "  payload_hex TEXT NOT NULL DEFAULT '',"
        "  payload_dec TEXT NOT NULL DEFAULT '',"
        "  synced INTEGER NOT NULL DEFAULT 0,"
        "  retry_count INTEGER NOT NULL DEFAULT 0"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_readings_time ON sensor_readings(recorded_at);"
        "CREATE INDEX IF NOT EXISTS idx_readings_sync ON sensor_readings(synced, id);"
        "CREATE TABLE IF NOT EXISTS system_events ("
        "  id INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  event_uid TEXT UNIQUE NOT NULL,"
        "  device_id TEXT NOT NULL,"
        "  created_at TEXT NOT NULL,"
        "  level TEXT NOT NULL,"
        "  message TEXT NOT NULL,"
        "  synced INTEGER NOT NULL DEFAULT 0"
        ");"
        "CREATE INDEX IF NOT EXISTS idx_events_sync ON system_events(synced, id);";

    char *errmsg = NULL;
    rc = sqlite3_exec(s_db, schema_sql, NULL, NULL, &errmsg);
    if (errmsg != NULL) {
        sqlite3_free(errmsg);
    }

    if (rc != SQLITE_OK) {
        sqlite3_close(s_db);
        s_db = NULL;
        LeaveCriticalSection(&s_db_lock);
        return false;
    }

    /* Tự động bổ sung cột payload_hex / payload_dec nếu mở file env_data.db cũ */
    migrate_sensor_readings_columns(s_db);

    LeaveCriticalSection(&s_db_lock);
    return true;
}

void db_close(void)
{
    if (!s_lock_init) return;
    EnterCriticalSection(&s_db_lock);
    if (s_db != NULL) {
        sqlite3_close(s_db);
        s_db = NULL;
    }
    LeaveCriticalSection(&s_db_lock);
    DeleteCriticalSection(&s_db_lock);
    s_lock_init = false;
}

bool db_insert_reading(const char *device_id,
                       const char *recorded_at,
                       const char *record_uid,
                       const sensor_sample_t *s)
{
    if (!s_lock_init || (s_db == NULL) || (s == NULL) ||
        (device_id == NULL) || (recorded_at == NULL) || (record_uid == NULL)) {
        return false;
    }

    if (!validate_sample_physics(s)) {
        EnterCriticalSection(&s_db_lock);
        s_rej_invalid++;
        LeaveCriticalSection(&s_db_lock);
        return false;
    }

    sensor_sample_t tmp = *s;
    if ((tmp.payload_hex[0] == '\0') || (tmp.payload_dec[0] == '\0')) {
        proto_build_ble_payload_from_sample(&tmp);
    }

    const char *sql =
        "INSERT OR IGNORE INTO sensor_readings ("
        "record_uid, device_id, recorded_at, sample_id, "
        "aht_temp, aht_hum, bmp_press, bmp_temp, bmp_alt, "
        "sample_period_ms, ble_adv_interval_ms, filter_mode, sensor_mask, "
        "temp_alert, aht_ok, bmp_ok, payload_hex, payload_dec, synced, retry_count"
        ") VALUES (?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,0,0);";

    EnterCriticalSection(&s_db_lock);
    sqlite3_stmt *stmt = NULL;
    bool inserted = false;

    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, record_uid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, device_id, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, recorded_at, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt,  4, (int)tmp.sample_id);
        sqlite3_bind_double(stmt, 5, (double)tmp.aht_temp);
        sqlite3_bind_double(stmt, 6, (double)tmp.aht_hum);
        sqlite3_bind_double(stmt, 7, (double)tmp.bmp_press);
        sqlite3_bind_double(stmt, 8, (double)tmp.bmp_temp);
        sqlite3_bind_double(stmt, 9, (double)tmp.bmp_alt);
        sqlite3_bind_int(stmt, 10, (int)tmp.sample_period_ms);
        sqlite3_bind_int(stmt, 11, (int)tmp.ble_adv_interval_ms);
        sqlite3_bind_int(stmt, 12, (int)tmp.filter_mode);
        sqlite3_bind_int(stmt, 13, (int)tmp.sensor_mask);
        sqlite3_bind_int(stmt, 14, tmp.temp_alert ? 1 : 0);
        sqlite3_bind_int(stmt, 15, tmp.aht_ok ? 1 : 0);
        sqlite3_bind_int(stmt, 16, tmp.bmp_ok ? 1 : 0);
        sqlite3_bind_text(stmt, 17, tmp.payload_hex, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 18, tmp.payload_dec, -1, SQLITE_TRANSIENT);

        if (sqlite3_step(stmt) == SQLITE_DONE) {
            if (sqlite3_changes(s_db) > 0) {
                inserted = true;
            } else {
                s_rej_dup++;
            }
        }
        sqlite3_finalize(stmt);
    }

    LeaveCriticalSection(&s_db_lock);
    return inserted;
}

bool db_insert_event(const char *device_id,
                     const char *created_at,
                     const char *level,
                     const char *message)
{
    if (!s_lock_init || (s_db == NULL) || (created_at == NULL) || (message == NULL)) {
        return false;
    }

    EnterCriticalSection(&s_db_lock);
    s_evt_seq++;
    char uid[DB_UID_MAX];
    snprintf(uid, sizeof(uid), "%s_%s_%lu",
             device_id ? device_id : "MCU",
             created_at,
             (unsigned long)s_evt_seq);

    const char *sql =
        "INSERT OR IGNORE INTO system_events (event_uid, device_id, created_at, level, message, synced) "
        "VALUES (?,?,?,?,?,0);";

    sqlite3_stmt *stmt = NULL;
    bool ok = false;
    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uid, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, device_id ? device_id : "MCU", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, created_at, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, level ? level : "INFO", -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 5, message, -1, SQLITE_TRANSIENT);
        ok = (sqlite3_step(stmt) == SQLITE_DONE);
        sqlite3_finalize(stmt);
    }
    LeaveCriticalSection(&s_db_lock);
    return ok;
}

void db_compute_summary(const db_reading_row_t *rows, int count, db_stats_summary_t *out)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    if ((rows == NULL) || (count <= 0)) return;

    out->total_rows = count;
    double sum_at = 0.0, sum_ah = 0.0, sum_bp = 0.0, sum_bt = 0.0;

    for (int i = 0; i < count; i++) {
        const db_reading_row_t *r = &rows[i];
        if (r->temp_alert) out->alert_count++;
        if (r->synced)     out->synced_count++;
        else               out->pending_count++;

        if (r->aht_ok) {
            if (out->aht_valid_count == 0) {
                out->aht_temp_min = out->aht_temp_max = r->aht_temp;
                out->aht_hum_min  = out->aht_hum_max  = r->aht_hum;
            } else {
                if (r->aht_temp < out->aht_temp_min) out->aht_temp_min = r->aht_temp;
                if (r->aht_temp > out->aht_temp_max) out->aht_temp_max = r->aht_temp;
                if (r->aht_hum  < out->aht_hum_min)  out->aht_hum_min  = r->aht_hum;
                if (r->aht_hum  > out->aht_hum_max)  out->aht_hum_max  = r->aht_hum;
            }
            sum_at += r->aht_temp;
            sum_ah += r->aht_hum;
            out->aht_valid_count++;
        }

        if (r->bmp_ok) {
            if (out->bmp_valid_count == 0) {
                out->bmp_press_min = out->bmp_press_max = r->bmp_press;
                out->bmp_temp_min  = out->bmp_temp_max  = r->bmp_temp;
            } else {
                if (r->bmp_press < out->bmp_press_min) out->bmp_press_min = r->bmp_press;
                if (r->bmp_press > out->bmp_press_max) out->bmp_press_max = r->bmp_press;
                if (r->bmp_temp  < out->bmp_temp_min)  out->bmp_temp_min  = r->bmp_temp;
                if (r->bmp_temp  > out->bmp_temp_max)  out->bmp_temp_max  = r->bmp_temp;
            }
            sum_bp += r->bmp_press;
            sum_bt += r->bmp_temp;
            out->bmp_valid_count++;
        }
    }

    if (out->aht_valid_count > 0) {
        out->aht_temp_avg = (float)(sum_at / (double)out->aht_valid_count);
        out->aht_hum_avg  = (float)(sum_ah / (double)out->aht_valid_count);
    }
    if (out->bmp_valid_count > 0) {
        out->bmp_press_avg = (float)(sum_bp / (double)out->bmp_valid_count);
        out->bmp_temp_avg  = (float)(sum_bt / (double)out->bmp_valid_count);
    }
}

static void read_row_from_stmt(sqlite3_stmt *stmt, db_reading_row_t *r)
{
    memset(r, 0, sizeof(*r));
    r->id = sqlite3_column_int64(stmt, 0);
    const unsigned char *s1 = sqlite3_column_text(stmt, 1);
    const unsigned char *s2 = sqlite3_column_text(stmt, 2);
    const unsigned char *s3 = sqlite3_column_text(stmt, 3);
    if (s1) snprintf(r->record_uid, sizeof(r->record_uid), "%s", (const char *)s1);
    if (s2) snprintf(r->device_id, sizeof(r->device_id), "%s", (const char *)s2);
    if (s3) snprintf(r->recorded_at, sizeof(r->recorded_at), "%s", (const char *)s3);
    r->sample_id           = (uint32_t)sqlite3_column_int(stmt, 4);
    r->aht_temp            = (float)sqlite3_column_double(stmt, 5);
    r->aht_hum             = (float)sqlite3_column_double(stmt, 6);
    r->bmp_press           = (float)sqlite3_column_double(stmt, 7);
    r->bmp_temp            = (float)sqlite3_column_double(stmt, 8);
    r->bmp_alt             = (float)sqlite3_column_double(stmt, 9);
    r->sample_period_ms    = (uint32_t)sqlite3_column_int(stmt, 10);
    r->ble_adv_interval_ms = (uint32_t)sqlite3_column_int(stmt, 11);
    r->filter_mode         = (uint8_t)sqlite3_column_int(stmt, 12);
    r->sensor_mask         = (uint8_t)sqlite3_column_int(stmt, 13);
    r->temp_alert          = (sqlite3_column_int(stmt, 14) != 0);
    r->aht_ok              = (sqlite3_column_int(stmt, 15) != 0);
    r->bmp_ok              = (sqlite3_column_int(stmt, 16) != 0);
    const unsigned char *phex = sqlite3_column_text(stmt, 17);
    const unsigned char *pdec = sqlite3_column_text(stmt, 18);
    if (phex) snprintf(r->payload_hex, sizeof(r->payload_hex), "%s", (const char *)phex);
    if (pdec) snprintf(r->payload_dec, sizeof(r->payload_dec), "%s", (const char *)pdec);
    r->synced              = (sqlite3_column_int(stmt, 19) != 0);
    r->retry_count         = sqlite3_column_int(stmt, 20);

    /* Tương thích ngược với các bản ghi cũ trong env_data.db chưa lưu payload */
    if ((r->payload_hex[0] == '\0') || (r->payload_dec[0] == '\0')) {
        sensor_sample_t tmp;
        memset(&tmp, 0, sizeof(tmp));
        tmp.aht_temp    = r->aht_temp;
        tmp.aht_hum     = r->aht_hum;
        tmp.bmp_press   = r->bmp_press;
        tmp.bmp_temp    = r->bmp_temp;
        tmp.sensor_mask = r->sensor_mask;
        tmp.aht_ok      = r->aht_ok;
        tmp.bmp_ok      = r->bmp_ok;
        proto_build_ble_payload_from_sample(&tmp);
        if (r->payload_hex[0] == '\0') {
            snprintf(r->payload_hex, sizeof(r->payload_hex), "%s", tmp.payload_hex);
        }
        if (r->payload_dec[0] == '\0') {
            snprintf(r->payload_dec, sizeof(r->payload_dec), "%s", tmp.payload_dec);
        }
    }
}

bool db_query_readings(const char *from_ts,
                       const char *to_ts,
                       db_sensor_filter_t filter,
                       int limit,
                       db_query_result_t *out)
{
    if ((out == NULL) || !s_lock_init || (s_db == NULL)) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if ((limit <= 0) || (limit > DB_MAX_QUERY_ROWS)) {
        limit = DB_MAX_QUERY_ROWS;
    }

    char sql[768];
    snprintf(sql, sizeof(sql),
             "SELECT id, record_uid, device_id, recorded_at, sample_id, "
             "aht_temp, aht_hum, bmp_press, bmp_temp, bmp_alt, "
             "sample_period_ms, ble_adv_interval_ms, filter_mode, sensor_mask, "
             "temp_alert, aht_ok, bmp_ok, payload_hex, payload_dec, synced, retry_count "
             "FROM sensor_readings WHERE 1=1");

    bool has_from = (from_ts != NULL) && (from_ts[0] != '\0');
    bool has_to   = (to_ts != NULL)   && (to_ts[0] != '\0');

    if (has_from) strcat(sql, " AND recorded_at >= ?");
    if (has_to)   strcat(sql, " AND recorded_at <= ?");

    switch (filter) {
        case DB_FILTER_AHT_OK:       strcat(sql, " AND aht_ok = 1"); break;
        case DB_FILTER_BMP_OK:       strcat(sql, " AND bmp_ok = 1"); break;
        case DB_FILTER_ALERT_ONLY:   strcat(sql, " AND temp_alert = 1"); break;
        case DB_FILTER_PENDING_SYNC: strcat(sql, " AND synced = 0"); break;
        default: break;
    }

    strcat(sql, " ORDER BY id DESC LIMIT ?;");

    EnterCriticalSection(&s_db_lock);
    sqlite3_stmt *stmt = NULL;
    bool ok = false;

    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        int bind_idx = 1;
        if (has_from) sqlite3_bind_text(stmt, bind_idx++, from_ts, -1, SQLITE_TRANSIENT);
        if (has_to)   sqlite3_bind_text(stmt, bind_idx++, to_ts, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(stmt, bind_idx, limit);

        while ((out->count < DB_MAX_QUERY_ROWS) && (sqlite3_step(stmt) == SQLITE_ROW)) {
            read_row_from_stmt(stmt, &out->rows[out->count]);
            out->count++;
        }
        sqlite3_finalize(stmt);
        ok = true;
    }
    LeaveCriticalSection(&s_db_lock);

    db_compute_summary(out->rows, out->count, &out->summary);
    return ok;
}

int db_fetch_pending_readings(db_reading_row_t *out, int max_count)
{
    if ((out == NULL) || (max_count <= 0) || !s_lock_init || (s_db == NULL)) {
        return 0;
    }

    const char *sql =
        "SELECT id, record_uid, device_id, recorded_at, sample_id, "
        "aht_temp, aht_hum, bmp_press, bmp_temp, bmp_alt, "
        "sample_period_ms, ble_adv_interval_ms, filter_mode, sensor_mask, "
        "temp_alert, aht_ok, bmp_ok, payload_hex, payload_dec, synced, retry_count "
        "FROM sensor_readings WHERE synced = 0 ORDER BY id ASC LIMIT ?;";

    EnterCriticalSection(&s_db_lock);
    sqlite3_stmt *stmt = NULL;
    int cnt = 0;
    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, max_count);
        while ((cnt < max_count) && (sqlite3_step(stmt) == SQLITE_ROW)) {
            read_row_from_stmt(stmt, &out[cnt++]);
        }
        sqlite3_finalize(stmt);
    }
    LeaveCriticalSection(&s_db_lock);
    return cnt;
}

bool db_mark_readings_synced(const int64_t *ids, int count)
{
    if ((ids == NULL) || (count <= 0) || !s_lock_init || (s_db == NULL)) {
        return false;
    }
    EnterCriticalSection(&s_db_lock);
    sqlite3_exec(s_db, "BEGIN TRANSACTION;", NULL, NULL, NULL);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(s_db, "UPDATE sensor_readings SET synced = 1 WHERE id = ?;", -1, &stmt, NULL) == SQLITE_OK) {
        for (int i = 0; i < count; i++) {
            sqlite3_reset(stmt);
            sqlite3_bind_int64(stmt, 1, ids[i]);
            sqlite3_step(stmt);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL);
    LeaveCriticalSection(&s_db_lock);
    return true;
}

void db_increment_readings_retry(const int64_t *ids, int count)
{
    if ((ids == NULL) || (count <= 0) || !s_lock_init || (s_db == NULL)) {
        return;
    }
    EnterCriticalSection(&s_db_lock);
    sqlite3_exec(s_db, "BEGIN TRANSACTION;", NULL, NULL, NULL);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(s_db, "UPDATE sensor_readings SET retry_count = retry_count + 1 WHERE id = ?;", -1, &stmt, NULL) == SQLITE_OK) {
        for (int i = 0; i < count; i++) {
            sqlite3_reset(stmt);
            sqlite3_bind_int64(stmt, 1, ids[i]);
            sqlite3_step(stmt);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL);
    LeaveCriticalSection(&s_db_lock);
}

int db_fetch_pending_events(db_event_row_t *out, int max_count)
{
    if ((out == NULL) || (max_count <= 0) || !s_lock_init || (s_db == NULL)) {
        return 0;
    }

    const char *sql =
        "SELECT id, event_uid, device_id, created_at, level, message, synced "
        "FROM system_events WHERE synced = 0 ORDER BY id ASC LIMIT ?;";

    EnterCriticalSection(&s_db_lock);
    sqlite3_stmt *stmt = NULL;
    int cnt = 0;
    if (sqlite3_prepare_v2(s_db, sql, -1, &stmt, NULL) == SQLITE_OK) {
        sqlite3_bind_int(stmt, 1, max_count);
        while ((cnt < max_count) && (sqlite3_step(stmt) == SQLITE_ROW)) {
            db_event_row_t *e = &out[cnt++];
            memset(e, 0, sizeof(*e));
            e->id = sqlite3_column_int64(stmt, 0);
            const unsigned char *u = sqlite3_column_text(stmt, 1);
            const unsigned char *d = sqlite3_column_text(stmt, 2);
            const unsigned char *t = sqlite3_column_text(stmt, 3);
            const unsigned char *l = sqlite3_column_text(stmt, 4);
            const unsigned char *m = sqlite3_column_text(stmt, 5);
            if (u) snprintf(e->event_uid, sizeof(e->event_uid), "%s", (const char *)u);
            if (d) snprintf(e->device_id, sizeof(e->device_id), "%s", (const char *)d);
            if (t) snprintf(e->created_at, sizeof(e->created_at), "%s", (const char *)t);
            if (l) snprintf(e->level, sizeof(e->level), "%s", (const char *)l);
            if (m) snprintf(e->message, sizeof(e->message), "%s", (const char *)m);
            e->synced = (sqlite3_column_int(stmt, 6) != 0);
        }
        sqlite3_finalize(stmt);
    }
    LeaveCriticalSection(&s_db_lock);
    return cnt;
}

bool db_mark_events_synced(const int64_t *ids, int count)
{
    if ((ids == NULL) || (count <= 0) || !s_lock_init || (s_db == NULL)) {
        return false;
    }
    EnterCriticalSection(&s_db_lock);
    sqlite3_exec(s_db, "BEGIN TRANSACTION;", NULL, NULL, NULL);
    sqlite3_stmt *stmt = NULL;
    if (sqlite3_prepare_v2(s_db, "UPDATE system_events SET synced = 1 WHERE id = ?;", -1, &stmt, NULL) == SQLITE_OK) {
        for (int i = 0; i < count; i++) {
            sqlite3_reset(stmt);
            sqlite3_bind_int64(stmt, 1, ids[i]);
            sqlite3_step(stmt);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_exec(s_db, "COMMIT;", NULL, NULL, NULL);
    LeaveCriticalSection(&s_db_lock);
    return true;
}

void db_get_overview(const char *device_id_filter, db_overview_t *out)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    if (!s_lock_init || (s_db == NULL)) return;

    bool has_dev = (device_id_filter != NULL) && (device_id_filter[0] != '\0');

    EnterCriticalSection(&s_db_lock);
    out->rejected_invalid   = s_rej_invalid;
    out->rejected_duplicate = s_rej_dup;

    sqlite3_stmt *stmt = NULL;
    const char *sql_r = has_dev
        ? "SELECT COUNT(*), SUM(CASE WHEN synced=1 THEN 1 ELSE 0 END) FROM sensor_readings WHERE device_id = ?;"
        : "SELECT COUNT(*), SUM(CASE WHEN synced=1 THEN 1 ELSE 0 END) FROM sensor_readings;";

    if (sqlite3_prepare_v2(s_db, sql_r, -1, &stmt, NULL) == SQLITE_OK) {
        if (has_dev) sqlite3_bind_text(stmt, 1, device_id_filter, -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            out->total_readings   = sqlite3_column_int(stmt, 0);
            out->synced_readings  = sqlite3_column_int(stmt, 1);
            out->pending_readings = out->total_readings - out->synced_readings;
        }
        sqlite3_finalize(stmt);
    }

    const char *sql_e = "SELECT COUNT(*), SUM(CASE WHEN synced=0 THEN 1 ELSE 0 END) FROM system_events;";
    if (sqlite3_prepare_v2(s_db, sql_e, -1, &stmt, NULL) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            out->total_events   = sqlite3_column_int(stmt, 0);
            out->pending_events = sqlite3_column_int(stmt, 1);
        }
        sqlite3_finalize(stmt);
    }

    LeaveCriticalSection(&s_db_lock);
}
