@echo off
setlocal
cd /d "%~dp0"
echo === BLE-Mesh Cau 3 ^| Server Gateway Web GUI (Windows) ===

set "python_cmd=python"
python -c "import sys; sys.exit(sys.version_info.major != 3)" >nul 2>nul
if errorlevel 1 (
    py -3 -c "import sys" >nul 2>nul
    if errorlevel 1 (
        echo [ERROR] Khong chay duoc Python 3. Tai tai https://www.python.org/downloads/
        echo Chon "Add Python to PATH" khi cai dat.
        pause
        exit /b 1
    )
    set "python_cmd=py -3"
)

%python_cmd% -c "import serial" >nul 2>nul
if errorlevel 1 (
    echo [INFO] Dang cai thu vien pyserial...
    %python_cmd% -m pip install pyserial
    if errorlevel 1 (
        echo [ERROR] Khong cai duoc pyserial!
        pause
        exit /b 1
    )
)

%python_cmd% mesh_pc_gui_win.py %*
set "gui_status=%errorlevel%"
pause
exit /b %gui_status%
