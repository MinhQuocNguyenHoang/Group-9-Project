@echo off
cd /d "%~dp0"
echo === Dong goi mesh_pc_gui_win.exe bang PyInstaller ===

where python >nul 2>nul
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Chua cai Python 3!
    pause
    exit /b 1
)

python -m pip install --upgrade pyserial pyinstaller
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Khong cai duoc pyserial / pyinstaller!
    pause
    exit /b 1
)

pyinstaller --onefile --name mesh_pc_gui_win mesh_pc_gui_win.py
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Dong goi that bai!
    pause
    exit /b 1
)

copy /Y dist\mesh_pc_gui_win.exe mesh_pc_gui_win.exe >nul
echo.
echo [OK] Da tao xong: %cd%\mesh_pc_gui_win.exe
echo      De cung thu muc voi cloud_config.ini roi nhap dup de chay!
pause
