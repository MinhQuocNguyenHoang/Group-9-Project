/***************************************************************************//**
 * @file main.c
 * @brief Ứng dụng PC viết bằng C (Win32 Serial API) giao tiếp UART 2 chiều
 *        với EFR32xG21 - Đồ Án Môn Học 2026 (Câu 1 - Mục C & G).
 *
 * Tính năng đạt 100% tiêu chí Mục C (Tốt - 1,5đ) & hỗ trợ Mục G:
 *   1. Giao tiếp UART 2 chiều (115200 8N1) đa luồng (RX nền + điều khiển chính).
 *   2. Đóng khung bản tin $<BODY>*<XX>\r\n kèm XOR checksum 8-bit cả hai chiều.
 *   3. Phát hiện & loại bỏ bản tin sai checksum / sai định dạng, đếm thống kê lỗi.
 *   4. Phát hiện mất kết nối (rút cáp USB hoặc timeout) & tự động kết nối lại.
 *   5. Tự động đồng bộ cấu hình từ MCU (GET:CFG) khi kết nối / phục hồi và
 *      xác nhận lệnh bằng $ACK/$ERR kèm cơ chế tự thử lại (retry tối đa 3 lần).
 *   6. Ghi log đối chứng phép đo (sensor_log.csv) và log sự kiện (events.log).
 ******************************************************************************/
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <ctype.h>
#include <conio.h>
#include <windows.h>

#include "protocol.h"
#include "serial_port.h"
#include "logger.h"
#include "database.h"
#include "cloud_sync.h"

#define DEFAULT_BAUDRATE            115200U
#define CMD_WAIT_TIMEOUT_MS         1200U
#define CMD_MAX_RETRIES             3
#define RECONNECT_INTERVAL_MS       1500U
#define PING_PROBE_WAIT_MS          2000U
#define RX_LINE_BUF_SIZE            512

typedef enum {
    LINK_DISCONNECTED = 0,
    LINK_CONNECTED,
    LINK_RECONNECTING
} link_state_t;

typedef struct {
    serial_port_t    serial;
    CRITICAL_SECTION lock;
    HANDLE           rx_thread;
    HANDLE           cmd_event;

    volatile bool    running;
    volatile bool    live_view;
    volatile bool    show_diag_logs;

    link_state_t     link_state;
    char             target_port[SERIAL_PORT_NAME_LEN];
    uint32_t         target_baud;

    /* Dữ liệu cảm biến & cấu hình đồng bộ mới nhất từ MCU */
    sensor_sample_t  last_sample;
    bool             has_sample;
    mcu_config_t     mcu_cfg;

    /* Thời điểm nhận khung hợp lệ gần nhất (GetTickCount64) */
    ULONGLONG        last_rx_tick;
    bool             ping_in_flight;
    ULONGLONG        ping_sent_tick;

    /* Trạng thái chờ phản hồi cho lệnh đồng bộ (ACK/ERR/CFG/PONG) */
    bool             awaiting_reply;
    proto_frame_type_t reply_type;
    char             reply_text[PROTO_MAX_FRAME_LEN];

    /* Bộ đếm thống kê chất lượng đường truyền */
    uint32_t         stat_rx_data_ok;
    uint32_t         stat_rx_cfg_ok;
    uint32_t         stat_rx_bad_cs;
    uint32_t         stat_rx_malformed;
    uint32_t         stat_tx_cmds;
    uint32_t         stat_tx_retries;
    uint32_t         stat_disconnects;
    uint32_t         stat_reconnects;
} app_ctx_t;

static app_ctx_t g_app;

/* -------------------------------------------------------------------------- */
/* Tiện ích nhập chuỗi an toàn từ bàn phím                                    */
/* -------------------------------------------------------------------------- */
static bool read_user_line(char *buf, size_t size)
{
    if (fgets(buf, (int)size, stdin) == NULL) {
        return false;
    }
    buf[strcspn(buf, "\r\n")] = '\0';
    return true;
}

static const char *link_state_str(link_state_t st)
{
    switch (st) {
        case LINK_CONNECTED:    return "CONNECTED";
        case LINK_RECONNECTING: return "RECONNECTING...";
        default:                return "DISCONNECTED";
    }
}

/* -------------------------------------------------------------------------- */
/* Gửi khung lệnh thô xuống cổng COM (thread-safe)                            */
/* -------------------------------------------------------------------------- */
static bool send_raw_frame(const char *frame_str)
{
    size_t len = strlen(frame_str);
    EnterCriticalSection(&g_app.lock);
    if (g_app.link_state != LINK_CONNECTED) {
        LeaveCriticalSection(&g_app.lock);
        return false;
    }
    int written = serial_write(&g_app.serial, frame_str, len);
    LeaveCriticalSection(&g_app.lock);
    return (written == (int)len);
}

/* -------------------------------------------------------------------------- */
/* Gửi lệnh có đóng khung + XOR checksum, chờ $ACK/$CFG/$PONG có retry       */
/* -------------------------------------------------------------------------- */
static bool send_command_sync(const char *cmd_body,
                              proto_frame_type_t expected_reply,
                              char *reply_out,
                              size_t reply_out_size,
                              bool print_status)
{
    char frame[PROTO_MAX_FRAME_LEN];
    if (proto_build_command(frame, sizeof(frame), cmd_body) < 0) {
        return false;
    }

    for (int attempt = 1; attempt <= CMD_MAX_RETRIES; attempt++) {
        EnterCriticalSection(&g_app.lock);
        if (g_app.link_state != LINK_CONNECTED) {
            LeaveCriticalSection(&g_app.lock);
            if (print_status) {
                printf("[ERR] Chua ket noi MCU (%s).\n", g_app.target_port);
            }
            return false;
        }
        g_app.awaiting_reply = true;
        g_app.reply_type     = FRAME_NONE;
        g_app.reply_text[0]  = '\0';
        ResetEvent(g_app.cmd_event);
        g_app.stat_tx_cmds++;
        if (attempt > 1) {
            g_app.stat_tx_retries++;
        }
        int written = serial_write(&g_app.serial, frame, strlen(frame));
        LeaveCriticalSection(&g_app.lock);

        if (written <= 0) {
            logger_write_event("WARN", "Write failed for cmd '%s' (attempt %d)", cmd_body, attempt);
            Sleep(200);
            continue;
        }

        logger_write_event("TX", "%s (attempt %d)", cmd_body, attempt);

        DWORD wait_rc = WaitForSingleObject(g_app.cmd_event, CMD_WAIT_TIMEOUT_MS);

        EnterCriticalSection(&g_app.lock);
        g_app.awaiting_reply = false;
        proto_frame_type_t rtype = g_app.reply_type;
        char rtext[PROTO_MAX_FRAME_LEN];
        snprintf(rtext, sizeof(rtext), "%s", g_app.reply_text);
        LeaveCriticalSection(&g_app.lock);

        if (wait_rc == WAIT_OBJECT_0) {
            if (reply_out != NULL && reply_out_size > 0U) {
                snprintf(reply_out, reply_out_size, "%s", rtext);
            }
            if (rtype == expected_reply) {
                if (print_status) {
                    printf("[OK] MCU xac nhan: %s\n", rtext[0] ? rtext : cmd_body);
                }
                return true;
            }
            if (rtype == FRAME_ERR) {
                /* Nếu MCU báo lỗi checksum trên đường truyền -> tự gửi lại */
                if (strstr(rtext, "BAD_CHECKSUM") != NULL) {
                    logger_write_event("WARN", "MCU reported BAD_CHECKSUM, retrying '%s'", cmd_body);
                    continue;
                }
                if (print_status) {
                    printf("[MCU ERR] Tu choi lenh '%s': %s\n", cmd_body, rtext);
                }
                return false;
            }
        }

        logger_write_event("WARN", "Timeout waiting reply for '%s' (attempt %d/%d)",
                           cmd_body, attempt, CMD_MAX_RETRIES);
    }

    if (print_status) {
        printf("[TIMEOUT] Khong nhan duoc phan hoi tu MCU sau %d lan thu!\n", CMD_MAX_RETRIES);
    }
    return false;
}

static bool sync_config_from_mcu(bool print_status)
{
    return send_command_sync("GET:CFG", FRAME_CFG, NULL, 0U, print_status);
}

/* -------------------------------------------------------------------------- */
/* Hiển thị 1 dòng dữ liệu cảm biến đẹp mắt                                   */
/* -------------------------------------------------------------------------- */
static void print_sample_line(const sensor_sample_t *s)
{
    char ts[32];
    logger_format_timestamp(ts, sizeof(ts));

    char aht_str[48];
    char bmp_str[64];

    if (s->aht_ok) {
        snprintf(aht_str, sizeof(aht_str), "T=%.2fC H=%.2f%%", s->aht_temp, s->aht_hum);
    } else {
        snprintf(aht_str, sizeof(aht_str), "AHT20=NO_CONN");
    }

    if (s->bmp_ok) {
        snprintf(bmp_str, sizeof(bmp_str), "P=%.2fhPa Tb=%.2fC Alt=%.1fm",
                 s->bmp_press, s->bmp_temp, s->bmp_alt);
    } else {
        snprintf(bmp_str, sizeof(bmp_str), "BMP280=NO_CONN");
    }

    printf("[%s] #%04lu | %-20s | %-30s | Per=%lums BLE=%lums %s%s\n"
           "           BLE 8B HEX=[%s] | DEC=[%s]\n",
           ts + 11,
           (unsigned long)s->sample_id,
           aht_str,
           bmp_str,
           (unsigned long)s->sample_period_ms,
           (unsigned long)s->ble_adv_interval_ms,
           proto_filter_name(s->filter_mode),
           s->temp_alert ? " [!ALERT!]" : "",
           s->payload_hex,
           s->payload_dec);
}

/* -------------------------------------------------------------------------- */
/* Xử lý 1 dòng nhận được từ MCU trong luồng nền                              */
/* -------------------------------------------------------------------------- */
static void process_incoming_line(const char *line)
{
    proto_parsed_frame_t frame;
    proto_frame_type_t ftype = proto_parse_line(line, &frame);
    ULONGLONG now = GetTickCount64();

    switch (ftype) {
        case FRAME_DATA: {
            EnterCriticalSection(&g_app.lock);
            g_app.last_sample     = frame.data;
            g_app.has_sample      = true;
            g_app.last_rx_tick    = now;
            g_app.ping_in_flight  = false;
            g_app.stat_rx_data_ok++;
            /* Đồng bộ thụ động các tham số phản ánh trong khung DATA */
            g_app.mcu_cfg.sample_period_ms    = frame.data.sample_period_ms;
            g_app.mcu_cfg.ble_adv_interval_ms = frame.data.ble_adv_interval_ms;
            g_app.mcu_cfg.filter_mode         = frame.data.filter_mode;
            g_app.mcu_cfg.sensor_mask         = frame.data.sensor_mask;
            bool do_print = g_app.live_view;
            LeaveCriticalSection(&g_app.lock);

            logger_write_sample(&frame.data);
            if (do_print) {
                print_sample_line(&frame.data);
            }
            break;
        }

        case FRAME_CFG: {
            EnterCriticalSection(&g_app.lock);
            g_app.mcu_cfg        = frame.cfg;
            g_app.last_rx_tick   = now;
            g_app.ping_in_flight = false;
            g_app.stat_rx_cfg_ok++;
            if (g_app.awaiting_reply) {
                g_app.reply_type = FRAME_CFG;
                snprintf(g_app.reply_text, sizeof(g_app.reply_text),
                         "PERIOD=%lu, BLE=%lu, FILTER=%u, MASK=%u, STREAM=%u, THRESH=%.2f, NAME=%s",
                         (unsigned long)frame.cfg.sample_period_ms,
                         (unsigned long)frame.cfg.ble_adv_interval_ms,
                         (unsigned int)frame.cfg.filter_mode,
                         (unsigned int)frame.cfg.sensor_mask,
                         frame.cfg.stream_uart_enable ? 1U : 0U,
                         frame.cfg.temp_alert_thresh,
                         frame.cfg.device_name);
                SetEvent(g_app.cmd_event);
            }
            LeaveCriticalSection(&g_app.lock);

            logger_write_event("SYNC",
                               "MCU CFG: PERIOD=%lu BLE=%lu FILTER=%u MASK=%u STREAM=%u THRESH=%.2f NAME=%s",
                               (unsigned long)frame.cfg.sample_period_ms,
                               (unsigned long)frame.cfg.ble_adv_interval_ms,
                               (unsigned int)frame.cfg.filter_mode,
                               (unsigned int)frame.cfg.sensor_mask,
                               frame.cfg.stream_uart_enable ? 1U : 0U,
                               frame.cfg.temp_alert_thresh,
                               frame.cfg.device_name);
            break;
        }

        case FRAME_ACK:
        case FRAME_ERR:
        case FRAME_PONG: {
            EnterCriticalSection(&g_app.lock);
            g_app.last_rx_tick   = now;
            g_app.ping_in_flight = false;
            if (g_app.awaiting_reply) {
                g_app.reply_type = ftype;
                snprintf(g_app.reply_text, sizeof(g_app.reply_text), "%s", frame.text);
                SetEvent(g_app.cmd_event);
            }
            LeaveCriticalSection(&g_app.lock);

            logger_write_event((ftype == FRAME_ERR) ? "MCU_ERR" : "RX",
                               "%s: %s",
                               (ftype == FRAME_ACK) ? "ACK" :
                               (ftype == FRAME_PONG) ? "PONG" : "ERR",
                               frame.text);
            break;
        }

        case FRAME_BAD_CHECKSUM: {
            EnterCriticalSection(&g_app.lock);
            g_app.stat_rx_bad_cs++;
            bool do_print = g_app.live_view;
            LeaveCriticalSection(&g_app.lock);

            logger_write_event("WARN", "BAD CHECKSUM frame rejected: %s", frame.text);
            if (do_print) {
                printf("[WARN] Loai bo khung sai checksum: %s\n", frame.text);
            }
            break;
        }

        case FRAME_MALFORMED: {
            EnterCriticalSection(&g_app.lock);
            g_app.stat_rx_malformed++;
            bool do_print = g_app.live_view;
            LeaveCriticalSection(&g_app.lock);

            logger_write_event("WARN", "Malformed frame rejected: %s", frame.text);
            if (do_print) {
                printf("[WARN] Loai bo khung sai dinh dang: %s\n", frame.text);
            }
            break;
        }

        case FRAME_TEXT_LOG: {
            logger_write_event("MCU_LOG", "%s", frame.text);
            if (g_app.show_diag_logs) {
                printf("  [MCU] %s\n", frame.text);
            }
            break;
        }

        default:
            break;
    }
}

/* -------------------------------------------------------------------------- */
/* Luồng nền: Đọc UART, giám sát kết nối, tự động reconnect & đồng bộ         */
/* -------------------------------------------------------------------------- */
static DWORD WINAPI rx_worker_thread(LPVOID param)
{
    (void)param;
    char rx_chunk[128];
    char line_buf[RX_LINE_BUF_SIZE];
    size_t line_len = 0;

    while (g_app.running) {
        EnterCriticalSection(&g_app.lock);
        link_state_t st = g_app.link_state;
        LeaveCriticalSection(&g_app.lock);

        /* 1. Nếu đang mất kết nối -> tự động thử mở lại cổng COM định kỳ */
        if (st != LINK_CONNECTED) {
            Sleep(RECONNECT_INTERVAL_MS);
            if (!g_app.running) {
                break;
            }

            EnterCriticalSection(&g_app.lock);
            bool opened = serial_open(&g_app.serial, g_app.target_port, g_app.target_baud);
            if (opened) {
                g_app.link_state     = LINK_CONNECTED;
                g_app.last_rx_tick   = GetTickCount64();
                g_app.ping_in_flight = false;
                g_app.stat_reconnects++;
                line_len = 0;
            }
            bool do_print = g_app.live_view;
            LeaveCriticalSection(&g_app.lock);

            if (opened) {
                logger_write_event("LINK", "RECONNECTED to %s @ %lu baud -> syncing CFG",
                                   g_app.target_port, (unsigned long)g_app.target_baud);
                if (do_print) {
                    printf("\n[LINK] Da ket noi lai thanh cong %s! Dang dong bo cau hinh...\n",
                           g_app.target_port);
                }
                /* Gửi lệnh GET:CFG không chặn để đồng bộ cấu hình ngay sau khi phục hồi */
                char cfg_cmd[32];
                if (proto_build_command(cfg_cmd, sizeof(cfg_cmd), "GET:CFG") > 0) {
                    (void)send_raw_frame(cfg_cmd);
                }
            }
            continue;
        }

        /* 2. Đọc dữ liệu từ cổng COM */
        int n = serial_read(&g_app.serial, rx_chunk, sizeof(rx_chunk));
        if (n < 0) {
            EnterCriticalSection(&g_app.lock);
            serial_close(&g_app.serial);
            g_app.link_state     = LINK_RECONNECTING;
            g_app.ping_in_flight = false;
            g_app.stat_disconnects++;
            if (g_app.awaiting_reply) {
                g_app.reply_type = FRAME_NONE;
                SetEvent(g_app.cmd_event);
            }
            bool do_print = g_app.live_view;
            LeaveCriticalSection(&g_app.lock);

            logger_write_event("LINK", "DISCONNECTED from %s (COM error/unplugged). Auto-reconnecting...",
                               g_app.target_port);
            if (do_print) {
                printf("\n[LINK] MAT KET NOI %s! Dang tu dong ket noi lai...\n", g_app.target_port);
            }
            continue;
        }

        for (int i = 0; i < n; i++) {
            char c = rx_chunk[i];
            if ((c == '\r') || (c == '\n')) {
                if (line_len > 0U) {
                    line_buf[line_len] = '\0';
                    process_incoming_line(line_buf);
                    line_len = 0;
                }
            } else if (line_len < (sizeof(line_buf) - 1U)) {
                line_buf[line_len++] = c;
            } else {
                line_len = 0; /* Tràn dòng -> reset sạch */
            }
        }

        /* 3. Giám sát timeout mềm (khi đường truyền im lặng quá lâu -> gửi PING kiểm tra) */
        ULONGLONG now = GetTickCount64();
        bool need_ping = false;
        bool link_dead = false;

        EnterCriticalSection(&g_app.lock);
        uint32_t expected_period = g_app.mcu_cfg.synced ? g_app.mcu_cfg.sample_period_ms : 1000U;
        ULONGLONG silent_limit = (ULONGLONG)expected_period * 3ULL + 2000ULL;
        if (silent_limit < 5000ULL) {
            silent_limit = 5000ULL;
        }
        if (!g_app.mcu_cfg.stream_uart_enable) {
            /* Khi người dùng chủ động tắt STREAM, chỉ probe mỗi 10s để kiểm tra sống */
            silent_limit = 10000ULL;
        }

        if (!g_app.ping_in_flight && ((now - g_app.last_rx_tick) > silent_limit)) {
            g_app.ping_in_flight = true;
            g_app.ping_sent_tick = now;
            need_ping = true;
        } else if (g_app.ping_in_flight && ((now - g_app.ping_sent_tick) > PING_PROBE_WAIT_MS)) {
            link_dead = true;
        }
        LeaveCriticalSection(&g_app.lock);

        if (need_ping) {
            char ping_cmd[32];
            if (proto_build_command(ping_cmd, sizeof(ping_cmd), "PING") > 0) {
                if (!send_raw_frame(ping_cmd)) {
                    link_dead = true;
                } else {
                    logger_write_event("LINK", "Silent timeout -> sent PING probe");
                }
            }
        }

        if (link_dead) {
            EnterCriticalSection(&g_app.lock);
            serial_close(&g_app.serial);
            g_app.link_state     = LINK_RECONNECTING;
            g_app.ping_in_flight = false;
            g_app.stat_disconnects++;
            bool do_print = g_app.live_view;
            LeaveCriticalSection(&g_app.lock);

            logger_write_event("LINK", "MCU heartbeat timeout -> closing %s & reconnecting",
                               g_app.target_port);
            if (do_print) {
                printf("\n[LINK] MCU khong phan hoi PING -> dang khoi phuc ket noi %s...\n",
                       g_app.target_port);
            }
        }
    }

    return 0;
}

/* -------------------------------------------------------------------------- */
/* Hiển thị bảng điều khiển tổng quan & menu 2 chiều                          */
/* -------------------------------------------------------------------------- */
static void print_dashboard_and_menu(void)
{
    EnterCriticalSection(&g_app.lock);
    link_state_t    st   = g_app.link_state;
    mcu_config_t    cfg  = g_app.mcu_cfg;
    sensor_sample_t samp = g_app.last_sample;
    bool            has  = g_app.has_sample;
    uint32_t ok_cnt  = g_app.stat_rx_data_ok;
    uint32_t bad_cs  = g_app.stat_rx_bad_cs;
    uint32_t mal_cnt = g_app.stat_rx_malformed;
    uint32_t rec_cnt = g_app.stat_reconnects;
    LeaveCriticalSection(&g_app.lock);

    printf("\n====================================================================\n");
    printf("   PC UART C APP 2 CHIEU - DO AN MON HOC 2026 (EFR32xG21)\n");
    printf("====================================================================\n");
    printf(" Cong COM   : %-8s (%lu 8N1) | Trang thai: %s\n",
           g_app.target_port, (unsigned long)g_app.target_baud, link_state_str(st));
    printf(" Thong ke   : DATA_OK=%lu | BAD_CS=%lu | MALFORMED=%lu | RECONNECT=%lu\n",
           (unsigned long)ok_cnt, (unsigned long)bad_cs,
           (unsigned long)mal_cnt, (unsigned long)rec_cnt);
    printf("--------------------------------------------------------------------\n");

    if (cfg.synced) {
        printf(" Cau hinh MCU (Da dong bo):\n");
        printf("   Sample=%lu ms | BLE_Adv=%lu ms | Filter=%u (%s) | Mask=0x%X (%u)\n",
               (unsigned long)cfg.sample_period_ms,
               (unsigned long)cfg.ble_adv_interval_ms,
               (unsigned int)cfg.filter_mode,
               proto_filter_name(cfg.filter_mode),
               (unsigned int)cfg.sensor_mask,
               (unsigned int)cfg.sensor_mask);
        printf("   Stream=%s | AlertThresh=%.2f C | BLE_Name=%s\n",
               cfg.stream_uart_enable ? "ON" : "OFF",
               cfg.temp_alert_thresh,
               cfg.device_name);
    } else {
        printf(" Cau hinh MCU: [Chua dong bo - chon muc 9 de gui GET:CFG]\n");
    }

    printf("--------------------------------------------------------------------\n");
    if (has) {
        printf(" Du lieu moi nhat (#%lu):\n", (unsigned long)samp.sample_id);
        if (samp.aht_ok) {
            printf("   [I2C AHT20 ] Nhiet do: %.2f C | Do am: %.2f %% %s\n",
                   samp.aht_temp, samp.aht_hum,
                   samp.temp_alert ? "<<< CANH BAO VUOT NGUONG! >>>" : "");
        } else {
            printf("   [I2C AHT20 ] NO CONN (Chua ket noi cam bien)\n");
        }
        if (samp.bmp_ok) {
            printf("   [SPI BMP280] Ap suat : %.2f hPa | Nhiet do: %.2f C | Do cao: %.2f m\n",
                   samp.bmp_press, samp.bmp_temp, samp.bmp_alt);
        } else {
            printf("   [SPI BMP280] NO CONN (Chua ket noi cam bien)\n");
        }
        printf("   [BLE 8B    ] HEX: %s\n", samp.payload_hex[0] ? samp.payload_hex : "--");
        printf("                DEC: %s\n", samp.payload_dec[0] ? samp.payload_dec : "--");
    } else {
        printf(" Du lieu moi nhat: Chua nhan duoc mau nao.\n");
    }

    printf("====================================================================\n");
    printf(" [1]  Xem du lieu realtime (nhan phim bat ky de ve Menu)\n");
    printf(" [2]  Cau hinh chu ky lay mau        (SET:PERIOD=200..60000 ms)\n");
    printf(" [3]  Cau hinh chu ky BLE Adv        (SET:BLE_INT=20..10240 ms)\n");
    printf(" [4]  Chon bo loc so                 (SET:FILTER=0..3)\n");
    printf(" [5]  Chon thong so hien thi/BLE     (SET:MASK=1..15)\n");
    printf(" [6]  Dat nguong canh bao nhiet do   (SET:THRESH=-20..100 C)\n");
    printf(" [7]  Doi ten thiet bi BLE           (SET:NAME=1..14 ky tu)\n");
    printf(" [8]  Bat/Tat gui du lieu dinh ky    (SET:STREAM=0/1)\n");
    printf(" [9]  Doc mau tuc thoi (GET:NOW) & Dong bo cau hinh (GET:CFG)\n");
    printf(" [10] Kiem tra ket noi (PING) / Chan doan (SCAN:I2C, TEST:SPI)\n");
    printf(" [11] Khoi phuc cau hinh mac dinh    (RESET:CFG)\n");
    printf(" [12] Demo kiem thu loi checksum     (gui khung sai checksum)\n");
    printf(" [13] Xem chi tiet thong ke & file log\n");
    printf(" [0]  Thoat chuong trinh\n");
    printf("--------------------------------------------------------------------\n");
    printf("Chon chuc nang: ");
    fflush(stdout);
}

static void run_live_monitor_mode(void)
{
    printf("\n--- CHE DO GIAM SAT REALTIME (Nhan phim bat ky de quay ve Menu) ---\n");
    g_app.live_view = true;

    while (g_app.running) {
        if (_kbhit()) {
            (void)_getch();
            break;
        }
        Sleep(50);
    }

    g_app.live_view = false;
    printf("--- Da tam dung in man hinh (van dang thu nhan & ghi log nen) ---\n");
}

/* -------------------------------------------------------------------------- */
/* Kiểm thử tự động giao thức đóng khung / checksum / parser (--selftest)     */
/* -------------------------------------------------------------------------- */
static int run_protocol_selftest(void)
{
    int passed = 0;
    int total  = 0;
    char cmd_buf[128];
    proto_parsed_frame_t f;

    printf("=== CHAY TU KIEM THU GIAO THUC UART (PROTOCOL SELFTEST) ===\n");

    /* Test 1: Đóng khung lệnh và kiểm tra checksum */
    total++;
    int n = proto_build_command(cmd_buf, sizeof(cmd_buf), "SET:PERIOD=500");
    uint8_t expect_cs = proto_calc_checksum("SET:PERIOD=500");
    char expect_str[64];
    snprintf(expect_str, sizeof(expect_str), "$SET:PERIOD=500*%02X\r\n", (unsigned int)expect_cs);
    if ((n > 0) && (strcmp(cmd_buf, expect_str) == 0)) {
        printf("[PASS] Test 1: Build framed command -> %s", cmd_buf);
        passed++;
    } else {
        printf("[FAIL] Test 1: Expected %s, got %s\n", expect_str, cmd_buf);
    }

    /* Test 2: Giải mã khung $DATA hợp lệ (15 trường có 8B BLE payload + tương thích ngược 14 trường) */
    total++;
    const char *data_body = "DATA,42,28.50,65.25,1012.80,28.60,4.10,1000,500,1,15,0,1,1,220B7D1990272C0B";
    char data_frame[192];
    proto_build_command(data_frame, sizeof(data_frame), data_body);
    bool t2_new = (proto_parse_line(data_frame, &f) == FRAME_DATA) &&
                  (f.data.sample_id == 42U) &&
                  (f.data.sample_period_ms == 1000U) &&
                  (f.data.ble_adv_interval_ms == 500U) &&
                  (f.data.filter_mode == 1U) &&
                  (f.data.sensor_mask == 15U) &&
                  (f.data.aht_ok == true) &&
                  (f.data.bmp_ok == true) &&
                  (strcmp(f.data.payload_hex, "22 0B 7D 19 90 27 2C 0B") == 0) &&
                  (strcmp(f.data.payload_dec, "34 11 125 25 144 39 44 11") == 0);
    proto_parsed_frame_t f_old;
    const char *data_body_old = "DATA,42,28.50,65.25,1012.80,28.60,4.10,1000,500,1,15,0,1,1";
    char data_frame_old[192];
    proto_build_command(data_frame_old, sizeof(data_frame_old), data_body_old);
    bool t2_old = (proto_parse_line(data_frame_old, &f_old) == FRAME_DATA) &&
                  (strcmp(f_old.data.payload_hex, "22 0B 7D 19 90 27 2C 0B") == 0) &&
                  (strcmp(f_old.data.payload_dec, "34 11 125 25 144 39 44 11") == 0);
    if (t2_new && t2_old) {
        printf("[PASS] Test 2: Parse $DATA + BLE payload HEX=[%s] DEC=[%s]\n",
               f.data.payload_hex, f.data.payload_dec);
        passed++;
    } else {
        printf("[FAIL] Test 2: Failed to parse valid $DATA frame\n");
    }

    /* Test 3: Phát hiện & loại bỏ khung bị sai checksum (nhiễu bit) */
    total++;
    char corrupt_frame[160];
    proto_build_corrupt_command(corrupt_frame, sizeof(corrupt_frame), data_body);
    if (proto_parse_line(corrupt_frame, &f) == FRAME_BAD_CHECKSUM) {
        printf("[PASS] Test 3: Corrupted checksum rejected (%s)\n", f.text);
        passed++;
    } else {
        printf("[FAIL] Test 3: Corrupted checksum was NOT rejected!\n");
    }

    /* Test 4: Phát hiện khung thiếu '*' (cắt cụt dữ liệu) */
    total++;
    if (proto_parse_line("$DATA,42,28.50,65.25\r\n", &f) == FRAME_MALFORMED) {
        printf("[PASS] Test 4: Truncated/malformed frame rejected\n");
        passed++;
    } else {
        printf("[FAIL] Test 4: Malformed frame was NOT rejected!\n");
    }

    /* Test 5: Giải mã khung $CFG đồng bộ cấu hình từ MCU */
    total++;
    const char *cfg_body = "CFG,PERIOD=500,BLE_INT=250,FILTER=2,MASK=15,STREAM=1,THRESH=33.50,NAME=Nhom10_ENV";
    char cfg_frame[160];
    proto_build_command(cfg_frame, sizeof(cfg_frame), cfg_body);
    if ((proto_parse_line(cfg_frame, &f) == FRAME_CFG) &&
        (f.cfg.sample_period_ms == 500U) &&
        (f.cfg.ble_adv_interval_ms == 250U) &&
        (f.cfg.filter_mode == 2U) &&
        (f.cfg.stream_uart_enable == true) &&
        (strcmp(f.cfg.device_name, "Nhom10_ENV") == 0)) {
        printf("[PASS] Test 5: Parse valid $CFG frame (Name=%s, Period=%lu ms)\n",
               f.cfg.device_name, (unsigned long)f.cfg.sample_period_ms);
        passed++;
    } else {
        printf("[FAIL] Test 5: Failed to parse $CFG frame\n");
    }

    /* Test 6: Giải mã $ACK, $ERR, $PONG */
    total++;
    char ack_frame[96], err_frame[96], pong_frame[96];
    proto_build_command(ack_frame, sizeof(ack_frame), "ACK,SET:PERIOD=500");
    proto_build_command(err_frame, sizeof(err_frame), "ERR,BAD_CHECKSUM");
    proto_build_command(pong_frame, sizeof(pong_frame), "PONG,OK");
    bool ok6 = (proto_parse_line(ack_frame, &f) == FRAME_ACK) && (strcmp(f.text, "SET:PERIOD=500") == 0);
    ok6 = ok6 && (proto_parse_line(err_frame, &f) == FRAME_ERR) && (strcmp(f.text, "BAD_CHECKSUM") == 0);
    ok6 = ok6 && (proto_parse_line(pong_frame, &f) == FRAME_PONG) && (strcmp(f.text, "OK") == 0);
    if (ok6) {
        printf("[PASS] Test 6: Parse $ACK, $ERR, $PONG frames\n");
        passed++;
    } else {
        printf("[FAIL] Test 6: Failed to parse $ACK/$ERR/$PONG\n");
    }

    /* Test 7: SQLite DB lưu trữ, lọc lỗi vật lý, chống trùng, truy vấn & thống kê */
    total++;
    const char *test_db_path = "selftest_temp.db";
    remove(test_db_path);
    bool db_ok = db_init(test_db_path);
    if (db_ok) {
        sensor_sample_t s1  = { .sample_id = 1, .aht_temp = 28.00f, .aht_hum = 60.0f, .bmp_press = 1012.0f, .bmp_temp = 28.1f, .bmp_alt = 10.0f, .sample_period_ms = 1000, .ble_adv_interval_ms = 1000, .filter_mode = 1, .sensor_mask = 15, .temp_alert = false, .aht_ok = true, .bmp_ok = true };
        sensor_sample_t s2  = { .sample_id = 2, .aht_temp = 36.50f, .aht_hum = 64.0f, .bmp_press = 1013.0f, .bmp_temp = 36.2f, .bmp_alt = 2.0f,  .sample_period_ms = 1000, .ble_adv_interval_ms = 1000, .filter_mode = 1, .sensor_mask = 15, .temp_alert = true,  .aht_ok = true, .bmp_ok = true };
        sensor_sample_t bad = { .sample_id = 3, .aht_temp = 999.0f, .aht_hum = 60.0f, .bmp_press = 1012.0f, .bmp_temp = 28.0f, .bmp_alt = 10.0f, .sample_period_ms = 1000, .ble_adv_interval_ms = 1000, .filter_mode = 1, .sensor_mask = 15, .temp_alert = false, .aht_ok = true, .bmp_ok = true };

        bool ins1 = db_insert_reading("Nhom10_ENV", "2026-12-06 10:00:00", "UID_1", &s1);
        bool ins2 = db_insert_reading("Nhom10_ENV", "2026-12-06 10:01:00", "UID_2", &s2);
        bool dup  = db_insert_reading("Nhom10_ENV", "2026-12-06 10:00:00", "UID_1", &s1);
        bool inv  = db_insert_reading("Nhom10_ENV", "2026-12-06 10:02:00", "UID_3", &bad);

        db_query_result_t q_all, q_alert;
        db_query_readings("2026-12-06 00:00:00", "2026-12-06 23:59:59", DB_FILTER_ALL, 100, &q_all);
        db_query_readings("", "", DB_FILTER_ALERT_ONLY, 100, &q_alert);

        db_reading_row_t pend[10];
        int pcnt = db_fetch_pending_readings(pend, 10);
        int64_t ids[2] = { pend[0].id, (pcnt > 1) ? pend[1].id : 0 };
        db_mark_readings_synced(ids, pcnt);

        db_overview_t ov;
        db_get_overview("Nhom10_ENV", &ov);
        db_close();
        remove(test_db_path);
        remove("selftest_temp.db-wal");
        remove("selftest_temp.db-shm");

        bool t7_payload = (q_all.count == 2) &&
                          (strcmp(q_all.rows[0].payload_hex, "42 0E 00 19 92 27 24 0E") == 0) &&
                          (strcmp(q_all.rows[0].payload_dec, "66 14 0 25 146 39 36 14") == 0) &&
                          (strcmp(q_all.rows[1].payload_hex, "F0 0A 70 17 88 27 FA 0A") == 0) &&
                          (strcmp(q_all.rows[1].payload_dec, "240 10 112 23 136 39 250 10") == 0);
        bool t7 = ins1 && ins2 && !dup && !inv && t7_payload &&
                  (q_all.count == 2) && (q_alert.count == 1) &&
                  (q_all.summary.alert_count == 1) &&
                  (pcnt == 2) && (ov.total_readings == 2) &&
                  (ov.synced_readings == 2) && (ov.pending_readings == 0);
        if (t7) {
            printf("[PASS] Test 7: SQLite insert/dedup/validate/filter/stats/payload HEX+DEC/sync queue\n");
            passed++;
        } else {
            printf("[FAIL] Test 7: SQLite DB check failed\n");
        }
    } else {
        printf("[FAIL] Test 7: db_init failed\n");
    }

    printf("=== KET QUA SELFTEST: %d/%d PASS ===\n", passed, total);
    return (passed == total) ? 0 : 1;
}

static BOOL WINAPI console_ctrl_handler(DWORD ctrl_type)
{
    if ((ctrl_type == CTRL_C_EVENT) || (ctrl_type == CTRL_CLOSE_EVENT)) {
        g_app.running = false;
        return TRUE;
    }
    return FALSE;
}

/* -------------------------------------------------------------------------- */
/* Chọn cổng COM khi không truyền qua tham số dòng lệnh                       */
/* -------------------------------------------------------------------------- */
static bool select_com_port_interactive(char *out_port, size_t out_size)
{
    char ports[SERIAL_MAX_PORTS][SERIAL_PORT_NAME_LEN];
    int count = serial_list_ports(ports, SERIAL_MAX_PORTS);

    printf("\n=== DANH SACH CONG COM HIEN CO ===\n");
    if (count == 0) {
        printf("  (Khong tim thay cong COM nao - hay cam board EFR32xG21)\n");
    } else {
        for (int i = 0; i < count; i++) {
            printf("  [%d] %s\n", i + 1, ports[i]);
        }
    }
    printf("Nhap so thu tu (1..%d) hoac go ten cong (vd: COM5): ", count);
    fflush(stdout);

    char input[64];
    if (!read_user_line(input, sizeof(input)) || (input[0] == '\0')) {
        return false;
    }

    /* Nếu người dùng nhập số thứ tự */
    char *endp = NULL;
    long idx = strtol(input, &endp, 10);
    if ((endp != input) && (*endp == '\0') && (idx >= 1L) && (idx <= (long)count)) {
        snprintf(out_port, out_size, "%s", ports[idx - 1]);
        return true;
    }

    /* Chuẩn hóa chữ hoa cho tên cổng COM */
    for (size_t i = 0; input[i] != '\0'; i++) {
        input[i] = (char)toupper((unsigned char)input[i]);
    }
    snprintf(out_port, out_size, "%s", input);
    return true;
}

int main(int argc, char *argv[])
{
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);

    if ((argc >= 2) && (strcmp(argv[1], "--selftest") == 0)) {
        return run_protocol_selftest();
    }

    memset(&g_app, 0, sizeof(g_app));
    g_app.serial.handle = INVALID_HANDLE_VALUE;
    g_app.target_baud   = DEFAULT_BAUDRATE;
    g_app.running       = true;

    InitializeCriticalSection(&g_app.lock);
    g_app.cmd_event = CreateEventA(NULL, FALSE, FALSE, NULL);
    SetConsoleCtrlHandler(console_ctrl_handler, TRUE);

    if (!logger_init("sensor_log.csv", "events.log")) {
        printf("[WARN] Khong the mo file log (sensor_log.csv / events.log).\n");
    }
    logger_write_event("INFO", "=== PC UART C App started ===");

    if (argc >= 2) {
        snprintf(g_app.target_port, sizeof(g_app.target_port), "%s", argv[1]);
        if (argc >= 3) {
            unsigned long b = strtoul(argv[2], NULL, 10);
            if (b >= 9600UL) {
                g_app.target_baud = (uint32_t)b;
            }
        }
    } else {
        if (!select_com_port_interactive(g_app.target_port, sizeof(g_app.target_port))) {
            printf("Da huy chon cong COM.\n");
            logger_close();
            return 0;
        }
    }

    printf("\nDang ket noi toi %s @ %lu baud...\n",
           g_app.target_port, (unsigned long)g_app.target_baud);

    if (serial_open(&g_app.serial, g_app.target_port, g_app.target_baud)) {
        g_app.link_state   = LINK_CONNECTED;
        g_app.last_rx_tick = GetTickCount64();
        printf("[OK] Da mo cong %s thanh cong!\n", g_app.target_port);
        logger_write_event("LINK", "Connected to %s @ %lu baud",
                           g_app.target_port, (unsigned long)g_app.target_baud);
    } else {
        g_app.link_state = LINK_RECONNECTING;
        printf("[WARN] Chua mo duoc %s. Ung dung se tu dong ket noi lai khi cam board!\n",
               g_app.target_port);
        logger_write_event("LINK", "Initial open failed for %s -> auto-reconnecting",
                           g_app.target_port);
    }

    g_app.rx_thread = CreateThread(NULL, 0, rx_worker_thread, NULL, 0, NULL);

    /* Đồng bộ cấu hình ngay khi vừa mở cổng */
    if (g_app.link_state == LINK_CONNECTED) {
        Sleep(150);
        printf("Dang dong bo cau hinh tu MCU (GET:CFG)...\n");
        if (sync_config_from_mcu(true)) {
            printf("[SYNC] Dong bo cau hinh thanh cong!\n");
        }
    }

    char input[128];
    char cmd[128];
    char reply[PROTO_MAX_FRAME_LEN];

    while (g_app.running) {
        print_dashboard_and_menu();
        if (!read_user_line(input, sizeof(input))) {
            break;
        }
        if (input[0] == '\0') {
            continue;
        }

        int choice = atoi(input);
        switch (choice) {
            case 1:
                run_live_monitor_mode();
                break;

            case 2: {
                printf("Nhap chu ky lay mau moi (200..60000 ms): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    unsigned long v = strtoul(input, NULL, 10);
                    if ((v >= 200UL) && (v <= 60000UL)) {
                        snprintf(cmd, sizeof(cmd), "SET:PERIOD=%lu", v);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Gia tri phai nam trong khoang 200..60000 ms.\n");
                    }
                }
                break;
            }

            case 3: {
                printf("Nhap chu ky quang ba BLE moi (20..10240 ms): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    unsigned long v = strtoul(input, NULL, 10);
                    if ((v >= 20UL) && (v <= 10240UL)) {
                        snprintf(cmd, sizeof(cmd), "SET:BLE_INT=%lu", v);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Gia tri phai nam trong khoang 20..10240 ms.\n");
                    }
                }
                break;
            }

            case 4: {
                printf("Chon bo loc (0=RAW, 1=MovAvg(5), 2=EMA(0.3), 3=Median(3)): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    int v = atoi(input);
                    if ((v >= 0) && (v <= 3)) {
                        snprintf(cmd, sizeof(cmd), "SET:FILTER=%d", v);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Chi chon tu 0 den 3.\n");
                    }
                }
                break;
            }

            case 5: {
                printf("Bitmask cam bien (Bit0=AHT_T:1, Bit1=AHT_H:2, Bit2=BMP_P:4, Bit3=BMP_T:8, Tat ca=15)\n");
                printf("Nhap gia tri mask (1..15): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    int v = atoi(input);
                    if ((v >= 1) && (v <= 15)) {
                        snprintf(cmd, sizeof(cmd), "SET:MASK=%d", v);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Gia tri mask phai tu 1 den 15.\n");
                    }
                }
                break;
            }

            case 6: {
                printf("Nhap nguong canh bao nhiet do (-20.0 .. 100.0 C): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    float v = (float)atof(input);
                    if ((v >= -20.0f) && (v <= 100.0f)) {
                        snprintf(cmd, sizeof(cmd), "SET:THRESH=%.2f", v);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Nguong nhiet phai tu -20 den 100 C.\n");
                    }
                }
                break;
            }

            case 7: {
                printf("Nhap ten thiet bi BLE moi (1..14 ky tu, khong chua $, *, ','): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    size_t nlen = strlen(input);
                    if ((nlen >= 1U) && (nlen <= PROTO_DEVICE_NAME_MAX)) {
                        snprintf(cmd, sizeof(cmd), "SET:NAME=%s", input);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Do dai ten phai tu 1 den 14 ky tu.\n");
                    }
                }
                break;
            }

            case 8: {
                printf("Bat/Tat tu dong gui UART (1=ON, 0=OFF): ");
                if (read_user_line(input, sizeof(input)) && input[0] != '\0') {
                    int v = atoi(input);
                    if ((v == 0) || (v == 1)) {
                        snprintf(cmd, sizeof(cmd), "SET:STREAM=%d", v);
                        if (send_command_sync(cmd, FRAME_ACK, reply, sizeof(reply), true)) {
                            (void)sync_config_from_mcu(false);
                        }
                    } else {
                        printf("[ERR] Chi nhap 0 hoac 1.\n");
                    }
                }
                break;
            }

            case 9:
                printf("-> Gui GET:CFG (dong bo cau hinh)...\n");
                (void)sync_config_from_mcu(true);
                printf("-> Gui GET:NOW (yeu cau doc mau tuc thoi)...\n");
                (void)send_command_sync("GET:NOW", FRAME_ACK, reply, sizeof(reply), true);
                Sleep(200);
                break;

            case 10: {
                printf("Chon: [1] PING  [2] SCAN:I2C  [3] TEST:SPI : ");
                if (read_user_line(input, sizeof(input))) {
                    int sub = atoi(input);
                    if (sub == 1) {
                        (void)send_command_sync("PING", FRAME_PONG, reply, sizeof(reply), true);
                    } else if (sub == 2) {
                        g_app.show_diag_logs = true;
                        (void)send_command_sync("SCAN:I2C", FRAME_ACK, reply, sizeof(reply), true);
                        Sleep(600);
                        g_app.show_diag_logs = false;
                    } else if (sub == 3) {
                        g_app.show_diag_logs = true;
                        (void)send_command_sync("TEST:SPI", FRAME_ACK, reply, sizeof(reply), true);
                        Sleep(800);
                        g_app.show_diag_logs = false;
                    }
                }
                break;
            }

            case 11:
                printf("Khoi phuc cau hinh mac dinh MCU & luu NVM3...\n");
                if (send_command_sync("RESET:CFG", FRAME_ACK, reply, sizeof(reply), true)) {
                    Sleep(150);
                    (void)sync_config_from_mcu(true);
                }
                break;

            case 12: {
                char bad_frame[128];
                proto_build_corrupt_command(bad_frame, sizeof(bad_frame), "SET:PERIOD=777");
                printf("Gui thu khung CO TINH SAI CHECKSUM: %s", bad_frame);

                EnterCriticalSection(&g_app.lock);
                g_app.awaiting_reply = true;
                g_app.reply_type     = FRAME_NONE;
                g_app.reply_text[0]  = '\0';
                ResetEvent(g_app.cmd_event);
                LeaveCriticalSection(&g_app.lock);

                if (send_raw_frame(bad_frame)) {
                    DWORD rc = WaitForSingleObject(g_app.cmd_event, CMD_WAIT_TIMEOUT_MS);
                    EnterCriticalSection(&g_app.lock);
                    g_app.awaiting_reply = false;
                    proto_frame_type_t rt = g_app.reply_type;
                    snprintf(reply, sizeof(reply), "%s", g_app.reply_text);
                    LeaveCriticalSection(&g_app.lock);

                    if ((rc == WAIT_OBJECT_0) && (rt == FRAME_ERR)) {
                        printf("[PASS] MCU da phat hien & tu choi khung loi: $ERR,%s\n", reply);
                    } else {
                        printf("[INFO] Khong nhan duoc $ERR (rc=%lu, type=%d)\n",
                               (unsigned long)rc, (int)rt);
                    }
                } else {
                    printf("[ERR] Chua ket noi MCU.\n");
                }
                break;
            }

            case 13: {
                EnterCriticalSection(&g_app.lock);
                printf("\n--- THONG KE TRUYEN THONG UART ---\n");
                printf("  Khung $DATA hop le      : %lu\n", (unsigned long)g_app.stat_rx_data_ok);
                printf("  Khung $CFG  hop le      : %lu\n", (unsigned long)g_app.stat_rx_cfg_ok);
                printf("  Khung loi CHECKSUM      : %lu\n", (unsigned long)g_app.stat_rx_bad_cs);
                printf("  Khung sai dinh dang     : %lu\n", (unsigned long)g_app.stat_rx_malformed);
                printf("  Tong lenh TX da gui     : %lu (so lan retry: %lu)\n",
                       (unsigned long)g_app.stat_tx_cmds, (unsigned long)g_app.stat_tx_retries);
                printf("  So lan mat ket noi      : %lu (phuc hoi: %lu)\n",
                       (unsigned long)g_app.stat_disconnects, (unsigned long)g_app.stat_reconnects);
                printf("  File log du lieu do     : sensor_log.csv\n");
                printf("  File log su kien/loi    : events.log\n");
                LeaveCriticalSection(&g_app.lock);
                break;
            }

            case 0:
                g_app.running = false;
                break;

            default:
                printf("[WARN] Lua chon khong hop le.\n");
                break;
        }
    }

    printf("\nDang dong cong COM va luu log...\n");
    g_app.running = false;
    if (g_app.rx_thread != NULL) {
        WaitForSingleObject(g_app.rx_thread, 2000);
        CloseHandle(g_app.rx_thread);
    }

    EnterCriticalSection(&g_app.lock);
    serial_close(&g_app.serial);
    LeaveCriticalSection(&g_app.lock);

    logger_write_event("INFO", "=== PC UART C App exited cleanly ===");
    logger_close();

    CloseHandle(g_app.cmd_event);
    DeleteCriticalSection(&g_app.lock);
    printf("Da thoat an toan.\n");
    return 0;
}
