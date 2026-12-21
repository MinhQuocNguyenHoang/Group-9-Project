@echo off
echo Building BLE-Mesh Cau 3 PC Application...
gcc -O2 -Wall -Wextra mesh_pc_app.c -o mesh_pc_app.exe -lwinhttp
if %ERRORLEVEL% NEQ 0 (
    echo [ERROR] Build failed!
    exit /b 1
)
echo [OK] Built mesh_pc_app.exe successfully!
