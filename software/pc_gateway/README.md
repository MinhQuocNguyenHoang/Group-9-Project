# PC Applications - BLE Mesh Question 3

Host PC applications communicating with `btmesh_server` over UART VCOM (`115200 8N1`) using framed `$<BODY>*<XX>\r\n` packets with XOR checksum verification, local CSV logging, and optional Supabase Cloud synchronization.

## Files

- `mesh_pc_app.c` & `build.bat`: Windows C CLI application (WinHTTP + UART VCOM).
- `mesh_pc_app_linux.py`: Linux Python CLI application (stdlib `termios` & `urllib`, supports `--selftest`).
- `mesh_pc_gui.py`: Linux Web GUI Dashboard served at `http://127.0.0.1:8765` (zero external dependencies).
- `supabase_cau3_schema.sql`: PostgreSQL schema creating `mesh_sensor_readings` and `mesh_eval_logs` in Supabase.
- `cloud_config.ini.example`: Template configuration file for Supabase integration.
- `../../data/sample_logs/`: Sample recorded sensor CSV, evaluation CSV, and security event log files.

## Quick Start

### 1. Cloud Setup (Optional)
1. Copy `cloud_config.ini.example` to `cloud_config.ini`, fill in your Supabase `base_url` and `api_key`, and set `enabled=1`.
2. Run `supabase_cau3_schema.sql` inside the Supabase SQL Editor.

### 2. Windows (C CLI)
```bat
build.bat
mesh_pc_app.exe
```
*(Requires MinGW-w64 GCC; `build.bat` runs `gcc -O2 -Wall -Wextra mesh_pc_app.c -o mesh_pc_app.exe -lwinhttp`)*

### 3. Linux (Python CLI / Web GUI)
```bash
# Run CLI
python3 mesh_pc_app_linux.py /dev/ttyACM0

# Or run built-in self-test without hardware
python3 mesh_pc_app_linux.py --selftest

# Or launch Web GUI Dashboard
python3 mesh_pc_gui.py /dev/ttyACM0 --port 8765
```
