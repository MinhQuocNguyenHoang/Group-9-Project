#include "uart_client.h"
#include "logger.h"
#include "database.h"
#include "cloud_sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CMD_QUEUE_SIZE          16
#define CMD_TIMEOUT_MS          1200ULL
#define CMD_MAX_RETRIES         3
#define RECONNECT_INTERVAL_MS   1500ULL
#define PING_PROBE_WAIT_MS      2000ULL
#define RX_LINE_BUF_SIZE        512

typedef struct {
    char               cmd_body[128];
    proto_frame_type_t expected_reply;
    bool               corrupt_test;
} queued_cmd_t;

typedef struct {
    HWND             hwnd;
    CRITICAL_SECTION lock;
    HANDLE           worker_thread;
    volatile bool    running;

    serial_port_t    serial;
    bool             want_connected;
    uart_link_state_t link_state;
    char             target_port[SERIAL_PORT_NAME_LEN];
    uint32_t         target_baud;

    bool             has_sample;
    sensor_sample_t  last_sample;
    mcu_config_t     mcu_cfg;
    uart_stats_t     stats;

    /* Lịch sử cho biểu đồ */
    int              hist_count;
    float            hist_aht_t[UART_HISTORY_LEN];
    float            hist_aht_h[UART_HISTORY_LEN];
    float            hist_bmp_p[UART_HISTORY_LEN];
    float            hist_bmp_t[UART_HISTORY_LEN];
    bool             hist_aht_ok[UART_HISTORY_LEN];
    bool             hist_bmp_ok[UART_HISTORY_LEN];

    /* Hàng đợi lệnh TX (không chặn luồng UI) */
    queued_cmd_t     cmd_q[CMD_QUEUE_SIZE];
    int              cmd_head;
    int              cmd_tail;
    int              cmd_count;

    /* Trạng thái lệnh đang chờ phản hồi */
    bool             cmd_active;
    queued_cmd_t     active_cmd;
    int              active_attempt;
    ULONGLONG        active_sent_tick;

    /* Giám sát kết nối */
    ULONGLONG        last_rx_tick;
    ULONGLONG        last_reconnect_try;
    bool             ping_in_flight;
    ULONGLONG        ping_sent_tick;
    char             session_tag[24];
} uart_client_ctx_t;

static uart_client_ctx_t g_uc;

static void post_ui_log(const char *tag, const char *fmt, ...)
{
    char msg[384];
    char ts[32];
    logger_format_timestamp(ts, sizeof(ts));

    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);

    logger_write_event(tag, "%s", msg);

    if (tag && ((strcmp(tag, "LINK") == 0) || (strcmp(tag, "SYNC") == 0) ||
                (strcmp(tag, "MCU_ERR") == 0) || (strcmp(tag, "BAD_CS") == 0) ||
                (strcmp(tag, "PASS") == 0))) {
        char ts_sec[24];
        snprintf(ts_sec, sizeof(ts_sec), "%.19s", ts);
        cloud_config_t ccfg;
        cloud_sync_get_config(&ccfg);
        db_insert_event(ccfg.device_id[0] ? ccfg.device_id : "Nhom10_ENV", ts_sec, tag, msg);
    }

    if ((g_uc.hwnd != NULL) && IsWindow(g_uc.hwnd)) {
        char *heap_str = (char *)malloc(448);
        if (heap_str != NULL) {
            snprintf(heap_str, 448, "[%s] [%s] %s", ts + 11, tag, msg);
            if (!PostMessageA(g_uc.hwnd, WM_APP_LOG_LINE, 0, (LPARAM)heap_str)) {
                free(heap_str);
            }
        }
    }
}

static void notify_ui(UINT msg)
{
    if ((g_uc.hwnd != NULL) && IsWindow(g_uc.hwnd)) {
        PostMessageW(g_uc.hwnd, msg, 0, 0);
    }
}

static void push_history_locked(const sensor_sample_t *s)
{
    if (g_uc.hist_count < UART_HISTORY_LEN) {
        int idx = g_uc.hist_count++;
        g_uc.hist_aht_t[idx]  = s->aht_temp;
        g_uc.hist_aht_h[idx]  = s->aht_hum;
        g_uc.hist_bmp_p[idx]  = s->bmp_press;
        g_uc.hist_bmp_t[idx]  = s->bmp_temp;
        g_uc.hist_aht_ok[idx] = s->aht_ok;
        g_uc.hist_bmp_ok[idx] = s->bmp_ok;
    } else {
        memmove(&g_uc.hist_aht_t[0],  &g_uc.hist_aht_t[1],  (UART_HISTORY_LEN - 1) * sizeof(float));
        memmove(&g_uc.hist_aht_h[0],  &g_uc.hist_aht_h[1],  (UART_HISTORY_LEN - 1) * sizeof(float));
        memmove(&g_uc.hist_bmp_p[0],  &g_uc.hist_bmp_p[1],  (UART_HISTORY_LEN - 1) * sizeof(float));
        memmove(&g_uc.hist_bmp_t[0],  &g_uc.hist_bmp_t[1],  (UART_HISTORY_LEN - 1) * sizeof(float));
        memmove(&g_uc.hist_aht_ok[0], &g_uc.hist_aht_ok[1], (UART_HISTORY_LEN - 1) * sizeof(bool));
        memmove(&g_uc.hist_bmp_ok[0], &g_uc.hist_bmp_ok[1], (UART_HISTORY_LEN - 1) * sizeof(bool));
        int last = UART_HISTORY_LEN - 1;
        g_uc.hist_aht_t[last]  = s->aht_temp;
        g_uc.hist_aht_h[last]  = s->aht_hum;
        g_uc.hist_bmp_p[last]  = s->bmp_press;
        g_uc.hist_bmp_t[last]  = s->bmp_temp;
        g_uc.hist_aht_ok[last] = s->aht_ok;
        g_uc.hist_bmp_ok[last] = s->bmp_ok;
    }
}

static bool enqueue_internal(const char *cmd_body, proto_frame_type_t expect, bool corrupt_test)
{
    if ((cmd_body == NULL) || (cmd_body[0] == '\0')) {
        return false;
    }
    EnterCriticalSection(&g_uc.lock);
    if (g_uc.cmd_count >= CMD_QUEUE_SIZE) {
        LeaveCriticalSection(&g_uc.lock);
        return false;
    }
    queued_cmd_t *slot = &g_uc.cmd_q[g_uc.cmd_tail];
    snprintf(slot->cmd_body, sizeof(slot->cmd_body), "%s", cmd_body);
    slot->expected_reply = expect;
    slot->corrupt_test   = corrupt_test;
    g_uc.cmd_tail = (g_uc.cmd_tail + 1) % CMD_QUEUE_SIZE;
    g_uc.cmd_count++;
    LeaveCriticalSection(&g_uc.lock);
    return true;
}

static void transmit_active_cmd(void)
{
    char frame[PROTO_MAX_FRAME_LEN];
    int n = g_uc.active_cmd.corrupt_test
                ? proto_build_corrupt_command(frame, sizeof(frame), g_uc.active_cmd.cmd_body)
                : proto_build_command(frame, sizeof(frame), g_uc.active_cmd.cmd_body);
    if (n <= 0) {
        g_uc.cmd_active = false;
        return;
    }

    int w = serial_write(&g_uc.serial, frame, (size_t)n);
    g_uc.active_sent_tick = GetTickCount64();

    EnterCriticalSection(&g_uc.lock);
    g_uc.stats.tx_cmds++;
    if (g_uc.active_attempt > 1) {
        g_uc.stats.tx_retries++;
    }
    LeaveCriticalSection(&g_uc.lock);

    if (w == n) {
        /* Xóa \r\n khi in log cho đẹp */
        frame[strcspn(frame, "\r\n")] = '\0';
        if (g_uc.active_cmd.corrupt_test) {
            post_ui_log("TEST", "Gui khung CO TINH SAI CHECKSUM: %s", frame);
        } else {
            post_ui_log("TX", "%s (lan %d/%d)", frame, g_uc.active_attempt, CMD_MAX_RETRIES);
        }
    } else {
        post_ui_log("WARN", "Ghi UART that bai cho lenh %s", g_uc.active_cmd.cmd_body);
    }
    notify_ui(WM_APP_STATS_UPDATED);
}

static void handle_incoming_line(const char *line)
{
    proto_parsed_frame_t f;
    proto_frame_type_t ftype = proto_parse_line(line, &f);
    ULONGLONG now = GetTickCount64();

    switch (ftype) {
        case FRAME_DATA: {
            EnterCriticalSection(&g_uc.lock);
            g_uc.last_sample    = f.data;
            g_uc.has_sample     = true;
            g_uc.last_rx_tick   = now;
            g_uc.ping_in_flight = false;
            g_uc.stats.rx_data_ok++;
            g_uc.mcu_cfg.sample_period_ms    = f.data.sample_period_ms;
            g_uc.mcu_cfg.ble_adv_interval_ms = f.data.ble_adv_interval_ms;
            g_uc.mcu_cfg.filter_mode         = f.data.filter_mode;
            g_uc.mcu_cfg.sensor_mask         = f.data.sensor_mask;
            push_history_locked(&f.data);
            LeaveCriticalSection(&g_uc.lock);

            logger_write_sample(&f.data);

            /* Lưu bền vững vào SQLite Local & kích hoạt đồng bộ Cloud (F4) */
            char ts_full[32], ts_sec[24], uid[DB_UID_MAX];
            logger_format_timestamp(ts_full, sizeof(ts_full));
            snprintf(ts_sec, sizeof(ts_sec), "%.19s", ts_full);

            cloud_config_t ccfg;
            cloud_sync_get_config(&ccfg);
            const char *dev = (ccfg.device_id[0] != '\0') ? ccfg.device_id : "Nhom10_ENV";
            snprintf(uid, sizeof(uid), "%s_%s_%06lu",
                     dev, g_uc.session_tag, (unsigned long)f.data.sample_id);

            if (db_insert_reading(dev, ts_sec, uid, &f.data)) {
                cloud_sync_trigger_now();
            }

            notify_ui(WM_APP_SAMPLE_UPDATED);
            notify_ui(WM_APP_STATS_UPDATED);
            break;
        }

        case FRAME_CFG: {
            EnterCriticalSection(&g_uc.lock);
            g_uc.mcu_cfg        = f.cfg;
            g_uc.last_rx_tick   = now;
            g_uc.ping_in_flight = false;
            g_uc.stats.rx_cfg_ok++;
            if (g_uc.cmd_active && (g_uc.active_cmd.expected_reply == FRAME_CFG)) {
                g_uc.cmd_active = false;
            }
            LeaveCriticalSection(&g_uc.lock);

            post_ui_log("SYNC",
                        "Dong bo CFG: Period=%lums BLE=%lums Filter=%s Mask=%u Stream=%u Thresh=%.2fC Name=%s",
                        (unsigned long)f.cfg.sample_period_ms,
                        (unsigned long)f.cfg.ble_adv_interval_ms,
                        proto_filter_name(f.cfg.filter_mode),
                        (unsigned int)f.cfg.sensor_mask,
                        f.cfg.stream_uart_enable ? 1U : 0U,
                        f.cfg.temp_alert_thresh,
                        f.cfg.device_name);
            notify_ui(WM_APP_CFG_UPDATED);
            notify_ui(WM_APP_STATS_UPDATED);
            break;
        }

        case FRAME_ACK: {
            bool auto_resync = false;
            EnterCriticalSection(&g_uc.lock);
            g_uc.last_rx_tick   = now;
            g_uc.ping_in_flight = false;
            if (g_uc.cmd_active && (g_uc.active_cmd.expected_reply == FRAME_ACK)) {
                if ((strncmp(g_uc.active_cmd.cmd_body, "SET:", 4) == 0) ||
                    (strcmp(g_uc.active_cmd.cmd_body, "RESET:CFG") == 0)) {
                    auto_resync = true;
                }
                g_uc.cmd_active = false;
            }
            LeaveCriticalSection(&g_uc.lock);

            post_ui_log("ACK", "MCU xac nhan: %s", f.text);
            if (auto_resync) {
                enqueue_internal("GET:CFG", FRAME_CFG, false);
            }
            break;
        }

        case FRAME_PONG: {
            EnterCriticalSection(&g_uc.lock);
            g_uc.last_rx_tick   = now;
            g_uc.ping_in_flight = false;
            if (g_uc.cmd_active && (g_uc.active_cmd.expected_reply == FRAME_PONG)) {
                g_uc.cmd_active = false;
            }
            LeaveCriticalSection(&g_uc.lock);

            post_ui_log("PONG", "Ket noi MCU tot (%s)", f.text);
            break;
        }

        case FRAME_ERR: {
            bool retry_bad_cs = false;
            bool was_corrupt_test = false;
            EnterCriticalSection(&g_uc.lock);
            g_uc.last_rx_tick   = now;
            g_uc.ping_in_flight = false;
            if (g_uc.cmd_active) {
                was_corrupt_test = g_uc.active_cmd.corrupt_test;
                if (!was_corrupt_test && (strstr(f.text, "BAD_CHECKSUM") != NULL) &&
                    (g_uc.active_attempt < CMD_MAX_RETRIES)) {
                    retry_bad_cs = true;
                    g_uc.active_attempt++;
                } else {
                    g_uc.cmd_active = false;
                }
            }
            LeaveCriticalSection(&g_uc.lock);

            if (was_corrupt_test) {
                post_ui_log("PASS", "MCU da phat hien & tu choi khung sai checksum: $ERR,%s", f.text);
            } else if (retry_bad_cs) {
                post_ui_log("WARN", "MCU bao %s -> tu dong gui lai...", f.text);
                transmit_active_cmd();
            } else {
                post_ui_log("MCU_ERR", "MCU tu choi lenh: %s", f.text);
            }
            break;
        }

        case FRAME_BAD_CHECKSUM: {
            EnterCriticalSection(&g_uc.lock);
            g_uc.stats.rx_bad_cs++;
            LeaveCriticalSection(&g_uc.lock);
            post_ui_log("BAD_CS", "Loai bo khung sai checksum: %s", f.text);
            notify_ui(WM_APP_STATS_UPDATED);
            break;
        }

        case FRAME_MALFORMED: {
            EnterCriticalSection(&g_uc.lock);
            g_uc.stats.rx_malformed++;
            LeaveCriticalSection(&g_uc.lock);
            post_ui_log("MALFORM", "Loai bo khung sai dinh dang: %s", f.text);
            notify_ui(WM_APP_STATS_UPDATED);
            break;
        }

        case FRAME_TEXT_LOG: {
            post_ui_log("MCU", "%s", f.text);
            break;
        }

        default:
            break;
    }
}

static void drop_link_to_reconnecting(const char *reason)
{
    EnterCriticalSection(&g_uc.lock);
    serial_close(&g_uc.serial);
    if (g_uc.want_connected) {
        g_uc.link_state = UART_LINK_RECONNECTING;
    } else {
        g_uc.link_state = UART_LINK_DISCONNECTED;
    }
    g_uc.ping_in_flight = false;
    g_uc.cmd_active     = false;
    g_uc.stats.disconnects++;
    g_uc.last_reconnect_try = GetTickCount64();
    LeaveCriticalSection(&g_uc.lock);

    post_ui_log("LINK", "%s", reason);
    notify_ui(WM_APP_LINK_CHANGED);
    notify_ui(WM_APP_STATS_UPDATED);
}

static DWORD WINAPI uart_worker_proc(LPVOID param)
{
    (void)param;
    char rx_chunk[128];
    char line_buf[RX_LINE_BUF_SIZE];
    size_t line_len = 0;

    while (g_uc.running) {
        ULONGLONG now = GetTickCount64();

        EnterCriticalSection(&g_uc.lock);
        bool want = g_uc.want_connected;
        uart_link_state_t st = g_uc.link_state;
        char port_copy[SERIAL_PORT_NAME_LEN];
        snprintf(port_copy, sizeof(port_copy), "%s", g_uc.target_port);
        uint32_t baud_copy = g_uc.target_baud;
        ULONGLONG last_try = g_uc.last_reconnect_try;
        LeaveCriticalSection(&g_uc.lock);

        if (!want) {
            if (g_uc.serial.is_open) {
                EnterCriticalSection(&g_uc.lock);
                serial_close(&g_uc.serial);
                g_uc.link_state = UART_LINK_DISCONNECTED;
                g_uc.cmd_active = false;
                LeaveCriticalSection(&g_uc.lock);
                notify_ui(WM_APP_LINK_CHANGED);
            }
            line_len = 0;
            Sleep(50);
            continue;
        }

        /* Đang chờ kết nối / tự động kết nối lại */
        if (st != UART_LINK_CONNECTED) {
            if ((now - last_try) >= RECONNECT_INTERVAL_MS) {
                bool opened = serial_open(&g_uc.serial, port_copy, baud_copy);
                EnterCriticalSection(&g_uc.lock);
                g_uc.last_reconnect_try = now;
                if (opened) {
                    bool was_reconnecting = (g_uc.link_state == UART_LINK_RECONNECTING);
                    g_uc.link_state     = UART_LINK_CONNECTED;
                    g_uc.last_rx_tick   = now;
                    g_uc.ping_in_flight = false;
                    if (was_reconnecting) {
                        g_uc.stats.reconnects++;
                    }
                    line_len = 0;
                    LeaveCriticalSection(&g_uc.lock);

                    post_ui_log("LINK", "%s %s @ %lu 8N1 -> dang dong bo cau hinh...",
                                was_reconnecting ? "Da phuc hoi ket noi" : "Da ket noi",
                                port_copy, (unsigned long)baud_copy);
                    notify_ui(WM_APP_LINK_CHANGED);
                    notify_ui(WM_APP_STATS_UPDATED);
                    enqueue_internal("GET:CFG", FRAME_CFG, false);
                } else {
                    g_uc.link_state = UART_LINK_RECONNECTING;
                    LeaveCriticalSection(&g_uc.lock);
                    notify_ui(WM_APP_LINK_CHANGED);
                }
            }
            Sleep(50);
            continue;
        }

        /* 1. Xử lý gửi lệnh trong hàng đợi TX hoặc retry nếu timeout */
        bool need_tx = false;
        bool timed_out_final = false;
        char failed_cmd_name[128] = {0};

        EnterCriticalSection(&g_uc.lock);
        if (g_uc.cmd_active) {
            if ((now - g_uc.active_sent_tick) >= CMD_TIMEOUT_MS) {
                if (!g_uc.active_cmd.corrupt_test && (g_uc.active_attempt < CMD_MAX_RETRIES)) {
                    g_uc.active_attempt++;
                    need_tx = true;
                } else {
                    snprintf(failed_cmd_name, sizeof(failed_cmd_name), "%s", g_uc.active_cmd.cmd_body);
                    g_uc.cmd_active = false;
                    timed_out_final = true;
                }
            }
        } else if (g_uc.cmd_count > 0) {
            g_uc.active_cmd     = g_uc.cmd_q[g_uc.cmd_head];
            g_uc.cmd_head       = (g_uc.cmd_head + 1) % CMD_QUEUE_SIZE;
            g_uc.cmd_count--;
            g_uc.cmd_active     = true;
            g_uc.active_attempt = 1;
            need_tx             = true;
        }
        LeaveCriticalSection(&g_uc.lock);

        if (timed_out_final) {
            post_ui_log("TIMEOUT", "Khong nhan duoc phan hoi cho lenh '%s'", failed_cmd_name);
        } else if (need_tx) {
            transmit_active_cmd();
        }

        /* 2. Đọc dữ liệu UART */
        int n = serial_read(&g_uc.serial, rx_chunk, sizeof(rx_chunk));
        if (n < 0) {
            drop_link_to_reconnecting("MAT KET NOI cong COM (rut cap/loi phan cung). Dang tu dong ket noi lai...");
            continue;
        }

        for (int i = 0; i < n; i++) {
            char c = rx_chunk[i];
            if ((c == '\r') || (c == '\n')) {
                if (line_len > 0U) {
                    line_buf[line_len] = '\0';
                    handle_incoming_line(line_buf);
                    line_len = 0;
                }
            } else if (line_len < (sizeof(line_buf) - 1U)) {
                line_buf[line_len++] = c;
            } else {
                line_len = 0;
            }
        }

        /* 3. Giám sát timeout mềm qua PING */
        now = GetTickCount64();
        bool send_probe = false;
        bool probe_failed = false;

        EnterCriticalSection(&g_uc.lock);
        uint32_t period = g_uc.mcu_cfg.synced ? g_uc.mcu_cfg.sample_period_ms : 1000U;
        ULONGLONG silent_limit = (ULONGLONG)period * 3ULL + 2000ULL;
        if (silent_limit < 5000ULL) silent_limit = 5000ULL;
        if (g_uc.mcu_cfg.synced && !g_uc.mcu_cfg.stream_uart_enable) {
            silent_limit = 10000ULL;
        }

        if (!g_uc.ping_in_flight && ((now - g_uc.last_rx_tick) > silent_limit)) {
            g_uc.ping_in_flight = true;
            g_uc.ping_sent_tick = now;
            send_probe = true;
        } else if (g_uc.ping_in_flight && ((now - g_uc.ping_sent_tick) > PING_PROBE_WAIT_MS)) {
            probe_failed = true;
        }
        LeaveCriticalSection(&g_uc.lock);

        if (send_probe) {
            char ping_frame[32];
            if (proto_build_command(ping_frame, sizeof(ping_frame), "PING") > 0) {
                if (serial_write(&g_uc.serial, ping_frame, strlen(ping_frame)) <= 0) {
                    probe_failed = true;
                } else {
                    post_ui_log("LINK", "Duong truyen im lang -> gui PING kiem tra ket noi");
                }
            }
        }

        if (probe_failed) {
            drop_link_to_reconnecting("MCU khong phan hoi PING -> dong cong & tu dong ket noi lai...");
        }
    }

    serial_close(&g_uc.serial);
    return 0;
}

void uart_client_init(HWND notify_hwnd)
{
    memset(&g_uc, 0, sizeof(g_uc));
    g_uc.hwnd          = notify_hwnd;
    g_uc.serial.handle = INVALID_HANDLE_VALUE;
    g_uc.running       = true;

    SYSTEMTIME st;
    GetLocalTime(&st);
    snprintf(g_uc.session_tag, sizeof(g_uc.session_tag), "%04u%02u%02u%02u%02u%02u",
             st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    InitializeCriticalSection(&g_uc.lock);
    logger_init("sensor_log.csv", "events.log");
    (void)db_init("env_data.db");

    cloud_config_t ccfg;
    cloud_config_load("cloud_config.ini", &ccfg);
    cloud_sync_start(&ccfg);

    logger_write_event("INFO", "=== GUI Application Started (SQLite + Cloud F4 Ready) ===");
    g_uc.worker_thread = CreateThread(NULL, 0, uart_worker_proc, NULL, 0, NULL);
}

void uart_client_shutdown(void)
{
    g_uc.running = false;
    if (g_uc.worker_thread != NULL) {
        WaitForSingleObject(g_uc.worker_thread, 2500);
        CloseHandle(g_uc.worker_thread);
        g_uc.worker_thread = NULL;
    }
    cloud_sync_stop();
    db_close();
    logger_write_event("INFO", "=== GUI Application Exited ===");
    logger_close();
    DeleteCriticalSection(&g_uc.lock);
}

bool uart_client_connect(const char *port_name, uint32_t baudrate)
{
    if ((port_name == NULL) || (port_name[0] == '\0')) {
        return false;
    }
    EnterCriticalSection(&g_uc.lock);
    serial_close(&g_uc.serial);
    snprintf(g_uc.target_port, sizeof(g_uc.target_port), "%s", port_name);
    g_uc.target_baud        = baudrate;
    g_uc.want_connected     = true;
    g_uc.link_state         = UART_LINK_DISCONNECTED;
    g_uc.last_reconnect_try = 0; /* Mở kết nối ngay lập tức */
    g_uc.cmd_active         = false;
    g_uc.cmd_head = g_uc.cmd_tail = g_uc.cmd_count = 0;
    LeaveCriticalSection(&g_uc.lock);

    post_ui_log("LINK", "Dang ket noi %s @ %lu baud...", port_name, (unsigned long)baudrate);
    notify_ui(WM_APP_LINK_CHANGED);
    return true;
}

void uart_client_disconnect(void)
{
    EnterCriticalSection(&g_uc.lock);
    g_uc.want_connected = false;
    g_uc.link_state     = UART_LINK_DISCONNECTED;
    g_uc.cmd_active     = false;
    g_uc.cmd_head = g_uc.cmd_tail = g_uc.cmd_count = 0;
    LeaveCriticalSection(&g_uc.lock);

    post_ui_log("LINK", "Nguoi dung da ngat ket noi cong COM.");
    notify_ui(WM_APP_LINK_CHANGED);
}

bool uart_client_enqueue_cmd(const char *cmd_body, proto_frame_type_t expected_reply)
{
    return enqueue_internal(cmd_body, expected_reply, false);
}

bool uart_client_enqueue_corrupt_test(const char *cmd_body)
{
    return enqueue_internal(cmd_body, FRAME_ERR, true);
}

void uart_client_get_snapshot(uart_snapshot_t *out)
{
    if (out == NULL) return;
    EnterCriticalSection(&g_uc.lock);
    out->link_state  = g_uc.link_state;
    snprintf(out->port_name, sizeof(out->port_name), "%s", g_uc.target_port);
    out->baudrate    = g_uc.target_baud;
    out->has_sample  = g_uc.has_sample;
    out->last_sample = g_uc.last_sample;
    out->mcu_cfg     = g_uc.mcu_cfg;
    out->stats       = g_uc.stats;
    out->hist_count  = g_uc.hist_count;
    memcpy(out->hist_aht_t,  g_uc.hist_aht_t,  sizeof(out->hist_aht_t));
    memcpy(out->hist_aht_h,  g_uc.hist_aht_h,  sizeof(out->hist_aht_h));
    memcpy(out->hist_bmp_p,  g_uc.hist_bmp_p,  sizeof(out->hist_bmp_p));
    memcpy(out->hist_bmp_t,  g_uc.hist_bmp_t,  sizeof(out->hist_bmp_t));
    memcpy(out->hist_aht_ok, g_uc.hist_aht_ok, sizeof(out->hist_aht_ok));
    memcpy(out->hist_bmp_ok, g_uc.hist_bmp_ok, sizeof(out->hist_bmp_ok));
    LeaveCriticalSection(&g_uc.lock);
}

void uart_client_clear_history(void)
{
    EnterCriticalSection(&g_uc.lock);
    g_uc.hist_count = 0;
    LeaveCriticalSection(&g_uc.lock);
    notify_ui(WM_APP_SAMPLE_UPDATED);
}
