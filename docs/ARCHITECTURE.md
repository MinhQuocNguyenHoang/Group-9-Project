# Technical Architecture & Protocol Specification

This document provides the low-level firmware, wire protocol, DSP, compression, security, and energy model specifications implemented across `firmware/` and `software/`.

---

## 1. Part 1 — Dual-Sensor Environmental Node (`firmware/part1_dual_sensor_node`)

### 1.1. Layered Firmware Design
```text
┌────────────────────────────────────────────────────────────────┐
│ Application Layer (app.c): Non-blocking app_timer + NVM3 Sync  │
├───────────────┬──────────────────────┬─────────────────────────┤
│ Services      │ app_lcd.c (GLIB/DMD) │ custom_adv.c (BLE 0xFF) │
│               │ pc_uart_protocol.c   │ LED1 Thermal Alert      │
├───────────────┴──────────────────────┴─────────────────────────┤
│ Middleware    │ sensor_filter.c (RAW / MovAvg / EMA / Median)  │
├───────────────┴──────────────────────┬─────────────────────────┤
│ Sensor Drivers│ aht20.c (CRC-8 0x31) │ bmp280.c (32/64-bit)    │
├───────────────┴──────────────────────┼─────────────────────────┤
│ Bus HAL       │ i2c_bus.c (I2C0)     │ spi_bus.c (USART2)      │
└───────────────┴──────────────────────┴─────────────────────────┘
```

### 1.2. Bus Robustness Mechanisms
- **I²C0 Bus Recovery (`drivers/i2c_bus.c`):** Before initializing `I2C0` on `PB00`/`PB01`, EXTI interrupts for onboard `BTN0`/`BTN1` are disabled and cleared. `SCL` is temporarily driven as Push-Pull to emit **9 clock pulses (~100 kHz)**, releasing any slave holding `SDA` low after an unclean reset, before switching back to `gpioModeWiredAndPullUpFilter`.
- **Non-Blocking AHT20 Acquisition (`sensors/aht20.c`):** Split into `aht20_trigger()` (`0xAC 0x33 0x00`) followed by a one-shot **85 ms `app_timer`** callback calling `aht20_fetch()`. Eliminates busy-wait delays that would starve BLE events or UART polling. Validates all 7 response bytes using CRC-8 (polynomial `0x31`, init `0xFF`).
- **Safe Shared SPI Isolation (`drivers/spi_bus.c`):** Because the onboard Memory LCD (`LS013B7DH03`) shares `PC00` (`MOSI`) and `PC02` (`SCLK`) with BMP280 on `USART2`, every BMP280 transaction:
  1. Deasserts LCD `SCS` (`PC03 = 0`) while keeping `DISP_EN` (`PD04 = 1`).
  2. Saves `USART2->CTRL` (Mode 0, ~1 MHz) and switches `USART2` to **SPI Mode 3 @ 500 kHz** with `RXROUTE` enabled on `PC01`.
  3. Asserts BMP280 `CSB` (`PD02 = 0`), performs transfer, releases `CSB` (`PD02 = 1`), and restores `USART2->CTRL`.

### 1.3. BLE Legacy Advertising Frame (`services/custom_adv.c`)
Broadcast on primary advertising channels 37, 38, and 39 (configurable interval `20–10,240 ms`, default `100 ms`):

| Offset | Length | Field | Description |
| :---: | :---: | :--- | :--- |
| 0 | 3 B | Flags AD (`0x02 0x01 0x06`) | LE General Discoverable, BR/EDR Not Supported |
| 3 | 13 B | Complete Local Name (`0x09`) | Default `Nhom9_Node3` (reconfigurable via UART) |
| 16 | 12 B | Manufacturer Data (`0xFF`) | `[Len=0x0B][Type=0xFF][CID=0xFF, 0x02][8B Payload]` |

**8-Byte Sensor Payload (Little-Endian):**
- Bytes `0..1`: `int16_t` AHT20 Temperature (`°C × 100`)
- Bytes `2..3`: `uint16_t` AHT20 Relative Humidity (`%RH × 100`)
- Bytes `4..5`: `uint16_t` BMP280 Pressure (`hPa × 10`)
- Bytes `6..7`: `int16_t` BMP280 Temperature (`°C × 100`)

### 1.4. Bidirectional UART VCOM Protocol (`services/pc_uart_protocol.c`)
- Serial settings: `115200 bps, 8N1`, non-blocking ring polling in `app_process_action()`.
- Framing: `$<BODY>*<XX>\r\n`, where `<XX>` is the bitwise XOR of every byte between `$` and `*`.
- Telemetry uplink:
  ```text
  $DATA,<id>,<aht_t>,<aht_h>,<bmp_p>,<bmp_t>,<bmp_alt>,<period>,<ble_int>,<filter>,<mask>,<alert>,<aht_ok>,<bmp_ok>,<ble_hex16>*<XX>\r\n
  ```
- Downlink commands: `SET_PERIOD`, `SET_BLE`, `SET_FILTER`, `SET_MASK`, `SET_NAME`, `SET_THRESH`, `SET_STREAM`, `GET_CFG`, `GET_NOW`, `RESET_CFG`. All numeric bounds are checked in `config_is_valid()` before committing to Flash **NVM3** (key `0x0001`, `magic = "DA26"`, `version = 2`, XOR checksum).

---

## 2. Part 2 (Question 3) — Secure BLE-Mesh Network (`firmware/part2_ble_mesh_network`)

### 2.1. Vendor Model & Group Routing (`my_model_def.h`)
| Parameter | Value | Description |
| :--- | :---: | :--- |
| `VENDOR_ID` | `0x1221` | Custom Silicon Labs vendor identifier |
| `MY_VENDOR_SERVER_ID` | `0x1111` | Gateway (`SUB 0xC002`, `PUB 0xC001`) |
| `MY_VENDOR_CLIENT_ID` | `0x2222` | Sensor node (`PUB 0xC002`, `SUB 0xC001`) |
| `MY_VENDOR_RELAY_ID` | `0x3333` | Multi-hop Relay (`SUB/PUB 0xC002`, `TTL = 5`) |
| `OPCODE_AHT20_DATA` | `0x05` | Client → Server: Compressed + AES-128-CCM sensor frame |
| `OPCODE_EVAL_ACK` | `0x06` | Server → Client: 3-byte ACK (`seq_lo, seq_hi, flags`) for RTT/2 & keyframe sync |
| `OPCODE_EVAL_REPORT` | `0x07` | Client → Server: 20-byte packed periodic telemetry (`mesh_eval_report_t`) |
| `OPCODE_REMOTE_CFG` | `0x08` | Server → Client: 5-byte command (`cmd_id` + `int32_t` LE) |

### 2.2. Edge DSP & Adaptive Compression (`mesh_dsp.c`, `mesh_codec.c`)
- **DSP Stage:** Supports `RAW (0)`, `Moving Average N=5 (1)`, `EMA α=0.30 (2)`, and `Median N=3 (3)` with spike suppression. Smoothing reduces inter-sample variance so consecutive readings stay within the signed 6-bit delta bounds.
- **Unsegmented PDU Target:** A BLE-Mesh Vendor Access PDU fits without SAR segmentation when the application payload is **≤ 8 bytes** (15 B Access Payload − 3 B Vendor Opcode − 4 B TransMIC).
  - `NONE (0)`: 12 B raw IEEE-754 floats → 15 B plain / **19 B secured** (3 SAR segments).
  - `BITPACK (1)`: 12-bit quantized `T` (`-40..+85 °C`, 0.03 °C step) + `H` (`0..100 %RH`, 0.025% step) packed into 3 B → 6 B plain / **10 B secured** (2 SAR segments).
  - `DELTA (2)`: 2 B signed 6-bit delta relative to the last keyframe (`±3.1 °C` / `±3.1 %RH` step 0.1) → 4 B plain / **8 B secured (1 unsegmented PDU)**. Automatic keyframe refresh occurs every 20 packets, on delta overflow, or whenever the Server responds with `EVAL_ACK_NEED_KEYFRAME (0x01)`.

### 2.3. End-to-End Security & Anti-Replay (`mesh_crypto.c`)
- **Cipher:** Software/portable **AES-128-CCM** per **RFC 3610** & **NIST SP 800-38C**.
- **13-Byte Nonce:** Constructed deterministically from `[src_addr (2B) | seq_num (2B) | hdr (1B) | fixed salt (8B)]` so identical sensor readings never reuse a keystream.
- **Authentication Tag (MIC):** 32-bit (4-byte) CBC-MAC tag authenticated over header + ciphertext; any single-bit modification (`TEST:TAMPER`) or wrong key (`TEST:BADKEY`) fails tag verification (`AUTH_FAIL`).
- **Per-Source Sliding Window Anti-Replay:** The Server maintains an independent `(max_seq, uint32_t bitmap)` tuple per Client `src_addr` (up to 4 concurrent nodes), accepting out-of-order deliveries within a 32-packet window while dropping duplicates or stale sequence numbers (`REPLAY_BLOCKED`). The window state is committed **only after** MIC verification succeeds.

### 2.4. Energy & Latency Profiling (`mesh_energy.c`, `btmesh_server/app.c`)
- **Hardware Cycle Timing:** Both Client encryption and Server decryption use the ARM Cortex-M33 Data Watchpoint and Trace register (`DWT->CYCCNT`) for microsecond-accurate overhead measurement (~496–527 µs encrypt, ~556–567 µs decrypt).
- **One-Way Delay Estimate:** Computed as `RTT / 2` from the Client's timestamp difference between `OPCODE_AHT20_DATA` transmission and matching `OPCODE_EVAL_ACK` reception.
- **Energy Model:** Combines EFR32MG21 datasheet currents (`TX @ +10 dBm`, continuous `RX` listening baseline `~7.6 mA`, active MCU, and AHT20 measurement pulse) scaled by actual over-the-air segment count and active airtime.

---

## 3. Host PC Gateway & Cloud Database (`software/pc_gateway`)

- **Dual-Tier Persistence:** Incoming `$MESH_DATA` and `$MESH_EVAL` frames over UART VCOM (`115200 8N1`) are verified via XOR checksum, appended immediately to local CSV files, and asynchronously uploaded via HTTPS POST (`Bearer` + `apikey` headers) to Supabase PostgreSQL tables defined in `supabase_cau3_schema.sql`:
  - `mesh_sensor_readings`: Per-sample telemetry (`node_addr`, `seq_num`, `temp_c`, `hum_pct`, `comp_mode`, `sec_mode`, `wire_bytes`, `segments`, `dec_us`, `rssi`).
  - `mesh_eval_logs`: Periodic evaluation reports (`tx_total`, `ack_rx`, `plr_pct`, `delay_avg_ms`, `avg_power_mw`, `energy_per_pkt_uj`, `enc_us`, `auth_fail`, `replay_drop`).
