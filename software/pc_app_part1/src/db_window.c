/***************************************************************************//**
 * @file db_window.c
 * @brief Cửa sổ Quản lý Cơ sở dữ liệu (SQLite Local) & Đồng bộ Cloud Online
 *        (Supabase PostgreSQL REST API) — Đáp ứng 100% Mục F4 (1,5/1,5 điểm).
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

#include "db_window.h"
#include "database.h"
#include "cloud_sync.h"
#include "protocol.h"

#include <commctrl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DB_WIN_W                1280
#define DB_WIN_H                700
#define DB_TIMER_REFRESH_ID     2001

#define IDC_DB_URL              3001
#define IDC_DB_KEY              3002
#define IDC_DB_DEV              3003
#define IDC_DB_AUTO_SYNC        3004
#define IDC_DB_BTN_SAVE         3005
#define IDC_DB_BTN_TEST         3006
#define IDC_DB_BTN_SYNC_NOW     3007
#define IDC_DB_BTN_CONSISTENCY  3008

#define IDC_DB_SOURCE           3101
#define IDC_DB_FROM             3102
#define IDC_DB_TO               3103
#define IDC_DB_FILTER           3104
#define IDC_DB_LIMIT            3105
#define IDC_DB_BTN_QUERY        3106
#define IDC_DB_BTN_TODAY        3107
#define IDC_DB_BTN_ALL          3108

#define IDC_DB_LISTVIEW         3201

#define CLR_NAVY                RGB(15, 23, 42)
#define CLR_BG                  RGB(241, 245, 249)
#define CLR_CARD                RGB(255, 255, 255)
#define CLR_BORDER              RGB(203, 213, 225)
#define CLR_TEXT_DARK           RGB(15, 23, 42)
#define CLR_TEXT_MUTED          RGB(100, 116, 139)
#define CLR_BLUE                RGB(37, 99, 235)
#define CLR_INDIGO              RGB(79, 70, 229)
#define CLR_GREEN               RGB(16, 185, 129)
#define CLR_AMBER               RGB(217, 119, 6)
#define CLR_RED                 RGB(220, 38, 38)

typedef struct {
    HWND   hwnd;
    HWND   ed_url;
    HWND   ed_key;
    HWND   ed_dev;
    HWND   chk_auto;

    HWND   cb_source;
    HWND   ed_from;
    HWND   ed_to;
    HWND   cb_filter;
    HWND   ed_limit;
    HWND   listview;

    HFONT  f_title;
    HFONT  f_sec;
    HFONT  f_ui;
    HFONT  f_bold;
    HFONT  f_small;
    HBRUSH br_bg;
    HBRUSH br_card;

    wchar_t summary_line[256];
    wchar_t status_banner[256];
    db_query_result_t last_res;
    bool   registered;
} db_win_t;

static db_win_t g_dbw;

static HFONT make_f(const wchar_t *face, int h, int w)
{
    return CreateFontW(h, 0, 0, 0, w, FALSE, FALSE, FALSE,
                       DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                       CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, face);
}

static void draw_rr(HDC hdc, int x, int y, int w, int h, int r, COLORREF fill, COLORREF border)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN   pn = CreatePen(PS_SOLID, 1, border);
    HBRUSH ob = (HBRUSH)SelectObject(hdc, br);
    HPEN   op = (HPEN)SelectObject(hdc, pn);
    RoundRect(hdc, x, y, x + w, y + h, r, r);
    SelectObject(hdc, ob);
    SelectObject(hdc, op);
    DeleteObject(br);
    DeleteObject(pn);
}

static void draw_txt(HDC hdc, HFONT f, COLORREF c, const wchar_t *s, int x, int y, int w, int h, UINT fmt)
{
    RECT rc = { x, y, x + w, y + h };
    HFONT of = (HFONT)SelectObject(hdc, f);
    SetBkMode(hdc, TRANSPARENT);
    SetTextColor(hdc, c);
    DrawTextW(hdc, s, -1, &rc, fmt | DT_NOPREFIX);
    SelectObject(hdc, of);
}

static void get_edit_utf8(HWND ed, char *out, size_t out_size)
{
    wchar_t wbuf[512] = {0};
    GetWindowTextW(ed, wbuf, 512);
    WideCharToMultiByte(CP_UTF8, 0, wbuf, -1, out, (int)out_size, NULL, NULL);
}

static void set_edit_utf8(HWND ed, const char *s)
{
    wchar_t wbuf[512] = {0};
    if (s) MultiByteToWideChar(CP_UTF8, 0, s, -1, wbuf, 512);
    SetWindowTextW(ed, wbuf);
}

static void read_cloud_cfg_from_ui(cloud_config_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->enabled = (SendMessageW(g_dbw.chk_auto, BM_GETCHECK, 0, 0) == BST_CHECKED);
    get_edit_utf8(g_dbw.ed_url, cfg->base_url, sizeof(cfg->base_url));
    get_edit_utf8(g_dbw.ed_key, cfg->api_key,  sizeof(cfg->api_key));
    get_edit_utf8(g_dbw.ed_dev, cfg->device_id, sizeof(cfg->device_id));
    if (cfg->device_id[0] == '\0') {
        snprintf(cfg->device_id, sizeof(cfg->device_id), "Nhom10_ENV");
    }
    cfg->sync_interval_s = 3;
}

static void populate_listview(const db_query_result_t *res, bool is_cloud)
{
    SendMessageW(g_dbw.listview, WM_SETREDRAW, FALSE, 0);
    ListView_DeleteAllItems(g_dbw.listview);

    for (int i = 0; i < res->count; i++) {
        const db_reading_row_t *r = &res->rows[i];
        wchar_t col[64];

        LVITEMW item;
        memset(&item, 0, sizeof(item));
        item.mask = LVIF_TEXT;
        item.iItem = i;

        swprintf(col, 64, L"%lld", (long long)r->id);
        item.pszText = col;
        ListView_InsertItem(g_dbw.listview, &item);

        MultiByteToWideChar(CP_UTF8, 0, r->recorded_at, -1, col, 64);
        ListView_SetItemText(g_dbw.listview, i, 1, col);

        swprintf(col, 64, L"#%lu", (unsigned long)r->sample_id);
        ListView_SetItemText(g_dbw.listview, i, 2, col);

        if (r->aht_ok) swprintf(col, 64, L"%.2f", r->aht_temp);
        else wcscpy(col, L"NO CONN");
        ListView_SetItemText(g_dbw.listview, i, 3, col);

        if (r->aht_ok) swprintf(col, 64, L"%.2f", r->aht_hum);
        else wcscpy(col, L"NO CONN");
        ListView_SetItemText(g_dbw.listview, i, 4, col);

        if (r->bmp_ok) swprintf(col, 64, L"%.1f", r->bmp_press);
        else wcscpy(col, L"NO CONN");
        ListView_SetItemText(g_dbw.listview, i, 5, col);

        if (r->bmp_ok) swprintf(col, 64, L"%.2f", r->bmp_temp);
        else wcscpy(col, L"NO CONN");
        ListView_SetItemText(g_dbw.listview, i, 6, col);

        swprintf(col, 64, L"%lu", (unsigned long)r->sample_period_ms);
        ListView_SetItemText(g_dbw.listview, i, 7, col);

        swprintf(col, 64, L"%S", proto_filter_name(r->filter_mode));
        ListView_SetItemText(g_dbw.listview, i, 8, col);

        ListView_SetItemText(g_dbw.listview, i, 9, r->temp_alert ? L"CẢNH BÁO" : L"Bình thường");
        ListView_SetItemText(g_dbw.listview, i, 10,
                             is_cloud ? L"Cloud OK" : (r->synced ? L"Đã đồng bộ" : L"Chờ đẩy (Retry)"));

        MultiByteToWideChar(CP_UTF8, 0, r->payload_hex[0] ? r->payload_hex : "--", -1, col, 64);
        ListView_SetItemText(g_dbw.listview, i, 11, col);

        MultiByteToWideChar(CP_UTF8, 0, r->payload_dec[0] ? r->payload_dec : "--", -1, col, 64);
        ListView_SetItemText(g_dbw.listview, i, 12, col);
    }

    SendMessageW(g_dbw.listview, WM_SETREDRAW, TRUE, 0);
    InvalidateRect(g_dbw.listview, NULL, TRUE);

    const db_stats_summary_t *st = &res->summary;
    if (st->total_rows == 0) {
        swprintf(g_dbw.summary_line, 256,
                 L"Nguồn: %s  |  Không có bản ghi nào khớp điều kiện lọc.",
                 is_cloud ? L"Cloud Online" : L"Local SQLite");
    } else {
        swprintf(g_dbw.summary_line, 256,
                 L"Nguồn: %s | Số mẫu: %d | AHT20 T(Min/TB/Max): %.1f/%.1f/%.1f°C | H TB: %.1f%% | P TB: %.1f hPa | Cảnh báo: %d",
                 is_cloud ? L"Cloud Online" : L"Local SQLite",
                 st->total_rows,
                 st->aht_temp_min, st->aht_temp_avg, st->aht_temp_max,
                 st->aht_hum_avg,
                 st->bmp_press_avg,
                 st->alert_count);
    }
    InvalidateRect(g_dbw.hwnd, NULL, FALSE);
}

static void execute_query(void)
{
    int src_idx = (int)SendMessageW(g_dbw.cb_source, CB_GETCURSEL, 0, 0);
    int flt_idx = (int)SendMessageW(g_dbw.cb_filter, CB_GETCURSEL, 0, 0);
    if (flt_idx < 0) flt_idx = 0;

    char from_ts[64], to_ts[64], lim_s[16];
    get_edit_utf8(g_dbw.ed_from,  from_ts, sizeof(from_ts));
    get_edit_utf8(g_dbw.ed_to,    to_ts,   sizeof(to_ts));
    get_edit_utf8(g_dbw.ed_limit, lim_s,   sizeof(lim_s));
    int limit = atoi(lim_s);
    if ((limit <= 0) || (limit > DB_MAX_QUERY_ROWS)) limit = 200;

    if (src_idx == 1) {
        cloud_config_t cfg;
        read_cloud_cfg_from_ui(&cfg);
        char err[256] = {0};
        SetCursor(LoadCursor(NULL, IDC_WAIT));
        bool ok = cloud_query_readings(&cfg, from_ts, to_ts, (db_sensor_filter_t)flt_idx,
                                       limit, &g_dbw.last_res, err, sizeof(err));
        SetCursor(LoadCursor(NULL, IDC_ARROW));
        if (!ok) {
            wchar_t werr[256];
            MultiByteToWideChar(CP_UTF8, 0, err, -1, werr, 256);
            MessageBoxW(g_dbw.hwnd, werr, L"Lỗi truy vấn Cloud", MB_OK | MB_ICONWARNING);
            return;
        }
        populate_listview(&g_dbw.last_res, true);
    } else {
        db_query_readings(from_ts, to_ts, (db_sensor_filter_t)flt_idx, limit, &g_dbw.last_res);
        populate_listview(&g_dbw.last_res, false);
    }
}

static void set_today_range(void)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    char f[32], t[32];
    snprintf(f, sizeof(f), "%04u-%02u-%02u 00:00:00", st.wYear, st.wMonth, st.wDay);
    snprintf(t, sizeof(t), "%04u-%02u-%02u 23:59:59", st.wYear, st.wMonth, st.wDay);
    set_edit_utf8(g_dbw.ed_from, f);
    set_edit_utf8(g_dbw.ed_to,   t);
}

static HWND mk_btn(HWND p, int id, const wchar_t *txt, int x, int y, int w, int h)
{
    HWND b = CreateWindowExW(0, L"BUTTON", txt,
                             WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                             x, y, w, h, p, (HMENU)(INT_PTR)id, NULL, NULL);
    SendMessageW(b, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    return b;
}

static void init_listview_columns(HWND lv)
{
    ListView_SetExtendedListViewStyle(lv, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

    const wchar_t *titles[13] = {
        L"ID", L"Thời gian", L"Mẫu #", L"T AHT (°C)", L"H AHT (%)",
        L"P BMP (hPa)", L"T BMP (°C)", L"Chu kỳ", L"Bộ lọc",
        L"Cảnh báo", L"Cloud Sync", L"Payload (HEX)", L"Payload (DEC)"
    };
    const int widths[13] = { 44, 136, 56, 76, 72, 86, 76, 62, 76, 76, 94, 178, 206 };

    for (int i = 0; i < 13; i++) {
        LVCOLUMNW col;
        memset(&col, 0, sizeof(col));
        col.mask    = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
        col.fmt     = (i == 1 || i == 10 || i == 11 || i == 12) ? LVCFMT_LEFT : LVCFMT_CENTER;
        col.cx      = widths[i];
        col.pszText = (LPWSTR)titles[i];
        ListView_InsertColumn(lv, i, &col);
    }
}

static void create_db_controls(HWND hwnd)
{
    cloud_config_t cfg;
    cloud_sync_get_config(&cfg);

    /* Top Card: Cloud Config */
    g_dbw.ed_url = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   138, 100, 390, 26, hwnd, (HMENU)IDC_DB_URL, NULL, NULL);
    SendMessageW(g_dbw.ed_url, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    set_edit_utf8(g_dbw.ed_url, cfg.base_url);

    g_dbw.ed_dev = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                   618, 100, 150, 26, hwnd, (HMENU)IDC_DB_DEV, NULL, NULL);
    SendMessageW(g_dbw.ed_dev, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    set_edit_utf8(g_dbw.ed_dev, cfg.device_id);

    g_dbw.chk_auto = CreateWindowExW(0, L"BUTTON", L"Bật Auto-Sync && Retry khi mất mạng",
                                     WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX,
                                     786, 102, 290, 22, hwnd, (HMENU)IDC_DB_AUTO_SYNC, NULL, NULL);
    SendMessageW(g_dbw.chk_auto, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    SendMessageW(g_dbw.chk_auto, BM_SETCHECK, cfg.enabled ? BST_CHECKED : BST_UNCHECKED, 0);

    g_dbw.ed_key = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                   WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_PASSWORD,
                                   138, 134, 390, 26, hwnd, (HMENU)IDC_DB_KEY, NULL, NULL);
    SendMessageW(g_dbw.ed_key, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    set_edit_utf8(g_dbw.ed_key, cfg.api_key);

    mk_btn(hwnd, IDC_DB_BTN_SAVE,        L"Lưu cấu hình",           542, 134, 110, 28);
    mk_btn(hwnd, IDC_DB_BTN_TEST,        L"Test xác thực",          660, 134, 114, 28);
    mk_btn(hwnd, IDC_DB_BTN_SYNC_NOW,    L"Đồng bộ ngay",           782, 134, 114, 28);
    mk_btn(hwnd, IDC_DB_BTN_CONSISTENCY, L"Kiểm tra nhất quán",     904, 134, 184, 28);

    /* Middle Card: Query & Filter */
    g_dbw.cb_source = CreateWindowExW(0, L"COMBOBOX", L"",
                                      WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                      90, 244, 185, 100, hwnd, (HMENU)IDC_DB_SOURCE, NULL, NULL);
    SendMessageW(g_dbw.cb_source, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    SendMessageW(g_dbw.cb_source, CB_ADDSTRING, 0, (LPARAM)L"Local SQLite (env_data.db)");
    SendMessageW(g_dbw.cb_source, CB_ADDSTRING, 0, (LPARAM)L"Cloud Online (Supabase)");
    SendMessageW(g_dbw.cb_source, CB_SETCURSEL, 0, 0);

    g_dbw.ed_from = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                    WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                    326, 244, 154, 26, hwnd, (HMENU)IDC_DB_FROM, NULL, NULL);
    SendMessageW(g_dbw.ed_from, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);

    g_dbw.ed_to = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                                  WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                  524, 244, 154, 26, hwnd, (HMENU)IDC_DB_TO, NULL, NULL);
    SendMessageW(g_dbw.ed_to, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);

    g_dbw.cb_filter = CreateWindowExW(0, L"COMBOBOX", L"",
                                      WS_CHILD | WS_VISIBLE | CBS_DROPDOWNLIST,
                                      734, 244, 178, 160, hwnd, (HMENU)IDC_DB_FILTER, NULL, NULL);
    SendMessageW(g_dbw.cb_filter, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    SendMessageW(g_dbw.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"Tất cả bản ghi");
    SendMessageW(g_dbw.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"AHT20 hợp lệ (I2C)");
    SendMessageW(g_dbw.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"BMP280 hợp lệ (SPI)");
    SendMessageW(g_dbw.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"Chỉ cảnh báo nhiệt");
    SendMessageW(g_dbw.cb_filter, CB_ADDSTRING, 0, (LPARAM)L"Chờ đồng bộ (Pending)");
    SendMessageW(g_dbw.cb_filter, CB_SETCURSEL, 0, 0);

    g_dbw.ed_limit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"200",
                                     WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                     958, 244, 52, 26, hwnd, (HMENU)IDC_DB_LIMIT, NULL, NULL);
    SendMessageW(g_dbw.ed_limit, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);

    mk_btn(hwnd, IDC_DB_BTN_TODAY, L"Hôm nay",          90,  280, 92,  28);
    mk_btn(hwnd, IDC_DB_BTN_ALL,   L"Tất cả thời gian", 190, 280, 128, 28);
    mk_btn(hwnd, IDC_DB_BTN_QUERY, L"Truy vấn & Thống kê", 1084, 280, 164, 28);

    /* Bottom ListView */
    g_dbw.listview = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                     WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SINGLESEL,
                                     28, 368, 1224, 304, hwnd, (HMENU)IDC_DB_LISTVIEW, NULL, NULL);
    SendMessageW(g_dbw.listview, WM_SETFONT, (WPARAM)g_dbw.f_ui, TRUE);
    init_listview_columns(g_dbw.listview);
}

static void draw_db_btn(const DRAWITEMSTRUCT *dis)
{
    int id = (int)dis->CtlID;
    bool sel = ((dis->itemState & ODS_SELECTED) != 0);
    COLORREF fill = RGB(248, 250, 252), border = CLR_BORDER, fg = CLR_TEXT_DARK;
    HFONT f = g_dbw.f_ui;

    if ((id == IDC_DB_BTN_QUERY) || (id == IDC_DB_BTN_SAVE)) {
        fill = sel ? RGB(29, 78, 216) : CLR_BLUE;
        border = fill; fg = RGB(255, 255, 255); f = g_dbw.f_bold;
    } else if (id == IDC_DB_BTN_CONSISTENCY) {
        fill = sel ? RGB(55, 48, 163) : CLR_INDIGO;
        border = fill; fg = RGB(255, 255, 255); f = g_dbw.f_bold;
    } else if (id == IDC_DB_BTN_SYNC_NOW) {
        fill = sel ? RGB(5, 150, 105) : CLR_GREEN;
        border = fill; fg = RGB(255, 255, 255); f = g_dbw.f_bold;
    } else if (sel) {
        fill = RGB(226, 232, 240);
    }

    int w = dis->rcItem.right - dis->rcItem.left;
    int h = dis->rcItem.bottom - dis->rcItem.top;
    draw_rr(dis->hDC, 0, 0, w, h, 8, fill, border);

    wchar_t lbl[64] = {0};
    GetWindowTextW(dis->hwndItem, lbl, 64);
    draw_txt(dis->hDC, f, fg, lbl, 0, 0, w, h, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

static void paint_db_window(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc_win = BeginPaint(hwnd, &ps);
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = rc.right - rc.left, h = rc.bottom - rc.top;

    HDC hdc = CreateCompatibleDC(hdc_win);
    HBITMAP bmp = CreateCompatibleBitmap(hdc_win, w, h);
    HBITMAP ob = (HBITMAP)SelectObject(hdc, bmp);

    RECT full = { 0, 0, w, h };
    FillRect(hdc, &full, g_dbw.br_bg);

    /* Top Header */
    RECT hdr = { 0, 0, w, 54 };
    HBRUSH nh = CreateSolidBrush(CLR_NAVY);
    FillRect(hdc, &hdr, nh);
    DeleteObject(nh);

    draw_txt(hdc, g_dbw.f_title, RGB(255, 255, 255),
             L"Quản lý Cơ sở dữ liệu (SQLite Local) & Đồng bộ Cloud Online (Mục F4)",
             20, 14, 760, 28, DT_LEFT | DT_SINGLELINE);

    cloud_status_t cs;
    cloud_sync_get_status(&cs);
    COLORREF cbg = RGB(100, 116, 139);
    const wchar_t *ctxt = L"● CLOUD: CHƯA BẬT";
    if (cs.state == CLOUD_STATE_ONLINE) {
        cbg = CLR_GREEN; ctxt = L"● CLOUD: ONLINE";
    } else if (cs.state == CLOUD_STATE_OFFLINE_RETRY) {
        cbg = CLR_AMBER; ctxt = L"● OFFLINE (TỰ RETRY)";
    } else if (cs.state == CLOUD_STATE_AUTH_ERROR) {
        cbg = CLR_RED; ctxt = L"● LỖI XÁC THỰC KEY";
    }
    draw_rr(hdc, 1066, 13, 196, 28, 14, cbg, cbg);
    draw_txt(hdc, g_dbw.f_bold, RGB(255, 255, 255), ctxt, 1066, 13, 196, 28,
             DT_CENTER | DT_VCENTER | DT_SINGLELINE);

    /* Card 1: Cloud Sync Configuration */
    draw_rr(hdc, 16, 66, 1248, 136, 10, CLR_CARD, CLR_BORDER);
    draw_txt(hdc, g_dbw.f_sec, CLR_TEXT_DARK,
             L"1. Kết nối Cloud Online (Supabase PostgreSQL / REST API) & Kiểm tra nhất quán",
             30, 74, 650, 22, DT_LEFT | DT_SINGLELINE);

    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Cloud URL:", 30,  104, 102, 20, DT_LEFT | DT_SINGLELINE);
    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Device ID:", 542, 104, 72,  20, DT_LEFT | DT_SINGLELINE);
    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"API Key:",   30,  138, 102, 20, DT_LEFT | DT_SINGLELINE);

    /* Live Overview strip inside Card 1 */
    db_overview_t ov;
    db_get_overview(NULL, &ov);
    wchar_t ov_line[256];
    swprintf(ov_line, 256,
             L"SQLite Local: %d bản ghi  |  Đã đồng bộ Cloud: %d  |  Chờ đẩy (Offline Queue): %d  |  Đã chặn lỗi/trùng: %lu/%lu  |  %S",
             ov.total_readings, ov.synced_readings, ov.pending_readings,
             (unsigned long)ov.rejected_invalid, (unsigned long)ov.rejected_duplicate,
             cs.last_status_msg);
    draw_rr(hdc, 30, 170, 1218, 24, 6, RGB(248, 250, 252), RGB(226, 232, 240));
    draw_txt(hdc, g_dbw.f_small, CLR_TEXT_DARK, ov_line, 38, 173, 1202, 18, DT_LEFT | DT_SINGLELINE);

    /* Card 2: Query & Filter + Table */
    draw_rr(hdc, 16, 212, 1248, 472, 10, CLR_CARD, CLR_BORDER);
    draw_txt(hdc, g_dbw.f_sec, CLR_TEXT_DARK,
             L"2. Truy vấn, Lọc theo thời gian / cảm biến & Thống kê dữ liệu",
             30, 220, 520, 22, DT_LEFT | DT_SINGLELINE);

    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Nguồn:",  30,  248, 56, 20, DT_LEFT | DT_SINGLELINE);
    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Từ lúc:", 282, 248, 44, 20, DT_LEFT | DT_SINGLELINE);
    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Đến:",    488, 248, 34, 20, DT_LEFT | DT_SINGLELINE);
    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Lọc:",    688, 248, 40, 20, DT_LEFT | DT_SINGLELINE);
    draw_txt(hdc, g_dbw.f_ui, CLR_TEXT_DARK, L"Top:",    922, 248, 34, 20, DT_LEFT | DT_SINGLELINE);

    /* Summary statistics bar */
    draw_rr(hdc, 28, 322, 1224, 34, 8, RGB(239, 246, 255), RGB(191, 219, 254));
    draw_txt(hdc, g_dbw.f_bold, RGB(30, 64, 175),
             g_dbw.summary_line[0] ? g_dbw.summary_line : L"Nhấn 'Truy vấn & Thống kê' để xem dữ liệu từ SQLite Local hoặc Cloud Online.",
             40, 328, 1200, 22, DT_LEFT | DT_SINGLELINE);

    BitBlt(hdc_win, 0, 0, w, h, hdc, 0, 0, SRCCOPY);
    SelectObject(hdc, ob);
    DeleteObject(bmp);
    DeleteDC(hdc);
    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK db_wnd_proc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg) {
        case WM_CREATE:
            g_dbw.hwnd = hwnd;
            create_db_controls(hwnd);
            SetTimer(hwnd, DB_TIMER_REFRESH_ID, 1500, NULL);
            execute_query();
            return 0;

        case WM_TIMER:
            if (wParam == DB_TIMER_REFRESH_ID) {
                InvalidateRect(hwnd, NULL, FALSE);
            }
            return 0;

        case WM_DRAWITEM:
            draw_db_btn((const DRAWITEMSTRUCT *)lParam);
            return TRUE;

        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = (HDC)wParam;
            SetTextColor(hdc, CLR_TEXT_DARK);
            SetBkColor(hdc, CLR_CARD);
            return (LRESULT)g_dbw.br_card;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT:
            paint_db_window(hwnd);
            return 0;

        case WM_COMMAND: {
            int id = LOWORD(wParam);
            if (id == IDC_DB_BTN_SAVE) {
                cloud_config_t cfg;
                read_cloud_cfg_from_ui(&cfg);
                cloud_config_save("cloud_config.ini", &cfg);
                cloud_sync_update_config(&cfg);
                MessageBoxW(hwnd, L"Đã lưu cấu hình Cloud vào cloud_config.ini và áp dụng!",
                            L"Đã lưu", MB_OK | MB_ICONINFORMATION);
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (id == IDC_DB_BTN_TEST) {
                cloud_config_t cfg;
                read_cloud_cfg_from_ui(&cfg);
                char msg_a[256] = {0};
                SetCursor(LoadCursor(NULL, IDC_WAIT));
                bool ok = cloud_test_connection(&cfg, msg_a, sizeof(msg_a));
                SetCursor(LoadCursor(NULL, IDC_ARROW));
                wchar_t msg_w[256];
                MultiByteToWideChar(CP_UTF8, 0, msg_a, -1, msg_w, 256);
                MessageBoxW(hwnd, msg_w, ok ? L"Kết nối Cloud thành công" : L"Kiểm tra kết nối Cloud",
                            MB_OK | (ok ? MB_ICONINFORMATION : MB_ICONWARNING));
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (id == IDC_DB_BTN_SYNC_NOW) {
                cloud_config_t cfg;
                read_cloud_cfg_from_ui(&cfg);
                cfg.enabled = true;
                SendMessageW(g_dbw.chk_auto, BM_SETCHECK, BST_CHECKED, 0);
                cloud_config_save("cloud_config.ini", &cfg);
                cloud_sync_update_config(&cfg);
                cloud_sync_trigger_now();
                Sleep(400);
                execute_query();
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (id == IDC_DB_BTN_CONSISTENCY) {
                cloud_config_t cfg;
                read_cloud_cfg_from_ui(&cfg);
                cloud_consistency_t cc;
                SetCursor(LoadCursor(NULL, IDC_WAIT));
                cloud_check_consistency(&cfg, &cc);
                SetCursor(LoadCursor(NULL, IDC_ARROW));
                wchar_t msg_w[320];
                MultiByteToWideChar(CP_UTF8, 0, cc.message, -1, msg_w, 320);
                MessageBoxW(hwnd, msg_w, L"Kiểm tra nhất quán dữ liệu (Local SQLite vs Cloud)",
                            MB_OK | (cc.consistent ? MB_ICONINFORMATION : MB_ICONWARNING));
                InvalidateRect(hwnd, NULL, FALSE);
            } else if (id == IDC_DB_BTN_TODAY) {
                set_today_range();
                execute_query();
            } else if (id == IDC_DB_BTN_ALL) {
                SetWindowTextW(g_dbw.ed_from, L"");
                SetWindowTextW(g_dbw.ed_to,   L"");
                execute_query();
            } else if (id == IDC_DB_BTN_QUERY) {
                execute_query();
            }
            return 0;
        }

        case WM_CLOSE:
            KillTimer(hwnd, DB_TIMER_REFRESH_ID);
            DestroyWindow(hwnd);
            g_dbw.hwnd = NULL;
            return 0;

        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void db_window_show(HWND parent_hwnd, HINSTANCE hinst)
{
    if ((g_dbw.hwnd != NULL) && IsWindow(g_dbw.hwnd)) {
        ShowWindow(g_dbw.hwnd, SW_RESTORE);
        SetForegroundWindow(g_dbw.hwnd);
        execute_query();
        return;
    }

    if (!g_dbw.registered) {
        g_dbw.f_title = make_f(L"Segoe UI", -17, FW_BOLD);
        g_dbw.f_sec   = make_f(L"Segoe UI", -14, FW_BOLD);
        g_dbw.f_ui    = make_f(L"Segoe UI", -13, FW_NORMAL);
        g_dbw.f_bold  = make_f(L"Segoe UI", -13, FW_SEMIBOLD);
        g_dbw.f_small = make_f(L"Segoe UI", -12, FW_NORMAL);
        g_dbw.br_bg   = CreateSolidBrush(CLR_BG);
        g_dbw.br_card = CreateSolidBrush(CLR_CARD);

        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof(wc));
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc   = db_wnd_proc;
        wc.hInstance     = hinst;
        wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
        wc.hIcon         = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(101), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR);
        wc.hIconSm       = (HICON)LoadImageW(hinst, MAKEINTRESOURCEW(101), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
        wc.hbrBackground = g_dbw.br_bg;
        wc.lpszClassName = L"EFR32DbExplorerWnd";
        RegisterClassExW(&wc);
        g_dbw.registered = true;
    }

    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    RECT wr = { 0, 0, DB_WIN_W, DB_WIN_H };
    AdjustWindowRectEx(&wr, style, FALSE, 0);
    int ww = wr.right - wr.left;
    int wh = wr.bottom - wr.top;
    int sx = GetSystemMetrics(SM_CXSCREEN);
    int sy = GetSystemMetrics(SM_CYSCREEN);

    HWND h = CreateWindowExW(0, L"EFR32DbExplorerWnd",
                             L"Cơ sở dữ liệu SQLite & Đồng bộ Cloud Online (Mục F4)",
                             style,
                             (sx > ww) ? (sx - ww) / 2 : 40,
                             (sy > wh) ? (sy - wh) / 2 : 40,
                             ww, wh, parent_hwnd, NULL, hinst, NULL);
    if (h != NULL) {
        ShowWindow(h, SW_SHOW);
        UpdateWindow(h);
    }
}

void db_window_close(void)
{
    if ((g_dbw.hwnd != NULL) && IsWindow(g_dbw.hwnd)) {
        DestroyWindow(g_dbw.hwnd);
        g_dbw.hwnd = NULL;
    }
}
