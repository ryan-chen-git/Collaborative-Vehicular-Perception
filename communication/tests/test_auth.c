/**
 * Host tests for Ed25519 signing, verification, and replay protection.
 * Ensures rejected / unauthenticated packets never look like valid trajectories
 * to the decoder path (verify fails before decode is meaningful).
 */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "crypto.h"
#include "crypto_metrics.h"
#include "dev_only_rx_trusted.h"
#include "dev_only_tx_private.h"
#include "packet.h"
#include "replay.h"
#include "third_party/monocypher/monocypher-ed25519.h"
#include "trusted_keys.h"

static int g_failures = 0;

#define EXPECT(cond, msg)                                                                              \
  do {                                                                                                 \
    if (!(cond)) {                                                                                     \
      printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                           \
      g_failures++;                                                                                    \
    }                                                                                                  \
  } while (0)

static CvpPeoplePacket sample_packet(void) {
  CvpPeoplePacket p;
  memset(&p, 0, sizeof(p));
  p.protocol_version = CVP_PROTOCOL_VERSION;
  p.sender_id = CVP_TX_SENDER_ID_DEFAULT;
  p.session_id = 3;
  p.sequence = 10;
  p.timestamp_ms = 999ULL;
  p.people.frame = 1234;
  p.people.count = 2;
  p.people.person[0] = (CvpPerson){.id = 3, .x_cm = 120, .y_cm = 345, .vx_cms = -10, .vy_cms = -95};
  p.people.person[1] = (CvpPerson){.id = 4, .x_cm = 254, .y_cm = -25, .vx_cms = 0, .vy_cms = 12};
  return p;
}

static int encode_and_sign(CvpCryptoContext *ctx, const CvpPeoplePacket *pkt, uint8_t *buf,
                           size_t buf_cap, size_t *out_len) {
  size_t body_len = 0;
  if (cvp_packet_encode(pkt, buf, buf_cap, &body_len) != CVP_OK) {
    return -1;
  }
  if (cvp_crypto_sign_packet(ctx, buf, buf_cap, body_len, out_len) != CVP_CRYPTO_OK) {
    return -2;
  }
  return 0;
}

/** Simulate Verifier accept gate: structural + verify + replay. */
static int verify_frame(const uint8_t *buf, size_t len, CvpReplayTracker *replay,
                        CvpPeoplePacket *out_pkt) {
  if (!cvp_packet_is_signed_frame(buf, len)) {
    cvp_crypto_metrics_record_auth_reject();
    return -1;
  }
  const size_t body_len = cvp_packet_body_len(buf, len);
  uint8_t sender_id = buf[1];
  uint32_t session_id = (uint32_t)buf[4] | ((uint32_t)buf[5] << 8) | ((uint32_t)buf[6] << 16) |
                        ((uint32_t)buf[7] << 24);
  uint32_t sequence = (uint32_t)buf[8] | ((uint32_t)buf[9] << 8) | ((uint32_t)buf[10] << 16) |
                      ((uint32_t)buf[11] << 24);

  uint8_t pk[CVP_PUBLIC_KEY_SIZE];
  if (!cvp_trusted_key_lookup(sender_id, pk)) {
    cvp_crypto_metrics_record_auth_reject();
    return -2;
  }
  if (cvp_crypto_verify_with_key(pk, buf, body_len, buf + body_len) != CVP_CRYPTO_OK) {
    cvp_crypto_metrics_record_auth_reject();
    return -3;
  }
  CvpReplayStatus rst = cvp_replay_tracker_check(replay, sender_id, session_id, sequence);
  if (!cvp_replay_status_is_accept(rst)) {
    return -4;
  }
  if (cvp_packet_decode(buf, len, out_pkt) != CVP_OK) {
    return -5;
  }
  return 0;
}

static void test_valid_signed_packet(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  EXPECT(cvp_crypto_init(&ctx) == CVP_CRYPTO_OK, "init");
  EXPECT(cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY) == CVP_CRYPTO_OK, "load sk");

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  EXPECT(encode_and_sign(&ctx, &in, buf, sizeof(buf), &len) == 0, "sign");
  EXPECT(len == CVP_SIGNED_SIZE(2u), "signed len");
  EXPECT(cvp_packet_is_signed_frame(buf, len), "has sig flag");

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == 0, "verify+decode");
  EXPECT(out.sequence == in.sequence, "seq");
  EXPECT(out.session_id == in.session_id, "sess");
  cvp_crypto_cleanup(&ctx);
}

static void test_modified_payload(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  buf[24] ^= 0x01; /* first person's x LSB */

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == -3, "tampered payload rejected");
  cvp_crypto_cleanup(&ctx);
}

/** Every people count must sign and verify; changing the count must not. */
static void test_all_counts(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  for (unsigned n = 0; n <= CVP_MAX_PEOPLE; n++) {
    CvpPeoplePacket in = sample_packet();
    in.sequence = 100u + n;
    in.people.count = (uint8_t)n;
    uint8_t buf[CVP_MAX_PACKET_SIZE];
    size_t len = 0;
    EXPECT(encode_and_sign(&ctx, &in, buf, sizeof(buf), &len) == 0, "sign any count");
    EXPECT(len == CVP_SIGNED_SIZE(n), "signed size follows count");
    CvpPeoplePacket out;
    EXPECT(verify_frame(buf, len, &replay, &out) == 0, "verify any count");
    EXPECT(out.people.count == n, "count preserved");
    buf[22] ^= 0x01;
    EXPECT(verify_frame(buf, len, &replay, &out) == -1, "changed count rejected");
  }
  cvp_crypto_cleanup(&ctx);
}

static void test_modified_header(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  buf[8] ^= 0x01; /* sequence */

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == -3, "tampered header rejected");
  cvp_crypto_cleanup(&ctx);
}

static void test_modified_signature(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  buf[CVP_BODY_SIZE(2u)] ^= 0xff;

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == -3, "tampered sig rejected");
  cvp_crypto_cleanup(&ctx);
}

static void test_incorrect_public_key(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);

  uint8_t wrong_pk[CVP_PUBLIC_KEY_SIZE];
  uint8_t wrong_sk[CVP_PRIVATE_KEY_SIZE];
  EXPECT(cvp_crypto_generate_keypair(wrong_sk, wrong_pk) == CVP_CRYPTO_OK, "gen other key");
  EXPECT(cvp_crypto_verify_with_key(wrong_pk, buf, CVP_BODY_SIZE(2u),
                                    buf + CVP_BODY_SIZE(2u)) == CVP_CRYPTO_ERR_VERIFY,
         "wrong pk fails");
  cvp_crypto_cleanup(&ctx);
}

static void test_unknown_sender(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  in.sender_id = 99;
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  /* Sign with DEV key but advertise unknown sender — lookup fails first. */
  EXPECT(encode_and_sign(&ctx, &in, buf, sizeof(buf), &len) == 0, "sign unknown sender id");

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == -2, "unknown sender rejected");
  cvp_crypto_cleanup(&ctx);
}

static void test_missing_signature(void) {
  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &len);
  EXPECT(!cvp_packet_is_signed_frame(buf, len), "unsigned not signed");

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == -1, "missing sig rejected");
}

static void test_truncated_malformed(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len - 1, &replay, &out) == -1, "truncated rejected");
  EXPECT(verify_frame(buf, 5, &replay, &out) == -1, "tiny rejected");
  cvp_crypto_cleanup(&ctx);
}

static void test_duplicate_and_stale(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == 0, "first ok");
  EXPECT(verify_frame(buf, len, &replay, &out) == -4, "duplicate rejected");

  /* Stale: lower sequence, same session, freshly signed. */
  in.sequence = 5;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  EXPECT(verify_frame(buf, len, &replay, &out) == -4, "stale rejected");
  cvp_crypto_cleanup(&ctx);
}

static void test_session_restart(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  CvpPeoplePacket out;
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;

  CvpPeoplePacket in = sample_packet();
  in.session_id = 5;
  in.sequence = 1;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  EXPECT(verify_frame(buf, len, &replay, &out) == 0, "sess5 ok");

  /* Older session must not be accepted just because it is "different". */
  in.session_id = 4;
  in.sequence = 100;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  EXPECT(verify_frame(buf, len, &replay, &out) == -4, "old session rejected");

  /* Monotonic advance accepted and resets sequence space. */
  in.session_id = 6;
  in.sequence = 1;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  EXPECT(verify_frame(buf, len, &replay, &out) == 0, "new session accepted");
  cvp_crypto_cleanup(&ctx);
}

static void test_signing_failure_no_transmit(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  /* No private key loaded */
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  CvpPeoplePacket in = sample_packet();
  size_t body = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &body);
  size_t out_len = 0;
  EXPECT(cvp_crypto_sign_packet(&ctx, buf, sizeof(buf), body, &out_len) == CVP_CRYPTO_ERR_STATE,
         "sign without key fails");
  EXPECT(out_len == 0, "no output length on failure");
  /* Body must not be treated as a signed frame ready to send. */
  EXPECT(!cvp_packet_is_signed_frame(buf, body), "unsigned body not marked signed");
  cvp_crypto_cleanup(&ctx);
}

static void test_verification_failure_metrics(void) {
  uint32_t before = cvp_crypto_metrics_get()->verify_fail_count;
  uint8_t pk[CVP_PUBLIC_KEY_SIZE];
  memcpy(pk, CVP_DEV_TX_PUBLIC_KEY, sizeof(pk));
  uint8_t msg[8] = {1, 2, 3, 4, 5, 6, 7, 8};
  uint8_t sig[CVP_SIGNATURE_SIZE];
  memset(sig, 0, sizeof(sig));
  EXPECT(cvp_crypto_verify_with_key(pk, msg, sizeof(msg), sig) == CVP_CRYPTO_ERR_VERIFY,
         "zero sig fails");
  EXPECT(cvp_crypto_metrics_get()->verify_fail_count == before + 1, "verify fail counted");
}

static void test_public_matches_dev_header(void) {
  uint8_t pk[CVP_PUBLIC_KEY_SIZE];
  EXPECT(cvp_trusted_key_lookup(CVP_TX_SENDER_ID_DEFAULT, pk), "lookup sender 1");
  EXPECT(memcmp(pk, CVP_DEV_TX_PUBLIC_KEY, CVP_PUBLIC_KEY_SIZE) == 0, "matches DEV pk");
  EXPECT(!cvp_trusted_key_lookup(2, pk), "sender 2 unknown");
}

static void hex_to_bytes(const char *hex, uint8_t *out, size_t out_len) {
  for (size_t i = 0; i < out_len; i++) {
    unsigned int b = 0;
    sscanf(hex + (2 * i), "%2x", &b);
    out[i] = (uint8_t)b;
  }
}

/** RFC 8032 §7.1 TEST 1 (empty) and TEST 2 (1-byte) — official RFC text. */
static void test_rfc8032_ed25519(void) {
  uint8_t seed[32], sk[64], pk[32], pk_exp[32], sig[64], sig_exp[64];

  /* TEST 1 */
  hex_to_bytes("9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60", seed, 32);
  hex_to_bytes("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", pk_exp, 32);
  hex_to_bytes("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e06522490155"
               "5fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b",
               sig_exp, 64);
  crypto_ed25519_key_pair(sk, pk, seed);
  EXPECT(memcmp(pk, pk_exp, 32) == 0, "RFC8032 T1 public key");
  crypto_ed25519_sign(sig, sk, NULL, 0);
  EXPECT(memcmp(sig, sig_exp, 64) == 0, "RFC8032 T1 signature bytes");
  EXPECT(crypto_ed25519_check(sig_exp, pk_exp, NULL, 0) == 0, "RFC8032 T1 check");
  EXPECT(cvp_crypto_verify_with_key(pk_exp, NULL, 0, sig_exp) == CVP_CRYPTO_OK,
         "wrapper verifies RFC8032 T1");

  /* TEST 2 */
  uint8_t msg2[1] = {0x72};
  hex_to_bytes("4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb", seed, 32);
  hex_to_bytes("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", pk_exp, 32);
  hex_to_bytes("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da"
               "085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00",
               sig_exp, 64);
  crypto_ed25519_key_pair(sk, pk, seed);
  EXPECT(memcmp(pk, pk_exp, 32) == 0, "RFC8032 T2 public key");
  crypto_ed25519_sign(sig, sk, msg2, 1);
  EXPECT(memcmp(sig, sig_exp, 64) == 0, "RFC8032 T2 signature bytes");
  EXPECT(crypto_ed25519_check(sig_exp, pk_exp, msg2, 1) == 0, "RFC8032 T2 check");
  EXPECT(cvp_crypto_verify_with_key(pk_exp, msg2, 1, sig_exp) == CVP_CRYPTO_OK,
         "wrapper verifies RFC8032 T2");
}

/**
 * Failed authentication must not mutate replay state (mirrors Verifier order:
 * verify signature, then call cvp_replay_tracker_check).
 */
static void test_auth_before_replay_state_update(void) {
  CvpCryptoContext ctx;
  memset(&ctx, 0, sizeof(ctx));
  cvp_crypto_init(&ctx);
  cvp_crypto_load_private_key(&ctx, CVP_DEV_TX_PRIVATE_KEY);

  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  buf[CVP_BODY_SIZE(2u)] ^= 0xaa; /* break signature */

  CvpReplayTracker replay;
  cvp_replay_tracker_init(&replay);
  EXPECT(!replay.initialized, "replay cold");

  CvpPeoplePacket out;
  EXPECT(verify_frame(buf, len, &replay, &out) == -3, "bad sig rejected");
  EXPECT(!replay.initialized, "replay unchanged after auth failure");
  EXPECT(replay.accept_count == 0, "no accept after auth failure");

  /* Repair signature path: re-sign and ensure state updates only then. */
  encode_and_sign(&ctx, &in, buf, sizeof(buf), &len);
  EXPECT(verify_frame(buf, len, &replay, &out) == 0, "valid after repair");
  EXPECT(replay.initialized, "replay updated after successful auth");
  EXPECT(replay.last_sequence == in.sequence, "seq recorded after auth");
  cvp_crypto_cleanup(&ctx);
}

int main(void) {
  test_rfc8032_ed25519();
  test_public_matches_dev_header();
  test_valid_signed_packet();
  test_modified_payload();
  test_all_counts();
  test_modified_header();
  test_modified_signature();
  test_incorrect_public_key();
  test_unknown_sender();
  test_missing_signature();
  test_truncated_malformed();
  test_duplicate_and_stale();
  test_session_restart();
  test_auth_before_replay_state_update();
  test_signing_failure_no_transmit();
  test_verification_failure_metrics();

  if (g_failures == 0) {
    printf("All auth tests passed.\n");
    CvpCryptoMetrics *m = cvp_crypto_metrics_get();
    printf("Host timing (not ESP32-C6 hardware):\n");
    printf("  sign_count=%u verify_count=%u verify_fail=%u replay_rej=%u\n", m->sign_count,
           m->verify_count, m->verify_fail_count, m->replay_reject_count);
    if (m->sign_count > 0) {
      printf("  sign avg_us=%llu max_us=%llu last_pkt=%u\n",
             (unsigned long long)(m->sign_latency_us_total / m->sign_count),
             (unsigned long long)m->sign_latency_us_max, (unsigned)m->last_signed_packet_size);
    }
    if (m->verify_count > 0) {
      printf("  verify avg_us=%llu max_us=%llu\n",
             (unsigned long long)(m->verify_latency_us_total / m->verify_count),
             (unsigned long long)m->verify_latency_us_max);
    }
    return 0;
  }
  printf("%d failure(s)\n", g_failures);
  return 1;
}
