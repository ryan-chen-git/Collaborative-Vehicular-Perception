/**
 * Host unit tests for CVP packet encode/decode and sequence tracking.
 * Build: make -C communication/tests
 * Run:   make -C communication/tests test
 */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "packet.h"

static int g_failures = 0;

#define EXPECT(cond, msg)                                                                              \
  do {                                                                                                 \
    if (!(cond)) {                                                                                     \
      printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                           \
      g_failures++;                                                                                    \
    }                                                                                                  \
  } while (0)

static CvpTrajectoryPacket sample_packet(void) {
  CvpTrajectoryPacket p;
  memset(&p, 0, sizeof(p));
  p.protocol_version = CVP_PROTOCOL_VERSION;
  p.sender_id = 1;
  p.flags = 0;
  p.session_id = 7;
  p.sequence = 42;
  p.timestamp_ms = 123456789ULL;
  p.pedestrian_id = 7;
  /* TrajectoryTest-like values */
  p.pedestrian.position.x = 2.54f;
  p.pedestrian.position.y = -0.25f;
  p.pedestrian.velocity.x = 0.0f;
  p.pedestrian.velocity.y = 0.12f;
  p.pedestrian.acceleration.x = 0.0f;
  p.pedestrian.acceleration.y = -0.05f;
  return p;
}

static void test_roundtrip(void) {
  CvpTrajectoryPacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  EXPECT(cvp_packet_encode(&in, buf, sizeof(buf), &len) == CVP_OK, "encode ok");
  EXPECT(len == CVP_UNSIGNED_PAYLOAD_SIZE, "unsigned size 46");

  CvpTrajectoryPacket out;
  EXPECT(cvp_packet_decode(buf, len, &out) == CVP_OK, "decode ok");
  EXPECT(out.sender_id == in.sender_id, "sender");
  EXPECT(out.session_id == in.session_id, "session");
  EXPECT(out.sequence == in.sequence, "sequence");
  EXPECT(out.timestamp_ms == in.timestamp_ms, "timestamp");
  EXPECT(out.pedestrian_id == in.pedestrian_id, "ped id");
  EXPECT(fabsf(out.pedestrian.position.x - in.pedestrian.position.x) < 1e-6f, "px");
  EXPECT(fabsf(out.pedestrian.position.y - in.pedestrian.position.y) < 1e-6f, "py");
  EXPECT(fabsf(out.pedestrian.velocity.y - in.pedestrian.velocity.y) < 1e-6f, "vy");
  EXPECT(fabsf(out.pedestrian.acceleration.y - in.pedestrian.acceleration.y) < 1e-6f, "ay");
}

static void test_endianness_layout(void) {
  CvpTrajectoryPacket in = sample_packet();
  uint8_t buf[64];
  size_t len = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &len);
  EXPECT(buf[0] == CVP_PROTOCOL_VERSION, "version byte");
  EXPECT(buf[1] == 1, "sender byte");
  EXPECT(buf[4] == 7 && buf[5] == 0 && buf[6] == 0 && buf[7] == 0, "session le");
  EXPECT(buf[8] == 42 && buf[9] == 0 && buf[10] == 0 && buf[11] == 0, "seq le");
}

static void test_malformed(void) {
  uint8_t buf[CVP_UNSIGNED_PAYLOAD_SIZE];
  memset(buf, 0, sizeof(buf));
  buf[0] = CVP_PROTOCOL_VERSION;
  CvpTrajectoryPacket out;

  EXPECT(cvp_packet_decode(buf, 10, &out) == CVP_ERR_LENGTH, "short");
  buf[0] = 99;
  EXPECT(cvp_packet_decode(buf, sizeof(buf), &out) == CVP_ERR_VERSION, "bad ver");

  CvpTrajectoryPacket bad = sample_packet();
  bad.pedestrian.position.x = NAN;
  size_t len = 0;
  EXPECT(cvp_packet_encode(&bad, buf, sizeof(buf), &len) == CVP_ERR_FIELD, "nan encode");

  bad = sample_packet();
  cvp_packet_encode(&bad, buf, sizeof(buf), &len);
  /* Corrupt a float to NaN via quiet-NaN bits (LE). */
  buf[22] = 0x00;
  buf[23] = 0x00;
  buf[24] = 0xc0;
  buf[25] = 0x7f;
  EXPECT(cvp_packet_decode(buf, len, &out) == CVP_ERR_FIELD, "nan decode");
}

static void test_sequence(void) {
  CvpSeqTracker t;
  memset(&t, 0, sizeof(t));
  EXPECT(cvp_seq_tracker_update(&t, 1, 1) == CVP_SEQ_OK, "first");
  EXPECT(cvp_seq_tracker_update(&t, 1, 2) == CVP_SEQ_OK, "next");
  EXPECT(cvp_seq_tracker_update(&t, 1, 2) == CVP_SEQ_DUPLICATE, "dup");
  EXPECT(cvp_seq_tracker_update(&t, 1, 1) == CVP_SEQ_OUT_OF_ORDER, "ooo");
  EXPECT(cvp_seq_tracker_update(&t, 1, 5) == CVP_SEQ_GAP, "gap");
  EXPECT(t.gap_total == 2, "gap size");
  /* Large backward jump (>16) is treated as sender restart. */
  EXPECT(cvp_seq_tracker_update(&t, 1, 1) == CVP_SEQ_OUT_OF_ORDER, "small ooo");
  EXPECT(cvp_seq_tracker_update(&t, 1, 100) == CVP_SEQ_GAP, "advance");
  EXPECT(cvp_seq_tracker_update(&t, 1, 3) == CVP_SEQ_RESET, "restart");
}

static void test_signed_length_ignored(void) {
  CvpTrajectoryPacket in = sample_packet();
  uint8_t buf[CVP_SIGNED_PAYLOAD_SIZE];
  size_t len = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &len);
  memset(buf + len, 0xab, CVP_SIGNATURE_SIZE);
  CvpTrajectoryPacket out;
  EXPECT(cvp_packet_decode(buf, CVP_SIGNED_PAYLOAD_SIZE, &out) == CVP_OK,
         "decode ignores trailing signature bytes");
  EXPECT(out.sequence == in.sequence, "seq preserved with sig trailer");
  EXPECT(out.session_id == in.session_id, "session preserved with sig trailer");
}

static void test_max_signed_size(void) {
  EXPECT(CVP_SIGNED_PAYLOAD_SIZE == 110u, "signed size 110");
  EXPECT(CVP_SIGNED_PAYLOAD_SIZE < CVP_MAX_PACKET_SIZE, "under espnow limit");
  EXPECT(CVP_SIGNED_PAYLOAD_SIZE <= 250u, "under 250");
}

int main(void) {
  test_roundtrip();
  test_endianness_layout();
  test_malformed();
  test_sequence();
  test_signed_length_ignored();
  test_max_signed_size();
  if (g_failures == 0) {
    printf("All packet tests passed.\n");
    return 0;
  }
  printf("%d failure(s)\n", g_failures);
  return 1;
}
