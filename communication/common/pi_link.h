/**
 * Serial link from the Raspberry Pi to the stationary ESP32-C6 (format v1).
 *
 *   A5 5A | version (01) | length | payload (length bytes) | check
 *
 * payload is the people list in packet.h (3 + 9 * count bytes) and check is the
 * XOR of the payload bytes. The wrapper is removed here; the payload goes over
 * ESP-NOW unchanged, between our header and signature.
 *
 * The receiving ESP32 uses the same message to pass verified lists to the 3pi+
 * over UART (PololuLink.ulf), so both serial links speak one format.
 *
 * The XOR check only catches corruption. Authenticity starts at the Signer, so
 * whoever controls the Pi's USB cable is trusted.
 */

#ifndef CVP_PI_LINK_H
#define CVP_PI_LINK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CVP_PI_SYNC0 0xA5u
#define CVP_PI_SYNC1 0x5Au
#define CVP_PI_VERSION 0x01u
#define CVP_PI_WRAPPER_SIZE 5u /* sync, version, length, check */
#define CVP_PI_MAX_MESSAGE_SIZE (CVP_MAX_PEOPLE_SIZE + CVP_PI_WRAPPER_SIZE)

/** Parser state. Zero-initialize before first use. */
typedef struct {
  uint8_t state;
  uint8_t len;
  uint8_t got;
  uint8_t payload[CVP_MAX_PEOPLE_SIZE];
  uint32_t ok_count;
  uint32_t bad_version_count;
  uint32_t bad_length_count; /* includes messages with more than CVP_MAX_PEOPLE */
  uint32_t bad_check_count;
} CvpPiParser;

/**
 * Feed one byte. Returns true, and fills *out, when that byte completes a valid
 * message. Anything invalid is dropped and the parser looks for the next sync.
 */
bool cvp_pi_parser_push(CvpPiParser *p, uint8_t byte, CvpPeople *out);

/** Write one wrapped message. Returns its length, or 0 if it does not fit. */
size_t cvp_pi_message_encode(const CvpPeople *people, uint8_t *buf, size_t cap);

/**
 * Read whatever the Pi has sent, without blocking, until one message completes.
 * Returns true and fills *out if one did; call again for the next. Reads the
 * ESP32-C6's built-in USB serial port, which is also the console (logs go out,
 * Pi messages come in). Host builds always return false.
 */
bool cvp_pi_link_poll(CvpPiParser *p, CvpPeople *out);

#ifdef __cplusplus
}
#endif

#endif /* CVP_PI_LINK_H */
