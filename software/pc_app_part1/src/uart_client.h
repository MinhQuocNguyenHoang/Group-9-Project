#ifndef PC_APP_UART_CLIENT_H
#define PC_APP_UART_CLIENT_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include "protocol.h"
#include "serial_port.h"

/* Tin nhắn Win32 gửi từ luồng UART nền về cửa sổ GUI */
#define WM_APP_SAMPLE_UPDATED   (WM_APP + 1)
#define WM_APP_CFG_UPDATED      (WM_APP + 2)
#define WM_APP_LINK_CHANGED     (WM_APP + 3)
#define WM_APP_LOG_LINE         (WM_APP + 4)
#define WM_APP_STATS_UPDATED    (WM_APP + 5)

#define UART_HISTORY_LEN        60

typedef enum {
    UART_LINK_DISCONNECTED = 0,
    UART_LINK_CONNECTED,
    UART_LINK_RECONNECTING
} uart_link_state_t;

typedef struct {
    uint32_t rx_data_ok;
    uint32_t rx_cfg_ok;
    uint32_t rx_bad_cs;
    uint32_t rx_malformed;
    uint32_t tx_cmds;
    uint32_t tx_retries;
    uint32_t disconnects;
    uint32_t reconnects;
} uart_stats_t;

typedef struct {
    uart_link_state_t link_state;
    char              port_name[SERIAL_PORT_NAME_LEN];
    uint32_t          baudrate;
    bool              has_sample;
    sensor_sample_t   last_sample;
    mcu_config_t      mcu_cfg;
    uart_stats_t      stats;

    /* Ring-buffer lịch sử 60 mẫu gần nhất để vẽ biểu đồ realtime */
    int               hist_count;
    float             hist_aht_t[UART_HISTORY_LEN];
    float             hist_aht_h[UART_HISTORY_LEN];
    float             hist_bmp_p[UART_HISTORY_LEN];
    float             hist_bmp_t[UART_HISTORY_LEN];
    bool              hist_aht_ok[UART_HISTORY_LEN];
    bool              hist_bmp_ok[UART_HISTORY_LEN];
} uart_snapshot_t;

void uart_client_init(HWND notify_hwnd);
void uart_client_shutdown(void);

bool uart_client_connect(const char *port_name, uint32_t baudrate);
void uart_client_disconnect(void);

/* Gửi lệnh bất đồng bộ (không bao giờ treo UI), tự đóng khung XOR + retry */
bool uart_client_enqueue_cmd(const char *cmd_body, proto_frame_type_t expected_reply);

/* Gửi thử khung cố tình sai checksum để demo cơ chế phát hiện lỗi */
bool uart_client_enqueue_corrupt_test(const char *cmd_body);

/* Lấy bản sao an toàn (thread-safe) của toàn bộ trạng thái để GUI vẽ */
void uart_client_get_snapshot(uart_snapshot_t *out);

void uart_client_clear_history(void);

#endif /* PC_APP_UART_CLIENT_H */
