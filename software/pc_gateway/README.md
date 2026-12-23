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
- **Web GUI Dashboard (recommended):** plug in `btmesh_server` and double-click `windows\run_gui_win.bat` (auto-installs `pyserial` once and opens `http://127.0.0.1:8765`). Run `windows\build_gui_exe.bat` to package a standalone `mesh_pc_gui_win.exe`.
- **C CLI:**
  ```bat
  cd software\pc_gateway\windows
  build.bat
  mesh_pc_app.exe COM5
  ```
  *(Requires MinGW-w64 GCC; supports `--selftest` without hardware.)*
