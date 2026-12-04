#include "trusted_keys.h"

#include <string.h>

/*
 * Trusted public keys only — never include transmitter private key headers here.
 *
 *   1. Prefer keys/local_rx_trusted.h (gitignored).
 *   2. Fall back to DEV-ONLY public key only when CVP_ALLOW_DEV_KEYS=1.
 */
#if defined(__has_include)
#  if __has_include("local_rx_trusted.h")
#    include "local_rx_trusted.h"
#    define CVP_TRUSTED_PK CVP_LOCAL_TX_PUBLIC_KEY
#    define CVP_TRUSTED_SENDER CVP_TX_SENDER_ID_DEFAULT
#  elif defined(CVP_ALLOW_DEV_KEYS)
#    include "dev_only_rx_trusted.h"
#    define CVP_TRUSTED_PK CVP_DEV_TX_PUBLIC_KEY
#    define CVP_TRUSTED_SENDER CVP_TX_SENDER_ID_DEFAULT
#    pragma message("CVP: linking DEV-ONLY trusted public key (lab builds only)")
#  else
#    error "Missing keys/local_rx_trusted.h. Run communication/keys/generate_keys.sh, or build with -DCVP_ALLOW_DEV_KEYS=1 for lab DEV keys."
#  endif
#else
#  if defined(CVP_ALLOW_DEV_KEYS)
#    include "dev_only_rx_trusted.h"
#    define CVP_TRUSTED_PK CVP_DEV_TX_PUBLIC_KEY
#    define CVP_TRUSTED_SENDER CVP_TX_SENDER_ID_DEFAULT
#  else
#    error "Compiler lacks __has_include; provide local_rx_trusted.h or define CVP_ALLOW_DEV_KEYS."
#  endif
#endif

bool cvp_trusted_key_lookup(uint8_t sender_id, uint8_t out_public_key[CVP_PUBLIC_KEY_SIZE]) {
  if (out_public_key == NULL) {
    return false;
  }
  if (sender_id != CVP_TRUSTED_SENDER) {
    return false;
  }
  memcpy(out_public_key, CVP_TRUSTED_PK, CVP_PUBLIC_KEY_SIZE);
  return true;
}

unsigned cvp_trusted_key_count(void) { return 1u; }
