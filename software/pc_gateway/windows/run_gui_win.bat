@echo off
cd /d "%~dp0"
echo === BLE-Mesh Cau 3 | Server Gateway Web GUI (Windows) ===

where python >nul 2>nul
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Chua cai Python 3! Hay tai tai https://www.python.org/downloads/ (tick "Add Python to PATH")
    pause
    exit /b 1
)

python -c "import serial" >nul 2>nul
if %ERRORLEVEL% NEQ 0 (
    echo [INFO] Dang cai thu vien pyserial (chi can 1 lan)...
    python -m pip install pyserial
    if %ERRORLEVEL% NEQ 0 (
        echo [ERROR] Khong cai duoc pyserial!
        pause
        exit /b 1
    )
)

python mesh_pc_gui_win.py %*
pause
