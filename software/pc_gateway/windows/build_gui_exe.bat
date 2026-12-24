@echo off
cd /d "%~dp0"
echo === Dong goi mesh_pc_gui_win.exe bang PyInstaller ===

python -c "import sys; sys.exit(sys.version_info.major != 3)" >nul 2>nul
if errorlevel 1 (
    echo [ERROR] Chua cai Python 3!
    pause
    exit /b 1
)

python -m pip install pyserial pyinstaller
if errorlevel 1 (
    echo [ERROR] Khong cai duoc pyserial / pyinstaller!
    pause
    exit /b 1
)

python -m PyInstaller --onefile --windowed --name mesh_pc_gui_win --distpath . --workpath build --specpath build mesh_pc_gui_win.py
if errorlevel 1 (
    echo [ERROR] Dong goi that bai!
    pause
    exit /b 1
)

echo.
echo [OK] Da tao xong: %cd%\mesh_pc_gui_win.exe
echo      Nhan dup de chon cong COM hoac chay demo.
pause
