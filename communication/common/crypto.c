#include "crypto.h"

#include <string.h>

#include "crypto_metrics.h"
#include "third_party/monocypher/monocypher-ed25519.h"
#include "third_party/monocypher/monocypher.h"

#if defined(ESP_PLATFORM)
#include "esp_random.h"
#else
#include <stdio.h>
#endif

CvpCryptoStatus cvp_crypto_random(uint8_t *buf, size_t len) {
  if (buf == NULL && len > 0) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (len == 0) {
    return CVP_CRYPTO_OK;
  }
#if defined(ESP_PLATFORM)
  esp_fill_random(buf, len);
  return CVP_CRYPTO_OK;
#else
  FILE *f = fopen("/dev/urandom", "rb");
  if (f == NULL) {
    return CVP_CRYPTO_ERR_RNG;
  }
  size_t n = fread(buf, 1, len, f);
  fclose(f);
  return (n == len) ? CVP_CRYPTO_OK : CVP_CRYPTO_ERR_RNG;
#endif
}

CvpCryptoStatus cvp_crypto_init(CvpCryptoContext *ctx) {
  if (ctx == NULL) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (!ctx->initialized) {
    memset(ctx, 0, sizeof(*ctx));
    ctx->initialized = true;
  }
  return CVP_CRYPTO_OK;
}

void cvp_crypto_cleanup(CvpCryptoContext *ctx) {
  if (ctx == NULL) {
    return;
  }
  crypto_wipe(ctx->private_key, sizeof(ctx->private_key));
  crypto_wipe(ctx->public_key, sizeof(ctx->public_key));
  memset(ctx, 0, sizeof(*ctx));
}

CvpCryptoStatus cvp_crypto_load_private_key(CvpCryptoContext *ctx,
                                            const uint8_t private_key[CVP_PRIVATE_KEY_SIZE]) {
  if (ctx == NULL || private_key == NULL) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (!ctx->initialized) {
    CvpCryptoStatus st = cvp_crypto_init(ctx);
    if (st != CVP_CRYPTO_OK) {
      return st;
    }
  }
  memcpy(ctx->private_key, private_key, CVP_PRIVATE_KEY_SIZE);
  /* Monocypher secret is seed||pk; mirror public half when present. */
  memcpy(ctx->public_key, private_key + CVP_SEED_SIZE, CVP_PUBLIC_KEY_SIZE);
  ctx->has_private = true;
  ctx->has_public = true;
  return CVP_CRYPTO_OK;
}

CvpCryptoStatus cvp_crypto_load_public_key(CvpCryptoContext *ctx,
                                           const uint8_t public_key[CVP_PUBLIC_KEY_SIZE]) {
  if (ctx == NULL || public_key == NULL) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (!ctx->initialized) {
    CvpCryptoStatus st = cvp_crypto_init(ctx);
    if (st != CVP_CRYPTO_OK) {
      return st;
    }
  }
  memcpy(ctx->public_key, public_key, CVP_PUBLIC_KEY_SIZE);
  ctx->has_public = true;
  return CVP_CRYPTO_OK;
}

CvpCryptoStatus cvp_crypto_generate_keypair(uint8_t private_key[CVP_PRIVATE_KEY_SIZE],
                                            uint8_t public_key[CVP_PUBLIC_KEY_SIZE]) {
  if (private_key == NULL || public_key == NULL) {
    return CVP_CRYPTO_ERR_NULL;
  }
  uint8_t seed[CVP_SEED_SIZE];
  CvpCryptoStatus st = cvp_crypto_random(seed, sizeof(seed));
  if (st != CVP_CRYPTO_OK) {
    return st;
  }
  crypto_ed25519_key_pair(private_key, public_key, seed);
  crypto_wipe(seed, sizeof(seed));
  return CVP_CRYPTO_OK;
}

CvpCryptoStatus cvp_crypto_sign(CvpCryptoContext *ctx, const uint8_t *message, size_t message_len,
                                uint8_t signature[CVP_SIGNATURE_SIZE]) {
  if (ctx == NULL || signature == NULL || (message == NULL && message_len > 0)) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (!ctx->initialized || !ctx->has_private) {
    return CVP_CRYPTO_ERR_STATE;
  }

  uint64_t t0 = cvp_crypto_time_us();
  crypto_ed25519_sign(signature, ctx->private_key, message, message_len);
  uint64_t dt = cvp_crypto_time_us() - t0;
  cvp_crypto_metrics_record_sign(dt, 1, 0);
  return CVP_CRYPTO_OK;
}

CvpCryptoStatus cvp_crypto_verify(CvpCryptoContext *ctx, const uint8_t *message, size_t message_len,
                                  const uint8_t signature[CVP_SIGNATURE_SIZE]) {
  if (ctx == NULL || signature == NULL || (message == NULL && message_len > 0)) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (!ctx->initialized || !ctx->has_public) {
    return CVP_CRYPTO_ERR_STATE;
  }
  return cvp_crypto_verify_with_key(ctx->public_key, message, message_len, signature);
}

CvpCryptoStatus cvp_crypto_verify_with_key(const uint8_t public_key[CVP_PUBLIC_KEY_SIZE],
                                           const uint8_t *message, size_t message_len,
                                           const uint8_t signature[CVP_SIGNATURE_SIZE]) {
  if (public_key == NULL || signature == NULL || (message == NULL && message_len > 0)) {
    return CVP_CRYPTO_ERR_NULL;
  }

  uint64_t t0 = cvp_crypto_time_us();
  int rc = crypto_ed25519_check(signature, public_key, message, message_len);
  uint64_t dt = cvp_crypto_time_us() - t0;
  if (rc != 0) {
    cvp_crypto_metrics_record_verify(dt, 0);
    return CVP_CRYPTO_ERR_VERIFY;
  }
  cvp_crypto_metrics_record_verify(dt, 1);
  return CVP_CRYPTO_OK;
}

CvpCryptoStatus cvp_crypto_sign_packet(CvpCryptoContext *ctx, uint8_t *buf, size_t buf_cap,
                                       size_t body_len, size_t *out_len) {
  if (ctx == NULL || buf == NULL || out_len == NULL) {
    return CVP_CRYPTO_ERR_NULL;
  }
  if (body_len == 0 || cvp_packet_body_len(buf, body_len) != body_len) {
    cvp_crypto_metrics_record_sign(0, 0, 0);
    return CVP_CRYPTO_ERR_SIGN;
  }
  if (buf_cap < body_len + CVP_SIGNATURE_SIZE) {
    cvp_crypto_metrics_record_sign(0, 0, 0);
    return CVP_CRYPTO_ERR_SIGN;
  }
  if (!ctx->has_private) {
    cvp_crypto_metrics_record_sign(0, 0, 0);
    return CVP_CRYPTO_ERR_STATE;
  }

  if (cvp_packet_set_signature_flag(buf, body_len) != CVP_OK) {
    cvp_crypto_metrics_record_sign(0, 0, 0);
    return CVP_CRYPTO_ERR_SIGN;
  }

  uint8_t signature[CVP_SIGNATURE_SIZE];
  uint64_t t0 = cvp_crypto_time_us();
  crypto_ed25519_sign(signature, ctx->private_key, buf, body_len);
  uint64_t dt = cvp_crypto_time_us() - t0;

  if (cvp_packet_append_signature(buf, buf_cap, body_len, signature, out_len) != CVP_OK) {
    crypto_wipe(signature, sizeof(signature));
    cvp_crypto_metrics_record_sign(dt, 0, 0);
    return CVP_CRYPTO_ERR_SIGN;
  }
  crypto_wipe(signature, sizeof(signature));
  /* Override the generic sign() metric with packet-aware size. */
  cvp_crypto_metrics_record_sign(dt, 1, (uint16_t)(*out_len));
  return CVP_CRYPTO_OK;
}
