/***************************************************************************//**
 * @file mesh_crypto.h
 * @brief Application-Layer End-to-End Security Module:
 *        - RFC 3610 / NIST SP 800-38C AES-128-CCM Authenticated Encryption (AEAD)
 *        - 128-bit E2E key, 13-byte unique Nonce (L=2), 32-bit MIC tag (M=4)
 *        - Hardware PSA Crypto acceleration on EFR32MG21 with bit-exact RFC 3610
 *          software fallback (zero heap, constant-time MIC verification).
 *        - Sliding-window Anti-Replay Protection (32-packet window).
 ******************************************************************************/
#ifndef MESH_CRYPTO_H_
#define MESH_CRYPTO_H_

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define MESH_CRYPTO_KEY_LEN             16U
#define MESH_CRYPTO_NONCE_LEN           13U
#define MESH_CRYPTO_MIC_LEN             4U
#define MESH_REPLAY_WINDOW_SIZE         32U

typedef struct {
  bool     initialized;
  uint16_t highest_seq;
  uint32_t window_mask;   // Bit 0 = highest_seq, bit k = highest_seq - k
} mesh_replay_ctx_t;

/**************************************************************************//**
 * @brief Initialize E2E security module (loads default 128-bit E2E key).
 *****************************************************************************/
void mesh_crypto_init(void);

/**************************************************************************//**
 * @brief Build deterministic 13-byte AES-CCM nonce from source addr & seq.
 *****************************************************************************/
void mesh_crypto_build_nonce(uint16_t src_addr,
                             uint16_t seq_num,
                             uint8_t  hdr_byte,
                             uint8_t  nonce_out[MESH_CRYPTO_NONCE_LEN]);

/**************************************************************************//**
 * @brief AES-128-CCM Authenticated Encryption (RFC 3610, M=4, L=2).
 *
 * @param[in]  use_bad_key  If true, uses an intentionally wrong key (for security test).
 * @param[in]  nonce        13-byte unique nonce.
 * @param[in]  aad          Additional Authenticated Data (not encrypted, integrity-protected).
 * @param[in]  aad_len      Length of AAD in bytes.
 * @param[in]  plaintext    Input plaintext buffer.
 * @param[in]  pt_len       Length of plaintext in bytes.
 * @param[out] ciphertext   Output ciphertext buffer (pt_len bytes).
 * @param[out] mic_out      Output 4-byte authentication tag (MIC).
 * @return true on success.
 *****************************************************************************/
bool mesh_crypto_ccm_encrypt(bool           use_bad_key,
                             const uint8_t  nonce[MESH_CRYPTO_NONCE_LEN],
                             const uint8_t *aad,
                             size_t         aad_len,
                             const uint8_t *plaintext,
                             size_t         pt_len,
                             uint8_t       *ciphertext,
                             uint8_t        mic_out[MESH_CRYPTO_MIC_LEN]);

/**************************************************************************//**
 * @brief AES-128-CCM Authenticated Decryption & Constant-Time MIC Verification.
 *
 * @return true if MIC matches (authentic & untampered), false if tampered/wrong key.
 *****************************************************************************/
bool mesh_crypto_ccm_decrypt(const uint8_t  nonce[MESH_CRYPTO_NONCE_LEN],
                             const uint8_t *aad,
                             size_t         aad_len,
                             const uint8_t *ciphertext,
                             size_t         ct_len,
                             const uint8_t  mic_in[MESH_CRYPTO_MIC_LEN],
                             uint8_t       *plaintext_out);

/**************************************************************************//**
 * @brief Reset sliding-window anti-replay context.
 *****************************************************************************/
void mesh_replay_reset(mesh_replay_ctx_t *ctx);

/**************************************************************************//**
 * @brief Check if seq_num is fresh (not replayed) WITHOUT mutating state yet.
 *        Call mesh_replay_commit() ONLY AFTER AES-128-CCM MIC verification passes!
 *
 * @return true if fresh (acceptable), false if replay/duplicate/too-old.
 *****************************************************************************/
bool mesh_replay_check(const mesh_replay_ctx_t *ctx, uint16_t seq_num);

/**************************************************************************//**
 * @brief Commit authenticated seq_num into sliding replay window.
 *****************************************************************************/
void mesh_replay_commit(mesh_replay_ctx_t *ctx, uint16_t seq_num);

/**************************************************************************//**
 * @brief Reconstruct full 16-bit sequence number from 8-bit seq_lo in delta packet.
 *****************************************************************************/
uint16_t mesh_replay_expand_seq8(const mesh_replay_ctx_t *ctx, uint8_t seq_lo);

#endif /* MESH_CRYPTO_H_ */
