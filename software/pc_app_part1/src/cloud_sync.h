#ifndef PC_APP_CLOUD_SYNC_H
#define PC_APP_CLOUD_SYNC_H

#include <stdint.h>
#include <stdbool.h>
#include "database.h"

#define CLOUD_URL_MAX       256
#define CLOUD_KEY_MAX       512
#define CLOUD_DEV_MAX       32
#define CLOUD_MSG_MAX       256

typedef enum {
    CLOUD_STATE_DISABLED = 0,
    CLOUD_STATE_ONLINE,
    CLOUD_STATE_OFFLINE_RETRY,
    CLOUD_STATE_AUTH_ERROR
} cloud_state_t;

typedef struct {
    bool enabled;
    char base_url[CLOUD_URL_MAX];
    char api_key[CLOUD_KEY_MAX];
    char device_id[CLOUD_DEV_MAX];
    int  sync_interval_s;
} cloud_config_t;

typedef struct {
    cloud_state_t state;
    uint32_t      total_uploaded;
    uint32_t      retry_failures;
    char          last_status_msg[CLOUD_MSG_MAX];
} cloud_status_t;

typedef struct {
    bool ok;
    bool consistent;
    int  local_total;
    int  local_synced;
    int  local_pending;
    int  cloud_total;
    char message[CLOUD_MSG_MAX];
} cloud_consistency_t;

/* Tải / lưu cấu hình kết nối Cloud từ file cloud_config.ini */
void cloud_config_load(const char *ini_path, cloud_config_t *cfg);
bool cloud_config_save(const char *ini_path, const cloud_config_t *cfg);

/* Khởi động / tắt luồng nền đồng bộ & retry mất mạng tự động */
void cloud_sync_start(const cloud_config_t *initial_cfg);
void cloud_sync_stop(void);
void cloud_sync_update_config(const cloud_config_t *cfg);
void cloud_sync_get_config(cloud_config_t *out);
void cloud_sync_get_status(cloud_status_t *out);

/* Kích hoạt đồng bộ ngay lập tức (hoặc chạy đồng bộ 1 lượt để kiểm thử) */
void cloud_sync_trigger_now(void);

/* Kiểm tra kết nối + xác thực API key tới Cloud */
bool cloud_test_connection(const cloud_config_t *cfg, char *msg_out, size_t msg_size);

/* Truy vấn & lọc dữ liệu trực tiếp từ Cloud (Supabase PostgREST) */
bool cloud_query_readings(const cloud_config_t *cfg,
                          const char *from_ts,
                          const char *to_ts,
                          db_sensor_filter_t filter,
                          int limit,
                          db_query_result_t *out,
                          char *err_msg,
                          size_t err_size);

/* Đối chiếu kiểm tra nhất quán dữ liệu giữa Local SQLite và Cloud Server */
bool cloud_check_consistency(const cloud_config_t *cfg, cloud_consistency_t *out);

#endif /* PC_APP_CLOUD_SYNC_H */
