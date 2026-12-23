@echo off
echo === Building EFR32xG21 PC Monitor GUI + SQLite + Cloud Sync F4 (Pure C) ===
windres src\app.rc -O coff -o app_res.o
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Resource compile failed!
    exit /b 1
)

gcc -std=c11 -finput-charset=UTF-8 -Wall -Wextra -O2 -Isrc -Ithird_party\include src\gui_main.c src\uart_client.c src\db_window.c src\database.c src\cloud_sync.c src\protocol.c src\serial_port.c src\logger.c app_res.o -o pc_app.exe -mwindows -lgdi32 -lcomctl32 -ladvapi32 -lshell32 -Lthird_party\lib -lsqlite3 -lwinhttp
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] GUI build failed!
    exit /b 1
)

gcc -std=c11 -finput-charset=UTF-8 -Wall -Wextra -O2 -Isrc -Ithird_party\include src\main.c src\database.c src\cloud_sync.c src\protocol.c src\serial_port.c src\logger.c -o pc_app_cli.exe -ladvapi32 -Lthird_party\lib -lsqlite3 -lwinhttp
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] CLI build failed!
    exit /b 1
)

echo [OK] Build succeeded:
echo      - pc_app.exe     (Ung dung GUI desktop + SQLite + Cloud F4)
echo      - pc_app_cli.exe (Ban console + --selftest)
echo.
pc_app_cli.exe --selftest
