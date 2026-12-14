#include "pi_link.h"

#if defined(ESP_PLATFORM)
#include "hal/usb_serial_jtag_ll.h"
#endif

enum { ST_SYNC0 = 0, ST_SYNC1, ST_VERSION, ST_LENGTH, ST_PAYLOAD, ST_CHECK };

/* A byte that fails a field may itself be the start of the next message. */
static uint8_t resync(uint8_t byte) { return byte == CVP_PI_SYNC0 ? ST_SYNC1 : ST_SYNC0; }

bool cvp_pi_parser_push(CvpPiParser *p, uint8_t byte, CvpPeople *out) {
  if (p == NULL || out == NULL) {
    return false;
  }
  switch (p->state) {
  case ST_SYNC0:
    p->state = resync(byte);
    return false;
  case ST_SYNC1:
    p->state = (byte == CVP_PI_SYNC1) ? ST_VERSION : resync(byte);
    return false;
  case ST_VERSION:
    if (byte != CVP_PI_VERSION) {
      p->bad_version_count++;
      p->state = resync(byte);
      return false;
    }
    p->state = ST_LENGTH;
    return false;
  case ST_LENGTH:
    if (byte < CVP_PEOPLE_FIXED_SIZE || byte > CVP_MAX_PEOPLE_SIZE ||
        (byte - CVP_PEOPLE_FIXED_SIZE) % CVP_PERSON_SIZE != 0) {
      p->bad_length_count++;
      p->state = resync(byte);
      return false;
    }
    p->len = byte;
    p->got = 0;
    p->state = ST_PAYLOAD;
    return false;
  case ST_PAYLOAD:
    p->payload[p->got++] = byte;
    if (p->got == p->len) {
      p->state = ST_CHECK;
    }
    return false;
  case ST_CHECK:
  default: {
    uint8_t x = 0;
    for (uint8_t i = 0; i < p->len; i++) {
      x ^= p->payload[i];
    }
    if (x != byte) {
      p->bad_check_count++;
      p->state = resync(byte);
      return false;
    }
    p->state = ST_SYNC0;
    if (cvp_people_decode(p->payload, p->len, out) != CVP_OK) {
      p->bad_length_count++; /* count disagrees with length */
      return false;
    }
    p->ok_count++;
    return true;
  }
  }
}

size_t cvp_pi_message_encode(const CvpPeople *people, uint8_t *buf, size_t cap) {
  size_t n = 0;
  if (buf == NULL || cap < CVP_PI_WRAPPER_SIZE ||
      cvp_people_encode(people, buf + 4, cap - CVP_PI_WRAPPER_SIZE, &n) != CVP_OK) {
    return 0;
  }
  buf[0] = CVP_PI_SYNC0;
  buf[1] = CVP_PI_SYNC1;
  buf[2] = CVP_PI_VERSION;
  buf[3] = (uint8_t)n;
  uint8_t x = 0;
  for (size_t i = 0; i < n; i++) {
    x ^= buf[4 + i];
  }
  buf[4 + n] = x;
  return n + CVP_PI_WRAPPER_SIZE;
}

#if defined(ESP_PLATFORM)
/* Bounds one poll so a babbling host cannot starve the other reactions. */
#define CVP_PI_MAX_BYTES_PER_POLL 1024

/* Polls the 64-byte hardware FIFO directly, as ESP-IDF's console does when no
 * USB driver is installed. When the FIFO is full the hardware holds the Pi off,
 * so polling late delays bytes but does not lose them. */
bool cvp_pi_link_poll(CvpPiParser *p, CvpPeople *out) {
  uint8_t byte;
  for (int i = 0; i < CVP_PI_MAX_BYTES_PER_POLL; i++) {
    if (usb_serial_jtag_ll_read_rxfifo(&byte, 1) != 1) {
      return false;
    }
    if (cvp_pi_parser_push(p, byte, out)) {
      return true;
    }
  }
  return false;
}
#else
bool cvp_pi_link_poll(CvpPiParser *p, CvpPeople *out) {
  (void)p;
  (void)out;
  return false;
}
#endif
