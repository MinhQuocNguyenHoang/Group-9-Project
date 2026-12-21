/***************************************************************************//**
 * @file my_model_def.h
 * @brief Shared BLE Mesh Vendor Model & Câu 3 Protocol Definitions
 *        (Used by both btmesh_client and btmesh_server).
 *
 * Hệ thống BLE Mesh Câu 3:
 *   - Client đọc trực tiếp cảm biến AHT20 (I2C0: PB00-SCL, PB01-SDA)
 *   - Xử lý dữ liệu số (RAW / MovAvg / EMA / Median + chống nhiễu đột biến)
 *   - Nén dữ liệu thích nghi (NONE 12B / BITPACK 3B / DELTA 2B -> 8B unsegmented)
 *   - Bảo mật đa lớp (BLE Mesh NetKey+AppKey + E2E AES-128-CCM 32-bit MIC + Anti-Replay)
 *   - Đánh giá hệ thống: Năng lượng (mW, uJ/pkt), Mất gói (PLR %), Delay (RTT/2 ms), Bảo mật
 ******************************************************************************/

#ifndef MY_MODEL_DEF_H_
#define MY_MODEL_DEF_H_

#include <stdint.h>
#include <stdbool.h>

/* ============================================================================
 * BLE Mesh Vendor Model IDs & Group Addresses
 * ============================================================================ */
#define PRIMARY_ELEMENT                 0
#define VENDOR_ID                       0x1221

#define MY_VENDOR_SERVER_ID             0x1111
#define MY_VENDOR_CLIENT_ID             0x2222
#define MY_VENDOR_RELAY_ID              0x3333

#define CUSTOM_STATUS_GRP_ADDR          0xC001  // Server PUB -> Client SUB
#define CUSTOM_CTRL_GRP_ADDR            0xC002  // Client PUB -> Server SUB

/* ============================================================================
 * Vendor Model Opcodes (6-bit vendor opcodes: 0x01 .. 0x3F)
 * ============================================================================ */
#define OPCODE_SENSOR_LEGACY            0x01
#define OPCODE_STUDENT_ID               0x02
#define OPCODE_UPTIME_STATUS            0x03
#define OPCODE_LED_STATUS               0x04

// Câu 3 opcodes
#define OPCODE_AHT20_DATA               0x05    // Client -> Server: Compressed + Encrypted AHT20 frame
#define OPCODE_EVAL_ACK                 0x06    // Server -> Client: Lightweight ACK for RTT/Delay
#define OPCODE_EVAL_REPORT              0x07    // Client -> Server: Energy & Latency evaluation report
#define OPCODE_REMOTE_CFG               0x08    // Server -> Client: Remote config & security test cmd

// Legacy aliases (keep compatibility with starter code)
#define sensor_status                   OPCODE_SENSOR_LEGACY
#define student_id                      OPCODE_STUDENT_ID
#define uptime_status                   OPCODE_UPTIME_STATUS
#define led_status                      OPCODE_LED_STATUS

#define DATA_LENGTH                     8
#define NUMBER_OF_OPCODES               8

/* ============================================================================
 * Processing, Compression & Security Modes
 * ============================================================================ */
typedef enum {
  MESH_FILTER_RAW        = 0,
  MESH_FILTER_MOVING_AVG = 1,
  MESH_FILTER_EMA        = 2,
  MESH_FILTER_MEDIAN     = 3
} mesh_filter_mode_t;

typedef enum {
  MESH_COMP_NONE         = 0,   // 12B raw payload (15B plain / 19B secured -> 2-3 segments)
  MESH_COMP_BITPACK      = 1,   // 3B quantized 12-bit T & H (6B plain / 10B secured)
  MESH_COMP_DELTA        = 2    // 2B signed 6-bit delta (4B plain / 8B secured -> 1 segment!)
} mesh_comp_mode_t;

typedef enum {
  MESH_SEC_NONE          = 0,   // Mesh Layer-1 only (E2E plaintext for A/B benchmark)
  MESH_SEC_AES_CCM       = 1    // Mesh Layer-1 + Layer-2 E2E AES-128-CCM + Anti-Replay
} mesh_sec_mode_t;

/* ============================================================================
 * ACK Status Flags (OPCODE_EVAL_ACK payload: 3 bytes)
 *   [0] seq_lo, [1] seq_hi, [2] ack_flags
 * ============================================================================ */
#define EVAL_ACK_OK                     0x00U
#define EVAL_ACK_NEED_KEYFRAME          0x01U
#define EVAL_ACK_AUTH_FAIL              0x02U
#define EVAL_ACK_REPLAY_DROP            0x03U

/* ============================================================================
 * Remote Config Command IDs (OPCODE_REMOTE_CFG payload: 5 bytes)
 *   [0] cmd_id, [1..4] int32_t value (Little-Endian)
 * ============================================================================ */
typedef enum {
  CFG_CMD_SET_PERIOD     = 1,   // value: period_ms (500..60000)
  CFG_CMD_SET_FILTER     = 2,   // value: 0..3 (RAW/MovAvg/EMA/Median)
  CFG_CMD_SET_COMPRESS   = 3,   // value: 0..2 (NONE/BITPACK/DELTA)
  CFG_CMD_SET_SECURITY   = 4,   // value: 0..1 (OFF/AES-128-CCM)
  CFG_CMD_SET_THRESH     = 5,   // value: temp_thresh_x100 (e.g. 3500 = 35.00 C)
  CFG_CMD_GET_NOW        = 6,   // value: unused (trigger immediate sample)
  CFG_CMD_GET_EVAL       = 7,   // value: unused (send immediate eval report)
  CFG_CMD_RESET_STATS    = 8,   // value: unused (reset counters)
  CFG_CMD_TEST_TAMPER    = 9,   // value: unused (flip 1 bit in next encrypted pkt)
  CFG_CMD_TEST_REPLAY    = 10,  // value: unused (re-send previous pkt with old seq)
  CFG_CMD_TEST_BADKEY    = 11   // value: unused (encrypt next pkt with wrong key)
} mesh_cfg_cmd_id_t;

/* ============================================================================
 * Client Evaluation Report Payload (OPCODE_EVAL_REPORT: 20 bytes)
 * ============================================================================ */
typedef struct __attribute__((packed)) {
  uint16_t tx_total;            // Total sensor packets published
  uint16_t ack_received;        // Total ACKs received from server
  uint16_t delay_last_ms;       // Latest one-way delay estimate (RTT / 2) in ms
  uint16_t delay_avg_ms;        // Average one-way delay (ms)
  uint16_t delay_max_ms;        // Maximum one-way delay (ms)
  uint16_t avg_power_mw_x10;    // Average power consumption * 10 (e.g. 325 = 32.5 mW)
  uint16_t energy_per_pkt_uj;   // Energy per transmitted sensor packet (uJ)
  uint16_t total_energy_mj;     // Accumulated total energy (mJ)
  uint16_t crypto_time_us;      // Last AES-128-CCM encryption time (us)
  uint8_t  avg_pkt_bytes_x10;   // Average over-the-air payload bytes * 10
  uint8_t  cfg_packed;          // [7:6]comp | [5]sec | [4:3]filter | [2:0]reserved
} mesh_eval_report_t;

/* ============================================================================
 * Vendor Model Struct
 * ============================================================================ */
typedef struct {
  uint16_t elem_index;
  uint16_t vendor_id;
  uint16_t model_id;
  uint8_t  publish;             // 1 = publish enabled
  uint8_t  opcodes_len;
  uint8_t  opcodes_data[NUMBER_OF_OPCODES];
} my_model_t;

#endif /* MY_MODEL_DEF_H_ */
