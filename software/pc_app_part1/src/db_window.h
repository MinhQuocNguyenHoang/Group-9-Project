#ifndef PC_APP_DB_WINDOW_H
#define PC_APP_DB_WINDOW_H

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif

#include <windows.h>

/* Mở (hoặc đưa lên trước) cửa sổ Quản lý CSDL SQLite & Đồng bộ Cloud (Mục F4) */
void db_window_show(HWND parent_hwnd, HINSTANCE hinst);
void db_window_close(void);

#endif /* PC_APP_DB_WINDOW_H */
