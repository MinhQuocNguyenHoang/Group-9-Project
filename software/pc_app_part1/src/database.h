#ifndef PC_APP_DATABASE_H
#define PC_APP_DATABASE_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include "protocol.h"

#define DB_UID_MAX          64
#define DB_TIME_MAX         32
#define DB_DEV_MAX          32
#define DB_MAX_QUERY_ROWS   500

typedef enum {
    DB_FILTER_ALL = 0,
    DB_FILTER_AHT_OK,
    DB_FILTER_BMP_OK,
    DB_FILTER_ALERT_ONLY,
    DB_FILTER_PENDING_SYNC
} db_sensor_filter_t;

typedef struct {
    int64_t  id;
    char     record_uid[DB_UID_MAX];
    char     device_id[DB_DEV_MAX];
    char     recorded_at[DB_TIME_MAX];
    uint32_t sample_id;
    float    aht_temp;
    float    aht_hum;
    float    bmp_press;
    float    bmp_temp;
    float    bmp_alt;
    uint32_t sample_period_ms;
    uint32_t ble_adv_interval_ms;
    uint8_t  filter_mode;
    uint8_t  sensor_mask;
    bool     temp_alert;
    bool     aht_ok;
    bool     bmp_ok;
    char     payload_hex[PROTO_PAYLOAD_HEX_MAX];
    char     payload_dec[PROTO_PAYLOAD_DEC_MAX];
    bool     synced;
    int      retry_count;
} db_reading_row_t;

typedef struct {
    int64_t id;
    char    event_uid[DB_UID_MAX];
    char    device_id[DB_DEV_MAX];
    char    created_at[DB_TIME_MAX];
    char    level[16];
    char    message[256];
    bool    synced;
} db_event_row_t;

typedef struct {
    int   total_rows;
    int   aht_valid_count;
    float aht_temp_min, aht_temp_avg, aht_temp_max;
    float aht_hum_min,  aht_hum_avg,  aht_hum_max;
    int   bmp_valid_count;
    float bmp_press_min, bmp_press_avg, bmp_press_max;
    float bmp_temp_min,  bmp_temp_avg,  bmp_temp_max;
    int   alert_count;
    int   synced_count;
    int   pending_count;
} db_stats_summary_t;

typedef struct {
    int                count;
    db_reading_row_t   rows[DB_MAX_QUERY_ROWS];
    db_stats_summary_t summary;
} db_query_result_t;

typedef struct {
    int      total_readings;
    int      synced_readings;
    int      pending_readings;
    int      total_events;
    int      pending_events;
    uint32_t rejected_invalid;
    uint32_t rejected_duplicate;
} db_overview_t;

bool db_init(const char *db_path);
void db_close(void);

/* Kiểm tra hợp lệ + chống trùng + lưu 1 mẫu cảm biến vào SQLite */
bool db_insert_reading(const char *device_id,
                       const char *recorded_at,
                       const char *record_uid,
                       const sensor_sample_t *s);

/* Lưu sự kiện hệ thống (mất kết nối, phục hồi, lỗi...) vào bảng system_events */
bool db_insert_event(const char *device_id,
                     const char *created_at,
                     const char *level,
                     const char *message);

/* Truy vấn có lọc theo khoảng thời gian, loại cảm biến, giới hạn số dòng + thống kê */
bool db_query_readings(const char *from_ts,
                       const char *to_ts,
                       db_sensor_filter_t filter,
                       int limit,
                       db_query_result_t *out);

/* Tính thống kê tổng hợp từ danh sách bản ghi (dùng chung cho cả Local & Cloud) */
void db_compute_summary(const db_reading_row_t *rows, int count, db_stats_summary_t *out);

/* Phục vụ luồng đồng bộ Cloud (lấy batch chưa sync, đánh dấu đã sync hoặc tăng retry) */
int  db_fetch_pending_readings(db_reading_row_t *out, int max_count);
bool db_mark_readings_synced(const int64_t *ids, int count);
void db_increment_readings_retry(const int64_t *ids, int count);

int  db_fetch_pending_events(db_event_row_t *out, int max_count);
bool db_mark_events_synced(const int64_t *ids, int count);

/* Lấy thống kê tổng quan CSDL local (hỗ trợ kiểm tra nhất quán Local vs Cloud) */
void db_get_overview(const char *device_id_filter, db_overview_t *out);

#endif /* PC_APP_DATABASE_H */
