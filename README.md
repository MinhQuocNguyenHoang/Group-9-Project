# Environmental Monitoring & Secure BLE-Mesh Telemetry System on EFR32xG21

[![MCU](https://img.shields.io/badge/MCU-EFR32xG21%20(BRD4180B)-003B73)](https://www.silabs.com/wireless/bluetooth/efr32bg21-series-2-modules)
[![Firmware](https://img.shields.io/badge/Firmware-C%20%7C%20Simplicity%20SDK-1874B8)](#firmware-architecture)
[![Android](https://img.shields.io/badge/Android-Kotlin%20%7C%20Compose%20%7C%20Room-057A55)](software/android_ble_monitor/BleEnvMonitor)
[![Cloud](https://img.shields.io/badge/Cloud-Supabase%20PostgreSQL-0E7490)](software/pc_gateway/supabase_cau3_schema.sql)

Final Project for **Computer Interfacing and Data Acquisition Practice** (*Thực hành Giao tiếp máy tính và Thu nhận dữ liệu*) — **Group 09, Class `23DTV_CLC2`**, Faculty of Electronics and Telecommunications, **University of Science, VNU-HCM (HCMUS)**.

---

## Table of Contents

1. [Project Overview](#1-project-overview)
2. [Repository Structure](#2-repository-structure)
3. [Hardware & Pinout Mapping](#3-hardware--pinout-mapping)
4. [System Architecture & Protocols](#4-system-architecture--protocols)
5. [Build, Flash & Run Instructions](#5-build-flash--run-instructions)
6. [Experimental Evaluation & Security Verification](#6-experimental-evaluation--security-verification)
7. [Known Limitations & Future Work](#7-known-limitations--future-work)
8. [Documentation & Demo](#8-documentation--demo)
9. [Contributors](#9-contributors)

---

## 1. Project Overview

This repository consolidates both the mandatory assignment (**Part 1**) and the advanced bonus track (**Part 2 / Question 3**) built around Silicon Labs **EFR32xG21** (`BRD4180B` + `BRD4001A` WSTK):

### Part 1 — Dual-Sensor Environmental Monitoring Node (`firmware/part1_dual_sensor_node`)
- **Dual-protocol sensor acquisition:** Reads **AHT20** (temperature & humidity via **I²C0** with 9-clock bus recovery and CRC-8 verification) and **BMP280** (barometric pressure & temperature via **4-wire SPI USART2** with 32/64-bit Bosch calibration compensation).
- **Safe SPI bus sharing:** Shares `USART2` (`PC00`/`PC02`) safely between **BMP280 (SPI Mode 3 @ 500 kHz, Active-Low CSB)** and the onboard **Sharp Memory LCD 128×128 (SPI Mode 0, Active-High SCS)** by saving/restoring `USART2->CTRL` on every sensor transaction.
- **Non-blocking execution & DSP filtering:** Event-driven `app_timer` pipeline with 4 runtime-selectable filters (`RAW`, `Moving Average N=5`, `EMA α=0.30`, `Median N=3`) and over-temperature alert on `LED1` (`PD03`).
- **Bidirectional UART VCOM & NVM3 persistence:** Framed `$<BODY>*<XX>\r\n` ASCII protocol (115200 8N1, XOR checksum) for hot reconfiguration of sampling period, BLE advertising interval, filter mode, sensor mask, device name, and alert threshold — saved to **NVM3 Flash** (`magic = "DA26"`, XOR integrity check).
- **BLE Legacy Advertising & Native Android App (`software/android_ble_monitor`):** Broadcasts an 8-byte Little-Endian Manufacturer Specific payload (`Company ID = 0x02FF`) on channels 37–39, decoded in real time by **`BleEnvMonitor`** (Kotlin, Jetpack Compose, Room SQLite, MPAndroidChart, CSV export).

### Part 2 (Question 3) — Secure BLE-Mesh Telemetry Network (`firmware/part2_ble_mesh_network`)
- **3-role BLE-Mesh topology (`VENDOR_ID = 0x1221`):**
  - **Provisioner (`btmesh_provisioner`):** Automates PB-ADV provisioning, DCD discovery, AppKey binding, group PUB/SUB wiring (`0xC002` uplink / `0xC001` downlink), and `TTL = 5` relay configuration.
  - **Client Node (`btmesh_client`, Model `0x2222`):** Reads AHT20, executes edge DSP filtering, applies adaptive payload compression (`NONE` / `BITPACK` / `DELTA`), performs **End-to-End AES-128-CCM** encryption (RFC 3610, 32-bit MIC), and tracks datasheet-calibrated energy metrics.
  - **Server Gateway (`btmesh_server`, Model `0x1111`):** Supports multi-node ingestion (`0x2002`, `0x2003`), enforces per-source **32-packet sliding Anti-Replay windows**, verifies 32-bit MIC tags, measures exact decryption latency via ARM Cortex-M33 **`DWT->CYCCNT`**, returns lightweight `EVAL_ACK` packets for RTT/2 latency estimation, and streams framed telemetry over UART VCOM.
- **Host PC Gateway & Cloud Sync (`software/pc_gateway`):** Cross-platform Windows C CLI (`mesh_pc_app.c` using WinHTTP), Linux Python CLI (`mesh_pc_app_linux.py`), and zero-dependency Web Dashboard (`mesh_pc_gui.py`), writing simultaneously to local CSV logs and **Supabase PostgreSQL** via REST API.

---

## 2. Repository Structure

```text
Do_an_CK_TTGTMT/
├── .gitignore
├── README.md                                  # Main project documentation (this file)
├── docs/
│   ├── ARCHITECTURE.md                        # Detailed wire formats, state machines, crypto & energy specs
│   └── report/
│       ├── 23DTV_CLC2_Nhom9_Report.pdf        # Final 31-page technical report (compiled PDF)
│       └── latex/                             # Modular LaTeX source (Overleaf-ready)
├── firmware/
│   ├── part1_dual_sensor_node/                # Part 1: EFR32xG21 dual-sensor + LCD + UART + BLE Adv
│   │   ├── Do_an_cuoi_ky.slcp                 # Simplicity Studio v5 project descriptor
│   │   ├── main.c / app.c / app.h             # Non-blocking event loop & NVM3 configuration manager
│   │   ├── drivers/                           # i2c_bus.c/.h (Bus Recovery), spi_bus.c/.h (Mode 3/0 isolation)
│   │   ├── sensors/                           # aht20.c/.h (CRC-8), bmp280.c/.h (32/64-bit compensation)
│   │   ├── middleware/                        # sensor_filter.c/.h (RAW / MovAvg / EMA / Median)
│   │   └── services/                          # app_lcd.c/.h, custom_adv.c/.h, pc_uart_protocol.c/.h
│   └── part2_ble_mesh_network/                # Part 2 (Q3): 3-role BLE-Mesh firmware
│       ├── btmesh_provisioner/                # PB-ADV auto-provisioning & network configurator
│       ├── btmesh_client/                     # Edge DSP, Codec, AES-128-CCM, Energy Model & AHT20
│       └── btmesh_server/                     # Multi-node Gateway, Anti-Replay, DWT profiler & UART
├── software/
│   ├── pc_gateway/                            # Host PC applications & cloud database schema
│   │   ├── README.md                          # PC gateway quick-start guide
│   │   ├── build.bat                          # MinGW-w64 build script for Windows C CLI
│   │   ├── mesh_pc_app.c                      # Windows C CLI (UART VCOM + WinHTTP Supabase sync)
│   │   ├── mesh_pc_app_linux.py               # Linux Python CLI (stdlib only, includes --selftest)
│   │   ├── mesh_pc_gui.py                     # Real-time Web Dashboard GUI (http://127.0.0.1:8765)
│   │   ├── supabase_cau3_schema.sql           # PostgreSQL tables & indexes for Supabase
│   │   └── cloud_config.ini.example           # Template configuration (copy to cloud_config.ini)
│   └── android_ble_monitor/
│       └── BleEnvMonitor/                     # Native Android BLE app (Kotlin, Jetpack Compose, Room)
└── data/
    └── sample_logs/                           # Recorded experimental logs (6,195 TX / 5,666 samples)
        ├── mesh_eval_report.csv
        ├── mesh_sensor_data.csv
        └── mesh_security_events.log
```

---

## 3. Hardware & Pinout Mapping

### Bill of Materials (BOM)
| Component | Quantity | Role |
| :--- | :---: | :--- |
| Silicon Labs `BRD4180B` (`EFR32MG21A020F1024IM32`) + `BRD4001A` WSTK | 1 (Part 1) / 3–4 (Part 2) | MCU, BLE 5.x / BLE-Mesh radio, onboard Memory LCD, J-Link VCOM |
| AHT20 Digital Temperature & Humidity Sensor | 1–2 | I²C0 sensor (`0x38`) for Part 1 and Part 2 Client nodes |
| BMP280 Digital Pressure & Temperature Sensor | 1 | 4-wire SPI sensor (`USART2`) for Part 1 |
| Android Smartphone (Android 8.0+, BLE 5.0) | 1 | Runs `BleEnvMonitor` app to decode Part 1 advertisements |
| Host PC (Windows / Linux) | 1 | Runs PC Gateway CLI/Web GUI and syncs to Supabase |

### 20-Pin EXP Header Pinout (`BRD4001A` + `BRD4180B`)
| Peripheral | Signal | MCU Pin | Kit Header | Configuration & Notes |
| :--- | :--- | :---: | :---: | :--- |
| Shared Power | `3V3` / `GND` | `VDD` / `GND` | `EXP_20` / `EXP_1` | Common 3.3 V supply and ground reference |
| **AHT20 (I²C0)** | `SCL` | `PB00` | `EXP_7` | 100 kHz Master, Open-Drain + pull-up, 9-clock Bus Recovery |
| **AHT20 (I²C0)** | `SDA` | `PB01` | `EXP_9` | Address `0x38`; EXTI disabled on `PB00`/`PB01` to avoid `BTN0`/`BTN1` conflict |
| **BMP280 (SPI)** | `MOSI (SDI)` | `PC00` | `EXP_4` | Master → Slave (shared with Memory LCD) |
| **BMP280 (SPI)** | `MISO (SDO)` | `PC01` | `EXP_6` | Slave → Master (`RXROUTE` explicitly routed) |
| **BMP280 (SPI)** | `SCLK (SCK)` | `PC02` | `EXP_8` | SPI Mode 3 @ 500 kHz during BMP280 read |
| **BMP280 (SPI)** | `CSB` | `PD02` | `EXP_11` | Active-Low chip select |
| **Memory LCD** | `SCS` / `DISP_EN` | `PC03` / `PD04` | Onboard | SPI Mode 0, Active-High `SCS`; isolated via `USART2->CTRL` save/restore |
| **Alert LED** | `LED1` | `PD03` | Onboard | Driven high when filtered $T_{\text{AHT20}} \ge T_{\text{thresh}}$ (default 35.0 °C) |
| **Host UART** | `VCOM TX/RX` | USB J-Link | Mainboard USB | 115200 bps, 8N1, non-blocking framed protocol |

---

## 4. System Architecture & Protocols

> For byte-level packet layouts, state machines, DSP equations, and security primitives, see **[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)**.

### Part 1 Protocols
- **BLE Legacy Advertising (31-byte max):** Manufacturer Specific Data (`AD Type = 0xFF`, `Company ID = 0x02FF`) carrying an 8-byte Little-Endian sensor block: `[AHT_T×100 : int16][AHT_H×100 : uint16][BMP_P×10 : uint16][BMP_T×100 : int16]`, broadcast alongside device name `Nhom9_Node3` (configurable 20–10,240 ms).
- **UART VCOM Framing:** `$<BODY>*<XX>\r\n`, where `<XX>` is the 8-bit uppercase hex XOR checksum over `<BODY>`. Supports `$DATA,...`, `$CFG,...`, `$ACK,...`, and runtime configuration commands (`SET_PERIOD`, `SET_BLE`, `SET_FILTER`, `SET_MASK`, `SET_NAME`, `SET_THRESH`, `GET_NOW`, `RESET_CFG`).

### Part 2 (Question 3) BLE-Mesh Protocol
- **Vendor Model Specification (`VENDOR_ID = 0x1221`):**
  - `0x1111` — Vendor Server Gateway (`SUB 0xC002`, `PUB 0xC001`)
  - `0x2222` — Vendor Client Node (`PUB 0xC002`, `SUB 0xC001`)
  - `0x3333` — Vendor Relay Node (`SUB/PUB 0xC002`, `TTL = 5`)
- **Custom Opcodes:** `0x05` (`OPCODE_AHT20_DATA`), `0x06` (`OPCODE_EVAL_ACK`), `0x07` (`OPCODE_EVAL_REPORT`), `0x08` (`OPCODE_REMOTE_CFG`).
- **Adaptive Compression (`mesh_codec.c`):**
  - `NONE` (`0`): 12 B raw → 19 B secured (3 SAR segments)
  - `BITPACK` (`1`): 3 B 12-bit quantized → 10 B secured (2 SAR segments)
  - `DELTA` (`2`): 2 B signed 6-bit delta → **8 B secured (1 unsegmented BLE-Mesh PDU!)**
- **Two-Layer Security (`mesh_crypto.c`):** Standard BLE-Mesh Layer-1 encryption (`NetKey` + `AppKey`) plus Application-Layer **AES-128-CCM** (RFC 3610, 13-byte nonce bound to `src_addr`, `seq`, and `hdr`, 4-byte MIC) and a per-node **32-packet Anti-Replay sliding window**.

---

## 5. Build, Flash & Run Instructions

### 5.1. Embedded Firmware (Simplicity Studio v5)
1. Install **Silicon Labs Simplicity Studio v5** with **Gecko SDK / Simplicity SDK** (Bluetooth & Bluetooth Mesh stacks) and the **GNU ARM v12.2.1** toolchain.
2. **Part 1 (`part1_dual_sensor_node`):**
   - Create a `Bluetooth - SoC Empty` project for `BRD4180B` + `BRD4001A` (or import `firmware/part1_dual_sensor_node/Do_an_cuoi_ky.slcp`).
   - Enable components: `I2CSPM` / `emlib I2C`, `emlib USART`, `Memory LCD with usart`, `GLIB`, `IO Stream: USART (vcom)`, `NVM3`, `App Timer`.
   - Copy all files from `firmware/part1_dual_sensor_node/` into the project workspace, build, and flash to the kit.
3. **Part 2 (`part2_ble_mesh_network`):**
   - Import or create the three matching BLE-Mesh projects (`btmesh_provisioner`, `btmesh_client`, `btmesh_server`) from `firmware/part2_ble_mesh_network/` using their `.slcp` manifests.
   - Flash `btmesh_provisioner` onto Board 1, `btmesh_server` onto Board 2 (connect via USB to PC), and `btmesh_client` onto Board 3 (attach AHT20 on `PB00`/`PB01`).
   - Power on the Provisioner and press `PB0` to scan and auto-provision Client and Server nodes into groups `0xC002` and `0xC001`.

### 5.2. Host PC Gateway & Supabase Cloud (`software/pc_gateway`)
1. **Optional Supabase Cloud Setup:**
   - Open your Supabase project's **SQL Editor** and execute `software/pc_gateway/supabase_cau3_schema.sql` to create `mesh_sensor_readings` and `mesh_eval_logs`.
   - Copy `cloud_config.ini.example` to `cloud_config.ini`, fill in your Supabase `base_url` and `api_key`, and set `enabled=1`. *(Note: `cloud_config.ini` is git-ignored to prevent leaking credentials.)*
2. **Windows (C CLI via MinGW-w64 GCC):**
   ```bat
   cd software\pc_gateway
   build.bat
   mesh_pc_app.exe
   ```
3. **Linux / macOS (Python 3 — zero external dependencies):**
   ```bash
   cd software/pc_gateway

   # Run offline protocol & parser self-test (no hardware required)
   python3 mesh_pc_app_linux.py --selftest

   # Run interactive CLI over USB VCOM
   python3 mesh_pc_app_linux.py /dev/ttyACM0

   # Or launch the real-time Web Dashboard at http://127.0.0.1:8765
   python3 mesh_pc_gui.py /dev/ttyACM0 --port 8765
   ```

### 5.3. Native Android App (`software/android_ble_monitor/BleEnvMonitor`)
Requires **Android Studio (JDK 17, Android SDK 35)** and a physical Android 8.0+ device with BLE:
```bash
cd software/android_ble_monitor/BleEnvMonitor

# Run host JVM unit tests (PacketParserTest & EnvAnalyzerTest)
./gradlew testDebugUnitTest

# Build debug APK
./gradlew assembleDebug
```
Install `app/build/outputs/apk/debug/app-debug.apk` on your smartphone, grant Bluetooth & Location permissions, and scan for `Nhom9_Node3`.

---

## 6. Experimental Evaluation & Security Verification

Metrics below are aggregated from real test logs stored in `data/sample_logs/` across **5 continuous sessions** on two physical BLE-Mesh Client nodes (`0x2003`, `0x2002`), totaling **6,195 transmitted packets** and **5,666 decoded sensor records**:

### 6.1. Multi-Session BLE-Mesh Performance (`data/sample_logs/mesh_eval_report.csv`)
| Session | Node | Duration | TX | RX OK | PLR (%) | Avg Delay (RTT/2) | Avg Power | Energy / Pkt | Payload Saving |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| P1 | `0x2003` | 10:18–10:22 | 405 | 390 | 3.20% | 85 ms | 25.2 mW | 770 µJ | 57.16% |
| P2 | `0x2003` | 10:22–10:27 | 280 | 272 | 2.85% | 83 ms | 25.3 mW | 784 µJ | 56.38% |
| P3 | `0x2003` | 10:27–10:45 | 2,075 | 1,955 | 5.64% | 84 ms | 25.7 mW | 762 µJ | 56.76% |
| P4 | `0x2003` | 10:52–11:22 | 3,175 | 3,064 | 3.36% | 82 ms | 25.6 mW | 827 µJ | 56.80% |
| P5 | `0x2002` | 11:33–11:35 | 260 | 246 | 1.98% | 86 ms | 25.2 mW | 872 µJ | 56.41% |
| **Total / Avg** | — | — | **6,195** | **5,927** | **3.41%** | **84.0 ms** | **25.4 mW** | **803 µJ** | **56.70%** |

### 6.2. Compression & AES-128-CCM Overhead (`data/sample_logs/mesh_sensor_data.csv`)
| Mode `(comp, sec)` | Samples | Avg Wire Size | Baseline | Reduction | Avg Segments | Server DWT Decrypt |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| `NONE + AES-CCM (0, 1)` | Baseline | 19.00 B | 19.0 B | 0.0% | 3.00 | ~565 µs |
| `BITPACK + AES-CCM (1, 1)` | 26 | 10.00 B | 19.0 B | 47.4% | 2.00 | 561.3 µs |
| `DELTA + AES-CCM (2, 1)` | 5,609 | **8.21 B** | 19.0 B | **56.8%** | **1.11** | **566.8 µs** |
| `DELTA + Plaintext (2, 0)` | 31 | 4.39 B | 15.0 B | 70.7% | 1.00 | 26.6 µs |

### 6.3. Active Security Testing (`data/sample_logs/mesh_security_events.log`)
Using remote test commands (`TEST:TAMPER` single-bit flip, `TEST:BADKEY` wrong 128-bit key, `TEST:REPLAY` old sequence number), the Server Gateway detected and rejected **13 / 13 injected attacks** (**9 `AUTH_FAIL`** + **4 `REPLAY_BLOCKED`** across nodes `0x2003` and `0x2002`), with zero tampered records written to CSV or Supabase.

---

## 7. Known Limitations & Future Work

- **Energy estimation model:** Reported power (`~25.4 mW`) and energy-per-packet (`762–872 µJ`) values are computed via a datasheet-calibrated mathematical model (`mesh_energy.c`) rather than direct current waveform capture with Simplicity Studio Energy Profiler.
- **Continuous RX duty cycle:** BLE-Mesh Client nodes currently keep the radio receiver listening continuously (~7.6 mA baseline at 3.3 V). Enabling **Low Power Node (LPN)** + **Friend Node** polling is planned as the next step for battery-powered deployments.

---

## 8. Documentation & Demo

- **Technical Specification:** [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)
- **Full Project Report (PDF, 31 pages):** [docs/report/23DTV_CLC2_Nhom9_Report.pdf](docs/report/23DTV_CLC2_Nhom9_Report.pdf)
- **Modular LaTeX Report Source:** [docs/report/latex/](docs/report/latex/)
- **Demo Videos (Google Drive):** [View Demo Folder](https://drive.google.com/drive/folders/1x5QELhA6REaNc2awsvdepmhuVq_pAbhI?usp=drive_link)

---

## 9. Contributors

**Group 09 — Class `23DTV_CLC2` (HCMUS — Faculty of Electronics and Telecommunications)**

| # | Student ID | Name | Primary Responsibilities |
| :-: | :---: | :--- | :--- |
| 1 | `23207099` | Nguyễn Hoàng Minh Quốc | BLE-Mesh Server Gateway, UART protocol & Host PC / Cloud apps, Memory LCD |
| 2 | `23207107` | Nguyễn Kim Thành | BLE-Mesh Client (DSP / Codec / Crypto / Energy), Android `BleEnvMonitor`, Memory LCD |
| 3 | `23207109` | Phạm Mai Diệu Thảo | I²C0 & AHT20 HAL/Driver, SPI USART2 & BMP280 HAL/Driver, Memory LCD |
| 4 | `23207132` | Lê Khánh Linh | BLE Legacy Advertising, BLE-Mesh Provisioner, Memory LCD |
