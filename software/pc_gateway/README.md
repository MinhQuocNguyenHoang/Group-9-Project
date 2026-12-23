# PC Gateway — BLE-Mesh Question 3

Host PC applications communicating with `btmesh_server` over UART VCOM (`115200 8N1`) using framed `$<BODY>*<XX>\r\n` packets with XOR checksum verification, local CSV logging, and optional Supabase Cloud synchronization.

## Structure

```text
software/pc_gateway/
├── README.md
├── supabase_cau3_schema.sql      # Shared PostgreSQL schema for Supabase
├── cloud_config.ini.example      # Template config (copy to linux/ or windows/)
├── linux/
│   ├── mesh_pc_app_linux.py      # Linux CLI (stdlib termios & urllib, --selftest)
│   └── mesh_pc_gui.py            # Linux Web GUI Dashboard (http://127.0.0.1:8765)
└── windows/
    ├── mesh_pc_app.c             # Windows C CLI source (UART VCOM + WinHTTP)
    ├── build.bat                 # Build mesh_pc_app.exe with MinGW-w64 GCC
    ├── mesh_pc_gui_win.py        # Windows Web GUI Dashboard (pyserial, supports --demo)
    ├── run_gui_win.bat           # One-click launch Web GUI on Windows
    └── build_gui_exe.bat         # Package mesh_pc_gui_win.exe with PyInstaller
```

## Quick Start

### 1. Cloud Setup (Optional)
1. Run `supabase_cau3_schema.sql` inside the Supabase SQL Editor (creates `mesh_sensor_readings` and `mesh_eval_logs`).
2. Copy `cloud_config.ini.example` to `linux/cloud_config.ini` and/or `windows/cloud_config.ini`, fill in `base_url` and `api_key`, and set `enabled=1`. *(Ignored by `.gitignore`.)*

### 2. Linux (`linux/`)
```bash
cd software/pc_gateway/linux

# Run offline self-test (no hardware required)
python3 mesh_pc_app_linux.py --selftest

# Run CLI
python3 mesh_pc_app_linux.py /dev/ttyACM0

# Or launch Web GUI Dashboard (zero external dependencies)
python3 mesh_pc_gui.py /dev/ttyACM0 --port 8765
```

### 3. Windows (`windows/`)

#### Option A — Web GUI Dashboard (recommended)
1. Plug in `btmesh_server` over USB.
2. Open `software\pc_gateway\windows\`.
3. Double-click `run_gui_win.bat` to start the dashboard:
   - Installs `pyserial` automatically on the first run (requires Python 3).
   - Auto-detects the J-Link / Silicon Labs COM port.
   - Opens `http://127.0.0.1:8765` in your browser.
4. *(Optional)* To test the UI without hardware:
   ```bat
   cd software\pc_gateway\windows
   python mesh_pc_gui_win.py --demo
   ```
5. *(Optional)* To package a standalone `mesh_pc_gui_win.exe`:
   - Double-click `build_gui_exe.bat` (requires Python 3).
   - Keep `cloud_config.ini` in the same folder as the `.exe` when running.

#### Option B — Prebuilt C CLI (`mesh_pc_app.exe`)
1. Check the **JLink CDC UART Port** number in *Device Manager* (for example `COM5`).
2. Run from Command Prompt:
   ```bat
   cd software\pc_gateway\windows
   mesh_pc_app.exe COM5
   ```
3. *(Optional)* Useful flags and rebuild command:
   ```bat
   REM Run offline self-test (no hardware required)
   mesh_pc_app.exe --selftest

   REM Rebuild from source (requires MinGW-w64 GCC)
   build.bat
   ```
