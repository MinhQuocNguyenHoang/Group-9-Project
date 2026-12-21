/***************************************************************************//**
 * @file mesh_codec.c
 * @brief Implementation of Adaptive Compression (NONE / BITPACK / DELTA) +
 *        AES-128-CCM Security Envelope for BLE Mesh Câu 3.
 ******************************************************************************/
#include <string.h>
#include <math.h>
#include "mesh_codec.h"

static uint16_t quantize_temp(float temp_c)
{
  float scaled = (temp_c + 40.0f) * 20.0f; // 0.05 C resolution
  if (scaled < 0.0f)    return 0U;
  if (scaled > 4095.0f) return 4095U;
  return (uint16_t)(scaled + 0.5f);
}

static float dequantize_temp(uint16_t q)
{
  return ((float)q / 20.0f) - 40.0f;
}

static uint16_t quantize_hum(float hum_pct)
{
  float scaled = hum_pct * 20.0f; // 0.05 %RH resolution
  if (scaled < 0.0f)    return 0U;
  if (scaled > 2000.0f) return 2000U;
  return (uint16_t)(scaled + 0.5f);
}

static float dequantize_hum(uint16_t q)
{
  if (q > 2000U) q = 2000U;
  return (float)q / 20.0f;
}

static int8_t sign_extend_6bit(uint8_t v)
{
  v &= 0x3FU;
  if (v & 0x20U) {
    return (int8_t)(v | 0xC0U);
  }
  return (int8_t)v;
}

static uint8_t pack_header(const mesh_sensor_frame_t *f, bool is_delta)
{
  uint8_t h = 0U;
  h |= (uint8_t)((f->comp_mode & 0x03U) << 6);
  h |= (uint8_t)((f->sec_mode  & 0x01U) << 5);
  h |= (uint8_t)((is_delta ? 1U : 0U)   << 4);
  h |= (uint8_t)((f->valid ? 1U : 0U)   << 3);
  h |= (uint8_t)((f->alert ? 1U : 0U)   << 2);
  h |= (uint8_t)(f->filter_mode & 0x03U);
  return h;
}

void mesh_delta_state_reset(mesh_delta_state_t *st)
{
  if (st == NULL) return;
  memset(st, 0, sizeof(*st));
  st->force_keyframe = true;
}

uint8_t mesh_codec_calc_segments(uint8_t vendor_payload_len)
{
  // Unsegmented BLE Mesh Access PDU = 11 bytes (3B vendor opcode + 8B vendor payload)
  if (vendor_payload_len <= 8U) {
    return 1U;
  }
  // Segmented Upper Transport PDU = (3B opcode + vendor_payload_len + 4B TransMIC) / 12B per segment
  uint16_t upper_len = (uint16_t)vendor_payload_len + 3U + 4U;
  return (uint8_t)((upper_len + 11U) / 12U);
}

bool mesh_codec_encode_sensor(mesh_delta_state_t  *delta_st,
                              uint16_t             src_addr,
                              mesh_sensor_frame_t *frame,
                              bool                 tamper_flip,
                              bool                 use_bad_key,
                              uint8_t             *out_buf,
                              uint8_t             *out_len)
{
  if ((delta_st == NULL) || (frame == NULL) || (out_buf == NULL) || (out_len == NULL)) {
    return false;
  }

  uint8_t pt_buf[MESH_RAW_PAYLOAD_LEN];
  uint8_t pt_len = 0U;
  uint8_t aad_len = 0U;
  bool    is_delta = false;

  uint16_t t_q = quantize_temp(frame->temperature);
  uint16_t h_q = quantize_hum(frame->humidity);

  // Decide whether we can encode as a 2-byte Delta frame
  if ((frame->comp_mode == MESH_COMP_DELTA)
      && delta_st->ref_valid
      && (!delta_st->force_keyframe)
      && (delta_st->delta_streak < (MESH_DELTA_KEYFRAME_INTERVAL - 1U))) {
    int32_t dt = (int32_t)t_q - (int32_t)delta_st->ref_temp_q;
    int32_t dh = (int32_t)h_q - (int32_t)delta_st->ref_hum_q;
    if ((dt >= -32) && (dt <= 31) && (dh >= -32) && (dh <= 31)) {
      is_delta = true;
      uint8_t dt6 = (uint8_t)(dt & 0x3F);
      uint8_t dh6 = (uint8_t)(dh & 0x3F);
      pt_buf[0] = (uint8_t)(dt6 | ((dh6 & 0x03U) << 6));
      pt_buf[1] = (uint8_t)(((dh6 >> 2) & 0x0FU) | ((delta_st->ref_kf_id & 0x0FU) << 4));
      pt_len = 2U;

      // Update reference incrementally? Keep fixed to keyframe so packet loss of 1 delta never corrupts next delta!
      // (Keyframe-referenced delta is resilient to BLE Mesh packet loss!)
      delta_st->delta_streak++;
    }
  }

  if (!is_delta) {
    if (frame->comp_mode == MESH_COMP_NONE) {
      // Uncompressed 12-byte baseline: float temp (4B) + float hum (4B) + uint32 uptime_ms (4B)
      memcpy(&pt_buf[0], &frame->temperature, 4);
      memcpy(&pt_buf[4], &frame->humidity, 4);
      pt_buf[8]  = (uint8_t)(frame->uptime_ms & 0xFFUL);
      pt_buf[9]  = (uint8_t)((frame->uptime_ms >> 8) & 0xFFUL);
      pt_buf[10] = (uint8_t)((frame->uptime_ms >> 16) & 0xFFUL);
      pt_buf[11] = (uint8_t)((frame->uptime_ms >> 24) & 0xFFUL);
      pt_len = 12U;
    } else {
      // BITPACK or DELTA Keyframe: 3-byte 12-bit Temp + 12-bit Hum
      pt_buf[0] = (uint8_t)(t_q & 0xFFU);
      pt_buf[1] = (uint8_t)(((t_q >> 8) & 0x0FU) | ((h_q & 0x0FU) << 4));
      pt_buf[2] = (uint8_t)((h_q >> 4) & 0xFFU);
      pt_len = 3U;

      // Refresh keyframe reference state (only if not intentionally corrupted)
      if (!tamper_flip && !use_bad_key) {
        delta_st->ref_valid      = true;
        delta_st->ref_temp_q     = t_q;
        delta_st->ref_hum_q      = h_q;
        delta_st->ref_kf_id      = (uint8_t)(frame->seq_num & 0x0FU);
        delta_st->delta_streak   = 0U;
        delta_st->force_keyframe = false;
      }
    }
  }

  // Build AAD header: [hdr] + [seq_lo] (for delta) OR [hdr] + [seq_lo, seq_hi] (for full/keyframe)
  uint8_t hdr = pack_header(frame, is_delta);
  out_buf[0] = hdr;
  if (is_delta) {
    out_buf[1] = (uint8_t)(frame->seq_num & 0xFFU);
    aad_len = 2U;
  } else {
    out_buf[1] = (uint8_t)(frame->seq_num & 0xFFU);
    out_buf[2] = (uint8_t)((frame->seq_num >> 8) & 0xFFU);
    aad_len = 3U;
  }

  // Apply E2E Security Layer (AES-128-CCM) or Plaintext
  if (frame->sec_mode == MESH_SEC_AES_CCM) {
    uint8_t nonce[MESH_CRYPTO_NONCE_LEN];
    uint8_t mic[MESH_CRYPTO_MIC_LEN];
    mesh_crypto_build_nonce(src_addr, frame->seq_num, hdr, nonce);

    if (!mesh_crypto_ccm_encrypt(use_bad_key,
                                 nonce,
                                 out_buf, aad_len,
                                 pt_buf, pt_len,
                                 &out_buf[aad_len],
                                 mic)) {
      return false;
    }

    memcpy(&out_buf[aad_len + pt_len], mic, MESH_CRYPTO_MIC_LEN);

    // Optional Tamper Attack Simulation: flip 1 bit in ciphertext after MIC calculation
    if (tamper_flip && (pt_len > 0U)) {
      out_buf[aad_len] ^= 0x01U;
    }

    *out_len = (uint8_t)(aad_len + pt_len + MESH_CRYPTO_MIC_LEN);
    frame->raw_len = (uint8_t)(3U + MESH_RAW_PAYLOAD_LEN + MESH_CRYPTO_MIC_LEN); // 19 B baseline
  } else {
    memcpy(&out_buf[aad_len], pt_buf, pt_len);
    if (tamper_flip && (pt_len > 0U)) {
      out_buf[aad_len] ^= 0x01U;
    }
    *out_len = (uint8_t)(aad_len + pt_len);
    frame->raw_len = (uint8_t)(3U + MESH_RAW_PAYLOAD_LEN); // 15 B baseline
  }

  frame->is_delta      = is_delta;
  frame->wire_len      = *out_len;
  frame->mesh_segments = mesh_codec_calc_segments(*out_len);
  return true;
}

mesh_decode_status_t mesh_codec_decode_sensor(mesh_delta_state_t  *delta_st,
                                              mesh_replay_ctx_t   *replay_ctx,
                                              uint16_t             src_addr,
                                              const uint8_t       *in_buf,
                                              uint8_t              in_len,
                                              mesh_sensor_frame_t *frame_out)
{
  if ((delta_st == NULL) || (replay_ctx == NULL) || (in_buf == NULL) || (frame_out == NULL)) {
    return MESH_DECODE_ERR_FORMAT;
  }
  if (in_len < 4U) {
    return MESH_DECODE_ERR_FORMAT;
  }

  memset(frame_out, 0, sizeof(*frame_out));

  uint8_t hdr = in_buf[0];
  frame_out->comp_mode   = (uint8_t)((hdr >> 6) & 0x03U);
  frame_out->sec_mode    = (uint8_t)((hdr >> 5) & 0x01U);
  frame_out->is_delta    = ((hdr & 0x10U) != 0U);
  frame_out->valid       = ((hdr & 0x08U) != 0U);
  frame_out->alert       = ((hdr & 0x04U) != 0U);
  frame_out->filter_mode = (uint8_t)(hdr & 0x03U);

  uint8_t aad_len = frame_out->is_delta ? 2U : 3U;
  uint8_t expected_pt_len = 0U;
  if (frame_out->is_delta) {
    expected_pt_len = 2U;
  } else if (frame_out->comp_mode == MESH_COMP_NONE) {
    expected_pt_len = 12U;
  } else {
    expected_pt_len = 3U;
  }

  uint8_t mic_len = (frame_out->sec_mode == MESH_SEC_AES_CCM) ? MESH_CRYPTO_MIC_LEN : 0U;
  if (in_len != (uint8_t)(aad_len + expected_pt_len + mic_len)) {
    return MESH_DECODE_ERR_FORMAT;
  }

  // Extract or expand 16-bit sequence number
  uint16_t seq_num = 0U;
  if (frame_out->is_delta) {
    seq_num = mesh_replay_expand_seq8(replay_ctx, in_buf[1]);
  } else {
    seq_num = (uint16_t)in_buf[1] | ((uint16_t)in_buf[2] << 8);
  }
  frame_out->seq_num = seq_num;

  // Step 1: Anti-Replay Check (BEFORE accepting packet)
  if (!mesh_replay_check(replay_ctx, seq_num)) {
    return MESH_DECODE_ERR_REPLAY;
  }

  // Step 2: Decrypt & Verify AES-128-CCM MIC (if security enabled)
  uint8_t pt_buf[MESH_RAW_PAYLOAD_LEN];
  if (frame_out->sec_mode == MESH_SEC_AES_CCM) {
    uint8_t nonce[MESH_CRYPTO_NONCE_LEN];
    mesh_crypto_build_nonce(src_addr, seq_num, hdr, nonce);

    if (!mesh_crypto_ccm_decrypt(nonce,
                                 in_buf, aad_len,
                                 &in_buf[aad_len], expected_pt_len,
                                 &in_buf[aad_len + expected_pt_len],
                                 pt_buf)) {
      return MESH_DECODE_ERR_AUTH;
    }
    frame_out->raw_len = (uint8_t)(3U + MESH_RAW_PAYLOAD_LEN + MESH_CRYPTO_MIC_LEN); // 19 B
  } else {
    memcpy(pt_buf, &in_buf[aad_len], expected_pt_len);
    frame_out->raw_len = (uint8_t)(3U + MESH_RAW_PAYLOAD_LEN); // 15 B
  }

  // Step 3: Commit sequence number to Anti-Replay window ONLY after authentication succeeded!
  mesh_replay_commit(replay_ctx, seq_num);

  // Step 4: Decompress payload
  if (frame_out->is_delta) {
    uint8_t dt6   = (uint8_t)(pt_buf[0] & 0x3FU);
    uint8_t dh6   = (uint8_t)(((pt_buf[0] >> 6) & 0x03U) | ((pt_buf[1] & 0x0FU) << 2));
    uint8_t kf_id = (uint8_t)((pt_buf[1] >> 4) & 0x0FU);

    if ((!delta_st->ref_valid) || (kf_id != delta_st->ref_kf_id)) {
      return MESH_DECODE_NEED_KEYFRAME;
    }

    int32_t t_q = (int32_t)delta_st->ref_temp_q + (int32_t)sign_extend_6bit(dt6);
    int32_t h_q = (int32_t)delta_st->ref_hum_q  + (int32_t)sign_extend_6bit(dh6);
    if (t_q < 0)    t_q = 0;
    if (t_q > 4095) t_q = 4095;
    if (h_q < 0)    h_q = 0;
    if (h_q > 2000) h_q = 2000;

    frame_out->temperature = dequantize_temp((uint16_t)t_q);
    frame_out->humidity    = dequantize_hum((uint16_t)h_q);
    frame_out->uptime_ms   = 0U;
  } else if (frame_out->comp_mode == MESH_COMP_NONE) {
    memcpy(&frame_out->temperature, &pt_buf[0], 4);
    memcpy(&frame_out->humidity, &pt_buf[4], 4);
    frame_out->uptime_ms = (uint32_t)pt_buf[8]
                         | ((uint32_t)pt_buf[9] << 8)
                         | ((uint32_t)pt_buf[10] << 16)
                         | ((uint32_t)pt_buf[11] << 24);
  } else {
    // BITPACK or DELTA Keyframe
    uint16_t t_q = (uint16_t)pt_buf[0] | ((uint16_t)(pt_buf[1] & 0x0FU) << 8);
    uint16_t h_q = (uint16_t)((pt_buf[1] >> 4) & 0x0FU) | ((uint16_t)pt_buf[2] << 4);

    delta_st->ref_valid  = true;
    delta_st->ref_temp_q = t_q;
    delta_st->ref_hum_q  = h_q;
    delta_st->ref_kf_id  = (uint8_t)(seq_num & 0x0FU);

    frame_out->temperature = dequantize_temp(t_q);
    frame_out->humidity    = dequantize_hum(h_q);
    frame_out->uptime_ms   = 0U;
  }

  frame_out->wire_len      = in_len;
  frame_out->mesh_segments = mesh_codec_calc_segments(in_len);
  return MESH_DECODE_OK;
}
