/***************************************************************************//**
 * @file gui_main.c
 * @brief Ứng dụng PC giao diện đồ họa (Win32 GUI viết 100% bằng ngôn ngữ C)
 *        giao tiếp UART 2 chiều với EFR32xG21 - Đồ Án Môn Học 2026.
 *
 * Giao diện hiện đại (Segoe UI, Windows Visual Styles v6, Double-Buffered GDI):
 *   - Thanh tiêu đề: Chọn cổng COM, Làm mới, Kết nối/Ngắt, Trạng thái realtime.
 *   - 4 thẻ KPI cảm biến: Nhiệt độ AHT20, Độ ẩm AHT20, Áp suất BMP280, Nhiệt độ BMP280.
 *   - Biểu đồ thời gian thực (60 mẫu) có vạch ngưỡng cảnh báo & chuyển đổi thông số.
 *   - Bảng cấu hình 2 chiều: Chu kỳ đo, BLE interval, Bộ lọc, Mask 4 checkbox,
 *     Ngưỡng cảnh báo, Tên BLE, Stream ON/OFF, Sync CFG, Read Now, PING, Reset.
 *   - Khu chẩn đoán & kiểm thử: SCAN:I2C, TEST:SPI, Gửi thử khung sai Checksum.
 *   - Nhật ký giao thức trực tiếp & thanh thống kê chất lượng đường truyền.
 ******************************************************************************/
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>

#include "uart_client.h"
#include "protocol.h"
#include "serial_port.h"
#include "database.h"
#include "cloud_sync.h"
#include "db_window.h"

/* Kích thước vùng hiển thị cố định sắc nét */
#define WIN_CLIENT_W            1200
#define WIN_CLIENT_H            760
#define DEFAULT_BAUDRATE        115200U
#define MAIN_STATUS_TIMER_ID    1901

/* ID các điều khiển */
#define IDC_COMBO_PORT          1001
#define IDC_BTN_REFRESH         1002
#define IDC_BTN_CONNECT         1003
#define IDC_BTN_DB_CLOUD        1004

#define IDC_BTN_CHART_TEMP      1101
#define IDC_BTN_CHART_HUM       1102
#define IDC_BTN_CHART_PRESS     1103
#define IDC_BTN_CHART_CLEAR     1104

#define IDC_EDIT_PERIOD         1201
#define IDC_BTN_SET_PERIOD      1202
#define IDC_BTN_PER_500         1203
#define IDC_BTN_PER_1000        1204
#define IDC_BTN_PER_2000        1205
#define IDC_BTN_PER_5000        1206

#define IDC_EDIT_BLE            1211
#define IDC_BTN_SET_BLE         1212
#define IDC_COMBO_FILTER        1221
#define IDC_BTN_SET_FILTER      1222
#define IDC_EDIT_THRESH         1231
#define IDC_BTN_SET_THRESH      1232
#define IDC_EDIT_NAME           1241
#define IDC_BTN_SET_NAME        1242

#define IDC_CHK_MASK_AHT_T      1251
#define IDC_CHK_MASK_AHT_H      1252
#define IDC_CHK_MASK_BMP_P      1253
#define IDC_CHK_MASK_BMP_T      1254
#define IDC_BTN_SET_MASK        1255
#define IDC_CHK_STREAM          1261

#define IDC_BTN_SYNC_CFG        1301
#define IDC_BTN_GET_NOW         1302
#define IDC_BTN_PING            1303
#define IDC_BTN_RESET_CFG       1304

#define IDC_BTN_SCAN_I2C        1311
#define IDC_BTN_TEST_SPI        1312
#define IDC_BTN_BAD_CS_TEST     1313

#define IDC_EDIT_LOG            1401
#define IDC_BTN_CLEAR_LOG       1402
#define IDC_BTN_OPEN_FOLDER     1403

/* Bảng màu giao diện hiện đại (Tailwind Slate / Indigo / Emerald) */
#define CLR_NAVY                RGB(15, 23, 42)
#define CLR_BG                  RGB(241, 245, 249)
#define CLR_CARD                RGB(255, 255, 255)
#define CLR_BORDER              RGB(203, 213, 225)
#define CLR_TEXT_DARK           RGB(15, 23, 42)
#define CLR_TEXT_MUTED          RGB(100, 116, 139)
#define CLR_BLUE                RGB(37, 99, 235)
#define CLR_BLUE_DARK           RGB(29, 78, 216)
#define CLR_CYAN                RGB(8, 145, 178)
#define CLR_INDIGO              RGB(79, 70, 229)
#define CLR_AMBER               RGB(217, 119, 6)
#define CLR_GREEN               RGB(16, 185, 129)
#define CLR_RED                 RGB(220, 38, 38)
#define CLR_RED_BG              RGB(254, 242, 242)
#define CLR_STATUS_BG           RGB(226, 232, 240)
#define CLR_LOG_BG              RGB(15, 23, 42)
#define CLR_LOG_FG              RGB(226, 232, 240)
#define CLR_BTN_SEC             RGB(248, 250, 252)
#define CLR_BTN_SEC_BORDER      RGB(203, 213, 225)

typedef enum {
    CHART_MODE_TEMP = 0,
    CHART_MODE_HUM,
    CHART_MODE_PRESS
} chart_mode_t;

typedef struct {
    HINSTANCE    hinst;
    HWND         hwnd;
    HWND         cb_port;
    HWND         btn_connect;
    HWND         ed_period;
    HWND         ed_ble;
    HWND         cb_filter;
    HWND         ed_thresh;
    HWND         ed_name;
    HWND         chk_mask[4];
    HWND         chk_stream;
    HWND         ed_log;

    HFONT        f_title;
    HFONT        f_sub;
    HFONT        f_section;
    HFONT        f_ui;
    HFONT        f_ui_bold;
    HFONT        f_kpi_val;
    HFONT        f_kpi_lbl;
    HFONT        f_small;
    HFONT        f_mono;

    HBRUSH       br_bg;
    HBRUSH       br_card;
    HBRUSH       br_log;

    chart_mode_t chart_mode;
    bool         updating_cfg_ui;
    uart_snapshot_t snap;
} gui_state_t;

static gui_state_t g_ui;

/* -------------------------------------------------------------------------- */
/* Tiện ích tạo font & vẽ đồ họa GDI                                          */
/* -------------------------------------------------------------------------- */
static HFONT make_font(const wchar_t *face, int height_px, int weight)
{
    return CreateFontW(height_px, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static void draw_round_rect(HDC hdc, int x, int y, int w, int h, int r,
                            COLORREF fill, COLORREF border)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN   pn = CreatePen(PS_SOLID, 1, border);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, br);
    HPEN   old_pn = (HPEN)SelectObject(hdc, pn);
    RoundRect(hdc, x, y, x + w, y + h, r, r);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pn);
    DeleteObject(br);
    DeleteObject(pn);
}

static void draw_filled_rect(HDC hdc, int x, int y, int w, int h, COLORREF fill)
{
    RECT rc = { x, y, x + w, y + h };
    HBRUSH br = CreateSolidBrush(fill);
    FillRect(hdc, &rc, br);
    DeleteObject(br);
}

static void draw_text_rect(HDC hdc, HFONT font, COLORREF color,
                           const wchar_t *text, int x, int y, int w, int h, UINT fmt)
{
    RECT rc = { x, y, x + w, y + h };
    HFONT old_f = (HFONT)SelectObject(hdc, font);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, color);
    DrawTextW(hdc, text, -1, &rc, fmt | DT_NOPREFIX);
    SelectObject(hdc, old_f);
}

/* -------------------------------------------------------------------------- */
/* Ghi thêm dòng mới vào khung nhật ký (tự động giới hạn độ dài để mượt)      */
/* -------------------------------------------------------------------------- */
static void append_log_utf8(const char *utf8_line)
{
    if ((g_ui.ed_log == NULL) || (utf8_line == NULL)) {
        return;
    }

    int wlen = MultiByteToWideChar(CP_UTF8, 0, utf8_line, -1, NULL, 0);
    if (wlen <= 0) return;

    wchar_t *wbuf = (wchar_t *)malloc((size_t)(wlen + 4) * sizeof(wchar_t));
    if (wbuf == NULL) return;

    MultiByteToWideChar(CP_UTF8, 0, utf8_line, -1, wbuf, wlen);
    wcscat(wbuf, L"\r\n");

    int cur_len = GetWindowTextLengthW(g_ui.ed_log);
    if (cur_len > 24000) {
        SendMessageW(g_ui.ed_log, EM_SETSEL, 0, 8000);
        SendMessageW(g_ui.ed_log, EM_REPLACESEL, FALSE, (LPARAM)L"");
        cur_len = GetWindowTextLengthW(g_ui.ed_log);
    }

    SendMessageW(g_ui.ed_log, EM_SETSEL, (WPARAM)cur_len, (LPARAM)cur_len);
    SendMessageW(g_ui.ed_log, EM_REPLACESEL, FALSE, (LPARAM)wbuf);
    SendMessageW(g_ui.ed_log, EM_SCROLLCARET, 0, 0);
    free(wbuf);
}

/* -------------------------------------------------------------------------- */
/* Quét và đổ danh sách cổng COM vào ComboBox                                 */
/* -------------------------------------------------------------------------- */
static void refresh_com_ports(void)
{
    wchar_t prev[32] = {0};
    GetWindowTextW(g_ui.cb_port, prev, 32);

    SendMessageW(g_ui.cb_port, CB_RESETCONTENT, 0, 0);

    char ports[SERIAL_MAX_PORTS][SERIAL_PORT_NAME_LEN];
    int count = serial_list_ports(ports, SERIAL_MAX_PORTS);

    int sel_idx = 0;
    for (int i = 0; i < count; i++) {
        wchar_t wport[32];
        MultiByteToWideChar(CP_ACP, 0, ports[i], -1, wport, 32);
        SendMessageW(g_ui.cb_port, CB_ADDSTRING, 0, (LPARAM)wport);
        if (wcscmp(wport, prev) == 0) {
            sel_idx = i;
        }
    }

    if (count > 0) {
        SendMessageW(g_ui.cb_port, CB_SETCURSEL, (WPARAM)sel_idx, 0);
    } else {
        SetWindowTextW(g_ui.cb_port, L"COM3");
    }
}

/* -------------------------------------------------------------------------- */
/* Đồng bộ cấu hình nhận được từ MCU lên các ô nhập liệu GUI                  */
/* -------------------------------------------------------------------------- */
static void sync_cfg_to_controls(const mcu_config_t *cfg)
{
    if ((cfg == NULL) || !cfg->synced) {
        return;
    }

    g_ui.updating_cfg_ui = true;

    wchar_t buf[64];
    swprintf(buf, 64, L"%lu", (unsigned long)cfg->sample_period_ms);
    SetWindowTextW(g_ui.ed_period, buf);

    swprintf(buf, 64, L"%lu", (unsigned long)cfg->ble_adv_interval_ms);
    SetWindowTextW(g_ui.ed_ble, buf);

    SendMessageW(g_ui.cb_filter, CB_SETCURSEL, (WPARAM)(cfg->filter_mode <= 3 ? cfg->filter_mode : 0), 0);

    swprintf(buf, 64, L"%.2f", cfg->temp_alert_thresh);
    SetWindowTextW(g_ui.ed_thresh, buf);

    wchar_t wname[32] = {0};
    MultiByteToWideChar(CP_UTF8, 0, cfg->device_name, -1, wname, 32);
    SetWindowTextW(g_ui.ed_name, wname);

    for (int b = 0; b < 4; b++) {
        bool checked = ((cfg->sensor_mask & (1U << b)) != 0U);
        SendMessageW(g_ui.chk_mask[b], BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
    }

    SendMessageW(g_ui.chk_stream, BM_SETCHECK,
                 cfg->stream_uart_enable ? BST_CHECKED : BST_UNCHECKED, 0);

    g_ui.updating_cfg_ui = false;
}

/* -------------------------------------------------------------------------- */
/* Vẽ 4 thẻ KPI cảm biến                                                      */
/* -------------------------------------------------------------------------- */
static void paint_kpi_cards(HDC hdc, const uart_snapshot_t *snap)
{
    const int y = 74;
    const int w = 182;
    const int h = 102;
    const int gap = 14;
    const int xs[4] = { 16, 16 + w + gap, 16 + 2 * (w + gap), 16 + 3 * (w + gap) };

    const sensor_sample_t *s = &snap->last_sample;
    bool has = snap->has_sample;

    /* Card 0: AHT20 Temperature */
    {
        bool alert = has && s->aht_ok && s->temp_alert;
        COLORREF accent = alert ? CLR_RED : CLR_BLUE;
        COLORREF bg     = alert ? CLR_RED_BG : CLR_CARD;
        COLORREF border = alert ? CLR_RED : CLR_BORDER;
        draw_round_rect(hdc, xs[0], y, w, h, 10, bg, border);
        draw_filled_rect(hdc, xs[0] + 6, y + 1, w - 12, 4, accent);

        draw_text_rect(hdc, g_ui.f_kpi_lbl, CLR_TEXT_MUTED,
                       L"NHIỆT ĐỘ AHT20 (I2C)", xs[0] + 12, y + 11, w - 24, 18, DT_LEFT | DT_SINGLELINE);

        wchar_t val[32], sub[48];
        if (!has) {
            wcscpy(val, L"--.-- °C");
            wcscpy(sub, L"Chờ dữ liệu...");
        } else if (!s->aht_ok) {
            wcscpy(val, L"NO CONN");
            wcscpy(sub, L"Chưa nối AHT20 (0x38)");
        } else {
            swprintf(val, 32, L"%.2f °C", s->aht_temp);
            if (alert) {
                wcscpy(sub, L"! VƯỢT NGƯỠNG !");
            } else {
                wcscpy(sub, L"Trạng thái: Bình thường");
            }
        }
        draw_text_rect(hdc, g_ui.f_kpi_val, alert ? CLR_RED : CLR_TEXT_DARK,
                       val, xs[0] + 12, y + 32, w - 24, 38, DT_LEFT | DT_SINGLELINE);
        draw_text_rect(hdc, g_ui.f_small, alert ? CLR_RED : CLR_TEXT_MUTED,
                       sub, xs[0] + 12, y + 76, w - 24, 18, DT_LEFT | DT_SINGLELINE);
    }

    /* Card 1: AHT20 Humidity */
    {
        draw_round_rect(hdc, xs[1], y, w, h, 10, CLR_CARD, CLR_BORDER);
        draw_filled_rect(hdc, xs[1] + 6, y + 1, w - 12, 4, CLR_CYAN);

        draw_text_rect(hdc, g_ui.f_kpi_lbl, CLR_TEXT_MUTED,
                       L"ĐỘ ẨM AHT20 (I2C)", xs[1] + 12, y + 11, w - 24, 18, DT_LEFT | DT_SINGLELINE);

        wchar_t val[32], sub[48];
        if (!has) {
            wcscpy(val, L"--.-- %");
            wcscpy(sub, L"I2C0: PB00/PB01");
        } else if (!s->aht_ok) {
            wcscpy(val, L"NO CONN");
            wcscpy(sub, L"Mất tín hiệu I2C0");
        } else {
            swprintf(val, 32, L"%.2f %%", s->aht_hum);
            swprintf(sub, 48, L"Lọc: %S", proto_filter_name(s->filter_mode));
        }
        draw_text_rect(hdc, g_ui.f_kpi_val, CLR_TEXT_DARK,
                       val, xs[1] + 12, y + 32, w - 24, 38, DT_LEFT | DT_SINGLELINE);
        draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED,
                       sub, xs[1] + 12, y + 76, w - 24, 18, DT_LEFT | DT_SINGLELINE);
    }

    /* Card 2: BMP280 Pressure */
    {
        draw_round_rect(hdc, xs[2], y, w, h, 10, CLR_CARD, CLR_BORDER);
        draw_filled_rect(hdc, xs[2] + 6, y + 1, w - 12, 4, CLR_INDIGO);

        draw_text_rect(hdc, g_ui.f_kpi_lbl, CLR_TEXT_MUTED,
                       L"ÁP SUẤT BMP280 (SPI)", xs[2] + 12, y + 11, w - 24, 18, DT_LEFT | DT_SINGLELINE);

        wchar_t val[32], sub[48];
        if (!has) {
            wcscpy(val, L"----.- hPa");
            wcscpy(sub, L"SPI USART2 (CS=PD02)");
        } else if (!s->bmp_ok) {
            wcscpy(val, L"NO CONN");
            wcscpy(sub, L"Chưa nối BMP280");
        } else {
            swprintf(val, 32, L"%.1f hPa", s->bmp_press);
            swprintf(sub, 48, L"Độ cao: %.1f m", s->bmp_alt);
        }
        draw_text_rect(hdc, g_ui.f_kpi_val, CLR_TEXT_DARK,
                       val, xs[2] + 12, y + 32, w - 24, 38, DT_LEFT | DT_SINGLELINE);
        draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED,
                       sub, xs[2] + 12, y + 76, w - 24, 18, DT_LEFT | DT_SINGLELINE);
    }

    /* Card 3: BMP280 Temp + Sample Info */
    {
        draw_round_rect(hdc, xs[3], y, w, h, 10, CLR_CARD, CLR_BORDER);
        draw_filled_rect(hdc, xs[3] + 6, y + 1, w - 12, 4, CLR_AMBER);

        draw_text_rect(hdc, g_ui.f_kpi_lbl, CLR_TEXT_MUTED,
                       L"NHIỆT ĐỘ BMP280 (SPI)", xs[3] + 12, y + 11, w - 24, 18, DT_LEFT | DT_SINGLELINE);

        wchar_t val[32], sub[48];
        if (!has) {
            wcscpy(val, L"--.-- °C");
            wcscpy(sub, L"Mẫu #0");
        } else if (!s->bmp_ok) {
            wcscpy(val, L"NO CONN");
            swprintf(sub, 48, L"Mẫu #%lu | %lums",
                     (unsigned long)s->sample_id, (unsigned long)s->sample_period_ms);
        } else {
            swprintf(val, 32, L"%.2f °C", s->bmp_temp);
            swprintf(sub, 48, L"Mẫu #%lu | %lums",
                     (unsigned long)s->sample_id, (unsigned long)s->sample_period_ms);
        }
        draw_text_rect(hdc, g_ui.f_kpi_val, CLR_TEXT_DARK,
                       val, xs[3] + 12, y + 32, w - 24, 38, DT_LEFT | DT_SINGLELINE);
        draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED,
                       sub, xs[3] + 12, y + 76, w - 24, 18, DT_LEFT | DT_SINGLELINE);
    }
}

/* -------------------------------------------------------------------------- */
/* Vẽ thẻ hiển thị 8 byte BLE Manufacturer Data Payload dạng HEX & DEC        */
/* -------------------------------------------------------------------------- */
static void paint_payload_card(HDC hdc, const uart_snapshot_t *snap)
{
    const int px = 16, py = 184, pw = 770, ph = 46;
    draw_round_rect(hdc, px, py, pw, ph, 10, CLR_CARD, CLR_BORDER);

    draw_round_rect(hdc, px + 10, py + 10, 134, 26, 8, RGB(238, 242, 255), RGB(199, 210, 254));
    draw_text_rect(hdc, g_ui.f_ui_bold, CLR_INDIGO,
                   L"BLE Payload (8B)", px + 10, py + 10, 134, 26,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    wchar_t hex_line[64];
    wchar_t dec_line[64];
    if (snap->has_sample && (snap->last_sample.payload_hex[0] != '\0')) {
        swprintf(hex_line, 64, L"HEX: %S", snap->last_sample.payload_hex);
        swprintf(dec_line, 64, L"DEC: %S", snap->last_sample.payload_dec);
    } else {
        wcscpy(hex_line, L"HEX: -- -- -- -- -- -- -- --");
        wcscpy(dec_line, L"DEC: -- -- -- -- -- -- -- --");
    }

    draw_round_rect(hdc, px + 152, py + 9, 268, 28, 6, RGB(248, 250, 252), RGB(226, 232, 240));
    draw_text_rect(hdc, g_ui.f_mono, CLR_BLUE_DARK,
                   hex_line, px + 160, py + 9, 252, 28,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    draw_round_rect(hdc, px + 428, py + 9, 330, 28, 6, RGB(248, 250, 252), RGB(226, 232, 240));
    draw_text_rect(hdc, g_ui.f_mono, RGB(5, 150, 105),
                   dec_line, px + 436, py + 9, 314, 28,
                   DT_LEFT | DT_VCENTER | DT_SINGLELINE);
}

/* -------------------------------------------------------------------------- */
/* Vẽ biểu đồ thời gian thực (Double-Buffered GDI)                            */
/* -------------------------------------------------------------------------- */
static void paint_chart_card(HDC hdc, const uart_snapshot_t *snap)
{
    const int cx = 16, cy = 238, cw = 770, ch = 240;
    draw_round_rect(hdc, cx, cy, cw, ch, 10, CLR_CARD, CLR_BORDER);

    draw_text_rect(hdc, g_ui.f_section, CLR_TEXT_DARK,
                   L"Biểu đồ thời gian thực (60 mẫu gần nhất)",
                   cx + 14, cy + 10, 360, 22, DT_LEFT | DT_SINGLELINE);

    /* Vùng plot */
    const int px = cx + 62;
    const int py = cy + 42;
    const int pw = cw - 78;
    const int ph = ch - 66;

    draw_filled_rect(hdc, px, py, pw, ph, RGB(248, 250, 252));

    /* Tính min / max trục Y tự động */
    float ymin = 0.0f, ymax = 100.0f;
    bool have_any = false;
    float dmin = 1e9f, dmax = -1e9f;

    for (int i = 0; i < snap->hist_count; i++) {
        if (g_ui.chart_mode == CHART_MODE_TEMP) {
            if (snap->hist_aht_ok[i]) {
                if (snap->hist_aht_t[i] < dmin) dmin = snap->hist_aht_t[i];
                if (snap->hist_aht_t[i] > dmax) dmax = snap->hist_aht_t[i];
                have_any = true;
            }
            if (snap->hist_bmp_ok[i]) {
                if (snap->hist_bmp_t[i] < dmin) dmin = snap->hist_bmp_t[i];
                if (snap->hist_bmp_t[i] > dmax) dmax = snap->hist_bmp_t[i];
                have_any = true;
            }
        } else if (g_ui.chart_mode == CHART_MODE_HUM) {
            if (snap->hist_aht_ok[i]) {
                if (snap->hist_aht_h[i] < dmin) dmin = snap->hist_aht_h[i];
                if (snap->hist_aht_h[i] > dmax) dmax = snap->hist_aht_h[i];
                have_any = true;
            }
        } else {
            if (snap->hist_bmp_ok[i]) {
                if (snap->hist_bmp_p[i] < dmin) dmin = snap->hist_bmp_p[i];
                if (snap->hist_bmp_p[i] > dmax) dmax = snap->hist_bmp_p[i];
                have_any = true;
            }
        }
    }

    if (!have_any) {
        if (g_ui.chart_mode == CHART_MODE_TEMP)       { ymin = 20.0f; ymax = 40.0f; }
        else if (g_ui.chart_mode == CHART_MODE_HUM)   { ymin = 0.0f;  ymax = 100.0f; }
        else                                          { ymin = 990.0f; ymax = 1030.0f; }
    } else {
        float span = dmax - dmin;
        if (span < 2.0f) span = 2.0f;
        ymin = floorf(dmin - span * 0.25f);
        ymax = ceilf(dmax + span * 0.25f);
        if (g_ui.chart_mode == CHART_MODE_HUM) {
            if (ymin < 0.0f) ymin = 0.0f;
            if (ymax > 100.0f) ymax = 100.0f;
        }
    }

    /* Vẽ lưới ngang & nhãn trục Y */
    HPEN grid_pen = CreatePen(PS_SOLID, 1, RGB(226, 232, 240));
    HPEN old_pen  = (HPEN)SelectObject(hdc, grid_pen);
    const int grid_rows = 4;
    for (int r = 0; r <= grid_rows; r++) {
        int gy = py + (ph * r) / grid_rows;
        MoveToEx(hdc, px, gy, NULL);
        LineTo(hdc, px + pw, gy);

        float val = ymax - (ymax - ymin) * ((float)r / (float)grid_rows);
        wchar_t lbl[24];
        if (g_ui.chart_mode == CHART_MODE_PRESS) {
            swprintf(lbl, 24, L"%.1f", val);
        } else {
            swprintf(lbl, 24, L"%.1f", val);
        }
        draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED, lbl,
                       cx + 6, gy - 8, 50, 16, DT_RIGHT | DT_SINGLELINE);
    }
    SelectObject(hdc, old_pen);
    DeleteObject(grid_pen);

    /* Viền khung đồ thị */
    HPEN axis_pen = CreatePen(PS_SOLID, 1, CLR_BORDER);
    old_pen = (HPEN)SelectObject(hdc, axis_pen);
    HBRUSH old_br = (HBRUSH)SelectObject(hdc, GetStockObject(NULL_BRUSH));
    Rectangle(hdc, px, py, px + pw, py + ph);
    SelectObject(hdc, old_br);
    SelectObject(hdc, old_pen);
    DeleteObject(axis_pen);

    /* Vẽ vạch đứt ngưỡng cảnh báo nhiệt độ nếu đang xem Nhiệt độ */
    if ((g_ui.chart_mode == CHART_MODE_TEMP) && snap->mcu_cfg.synced) {
        float th = snap->mcu_cfg.temp_alert_thresh;
        if ((th >= ymin) && (th <= ymax)) {
            int ty = py + ph - (int)(((th - ymin) / (ymax - ymin)) * (float)ph);
            HPEN th_pen = CreatePen(PS_DASH, 1, CLR_RED);
            old_pen = (HPEN)SelectObject(hdc, th_pen);
            MoveToEx(hdc, px + 1, ty, NULL);
            LineTo(hdc, px + pw - 1, ty);
            SelectObject(hdc, old_pen);
            DeleteObject(th_pen);

            wchar_t tlbl[32];
            swprintf(tlbl, 32, L"Ngưỡng %.1f°C", th);
            draw_text_rect(hdc, g_ui.f_small, CLR_RED, tlbl,
                           px + pw - 96, ty - 16, 92, 16, DT_RIGHT | DT_SINGLELINE);
        }
    }

    /* Vẽ các đường dữ liệu */
    if (snap->hist_count >= 1) {
        int n = snap->hist_count;
        int max_pts = (n > 1) ? (n - 1) : 1;

        /* Hàm nội bộ vẽ 1 chuỗi */
        for (int series = 0; series < 2; series++) {
            if ((series == 1) && (g_ui.chart_mode != CHART_MODE_TEMP)) {
                break;
            }
            COLORREF scolor = CLR_BLUE;
            if (g_ui.chart_mode == CHART_MODE_TEMP)       scolor = (series == 0) ? CLR_BLUE : CLR_AMBER;
            else if (g_ui.chart_mode == CHART_MODE_HUM)   scolor = CLR_CYAN;
            else                                          scolor = CLR_INDIGO;

            HPEN line_pen = CreatePen(PS_SOLID, 2, scolor);
            HBRUSH dot_br = CreateSolidBrush(scolor);
            old_pen = (HPEN)SelectObject(hdc, line_pen);
            old_br  = (HBRUSH)SelectObject(hdc, dot_br);

            bool prev_valid = false;
            for (int i = 0; i < n; i++) {
                bool valid = false;
                float v = 0.0f;
                if (g_ui.chart_mode == CHART_MODE_TEMP) {
                    valid = (series == 0) ? snap->hist_aht_ok[i] : snap->hist_bmp_ok[i];
                    v     = (series == 0) ? snap->hist_aht_t[i]  : snap->hist_bmp_t[i];
                } else if (g_ui.chart_mode == CHART_MODE_HUM) {
                    valid = snap->hist_aht_ok[i];
                    v     = snap->hist_aht_h[i];
                } else {
                    valid = snap->hist_bmp_ok[i];
                    v     = snap->hist_bmp_p[i];
                }

                if (!valid) {
                    prev_valid = false;
                    continue;
                }

                int x = px + 6 + (int)(((float)i / (float)max_pts) * (float)(pw - 12));
                float norm = (v - ymin) / (ymax - ymin);
                if (norm < 0.0f) norm = 0.0f;
                if (norm > 1.0f) norm = 1.0f;
                int y = py + ph - 4 - (int)(norm * (float)(ph - 8));

                if (prev_valid) {
                    LineTo(hdc, x, y);
                } else {
                    MoveToEx(hdc, x, y, NULL);
                }
                if (n <= 30) {
                    Ellipse(hdc, x - 3, y - 3, x + 3, y + 3);
                }
                prev_valid = true;
            }

            SelectObject(hdc, old_br);
            SelectObject(hdc, old_pen);
            DeleteObject(dot_br);
            DeleteObject(line_pen);
        }
    } else {
        draw_text_rect(hdc, g_ui.f_ui, CLR_TEXT_MUTED,
                       L"Chưa có dữ liệu biểu đồ — Hãy chọn cổng COM và nhấn Kết nối",
                       px, py + ph / 2 - 12, pw, 24, DT_CENTER | DT_SINGLELINE);
    }

    /* Chú giải dưới đáy đồ thị */
    wchar_t legend[128];
    if (g_ui.chart_mode == CHART_MODE_TEMP) {
        swprintf(legend, 128, L"■ Xanh: AHT20 (°C)    ■ Cam: BMP280 (°C)    |    Số mẫu: %d/%d",
                 snap->hist_count, UART_HISTORY_LEN);
    } else if (g_ui.chart_mode == CHART_MODE_HUM) {
        swprintf(legend, 128, L"■ Xanh ngọc: Độ ẩm AHT20 (%%RH)    |    Số mẫu: %d/%d",
                 snap->hist_count, UART_HISTORY_LEN);
    } else {
        swprintf(legend, 128, L"■ Tím chàm: Áp suất khí quyển BMP280 (hPa)    |    Số mẫu: %d/%d",
                 snap->hist_count, UART_HISTORY_LEN);
    }
    draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED,
                   legend, px, py + ph + 5, pw, 18, DT_LEFT | DT_SINGLELINE);
}

/* -------------------------------------------------------------------------- */
/* Vẽ toàn bộ nền, thanh tiêu đề, khung thẻ, thanh trạng thái (Double-Buffer) */
/* -------------------------------------------------------------------------- */
static void paint_main_window(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc_win = BeginPaint(hwnd, &ps);

    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;

    HDC hdc = CreateCompatibleDC(hdc_win);
    HBITMAP bmp = CreateCompatibleBitmap(hdc_win, w, h);
    HBITMAP old_bmp = (HBITMAP)SelectObject(hdc, bmp);

    uart_client_get_snapshot(&g_ui.snap);
    const uart_snapshot_t *snap = &g_ui.snap;

    /* 1. Nền tổng thể */
    draw_filled_rect(hdc, 0, 0, w, h, CLR_BG);

    /* 2. Thanh tiêu đề Navy phía trên */
    draw_filled_rect(hdc, 0, 0, w, 64, CLR_NAVY);
    draw_text_rect(hdc, g_ui.f_title, RGB(255, 255, 255),
                   L"EFR32xG21 Environmental Monitor", 20, 10, 420, 26, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_sub, RGB(148, 163, 184),
                   L"UART 2 chiều (115200)  •  AHT20 (I2C) + BMP280 (SPI)  •  SQLite & Cloud F4",
                   20, 38, 438, 18, DT_LEFT | DT_SINGLELINE);

    /* Pill trạng thái kết nối */
    COLORREF pill_bg = CLR_RED;
    const wchar_t *pill_txt = L"● CHƯA KẾT NỐI";
    if (snap->link_state == UART_LINK_CONNECTED) {
        pill_bg  = CLR_GREEN;
        pill_txt = L"● ĐÃ KẾT NỐI";
    } else if (snap->link_state == UART_LINK_RECONNECTING) {
        pill_bg  = CLR_AMBER;
        pill_txt = L"● KẾT NỐI LẠI...";
    }
    draw_round_rect(hdc, 610, 18, 168, 28, 14, pill_bg, pill_bg);
    draw_text_rect(hdc, g_ui.f_ui_bold, RGB(255, 255, 255),
                   pill_txt, 610, 18, 168, 28, DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* 3. Cột trái: 4 KPI Cards + BLE Payload 8B (HEX/DEC) + Biểu đồ + Card Nhật ký */
    paint_kpi_cards(hdc, snap);
    paint_payload_card(hdc, snap);
    paint_chart_card(hdc, snap);

    draw_round_rect(hdc, 16, 488, 770, 230, 10, CLR_CARD, CLR_BORDER);
    draw_text_rect(hdc, g_ui.f_section, CLR_TEXT_DARK,
                   L"Nhật ký giao thức UART ($<BODY>*<XX>) & Sự kiện",
                   30, 497, 460, 22, DT_LEFT | DT_SINGLELINE);

    /* 4. Cột phải: Card Cấu hình 2 chiều + Card Chẩn đoán */
    draw_round_rect(hdc, 802, 80, 382, 486, 10, CLR_CARD, CLR_BORDER);
    draw_text_rect(hdc, g_ui.f_section, CLR_TEXT_DARK,
                   L"Cấu hình MCU 2 chiều (NVM3)",
                   818, 92, 240, 22, DT_LEFT | DT_SINGLELINE);

    /* Badge trạng thái đồng bộ cấu hình */
    if (snap->mcu_cfg.synced) {
        draw_round_rect(hdc, 1068, 91, 100, 22, 11, RGB(220, 252, 231), RGB(134, 239, 172));
        draw_text_rect(hdc, g_ui.f_small, RGB(21, 128, 61),
                       L"Đã đồng bộ", 1068, 91, 100, 22, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    } else {
        draw_round_rect(hdc, 1068, 91, 100, 22, 11, RGB(241, 245, 249), CLR_BORDER);
        draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED,
                       L"Chưa đồng bộ", 1068, 91, 100, 22, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }

    /* Nhãn các dòng cấu hình */
    draw_text_rect(hdc, g_ui.f_ui, CLR_TEXT_DARK, L"Chu kỳ đo (ms):",      818, 134, 130, 22, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_MUTED, L"Chọn nhanh:",      818, 169, 130, 20, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_ui, CLR_TEXT_DARK, L"Chu kỳ BLE (ms):",     818, 204, 130, 22, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_ui, CLR_TEXT_DARK, L"Bộ lọc số:",           818, 242, 130, 22, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_ui, CLR_TEXT_DARK, L"Ngưỡng nhiệt (°C):",   818, 280, 130, 22, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_ui, CLR_TEXT_DARK, L"Tên BLE (≤14):",       818, 318, 130, 22, DT_LEFT | DT_SINGLELINE);
    draw_text_rect(hdc, g_ui.f_ui_bold, CLR_TEXT_DARK, L"Thông số hiển thị / BLE (Mask):", 818, 354, 340, 20, DT_LEFT | DT_SINGLELINE);

    /* Đường kẻ phân cách trong card cấu hình */
    draw_filled_rect(hdc, 818, 464, 350, 1, RGB(226, 232, 240));

    /* Card Chẩn đoán & Kiểm thử */
    draw_round_rect(hdc, 802, 580, 382, 138, 10, CLR_CARD, CLR_BORDER);
    draw_text_rect(hdc, g_ui.f_section, CLR_TEXT_DARK,
                   L"Chẩn đoán phần cứng & Kiểm thử lỗi",
                   818, 592, 350, 22, DT_LEFT | DT_SINGLELINE);

    /* 5. Thanh trạng thái thống kê phía dưới */
    draw_filled_rect(hdc, 0, 730, w, 30, CLR_STATUS_BG);
    draw_filled_rect(hdc, 0, 730, w, 1, CLR_BORDER);

    db_overview_t ov;
    cloud_status_t cs;
    db_get_overview(NULL, &ov);
    cloud_sync_get_status(&cs);
    const wchar_t *cloud_lbl = (cs.state == CLOUD_STATE_ONLINE)        ? L"ONLINE" :
                               (cs.state == CLOUD_STATE_OFFLINE_RETRY) ? L"OFFLINE (RETRY)" :
                               (cs.state == CLOUD_STATE_AUTH_ERROR)    ? L"LỖI KEY" : L"OFF";

    wchar_t st_line[256];
    swprintf(st_line, 256,
             L"DATA OK: %lu  |  LỖI CS: %lu  |  RETRY: %lu  |  RECONNECT: %lu  |  SQLite: %d mẫu (Đã sync: %d, Chờ: %d)  |  Cloud: %s",
             (unsigned long)snap->stats.rx_data_ok,
             (unsigned long)snap->stats.rx_bad_cs,
             (unsigned long)snap->stats.tx_retries,
             (unsigned long)snap->stats.reconnects,
             ov.total_readings, ov.synced_readings, ov.pending_readings,
             cloud_lbl);
    draw_text_rect(hdc, g_ui.f_small, CLR_TEXT_DARK, st_line,
                   16, 736, w - 32, 20, DT_LEFT | DT_SINGLELINE);

    BitBlt(hdc_win, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
    SelectObject(hdc, old_bmp);
    DeleteObject(bmp);
    DeleteDC(hdc);
    EndPaint(hwnd, &ps);
}

/* -------------------------------------------------------------------------- */
/* Vẽ nút hiện đại dạng phẳng bo góc (Owner-Draw Button)                      */
/* -------------------------------------------------------------------------- */
static void draw_modern_button(const DRAWITEMSTRUCT *dis)
{
    int id = (int)dis->CtlID;
    bool pressed = ((dis->itemState & ODS_SELECTED) != 0);

    COLORREF fill   = CLR_BTN_SEC;
    COLORREF border = CLR_BTN_SEC_BORDER;
    COLORREF text_c = CLR_TEXT_DARK;
    HFONT    font   = g_ui.f_ui;

    if (id == IDC_BTN_CONNECT) {
        bool connected_or_trying = (g_ui.snap.link_state != UART_LINK_DISCONNECTED);
        fill   = connected_or_trying ? (pressed ? RGB(185, 28, 28) : CLR_RED)
                                     : (pressed ? CLR_BLUE_DARK : CLR_BLUE);
        border = fill;
        text_c = RGB(255, 255, 255);
        font   = g_ui.f_ui_bold;
    } else if (id == IDC_BTN_DB_CLOUD) {
        fill   = pressed ? RGB(5, 150, 105) : CLR_GREEN;
        border = fill;
        text_c = RGB(255, 255, 255);
        font   = g_ui.f_ui_bold;
    } else if (id == IDC_BTN_REFRESH) {
        fill   = pressed ? RGB(51, 65, 85) : RGB(30, 41, 59);
        border = RGB(71, 85, 105);
        text_c = RGB(241, 245, 249);
    } else if ((id == IDC_BTN_SET_PERIOD) || (id == IDC_BTN_SET_BLE) ||
               (id == IDC_BTN_SET_FILTER) || (id == IDC_BTN_SET_THRESH) ||
               (id == IDC_BTN_SET_NAME)   || (id == IDC_BTN_SET_MASK)) {
        fill   = pressed ? CLR_BLUE_DARK : CLR_BLUE;
        border = fill;
        text_c = RGB(255, 255, 255);
        font   = g_ui.f_ui_bold;
    } else if (id == IDC_BTN_BAD_CS_TEST) {
        fill   = pressed ? RGB(254, 226, 226) : RGB(255, 241, 242);
        border = RGB(244, 63, 94);
        text_c = RGB(190, 18, 60);
        font   = g_ui.f_ui_bold;
    } else if ((id == IDC_BTN_CHART_TEMP) || (id == IDC_BTN_CHART_HUM) || (id == IDC_BTN_CHART_PRESS)) {
        bool active = ((id == IDC_BTN_CHART_TEMP  && g_ui.chart_mode == CHART_MODE_TEMP) ||
                       (id == IDC_BTN_CHART_HUM   && g_ui.chart_mode == CHART_MODE_HUM)  ||
                       (id == IDC_BTN_CHART_PRESS && g_ui.chart_mode == CHART_MODE_PRESS));
        fill   = active ? CLR_INDIGO : RGB(241, 245, 249);
        border = active ? CLR_INDIGO : CLR_BORDER;
        text_c = active ? RGB(255, 255, 255) : CLR_TEXT_DARK;
        font   = active ? g_ui.f_ui_bold : g_ui.f_small;
    } else if (pressed) {
        fill = RGB(226, 232, 240);
    }

    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    draw_round_rect(dis->hDC, 0, 0, w, h, 8, fill, border);

    wchar_t label[64] = {0};
    GetWindowTextW(dis->hwndItem, label, 64);
    draw_text_rect(dis->hDC, font, text_c, label, 0, 0, w, h,
                   DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static HWND create_btn(HWND parent, int id, const wchar_t *text,
                       int x, int y, int w, int h, bool owner_draw)
{
    DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (owner_draw ? BS_OWNERDRAW : BS_PUSHBUTTON);
    HWND b = CreateWindowExW(0, L"BUTTON", text, style,
                             x, y, w, h, parent, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(b, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    return b;
}

static void create_all_controls(HWND hwnd)
{
    /* Header controls */
    create_btn(hwnd, IDC_BTN_DB_CLOUD, L"CSDL & Cloud (F4)", 462, 18, 136, 28, true);

    g_ui.cb_port = CreateWindowExW(0, L"COMBOBOX", L"",
                                   WS_CHILD | WS_VISIBLE | CBS_DROPDOWN | WS_VSCROLL,
                                   794, 19, 114, 220, hwnd, (HMENU)IDC_COMBO_PORT, NULL, NULL);
    SendMessageW(g_ui.cb_port, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);

    create_btn(hwnd, IDC_BTN_REFRESH, L"Làm mới", 918, 18, 86, 28, true);
    g_ui.btn_connect = create_btn(hwnd, IDC_BTN_CONNECT, L"Kết nối UART", 1014, 18, 166, 28, true);

    /* Chart tabs */
    create_btn(hwnd, IDC_BTN_CHART_TEMP,  L"Nhiệt độ (°C)", 424, 246, 102, 25, true);
    create_btn(hwnd, IDC_BTN_CHART_HUM,   L"Độ ẩm (%RH)",   532, 246, 94,  25, true);
    create_btn(hwnd, IDC_BTN_CHART_PRESS, L"Áp suất (hPa)", 632, 246, 96,  25, true);
    create_btn(hwnd, IDC_BTN_CHART_CLEAR, L"Xóa",           734, 246, 40,  25, true);

    /* Log card controls */
    create_btn(hwnd, IDC_BTN_OPEN_FOLDER, L"Mở thư mục Log", 554, 495, 122, 24, true);
    create_btn(hwnd, IDC_BTN_CLEAR_LOG,   L"Xóa nhật ký",    682, 495, 92,  24, true);

    g_ui.ed_log = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | ES_MULTILINE | ES_READONLY |
                                  WS_VSCROLL | ES_AUTOVSCROLL,
                                  28, 526, 746, 180, hwnd, (HMENU)IDC_EDIT_LOG, NULL, NULL);
    SendMessageW(g_ui.ed_log, WM_SETFONT, (WPARAM)g_ui.f_mono, TRUE);

    /* Right Column: MCU Config controls */
    g_ui.ed_period = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1000",
                                     WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                     954, 130, 132, 26, hwnd, (HMENU)IDC_EDIT_PERIOD, NULL, NULL);
    SendMessageW(g_ui.ed_period, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    create_btn(hwnd, IDC_BTN_SET_PERIOD, L"Áp dụng", 1094, 130, 74, 26, true);

    create_btn(hwnd, IDC_BTN_PER_500,  L"500", 954,  164, 48, 24, true);
    create_btn(hwnd, IDC_BTN_PER_1000, L"1s",  1008, 164, 48, 24, true);
    create_btn(hwnd, IDC_BTN_PER_2000, L"2s",  1062, 164, 48, 24, true);
    create_btn(hwnd, IDC_BTN_PER_5000, L"5s",  1116, 164, 52, 24, true);

    g_ui.ed_ble = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"1000",
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  954, 200, 132, 26, hwnd, (HMENU)IDC_EDIT_BLE, NULL, NULL);
    SendMessageW(g_ui.ed_ble, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    create_btn(hwnd, IDC_BTN_SET_BLE, L"Áp dụng", 1094, 200, 74, 26, true);

    g_ui.cb_filter = CreateWindowExW(0, L"COMBOBOX", L"",
                                     WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                     954, 238, 132, 140, hwnd, (HMENU)IDC_COMBO_FILTER, NULL, NULL);
    SendMessageW(g_ui.cb_filter, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    SendMessageW(g_ui.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"0 - RAW");
    SendMessageW(g_ui.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"1 - MovAvg(5)");
    SendMessageW(g_ui.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"2 - EMA(0.3)");
    SendMessageW(g_ui.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"3 - Median(3)");
    SendMessageW(g_ui.cb_filter, CB_SETCURSEL, 1, 0);
    create_btn(hwnd, IDC_BTN_SET_FILTER, L"Áp dụng", 1094, 238, 74, 26, true);

    g_ui.ed_thresh = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"35.00",
                                     WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                     954, 276, 132, 26, hwnd, (HMENU)IDC_EDIT_THRESH, NULL, NULL);
    SendMessageW(g_ui.ed_thresh, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    create_btn(hwnd, IDC_BTN_SET_THRESH, L"Áp dụng", 1094, 276, 74, 26, true);

    g_ui.ed_name = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"Nhom10_ENV",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   954, 314, 132, 26, hwnd, (HMENU)IDC_EDIT_NAME, NULL, NULL);
    SendMessageW(g_ui.ed_name, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    SendMessageW(g_ui.ed_name, EM_SETLIMITTEXT, PROTO_DEVICE_NAME_MAX, 0);
    create_btn(hwnd, IDC_BTN_SET_NAME, L"Áp dụng", 1094, 314, 74, 26, true);

    /* 4 Checkboxes chọn cảm biến (Sensor Mask) */
    const wchar_t *mask_labels[4] = {
        L"Nhiệt độ AHT20",
        L"Độ ẩm AHT20",
        L"Áp suất BMP280",
        L"Nhiệt độ BMP280"
    };
    const int mx[4] = { 818, 954, 818, 954 };
    const int my[4] = { 378, 378, 402, 402 };
    for (int i = 0; i < 4; i++) {
        g_ui.chk_mask[i] = CreateWindowExW(0, L"BUTTON", mask_labels[i],
                                           WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                           mx[i], my[i], 132, 20, hwnd,
                                           (HMENU)(INT_PTR)(IDC_CHK_MASK_AHT_T + i), NULL, NULL);
        SendMessageW(g_ui.chk_mask[i], WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
        SendMessageW(g_ui.chk_mask[i], BM_SETCHECK, BST_CHECKED, 0);
    }
    create_btn(hwnd, IDC_BTN_SET_MASK, L"Áp dụng", 1094, 386, 74, 28, true);

    g_ui.chk_stream = CreateWindowExW(0, L"BUTTON",
                                      L"Tự động gửi dữ liệu định kỳ (SET:STREAM)",
                                      WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                      818, 434, 350, 22, hwnd, (HMENU)IDC_CHK_STREAM, NULL, NULL);
    SendMessageW(g_ui.chk_stream, WM_SETFONT, (WPARAM)g_ui.f_ui, TRUE);
    SendMessageW(g_ui.chk_stream, BM_SETCHECK, BST_CHECKED, 0);

    /* Action buttons */
    create_btn(hwnd, IDC_BTN_SYNC_CFG,  L"Đồng bộ (GET:CFG)", 818,  478, 168, 32, true);
    create_btn(hwnd, IDC_BTN_GET_NOW,   L"Đọc ngay (GET:NOW)", 1000, 478, 168, 32, true);
    create_btn(hwnd, IDC_BTN_PING,      L"Kiểm tra (PING)",   818,  518, 168, 32, true);
    create_btn(hwnd, IDC_BTN_RESET_CFG, L"Mặc định (RESET)",  1000, 518, 168, 32, true);

    /* Diagnostic & Error test buttons */
    create_btn(hwnd, IDC_BTN_SCAN_I2C,    L"Quét I2C (SCAN:I2C)",       818,  624, 168, 32, true);
    create_btn(hwnd, IDC_BTN_TEST_SPI,    L"Kiểm tra SPI (TEST:SPI)",   1000, 624, 168, 32, true);
    create_btn(hwnd, IDC_BTN_BAD_CS_TEST, L"Gửi thử khung sai Checksum (Demo $ERR)",
               818, 668, 350, 34, true);

    refresh_com_ports();
}

/* -------------------------------------------------------------------------- */
/* Xử lý sự kiện nhấn nút & điều khiển 2 chiều                                */
/* -------------------------------------------------------------------------- */
static bool get_edit_ascii(HWND ed, char *out, size_t out_size)
{
    wchar_t wbuf[128] = {0};
    GetWindowTextW(ed, wbuf, 128);
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, out, (int)out_size, NULL, NULL);
    return (out[0] != '\0');
}

static bool require_connected(HWND hwnd)
{
    uart_client_get_snapshot(&g_ui.snap);
    if (g_ui.snap.link_state != UART_LINK_CONNECTED) {
        MessageBoxW(hwnd,
                    L"Chưa kết nối tới MCU!\nVui lòng chọn cổng COM và nhấn 'Kết nối UART' trước.",
                    L"Chưa kết nối", MB_OK | MB_ICONINFORMATION);
        return false;
    }
    return true;
}

static void handle_command(HWND hwnd, int id)
{
    char val[128];
    char cmd[160];

    switch (id) {
        case IDC_BTN_DB_CLOUD:
            db_window_show(hwnd, g_ui.hinst);
            break;

        case IDC_BTN_REFRESH:
            refresh_com_ports();
            append_log_utf8("[UI] Đã làm mới danh sách cổng COM.");
            break;

        case IDC_BTN_CONNECT: {
            uart_client_get_snapshot(&g_ui.snap);
            if (g_ui.snap.link_state == UART_LINK_DISCONNECTED) {
                char port[32] = {0};
                if (!get_edit_ascii(g_ui.cb_port, port, sizeof(port))) {
                    MessageBoxW(hwnd, L"Vui lòng chọn hoặc nhập tên cổng COM (vd: COM5).",
                                L"Thiếu cổng COM", MB_OK | MB_ICONWARNING);
                    break;
                }
                uart_client_connect(port, DEFAULT_BAUDRATE);
            } else {
                uart_client_disconnect();
            }
            break;
        }

        case IDC_BTN_CHART_TEMP:
            g_ui.chart_mode = CHART_MODE_TEMP;
            InvalidateRect(hwnd, NULL, FALSE);
            break;

        case IDC_BTN_CHART_HUM:
            g_ui.chart_mode = CHART_MODE_HUM;
            InvalidateRect(hwnd, NULL, FALSE);
            break;

        case IDC_BTN_CHART_PRESS:
            g_ui.chart_mode = CHART_MODE_PRESS;
            InvalidateRect(hwnd, NULL, FALSE);
            break;

        case IDC_BTN_CHART_CLEAR:
            uart_client_clear_history();
            break;

        case IDC_BTN_PER_500:
        case IDC_BTN_PER_1000:
        case IDC_BTN_PER_2000:
        case IDC_BTN_PER_5000: {
            const unsigned long presets[4] = { 500, 1000, 2000, 5000 };
            unsigned long v = presets[id - IDC_BTN_PER_500];
            wchar_t wv[16];
            swprintf(wv, 16, L"%lu", v);
            SetWindowTextW(g_ui.ed_period, wv);
            if (require_connected(hwnd)) {
                snprintf(cmd, sizeof(cmd), "SET:PERIOD=%lu", v);
                uart_client_enqueue_cmd(cmd, FRAME_ACK);
            }
            break;
        }

        case IDC_BTN_SET_PERIOD: {
            if (!require_connected(hwnd)) break;
            if (get_edit_ascii(g_ui.ed_period, val, sizeof(val))) {
                unsigned long v = strtoul(val, NULL, 10);
                if ((v < 200UL) || (v > 60000UL)) {
                    MessageBoxW(hwnd, L"Chu kỳ đo phải nằm trong khoảng 200 .. 60000 ms.",
                                L"Giá trị không hợp lệ", MB_OK | MB_ICONWARNING);
                    break;
                }
                snprintf(cmd, sizeof(cmd), "SET:PERIOD=%lu", v);
                uart_client_enqueue_cmd(cmd, FRAME_ACK);
            }
            break;
        }

        case IDC_BTN_SET_BLE: {
            if (!require_connected(hwnd)) break;
            if (get_edit_ascii(g_ui.ed_ble, val, sizeof(val))) {
                unsigned long v = strtoul(val, NULL, 10);
                if ((v < 20UL) || (v > 10240UL)) {
                    MessageBoxW(hwnd, L"Chu kỳ BLE phải nằm trong khoảng 20 .. 10240 ms.",
                                L"Giá trị không hợp lệ", MB_OK | MB_ICONWARNING);
                    break;
                }
                snprintf(cmd, sizeof(cmd), "SET:BLE_INT=%lu", v);
                uart_client_enqueue_cmd(cmd, FRAME_ACK);
            }
            break;
        }

        case IDC_BTN_SET_FILTER: {
            if (!require_connected(hwnd)) break;
            int idx = (int)SendMessageW(g_ui.cb_filter, CB_GETCURSEL, 0, 0);
            if ((idx >= 0) && (idx <= 3)) {
                snprintf(cmd, sizeof(cmd), "SET:FILTER=%d", idx);
                uart_client_enqueue_cmd(cmd, FRAME_ACK);
            }
            break;
        }

        case IDC_BTN_SET_THRESH: {
            if (!require_connected(hwnd)) break;
            if (get_edit_ascii(g_ui.ed_thresh, val, sizeof(val))) {
                float v = (float)atof(val);
                if ((v < -20.0f) || (v > 100.0f)) {
                    MessageBoxW(hwnd, L"Ngưỡng cảnh báo phải từ -20.0 đến 100.0 °C.",
                                L"Giá trị không hợp lệ", MB_OK | MB_ICONWARNING);
                    break;
                }
                snprintf(cmd, sizeof(cmd), "SET:THRESH=%.2f", v);
                uart_client_enqueue_cmd(cmd, FRAME_ACK);
            }
            break;
        }

        case IDC_BTN_SET_NAME: {
            if (!require_connected(hwnd)) break;
            if (get_edit_ascii(g_ui.ed_name, val, sizeof(val))) {
                size_t nlen = strlen(val);
                if ((nlen == 0U) || (nlen > PROTO_DEVICE_NAME_MAX) ||
                    (strpbrk(val, ",*$") != NULL)) {
                    MessageBoxW(hwnd, L"Tên BLE từ 1..14 ký tự và không chứa $, *, ','",
                                L"Tên không hợp lệ", MB_OK | MB_ICONWARNING);
                    break;
                }
                snprintf(cmd, sizeof(cmd), "SET:NAME=%s", val);
                uart_client_enqueue_cmd(cmd, FRAME_ACK);
            }
            break;
        }

        case IDC_BTN_SET_MASK: {
            if (!require_connected(hwnd)) break;
            unsigned int mask = 0;
            for (int i = 0; i < 4; i++) {
                if (SendMessageW(g_ui.chk_mask[i], BM_GETCHECK, 0, 0) == BST_CHECKED) {
                    mask |= (1U << i);
                }
            }
            if (mask == 0U) {
                MessageBoxW(hwnd, L"Phải chọn ít nhất 1 thông số cảm biến.",
                            L"Mask không hợp lệ", MB_OK | MB_ICONWARNING);
                break;
            }
            snprintf(cmd, sizeof(cmd), "SET:MASK=%u", mask);
            uart_client_enqueue_cmd(cmd, FRAME_ACK);
            break;
        }

        case IDC_CHK_STREAM: {
            if (g_ui.updating_cfg_ui) break;
            if (!require_connected(hwnd)) break;
            bool en = (SendMessageW(g_ui.chk_stream, BM_GETCHECK, 0, 0) == BST_CHECKED);
            snprintf(cmd, sizeof(cmd), "SET:STREAM=%u", en ? 1U : 0U);
            uart_client_enqueue_cmd(cmd, FRAME_ACK);
            break;
        }

        case IDC_BTN_SYNC_CFG:
            if (require_connected(hwnd)) uart_client_enqueue_cmd("GET:CFG", FRAME_CFG);
            break;

        case IDC_BTN_GET_NOW:
            if (require_connected(hwnd)) uart_client_enqueue_cmd("GET:NOW", FRAME_ACK);
            break;

        case IDC_BTN_PING:
            if (require_connected(hwnd)) uart_client_enqueue_cmd("PING", FRAME_PONG);
            break;

        case IDC_BTN_RESET_CFG:
            if (require_connected(hwnd)) {
                if (MessageBoxW(hwnd, L"Khôi phục toàn bộ cấu hình MCU về mặc định và lưu NVM3?",
                                L"Xác nhận Reset", MB_YESNO | MB_ICONQUESTION) == IDYES) {
                    uart_client_enqueue_cmd("RESET:CFG", FRAME_ACK);
                }
            }
            break;

        case IDC_BTN_SCAN_I2C:
            if (require_connected(hwnd)) uart_client_enqueue_cmd("SCAN:I2C", FRAME_ACK);
            break;

        case IDC_BTN_TEST_SPI:
            if (require_connected(hwnd)) uart_client_enqueue_cmd("TEST:SPI", FRAME_ACK);
            break;

        case IDC_BTN_BAD_CS_TEST:
            if (require_connected(hwnd)) uart_client_enqueue_corrupt_test("SET:PERIOD=777");
            break;

        case IDC_BTN_CLEAR_LOG:
            SetWindowTextW(g_ui.ed_log, L"");
            break;

        case IDC_BTN_OPEN_FOLDER:
            ShellExecuteW(hwnd, L"open", L".", NULL, NULL, SW_SHOWNORMAL);
            break;

        default:
            break;
    }
}

/* -------------------------------------------------------------------------- */
/* Window Procedure                                                           */
/* -------------------------------------------------------------------------- */
static LRESULT CALLBACK main_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_CREATE:
            g_ui.hwnd = hwnd;
            create_all_controls(hwnd);
            uart_client_init(hwnd);
            SetTimer(hwnd, MAIN_STATUS_TIMER_ID, 2000, NULL);
            append_log_utf8("[UI] Khởi động ứng dụng thành công (SQLite + Cloud Sync F4 sẵn sàng).");
            return 0;

        case WM_TIMER:
            if (wParam == MAIN_STATUS_TIMER_ID) {
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_COMMAND:
            handle_command(hwnd, LOWORD(wParam));
            return 0;

        case WM_DRAWITEM:
            draw_modern_button((const DRAWITEMSTRUCT *)lParam);
            return TRUE;

        case WM_CTLCOLORSTATIC: {
            HDC hdc = (HDC)wParam;
            HWND ctrl = (HWND)lParam;
            if (ctrl == g_ui.ed_log) {
                SetTextColor(hdc, CLR_LOG_FG);
                SetBkColor(hdc, CLR_LOG_BG);
                return (LRESULT)g_ui.br_log;
            }
            SetTextColor(hdc, CLR_TEXT_DARK);
            SetBkColor(hdc, CLR_CARD);
            return (LRESULT)g_ui.br_card;
        }

        case WM_CTLCOLORBTN: {
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, CLR_TEXT_DARK);
            SetBkColor(hdc, CLR_CARD);
            return (LRESULT)g_ui.br_card;
        }

        case WM_ERASEBKGND:
            return 1; /* Tránh nhấp nháy vì ta tự vẽ double-buffered trong WM_PAINT */

        case WM_PAINT:
            paint_main_window(hwnd);
            return 0;

        case WM_APP_SAMPLE_UPDATED:
        case WM_APP_STATS_UPDATED:
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_APP_CFG_UPDATED:
            uart_client_get_snapshot(&g_ui.snap);
            sync_cfg_to_controls(&g_ui.snap.mcu_cfg);
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_APP_LINK_CHANGED:
            uart_client_get_snapshot(&g_ui.snap);
            if (g_ui.snap.link_state == UART_LINK_DISCONNECTED) {
                SetWindowTextW(g_ui.btn_connect, L"Kết nối UART");
            } else {
                SetWindowTextW(g_ui.btn_connect, L"Ngắt kết nối");
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_APP_LOG_LINE: {
            char *line = (char *)lParam;
            if (line != NULL) {
                append_log_utf8(line);
                free(line);
            }
            return 0;
        }

        case WM_DESTROY:
            KillTimer(hwnd, MAIN_STATUS_TIMER_ID);
            db_window_close();
            uart_client_shutdown();
            PostQuitMessage(0);
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR lpCmdLine, int nCmdShow)
{
    (void)hPrev;
    (void)lpCmdLine;

    INITCOMMONCONTROLSEX icc;
    icc.dwSize = sizeof(icc);
    icc.dwICC  = ICC_STANDARD_CLASSES | ICC_WIN95_CLASSES;
    InitCommonControlsEx(&icc);

    memset(&g_ui, 0, sizeof(g_ui));
    g_ui.hinst      = hInst;
    g_ui.f_title    = make_font(L"Segoe UI", -20, FW_BOLD);
    g_ui.f_sub      = make_font(L"Segoe UI", -12, FW_NORMAL);
    g_ui.f_section  = make_font(L"Segoe UI", -15, FW_BOLD);
    g_ui.f_ui       = make_font(L"Segoe UI", -13, FW_NORMAL);
    g_ui.f_ui_bold  = make_font(L"Segoe UI", -13, FW_SEMIBOLD);
    g_ui.f_kpi_val  = make_font(L"Segoe UI", -26, FW_BOLD);
    g_ui.f_kpi_lbl  = make_font(L"Segoe UI", -11, FW_BOLD);
    g_ui.f_small    = make_font(L"Segoe UI", -12, FW_NORMAL);
    g_ui.f_mono     = make_font(L"Consolas", -13, FW_NORMAL);

    g_ui.br_bg      = CreateSolidBrush(CLR_BG);
    g_ui.br_card    = CreateSolidBrush(CLR_CARD);
    g_ui.br_log     = CreateSolidBrush(CLR_LOG_BG);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = main_wnd_proc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon         = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
    wc.hIconSm       = (HICON)LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    wc.hbrBackground = g_ui.br_bg;
    wc.lpszClassName = L"EFR32MonitorMainWnd";

    if (!RegisterClassExW(&wc)) {
        return 1;
    }

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr = { 0, 0, WIN_CLIENT_W, WIN_CLIENT_H };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int win_w = wr.right - wr.left;
    int win_h = wr.bottom - wr.top;
    int scr_w = GetSystemMetrics(SM_CXSCREEN);
    int scr_h = GetSystemMetrics(SM_CYSCREEN);
    int pos_x = (scr_w > win_w) ? (scr_w - win_w) / 2 : 20;
    int pos_y = (scr_h > win_h) ? (scr_h - win_h) / 2 : 20;

    HWND hwnd = CreateWindowExW(0,
                                L"EFR32MonitorMainWnd",
                                L"EFR32xG21 Environmental Monitor — Đồ Án Môn Học 2026",
                                style,
                                pos_x, pos_y, win_w, win_h,
                                NULL, NULL, hInst, NULL);
    if (hwnd == NULL) {
        return 1;
    }

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    DeleteObject(g_ui.f_title);
    DeleteObject(g_ui.f_sub);
    DeleteObject(g_ui.f_section);
    DeleteObject(g_ui.f_ui);
    DeleteObject(g_ui.f_ui_bold);
    DeleteObject(g_ui.f_kpi_val);
    DeleteObject(g_ui.f_kpi_lbl);
    DeleteObject(g_ui.f_small);
    DeleteObject(g_ui.f_mono);
    DeleteObject(g_ui.br_bg);
    DeleteObject(g_ui.br_card);
    DeleteObject(g_ui.br_log);

    return (int)msg.wParam;
}
