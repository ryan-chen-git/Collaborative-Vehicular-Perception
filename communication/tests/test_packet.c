/**
 * Host unit tests for CVP packet encode/decode and sequence tracking.
 * Build: make -C communication/tests
 * Run:   make -C communication/tests test
 */
#include <stdio.h>
#include <string.h>

#include "packet.h"
#include "pi_link.h"

static int g_failures = 0;

#define EXPECT(cond, msg)                                                                              \
  do {                                                                                                 \
    if (!(cond)) {                                                                                     \
      printf("FAIL: %s (%s:%d)\n", msg, __FILE__, __LINE__);                                           \
      g_failures++;                                                                                    \
    }                                                                                                  \
  } while (0)

/* Both examples from section 5 of the Pi-to-ESP32 message format, as sent. */
static const uint8_t k_one_person[] = {0xA5, 0x5A, 0x01, 0x0C, 0xD2, 0x04, 0x01, 0x03, 0x78,
                                       0x00, 0x59, 0x01, 0xF6, 0xFF, 0xA1, 0xFF, 0xA3};
static const uint8_t k_nobody[] = {0xA5, 0x5A, 0x01, 0x03, 0xD3, 0x04, 0x00, 0xD7};

/** Feed bytes; returns how many messages completed (last one in *out). */
static int feed(CvpPiParser *p, const uint8_t *buf, size_t len, CvpPeople *out) {
  int n = 0;
  for (size_t i = 0; i < len; i++) {
    n += cvp_pi_parser_push(p, buf[i], out) ? 1 : 0;
  }
  return n;
}

static CvpPeoplePacket sample_packet(void) {
  CvpPeoplePacket p;
  memset(&p, 0, sizeof(p));
  p.protocol_version = CVP_PROTOCOL_VERSION;
  p.sender_id = 1;
  p.session_id = 7;
  p.sequence = 42;
  p.timestamp_ms = 123456789ULL;
  p.people.frame = 1234;
  p.people.count = 2;
  p.people.person[0] = (CvpPerson){.id = 3, .x_cm = 120, .y_cm = 345, .vx_cms = -10, .vy_cms = -95};
  p.people.person[1] =
      (CvpPerson){.id = 255, .x_cm = -32768, .y_cm = 32767, .vx_cms = -1, .vy_cms = 1};
  return p;
}

static void test_roundtrip(void) {
  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  EXPECT(cvp_packet_encode(&in, buf, sizeof(buf), &len) == CVP_OK, "encode ok");
  EXPECT(len == CVP_BODY_SIZE(2u), "body size");
  EXPECT(cvp_packet_body_len(buf, len) == len, "body_len agrees");

  CvpPeoplePacket out;
  EXPECT(cvp_packet_decode(buf, len, &out) == CVP_OK, "decode ok");
  EXPECT(out.sender_id == in.sender_id, "sender");
  EXPECT(out.session_id == in.session_id, "session");
  EXPECT(out.sequence == in.sequence, "sequence");
  EXPECT(out.timestamp_ms == in.timestamp_ms, "timestamp");
  EXPECT(out.people.frame == 1234 && out.people.count == 2, "frame and count");
  for (int k = 0; k < 2; k++) {
    const CvpPerson *a = &in.people.person[k];
    const CvpPerson *b = &out.people.person[k];
    EXPECT(a->id == b->id && a->x_cm == b->x_cm && a->y_cm == b->y_cm && a->vx_cms == b->vx_cms &&
               a->vy_cms == b->vy_cms,
           "person fields");
  }
}

static void test_endianness_layout(void) {
  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &len);
  EXPECT(buf[0] == CVP_PROTOCOL_VERSION, "version byte");
  EXPECT(buf[1] == 1, "sender byte");
  EXPECT(buf[4] == 7 && buf[5] == 0 && buf[6] == 0 && buf[7] == 0, "session le");
  EXPECT(buf[8] == 42 && buf[9] == 0 && buf[10] == 0 && buf[11] == 0, "seq le");
}

static void test_malformed(void) {
  CvpPeoplePacket in = sample_packet();
  CvpPeoplePacket out;
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &len);

  EXPECT(cvp_packet_decode(buf, 10, &out) == CVP_ERR_LENGTH, "short");
  EXPECT(cvp_packet_decode(buf, len - 1, &out) == CVP_ERR_LENGTH, "cut inside a person");
  EXPECT(cvp_packet_decode(buf, len + 1, &out) == CVP_ERR_LENGTH, "one byte extra");
  buf[0] = 2;
  EXPECT(cvp_packet_decode(buf, len, &out) == CVP_ERR_VERSION, "old v2 packet");
  buf[0] = CVP_PROTOCOL_VERSION;
  buf[22] = CVP_MAX_PEOPLE + 1u;
  EXPECT(cvp_packet_decode(buf, sizeof(buf), &out) == CVP_ERR_FIELD, "too many people");

  in.people.count = CVP_MAX_PEOPLE + 1u;
  EXPECT(cvp_packet_encode(&in, buf, sizeof(buf), &len) == CVP_ERR_FIELD, "encode too many");
  in = sample_packet();
  EXPECT(cvp_packet_encode(&in, buf, CVP_BODY_SIZE(2u) - 1u, &len) == CVP_ERR_BUFFER, "small buf");
}

static void test_pi_examples(void) {
  CvpPiParser p;
  CvpPeople m;
  memset(&p, 0, sizeof(p));
  EXPECT(feed(&p, k_one_person, sizeof(k_one_person), &m) == 1, "one person parsed");
  EXPECT(m.frame == 1234 && m.count == 1, "example frame/count");
  EXPECT(m.person[0].id == 3 && m.person[0].x_cm == 120 && m.person[0].y_cm == 345, "example pos");
  EXPECT(m.person[0].vx_cms == -10 && m.person[0].vy_cms == -95, "example vel");

  /* The payload must go over the air byte for byte. */
  CvpPeoplePacket pkt = sample_packet();
  pkt.people = m;
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  EXPECT(cvp_packet_encode(&pkt, buf, sizeof(buf), &len) == CVP_OK, "encode example");
  EXPECT(len == CVP_HEADER_SIZE + 12u, "example body size");
  EXPECT(memcmp(buf + CVP_HEADER_SIZE, k_one_person + 4, 12) == 0, "payload unchanged on air");

  EXPECT(feed(&p, k_nobody, sizeof(k_nobody), &m) == 1, "empty frame parsed");
  EXPECT(m.frame == 1235 && m.count == 0, "empty frame values");
  EXPECT(p.ok_count == 2, "ok count");

  /* The receiver must hand the car the same bytes the Pi sent. */
  uint8_t msg[CVP_PI_MAX_MESSAGE_SIZE];
  EXPECT(cvp_pi_message_encode(&pkt.people, msg, sizeof(msg)) == sizeof(k_one_person) &&
             memcmp(msg, k_one_person, sizeof(k_one_person)) == 0,
         "wrapped message matches example");
  EXPECT(cvp_pi_message_encode(&m, msg, sizeof(msg)) == sizeof(k_nobody) &&
             memcmp(msg, k_nobody, sizeof(k_nobody)) == 0,
         "wrapped empty message matches example");
  EXPECT(cvp_pi_message_encode(&pkt.people, msg, 16) == 0, "wrapped message too big");
}

static void test_pi_resync(void) {
  CvpPiParser p;
  CvpPeople m;
  uint8_t bad[sizeof(k_one_person)];
  memset(&p, 0, sizeof(p));

  /* Start mid-message, then stray sync bytes, then a good message. */
  const uint8_t noise[] = {0x59, 0x01, 0xF6, 0xA5, 0xA5};
  EXPECT(feed(&p, noise, sizeof(noise), &m) == 0, "noise ignored");
  EXPECT(feed(&p, k_nobody, sizeof(k_nobody), &m) == 1, "recovers after noise");

  memcpy(bad, k_one_person, sizeof(bad));
  bad[9] ^= 0x10;
  EXPECT(feed(&p, bad, sizeof(bad), &m) == 0 && p.bad_check_count == 1, "corrupt byte dropped");

  memcpy(bad, k_one_person, sizeof(bad));
  bad[2] = 0x02;
  EXPECT(feed(&p, bad, sizeof(bad), &m) == 0 && p.bad_version_count == 1, "unknown version");

  memcpy(bad, k_one_person, sizeof(bad));
  bad[3] = 0x0D;
  EXPECT(feed(&p, bad, sizeof(bad), &m) == 0 && p.bad_length_count == 1, "impossible length");

  /* Check byte is right but count (2) disagrees with length (one person). */
  memcpy(bad, k_one_person, sizeof(bad));
  bad[6] = 0x02;
  bad[16] ^= 0x01 ^ 0x02;
  EXPECT(feed(&p, bad, sizeof(bad), &m) == 0 && p.bad_length_count == 2, "count/length mismatch");

  EXPECT(feed(&p, k_one_person, sizeof(k_one_person), &m) == 1, "recovers after bad messages");
}

/** 18 people fit in ESP-NOW with our header and signature; 19 do not. */
static void test_pi_max_people(void) {
  CvpPiParser p;
  CvpPeople m;
  for (unsigned n = CVP_MAX_PEOPLE; n <= CVP_MAX_PEOPLE + 1u; n++) {
    uint8_t msg[8 + 9 * (CVP_MAX_PEOPLE + 1)];
    memset(msg, 0, sizeof(msg));
    msg[0] = CVP_PI_SYNC0;
    msg[1] = CVP_PI_SYNC1;
    msg[2] = CVP_PI_VERSION;
    msg[3] = (uint8_t)CVP_PEOPLE_SIZE(n);
    msg[6] = (uint8_t)n;
    msg[7 + 9 * n] = (uint8_t)n; /* XOR of an otherwise zero payload */
    memset(&p, 0, sizeof(p));
    int got = feed(&p, msg, 8 + 9 * n, &m);
    EXPECT(got == (n == CVP_MAX_PEOPLE ? 1 : 0), "max people boundary");
  }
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

static void test_signature_trailer(void) {
  CvpPeoplePacket in = sample_packet();
  uint8_t buf[CVP_MAX_PACKET_SIZE];
  size_t len = 0;
  cvp_packet_encode(&in, buf, sizeof(buf), &len);
  memset(buf + len, 0xab, CVP_SIGNATURE_SIZE);
  CvpPeoplePacket out;
  EXPECT(cvp_packet_decode(buf, len + CVP_SIGNATURE_SIZE, &out) == CVP_OK,
         "decode accepts signature trailer");
  EXPECT(out.sequence == in.sequence, "seq preserved with sig trailer");
}

static void test_sizes(void) {
  EXPECT(CVP_SIGNED_SIZE(0u) == 87u, "empty signed size");
  EXPECT(CVP_SIGNED_SIZE(6u) == 141u, "six people signed size");
  EXPECT(CVP_SIGNED_SIZE(CVP_MAX_PEOPLE) <= CVP_MAX_PACKET_SIZE, "max people fits");
  EXPECT(CVP_SIGNED_SIZE(CVP_MAX_PEOPLE + 1u) > CVP_MAX_PACKET_SIZE, "one more does not");
}

int main(void) {
  test_roundtrip();
  test_endianness_layout();
  test_malformed();
  test_sequence();
  test_pi_examples();
  test_pi_resync();
  test_pi_max_people();
  test_signature_trailer();
  test_sizes();
  if (g_failures == 0) {
    printf("All packet tests passed.\n");
    return 0;
  }
  printf("%d failure(s)\n", g_failures);
  return 1;
}
