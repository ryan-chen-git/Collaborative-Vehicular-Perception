/**
 * Trusted transmitter public-key table for the receiver.
 *
 * Today: a single development sender (id=1). Future multi-transmitter support
 * is a matter of adding rows to the table (or loading from NVS/secure element)
 * without changing Verifier reaction logic.
 */

#ifndef CVP_TRUSTED_KEYS_H
#define CVP_TRUSTED_KEYS_H

#include <stdbool.h>
#include <stdint.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint8_t sender_id;
  uint8_t public_key[CVP_PUBLIC_KEY_SIZE];
} CvpTrustedKeyEntry;

/** Look up public key for sender_id. Returns false if unknown. */
bool cvp_trusted_key_lookup(uint8_t sender_id, uint8_t out_public_key[CVP_PUBLIC_KEY_SIZE]);

/** Number of provisioned trusted transmitters. */
unsigned cvp_trusted_key_count(void);

#ifdef __cplusplus
}
#endif

#endif /* CVP_TRUSTED_KEYS_H */
