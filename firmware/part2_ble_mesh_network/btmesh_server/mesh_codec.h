/***************************************************************************//**
 * @file mesh_codec.h
 * @brief Data Compression (NONE / BITPACK 12-bit / Adaptive DELTA 6-bit) +
 *        AES-128-CCM Security Envelope Codec for BLE Mesh Câu 3.
 *
 * Frame Sizes (Vendor Model Payload):
 *   - MESH_COMP_NONE    : 15 B plain / 19 B AES-CCM (2-3 BLE Mesh SAR segments)
 *   - MESH_COMP_BITPACK :  6 B plain / 10 B AES-CCM (1-2 segments)
 *   - MESH_COMP_DELTA   :  4 B plain /  8 B AES-CCM (1 UNSEGMENTED BLE Mesh pkt!)
 ******************************************************************************/
#ifndef MESH_CODEC_H_
#define MESH_CODEC_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "my_model_def.h"
#include "mesh_crypto.h"

#define MESH_FRAME_MAX_LEN              24U
#define MESH_RAW_PAYLOAD_LEN            12U  // float T (4) + float H (4) + u32 uptime (4)
#define MESH_DELTA_KEYFRAME_INTERVAL    10U  // Force Bit-Pack Keyframe every N packets

typedef struct {
  float    temperature;
  float    humidity;
  uint32_t uptime_ms;
  uint16_t seq_num;
  uint8_t  comp_mode;       // mesh_comp_mode_t
  uint8_t  sec_mode;        // mesh_sec_mode_t
  uint8_t  filter_mode;     // mesh_filter_mode_t
  bool     valid;
  bool     alert;
  bool     is_delta;        // Output on decode/encode: true if encoded as 8B delta
  uint8_t  wire_len;        // Total over-the-air vendor payload length
  uint8_t  raw_len;         // Baseline uncompressed payload length (15B or 19B)
  uint8_t  mesh_segments;   // Number of BLE Mesh SAR segments (1 = unsegmented)
} mesh_sensor_frame_t;

typedef struct {
  bool     ref_valid;
  uint16_t ref_temp_q;      // Quantized temperature (0.05 C steps, offset +40 C)
  uint16_t ref_hum_q;       // Quantized humidity (0.05 %RH steps)
  uint8_t  ref_kf_id;       // Lower 4 bits of keyframe seq_num
  uint8_t  delta_streak;    // Consecutive delta frames since last keyframe
  bool     force_keyframe;  // Set true on ACK_NEED_KEYFRAME or config change
} mesh_delta_state_t;

typedef enum {
  MESH_DECODE_OK            = 0,
  MESH_DECODE_ERR_FORMAT    = 1,
  MESH_DECODE_ERR_REPLAY    = 2,
  MESH_DECODE_ERR_AUTH      = 3,
  MESH_DECODE_NEED_KEYFRAME = 4
} mesh_decode_status_t;

void mesh_delta_state_reset(mesh_delta_state_t *st);

/**************************************************************************//**
 * @brief Calculate how many BLE Mesh SAR segments a vendor payload requires.
 *        Vendor opcode = 3B, TransMIC = 4B -> max unsegmented payload = 8B.
 *****************************************************************************/
uint8_t mesh_codec_calc_segments(uint8_t vendor_payload_len);

/**************************************************************************//**
 * @brief Encode & optionally encrypt a sensor reading into a BLE Mesh payload.
 *
 * @param[in,out] delta_st       Encoder delta state (updated on keyframe/delta).
 * @param[in]     src_addr       Client unicast address (used in AES-CCM nonce).
 * @param[in,out] frame          Input sensor values & modes; outputs is_delta, wire_len, segments.
 * @param[in]     tamper_flip    If true, flips 1 bit in ciphertext (for tamper attack demo).
 * @param[in]     use_bad_key    If true, encrypts with wrong key (for bad-key demo).
 * @param[out]    out_buf        Output byte buffer (at least MESH_FRAME_MAX_LEN bytes).
 * @param[out]    out_len        Encoded byte length.
 * @return true on success.
 *****************************************************************************/
bool mesh_codec_encode_sensor(mesh_delta_state_t  *delta_st,
                              uint16_t             src_addr,
                              mesh_sensor_frame_t *frame,
                              bool                 tamper_flip,
                              bool                 use_bad_key,
                              uint8_t             *out_buf,
                              uint8_t             *out_len);

/**************************************************************************//**
 * @brief Authenticate, decrypt, anti-replay check, and decompress a received frame.
 *
 * @param[in,out] delta_st   Server per-client delta reference state.
 * @param[in,out] replay_ctx Server per-client anti-replay window.
 * @param[in]     src_addr   Source unicast address from BLE Mesh event.
 * @param[in]     in_buf     Received vendor model payload bytes.
 * @param[in]     in_len     Received payload length.
 * @param[out]    frame_out  Decoded sensor values, metadata & compression info.
 * @return MESH_DECODE_OK or specific security/format error code.
 *****************************************************************************/
mesh_decode_status_t mesh_codec_decode_sensor(mesh_delta_state_t  *delta_st,
                                              mesh_replay_ctx_t   *replay_ctx,
                                              uint16_t             src_addr,
                                              const uint8_t       *in_buf,
                                              uint8_t              in_len,
                                              mesh_sensor_frame_t *frame_out);

#endif /* MESH_CODEC_H_ */
