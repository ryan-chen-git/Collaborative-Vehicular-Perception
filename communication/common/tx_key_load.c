#include "tx_key_load.h"

/*
 * Key selection:
 *   1. Prefer keys/local_tx_private.h (gitignored, from generate_keys.sh).
 *   2. Fall back to committed DEV-ONLY keys only when CVP_ALLOW_DEV_KEYS=1.
 * Production builds must omit CVP_ALLOW_DEV_KEYS and provision local keys so
 * DEV material cannot be linked silently.
 */
#if defined(__has_include)
#  if __has_include("local_tx_private.h")
#    include "local_tx_private.h"
#    define CVP_TX_SK CVP_LOCAL_TX_PRIVATE_KEY
#  elif defined(CVP_ALLOW_DEV_KEYS)
#    include "dev_only_tx_private.h"
#    define CVP_TX_SK CVP_DEV_TX_PRIVATE_KEY
#    pragma message("CVP: linking DEV-ONLY transmitter private key (lab builds only)")
#  else
#    error "Missing keys/local_tx_private.h. Run communication/keys/generate_keys.sh, or build with -DCVP_ALLOW_DEV_KEYS=1 for lab DEV keys."
#  endif
#else
#  if defined(CVP_ALLOW_DEV_KEYS)
#    include "dev_only_tx_private.h"
#    define CVP_TX_SK CVP_DEV_TX_PRIVATE_KEY
#  else
#    error "Compiler lacks __has_include; provide local_tx_private.h or define CVP_ALLOW_DEV_KEYS."
#  endif
#endif

CvpCryptoStatus cvp_tx_load_signing_key(CvpCryptoContext *ctx) {
  if (ctx == NULL) {
    return CVP_CRYPTO_ERR_NULL;
  }
  CvpCryptoStatus st = cvp_crypto_init(ctx);
  if (st != CVP_CRYPTO_OK) {
    return st;
  }
  return cvp_crypto_load_private_key(ctx, CVP_TX_SK);
}
