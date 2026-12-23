#ifndef PC_APP_PROTOCOL_H
#define PC_APP_PROTOCOL_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define PROTO_MAX_FRAME_LEN     256
#define PROTO_DEVICE_NAME_MAX   14
#define PROTO_BLE_PAYLOAD_LEN   8
#define PROTO_PAYLOAD_HEX_MAX   32
#define PROTO_PAYLOAD_DEC_MAX   40

typedef enum {
    FRAME_NONE = 0,
    FRAME_DATA,
    FRAME_CFG,
    FRAME_ACK,
    FRAME_ERR,
    FRAME_PONG,
    FRAME_TEXT_LOG,
    FRAME_BAD_CHECKSUM,
    FRAME_MALFORMED
} proto_frame_type_t;

typedef struct {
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
    uint8_t  ble_payload[PROTO_BLE_PAYLOAD_LEN];
    char     payload_hex[PROTO_PAYLOAD_HEX_MAX];
    char     payload_dec[PROTO_PAYLOAD_DEC_MAX];
} sensor_sample_t;

typedef struct {
    uint32_t sample_period_ms;
    uint32_t ble_adv_interval_ms;
    uint8_t  filter_mode;
    uint8_t  sensor_mask;
    bool     stream_uart_enable;
    float    temp_alert_thresh;
    char     device_name[PROTO_DEVICE_NAME_MAX + 1];
    bool     synced;
} mcu_config_t;

typedef struct {
    proto_frame_type_t type;
    sensor_sample_t    data;
    mcu_config_t       cfg;
    char               text[PROTO_MAX_FRAME_LEN];
} proto_parsed_frame_t;

uint8_t proto_calc_checksum(const char *body);

/* Đóng khung lệnh gửi xuống MCU: "$<cmd_body>*<XX>\r\n" */
int proto_build_command(char *out_buf, size_t out_size, const char *cmd_body);

/* Đóng khung cố tình sai checksum (dùng demo xử lý lỗi truyền thông) */
int proto_build_corrupt_command(char *out_buf, size_t out_size, const char *cmd_body);

/* Giải mã 1 dòng nhận được từ MCU (kiểm tra khung & XOR checksum chặt chẽ) */
proto_frame_type_t proto_parse_line(const char *raw_line, proto_parsed_frame_t *out);

const char *proto_filter_name(uint8_t mode);

/* Định dạng 8 byte BLE Manufacturer Data sang chuỗi HEX & DEC cách nhau bởi dấu cách */
void proto_format_ble_payload(const uint8_t bytes[PROTO_BLE_PAYLOAD_LEN],
                              char *hex_out, size_t hex_size,
                              char *dec_out, size_t dec_size);

/* Dựng lại 8 byte BLE payload từ giá trị cảm biến (dùng khi tương thích ngược) */
void proto_build_ble_payload_from_sample(sensor_sample_t *s);

#endif /* PC_APP_PROTOCOL_H */
