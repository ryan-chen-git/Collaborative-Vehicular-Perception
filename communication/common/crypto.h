/**
 * Ed25519 signing / verification for CVP packets (Monocypher).
 *
 * Signature: RFC 8032 Ed25519, 64-byte R||S.
 * Public key: 32 bytes. Secret key: 64 bytes (Monocypher seed||pk).
 *
 * Cryptographic primitives are provided by Monocypher 4.0.2
 * (third_party/monocypher). Do not implement Ed25519 by hand.
 *
 * Key material loading is separate from application reactors — see
 * communication/keys/ and cvp_crypto_load_*.
 */

#ifndef CVP_CRYPTO_H
#define CVP_CRYPTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CVP_CRYPTO_OK = 0,
  CVP_CRYPTO_ERR_NULL = -1,
  CVP_CRYPTO_ERR_INIT = -2,
  CVP_CRYPTO_ERR_KEY = -3,
  CVP_CRYPTO_ERR_SIGN = -4,
  CVP_CRYPTO_ERR_VERIFY = -5,
  CVP_CRYPTO_ERR_RNG = -6,
  CVP_CRYPTO_ERR_STATE = -7,
} CvpCryptoStatus;

typedef struct {
  bool initialized;
  bool has_private;
  bool has_public;
  uint8_t private_key[CVP_PRIVATE_KEY_SIZE];
  uint8_t public_key[CVP_PUBLIC_KEY_SIZE];
} CvpCryptoContext;

/** Fill buf with cryptographically secure random bytes. */
CvpCryptoStatus cvp_crypto_random(uint8_t *buf, size_t len);

/** Initialize crypto subsystem (idempotent). */
CvpCryptoStatus cvp_crypto_init(CvpCryptoContext *ctx);

/** Wipe keys and mark context unused. */
void cvp_crypto_cleanup(CvpCryptoContext *ctx);

/** Load Monocypher Ed25519 secret key (64 bytes: seed||pk). */
CvpCryptoStatus cvp_crypto_load_private_key(CvpCryptoContext *ctx,
                                            const uint8_t private_key[CVP_PRIVATE_KEY_SIZE]);

/** Load trusted Ed25519 public key (32 bytes) for verification. */
CvpCryptoStatus cvp_crypto_load_public_key(CvpCryptoContext *ctx,
                                           const uint8_t public_key[CVP_PUBLIC_KEY_SIZE]);

/**
 * Generate a new Ed25519 key pair using the secure RNG.
 * Writes secret (64) and public (32). Intended for key-provisioning tools.
 */
CvpCryptoStatus cvp_crypto_generate_keypair(uint8_t private_key[CVP_PRIVATE_KEY_SIZE],
                                            uint8_t public_key[CVP_PUBLIC_KEY_SIZE]);

/**
 * Sign message bytes with the loaded private key.
 * signature must have room for CVP_SIGNATURE_SIZE bytes.
 */
CvpCryptoStatus cvp_crypto_sign(CvpCryptoContext *ctx, const uint8_t *message, size_t message_len,
                                uint8_t signature[CVP_SIGNATURE_SIZE]);

/**
 * Verify signature over message with the loaded public key.
 * Returns CVP_CRYPTO_OK on success, CVP_CRYPTO_ERR_VERIFY on failure.
 */
CvpCryptoStatus cvp_crypto_verify(CvpCryptoContext *ctx, const uint8_t *message, size_t message_len,
                                  const uint8_t signature[CVP_SIGNATURE_SIZE]);

/**
 * Verify with an explicit public key (does not require ctx->has_public).
 * ctx may be NULL; if non-NULL, metrics still update via crypto_metrics.
 */
CvpCryptoStatus cvp_crypto_verify_with_key(const uint8_t public_key[CVP_PUBLIC_KEY_SIZE],
                                           const uint8_t *message, size_t message_len,
                                           const uint8_t signature[CVP_SIGNATURE_SIZE]);

/**
 * Full TX path: set HAS_SIGNATURE on encoded body, sign body, append signature.
 * body_len must be exactly the body cvp_packet_encode() wrote. Signs in place.
 */
CvpCryptoStatus cvp_crypto_sign_packet(CvpCryptoContext *ctx, uint8_t *buf, size_t buf_cap,
                                       size_t body_len, size_t *out_len);

#ifdef __cplusplus
}
#endif

#endif /* CVP_CRYPTO_H */
