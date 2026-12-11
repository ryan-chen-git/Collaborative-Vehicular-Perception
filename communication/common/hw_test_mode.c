#include "hw_test_mode.h"

#include <stdio.h>
#include <string.h>

#include "crypto.h"
#include "third_party/monocypher/monocypher-ed25519.h"
#include "third_party/monocypher/monocypher.h"

#if defined(CVP_ENABLE_HW_TEST_MODES) && (CVP_HW_TEST_MODE != CVP_HW_TEST_NORMAL)

/* Alternate key for WRONG_KEY — not the provisioned TX key. */
static const uint8_t k_wrong_seed[32] = {
    0x57, 0x52, 0x4f, 0x4e, 0x47, 0x2d, 0x4b, 0x45, /* "WRONG-KE" */
    0x59, 0x2d, 0x48, 0x57, 0x2d, 0x54, 0x45, 0x53, /* "Y-HW-TES" */
    0x54, 0x2d, 0x4f, 0x4e, 0x4c, 0x59, 0x2d, 0x21, /* "T-ONLY-!" */
    0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
};

static uint8_t s_replay_frame[CVP_MAX_PACKET_SIZE];
static size_t s_replay_len = 0;
static int s_replay_have = 0;
static int s_wrong_ready = 0;
static uint8_t s_wrong_sk[CVP_PRIVATE_KEY_SIZE];

static void ensure_wrong_key(void) {
  if (s_wrong_ready) {
    return;
  }
  uint8_t seed[32];
  uint8_t pk[32];
  memcpy(seed, k_wrong_seed, sizeof(seed));
  crypto_ed25519_key_pair(s_wrong_sk, pk, seed);
  crypto_wipe(seed, sizeof(seed));
  crypto_wipe(pk, sizeof(pk));
  s_wrong_ready = 1;
}

#endif /* HW test modes enabled */

const char *cvp_hw_test_mode_name(void) {
  switch (cvp_hw_test_mode()) {
  case CVP_HW_TEST_TAMPER_PAYLOAD:
    return "TAMPER_PAYLOAD";
  case CVP_HW_TEST_TAMPER_SIGNATURE:
    return "TAMPER_SIGNATURE";
  case CVP_HW_TEST_REPLAY:
    return "REPLAY";
  case CVP_HW_TEST_WRONG_KEY:
    return "WRONG_KEY";
  case CVP_HW_TEST_UNSIGNED:
    return "UNSIGNED";
  case CVP_HW_TEST_NORMAL:
  default:
    return "NORMAL";
  }
}

int cvp_hw_test_apply(uint8_t *buf, size_t buf_cap, size_t *inout_len) {
  if (buf == NULL || inout_len == NULL) {
    return -1;
  }

#if !defined(CVP_ENABLE_HW_TEST_MODES) || (CVP_HW_TEST_MODE == CVP_HW_TEST_NORMAL)
  (void)buf_cap;
  return 0;
#else
  const int mode = cvp_hw_test_mode();
  /* Caller passes a signed frame; every mode but REPLAY needs its body length. */
  const size_t body_len = cvp_packet_body_len(buf, *inout_len);
  if (body_len == 0 || *inout_len != body_len + CVP_SIGNATURE_SIZE) {
    return -1;
  }

  if (mode == CVP_HW_TEST_UNSIGNED) {
    /* Strip signature and clear HAS_SIGNATURE flag. */
    buf[2] = (uint8_t)(buf[2] & (uint8_t)~0x01u); /* CVP_FLAG_HAS_SIGNATURE bit0 LE */
    *inout_len = body_len;
    return 0;
  }

  if (mode == CVP_HW_TEST_REPLAY) {
    if (!s_replay_have) {
      if (*inout_len == 0 || *inout_len > buf_cap) {
        return -1;
      }
      memcpy(s_replay_frame, buf, *inout_len);
      s_replay_len = *inout_len;
      s_replay_have = 1;
      return 0;
    }
    if (s_replay_len > buf_cap) {
      return -1;
    }
    memcpy(buf, s_replay_frame, s_replay_len);
    *inout_len = s_replay_len;
    return 0;
  }

  if (mode == CVP_HW_TEST_WRONG_KEY) {
    ensure_wrong_key();
    /* Re-sign body (with HAS_SIGNATURE already set) using the wrong key. */
    if (cvp_packet_set_signature_flag(buf, body_len) != CVP_OK) {
      return -1;
    }
    uint8_t sig[CVP_SIGNATURE_SIZE];
    crypto_ed25519_sign(sig, s_wrong_sk, buf, body_len);
    if (cvp_packet_append_signature(buf, buf_cap, body_len, sig, inout_len) != CVP_OK) {
      crypto_wipe(sig, sizeof(sig));
      return -1;
    }
    crypto_wipe(sig, sizeof(sig));
    return 0;
  }

  if (mode == CVP_HW_TEST_TAMPER_PAYLOAD) {
    /* First person's x LSB, or the frame number LSB when nobody is tracked.
     * Never the count byte: that would fail the length check instead. */
    buf[body_len > CVP_MIN_BODY_SIZE ? CVP_MIN_BODY_SIZE + 1u : CVP_HEADER_SIZE] ^= 0x01u;
    return 0;
  }

  if (mode == CVP_HW_TEST_TAMPER_SIGNATURE) {
    buf[body_len] ^= 0xffu;
    return 0;
  }

  return 0;
#endif
}
