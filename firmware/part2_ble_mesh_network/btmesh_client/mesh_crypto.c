/***************************************************************************//**
 * @file mesh_crypto.c
 * @brief RFC 3610 AES-128-CCM (M=4, L=2) + Sliding-Window Anti-Replay.
 *
 * - On EFR32MG21 with PSA Crypto present, attempts hardware SE AES-128-CCM
 *   via psa_aead_encrypt / psa_aead_decrypt.
 * - Includes a compact, zero-heap, bit-exact RFC 3610 AES-128-CCM engine as
 *   automatic fallback & host-testable reference implementation.
 ******************************************************************************/
#include <string.h>
#include "mesh_crypto.h"

#if defined(SL_COMPONENT_CATALOG_PRESENT)
#include "sl_component_catalog.h"
#endif

#if defined(SL_CATALOG_PSA_CRYPTO_PRESENT) && !defined(MESH_CRYPTO_FORCE_SW)
#include "psa/crypto.h"
#define MESH_HAVE_PSA_CRYPTO 1
#else
#define MESH_HAVE_PSA_CRYPTO 0
#endif

/* ============================================================================
 * 128-bit End-to-End Application Key (independent of BLE Mesh NetKey/AppKey)
 * ============================================================================ */
static const uint8_t k_e2e_aes128_key[MESH_CRYPTO_KEY_LEN] = {
  0x4E, 0x31, 0x30, 0x5F, 0x43, 0x41, 0x55, 0x33,
  0x23, 0x20, 0x70, 0x01, 0x23, 0x20, 0x71, 0x32
};

// Intentionally mismatched key used ONLY for CFG_CMD_TEST_BADKEY security evaluation
static const uint8_t k_bad_aes128_key[MESH_CRYPTO_KEY_LEN] = {
  0xDE, 0xAD, 0xBE, 0xEF, 0xBA, 0xAD, 0xF0, 0x0D,
  0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88
};

/* ============================================================================
 * Compact Standard AES-128 (FIPS-197) + RFC 3610 CCM (M=4, L=2) Engine
 * ============================================================================ */
static const uint8_t k_sbox[256] = {
  0x63,0x7c,0x77,0x7b,0xf2,0x6b,0x6f,0xc5,0x30,0x01,0x67,0x2b,0xfe,0xd7,0xab,0x76,
  0xca,0x82,0xc9,0x7d,0xfa,0x59,0x47,0xf0,0xad,0xd4,0xa2,0xaf,0x9c,0xa4,0x72,0xc0,
  0xb7,0xfd,0x93,0x26,0x36,0x3f,0xf7,0xcc,0x34,0xa5,0xe5,0xf1,0x71,0xd8,0x31,0x15,
  0x04,0xc7,0x23,0xc3,0x18,0x96,0x05,0x9a,0x07,0x12,0x80,0xe2,0xeb,0x27,0xb2,0x75,
  0x09,0x83,0x2c,0x1a,0x1b,0x6e,0x5a,0xa0,0x52,0x3b,0xd6,0xb3,0x29,0xe3,0x2f,0x84,
  0x53,0xd1,0x00,0xed,0x20,0xfc,0xb1,0x5b,0x6a,0xcb,0xbe,0x39,0x4a,0x4c,0x58,0xcf,
  0xd0,0xef,0xaa,0xfb,0x43,0x4d,0x33,0x85,0x45,0xf9,0x02,0x7f,0x50,0x3c,0x9f,0xa8,
  0x51,0xa3,0x40,0x8f,0x92,0x9d,0x38,0xf5,0xbc,0xb6,0xda,0x21,0x10,0xff,0xf3,0xd2,
  0xcd,0x0c,0x13,0xec,0x5f,0x97,0x44,0x17,0xc4,0xa7,0x7e,0x3d,0x64,0x5d,0x19,0x73,
  0x60,0x81,0x4f,0xdc,0x22,0x2a,0x90,0x88,0x46,0xee,0xb8,0x14,0xde,0x5e,0x0b,0xdb,
  0xe0,0x32,0x3a,0x0a,0x49,0x06,0x24,0x5c,0xc2,0xd3,0xac,0x62,0x91,0x95,0xe4,0x79,
  0xe7,0xc8,0x37,0x6d,0x8d,0xd5,0x4e,0xa9,0x6c,0x56,0xf4,0xea,0x65,0x7a,0xae,0x08,
  0xba,0x78,0x25,0x2e,0x1c,0xa6,0xb4,0xc6,0xe8,0xdd,0x74,0x1f,0x4b,0xbd,0x8b,0x8a,
  0x70,0x3e,0xb5,0x66,0x48,0x03,0xf6,0x0e,0x61,0x35,0x57,0xb9,0x86,0xc1,0x1d,0x9e,
  0xe1,0xf8,0x98,0x11,0x69,0xd9,0x8e,0x94,0x9b,0x1e,0x87,0xe9,0xce,0x55,0x28,0xdf,
  0x8c,0xa1,0x89,0x0d,0xbf,0xe6,0x42,0x68,0x41,0x99,0x2d,0x0f,0xb0,0x54,0xbb,0x16
};

static const uint8_t k_rcon[10] = {
  0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36
};

static uint8_t gf_xtime(uint8_t x)
{
  return (uint8_t)((x << 1) ^ (((x >> 7) & 1U) * 0x1BU));
}

static void aes128_key_expand(const uint8_t key[16], uint8_t rk[176])
{
  memcpy(rk, key, 16);
  for (uint8_t round = 0; round < 10U; round++) {
    uint8_t *prev = &rk[round * 16U];
    uint8_t *curr = &rk[(round + 1U) * 16U];
    uint8_t tmp[4] = {
      (uint8_t)(k_sbox[prev[13]] ^ k_rcon[round]),
      k_sbox[prev[14]],
      k_sbox[prev[15]],
      k_sbox[prev[12]]
    };
    for (uint8_t i = 0; i < 4U; i++) {
      curr[i] = (uint8_t)(prev[i] ^ tmp[i]);
    }
    for (uint8_t i = 4U; i < 16U; i++) {
      curr[i] = (uint8_t)(prev[i] ^ curr[i - 4U]);
    }
  }
}

static void aes128_encrypt_block(const uint8_t rk[176], uint8_t s[16])
{
  for (uint8_t i = 0; i < 16U; i++) {
    s[i] ^= rk[i];
  }

  for (uint8_t r = 1U; r <= 10U; r++) {
    // SubBytes
    for (uint8_t i = 0; i < 16U; i++) {
      s[i] = k_sbox[s[i]];
    }
    // ShiftRows
    uint8_t t;
    t = s[1];  s[1]  = s[5];  s[5]  = s[9];  s[9]  = s[13]; s[13] = t;
    t = s[2];  s[2]  = s[10]; s[10] = t;
    t = s[6];  s[6]  = s[14]; s[14] = t;
    t = s[15]; s[15] = s[11]; s[11] = s[7];  s[7]  = s[3];  s[3]  = t;

    // MixColumns (rounds 1..9)
    if (r < 10U) {
      for (uint8_t c = 0; c < 4U; c++) {
        uint8_t *col = &s[c * 4U];
        uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
        uint8_t x = (uint8_t)(a0 ^ a1 ^ a2 ^ a3);
        col[0] ^= (uint8_t)(x ^ gf_xtime((uint8_t)(a0 ^ a1)));
        col[1] ^= (uint8_t)(x ^ gf_xtime((uint8_t)(a1 ^ a2)));
        col[2] ^= (uint8_t)(x ^ gf_xtime((uint8_t)(a2 ^ a3)));
        col[3] ^= (uint8_t)(x ^ gf_xtime((uint8_t)(a3 ^ a0)));
      }
    }
    // AddRoundKey
    const uint8_t *k = &rk[r * 16U];
    for (uint8_t i = 0; i < 16U; i++) {
      s[i] ^= k[i];
    }
  }
}

static void ccm_compute_cbc_mac(const uint8_t rk[176],
                                const uint8_t nonce[MESH_CRYPTO_NONCE_LEN],
                                const uint8_t *aad,
                                size_t aad_len,
                                const uint8_t *plaintext,
                                size_t pt_len,
                                uint8_t mac_out[16])
{
  uint8_t b[16];
  // RFC 3610 B_0: Flags = (Adata<<6) | (((M-2)/2)<<3) | (L-1), M=4 -> 1, L=2 -> 1
  uint8_t flags = (uint8_t)(((aad_len > 0U) ? 0x40U : 0x00U)
                            | (((MESH_CRYPTO_MIC_LEN - 2U) / 2U) << 3)
                            | (2U - 1U));
  b[0] = flags;
  memcpy(&b[1], nonce, MESH_CRYPTO_NONCE_LEN);
  b[14] = (uint8_t)((pt_len >> 8) & 0xFFU);
  b[15] = (uint8_t)(pt_len & 0xFFU);

  aes128_encrypt_block(rk, b);

  // Process AAD (assuming aad_len < 0xFF00)
  if (aad_len > 0U) {
    b[0] ^= (uint8_t)((aad_len >> 8) & 0xFFU);
    b[1] ^= (uint8_t)(aad_len & 0xFFU);
    size_t idx = 2U;
    for (size_t i = 0; i < aad_len; i++) {
      b[idx++] ^= aad[i];
      if (idx == 16U) {
        aes128_encrypt_block(rk, b);
        idx = 0U;
      }
    }
    if (idx != 0U) {
      aes128_encrypt_block(rk, b);
    }
  }

  // Process Plaintext
  if (pt_len > 0U) {
    size_t idx = 0U;
    for (size_t i = 0; i < pt_len; i++) {
      b[idx++] ^= plaintext[i];
      if (idx == 16U) {
        aes128_encrypt_block(rk, b);
        idx = 0U;
      }
    }
    if (idx != 0U) {
      aes128_encrypt_block(rk, b);
    }
  }

  memcpy(mac_out, b, 16);
}

static void ccm_ctr_crypt(const uint8_t rk[176],
                          const uint8_t nonce[MESH_CRYPTO_NONCE_LEN],
                          const uint8_t *in,
                          uint8_t *out,
                          size_t len,
                          uint8_t s0_out[16])
{
  uint8_t ctr[16];
  // Flags for CTR block A_i: L-1 = 1
  ctr[0] = 0x01U;
  memcpy(&ctr[1], nonce, MESH_CRYPTO_NONCE_LEN);
  ctr[14] = 0x00U;
  ctr[15] = 0x00U;

  // Compute S_0 for MIC masking
  memcpy(s0_out, ctr, 16);
  aes128_encrypt_block(rk, s0_out);

  // Encrypt/decrypt payload starting from counter = 1
  uint16_t blk_cnt = 1U;
  size_t off = 0U;
  while (off < len) {
    uint8_t ks[16];
    ctr[14] = (uint8_t)((blk_cnt >> 8) & 0xFFU);
    ctr[15] = (uint8_t)(blk_cnt & 0xFFU);
    memcpy(ks, ctr, 16);
    aes128_encrypt_block(rk, ks);

    size_t chunk = (len - off > 16U) ? 16U : (len - off);
    for (size_t i = 0; i < chunk; i++) {
      out[off + i] = (uint8_t)(in[off + i] ^ ks[i]);
    }
    off += chunk;
    blk_cnt++;
  }
}

static bool sw_ccm_encrypt(const uint8_t key[16],
                           const uint8_t nonce[MESH_CRYPTO_NONCE_LEN],
                           const uint8_t *aad,
                           size_t aad_len,
                           const uint8_t *plaintext,
                           size_t pt_len,
                           uint8_t *ciphertext,
                           uint8_t mic_out[MESH_CRYPTO_MIC_LEN])
{
  uint8_t rk[176];
  uint8_t mac[16];
  uint8_t s0[16];

  aes128_key_expand(key, rk);
  ccm_compute_cbc_mac(rk, nonce, aad, aad_len, plaintext, pt_len, mac);
  ccm_ctr_crypt(rk, nonce, plaintext, ciphertext, pt_len, s0);

  for (size_t i = 0; i < MESH_CRYPTO_MIC_LEN; i++) {
    mic_out[i] = (uint8_t)(mac[i] ^ s0[i]);
  }
  return true;
}

static bool sw_ccm_decrypt(const uint8_t key[16],
                           const uint8_t nonce[MESH_CRYPTO_NONCE_LEN],
                           const uint8_t *aad,
                           size_t aad_len,
                           const uint8_t *ciphertext,
                           size_t ct_len,
                           const uint8_t mic_in[MESH_CRYPTO_MIC_LEN],
                           uint8_t *plaintext_out)
{
  uint8_t rk[176];
  uint8_t mac[16];
  uint8_t s0[16];
  uint8_t expected_mic[MESH_CRYPTO_MIC_LEN];

  aes128_key_expand(key, rk);
  ccm_ctr_crypt(rk, nonce, ciphertext, plaintext_out, ct_len, s0);
  ccm_compute_cbc_mac(rk, nonce, aad, aad_len, plaintext_out, ct_len, mac);

  uint8_t diff = 0U;
  for (size_t i = 0; i < MESH_CRYPTO_MIC_LEN; i++) {
    expected_mic[i] = (uint8_t)(mac[i] ^ s0[i]);
    diff |= (uint8_t)(expected_mic[i] ^ mic_in[i]);
  }

  if (diff != 0U) {
    memset(plaintext_out, 0, ct_len);
    return false;
  }
  return true;
}

/* ============================================================================
 * Public API
 * ============================================================================ */
void mesh_crypto_init(void)
{
#if MESH_HAVE_PSA_CRYPTO
  (void)psa_crypto_init();
#endif
}

void mesh_crypto_build_nonce(uint16_t src_addr,
                             uint16_t seq_num,
                             uint8_t  hdr_byte,
                             uint8_t  nonce_out[MESH_CRYPTO_NONCE_LEN])
{
  nonce_out[0]  = 0x4DU; // 'M'
  nonce_out[1]  = 0x33U; // '3' (Cau 3)
  nonce_out[2]  = (uint8_t)(src_addr & 0xFFU);
  nonce_out[3]  = (uint8_t)((src_addr >> 8) & 0xFFU);
  nonce_out[4]  = hdr_byte;
  nonce_out[5]  = 0x00U;
  nonce_out[6]  = 0x00U;
  nonce_out[7]  = 0x00U;
  nonce_out[8]  = 0x00U;
  nonce_out[9]  = 0x00U;
  nonce_out[10] = 0x00U;
  nonce_out[11] = (uint8_t)((seq_num >> 8) & 0xFFU);
  nonce_out[12] = (uint8_t)(seq_num & 0xFFU);
}

bool mesh_crypto_ccm_encrypt(bool           use_bad_key,
                             const uint8_t  nonce[MESH_CRYPTO_NONCE_LEN],
                             const uint8_t *aad,
                             size_t         aad_len,
                             const uint8_t *plaintext,
                             size_t         pt_len,
                             uint8_t       *ciphertext,
                             uint8_t        mic_out[MESH_CRYPTO_MIC_LEN])
{
  const uint8_t *key = use_bad_key ? k_bad_aes128_key : k_e2e_aes128_key;

#if MESH_HAVE_PSA_CRYPTO
  if (pt_len <= 32U) {
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t key_id = 0;
    psa_algorithm_t alg = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, MESH_CRYPTO_MIC_LEN);

    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 128);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_ENCRYPT);
    psa_set_key_algorithm(&attr, alg);

    if (psa_import_key(&attr, key, MESH_CRYPTO_KEY_LEN, &key_id) == PSA_SUCCESS) {
      uint8_t combined[32U + MESH_CRYPTO_MIC_LEN];
      size_t out_len = 0;
      psa_status_t st = psa_aead_encrypt(key_id,
                                         alg,
                                         nonce, MESH_CRYPTO_NONCE_LEN,
                                         aad, aad_len,
                                         plaintext, pt_len,
                                         combined, sizeof(combined),
                                         &out_len);
      (void)psa_destroy_key(key_id);
      if ((st == PSA_SUCCESS) && (out_len == (pt_len + MESH_CRYPTO_MIC_LEN))) {
        memcpy(ciphertext, combined, pt_len);
        memcpy(mic_out, combined + pt_len, MESH_CRYPTO_MIC_LEN);
        return true;
      }
    }
  }
#endif

  // Seamless bit-identical RFC 3610 fallback
  return sw_ccm_encrypt(key, nonce, aad, aad_len, plaintext, pt_len, ciphertext, mic_out);
}

bool mesh_crypto_ccm_decrypt(const uint8_t  nonce[MESH_CRYPTO_NONCE_LEN],
                             const uint8_t *aad,
                             size_t         aad_len,
                             const uint8_t *ciphertext,
                             size_t         ct_len,
                             const uint8_t  mic_in[MESH_CRYPTO_MIC_LEN],
                             uint8_t       *plaintext_out)
{
#if MESH_HAVE_PSA_CRYPTO
  if (ct_len <= 32U) {
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_key_id_t key_id = 0;
    psa_algorithm_t alg = PSA_ALG_AEAD_WITH_SHORTENED_TAG(PSA_ALG_CCM, MESH_CRYPTO_MIC_LEN);

    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_bits(&attr, 128);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
    psa_set_key_algorithm(&attr, alg);

    if (psa_import_key(&attr, k_e2e_aes128_key, MESH_CRYPTO_KEY_LEN, &key_id) == PSA_SUCCESS) {
      uint8_t combined[32U + MESH_CRYPTO_MIC_LEN];
      size_t out_len = 0;
      memcpy(combined, ciphertext, ct_len);
      memcpy(combined + ct_len, mic_in, MESH_CRYPTO_MIC_LEN);

      psa_status_t st = psa_aead_decrypt(key_id,
                                         alg,
                                         nonce, MESH_CRYPTO_NONCE_LEN,
                                         aad, aad_len,
                                         combined, ct_len + MESH_CRYPTO_MIC_LEN,
                                         plaintext_out, ct_len,
                                         &out_len);
      (void)psa_destroy_key(key_id);
      if (st == PSA_SUCCESS && out_len == ct_len) {
        return true;
      }
      if (st == PSA_ERROR_INVALID_SIGNATURE) {
        memset(plaintext_out, 0, ct_len);
        return false;
      }
    }
  }
#endif

  return sw_ccm_decrypt(k_e2e_aes128_key, nonce, aad, aad_len,
                        ciphertext, ct_len, mic_in, plaintext_out);
}

/* ============================================================================
 * Sliding-Window Anti-Replay Protection (Window = 32 packets)
 * ============================================================================ */
void mesh_replay_reset(mesh_replay_ctx_t *ctx)
{
  if (ctx == NULL) return;
  ctx->initialized = false;
  ctx->highest_seq = 0U;
  ctx->window_mask = 0U;
}

bool mesh_replay_check(const mesh_replay_ctx_t *ctx, uint16_t seq_num)
{
  if (ctx == NULL) return false;
  if (!ctx->initialized) {
    return true;
  }

  int16_t diff = (int16_t)(seq_num - ctx->highest_seq);
  if (diff > 0) {
    return true; // Strictly newer sequence number
  }
  uint16_t age = (uint16_t)(-diff);
  if (age >= MESH_REPLAY_WINDOW_SIZE) {
    return false; // Too old -> reject as replay
  }
  if ((ctx->window_mask & (1UL << age)) != 0UL) {
    return false; // Already seen -> REPLAY ATTACK!
  }
  return true;
}

void mesh_replay_commit(mesh_replay_ctx_t *ctx, uint16_t seq_num)
{
  if (ctx == NULL) return;
  if (!ctx->initialized) {
    ctx->initialized = true;
    ctx->highest_seq = seq_num;
    ctx->window_mask = 1UL;
    return;
  }

  int16_t diff = (int16_t)(seq_num - ctx->highest_seq);
  if (diff > 0) {
    if ((uint16_t)diff >= MESH_REPLAY_WINDOW_SIZE) {
      ctx->window_mask = 1UL;
    } else {
      ctx->window_mask = (ctx->window_mask << (uint16_t)diff) | 1UL;
    }
    ctx->highest_seq = seq_num;
  } else {
    uint16_t age = (uint16_t)(-diff);
    if (age < MESH_REPLAY_WINDOW_SIZE) {
      ctx->window_mask |= (1UL << age);
    }
  }
}

uint16_t mesh_replay_expand_seq8(const mesh_replay_ctx_t *ctx, uint8_t seq_lo)
{
  if ((ctx == NULL) || (!ctx->initialized)) {
    return (uint16_t)seq_lo;
  }
  uint16_t base = (uint16_t)(ctx->highest_seq & 0xFF00U);
  uint16_t cand = (uint16_t)(base | (uint16_t)seq_lo);
  int16_t diff  = (int16_t)(cand - ctx->highest_seq);
  if (diff < -128) {
    cand = (uint16_t)(cand + 256U);
  } else if (diff > 128) {
    cand = (uint16_t)(cand - 256U);
  }
  return cand;
}
