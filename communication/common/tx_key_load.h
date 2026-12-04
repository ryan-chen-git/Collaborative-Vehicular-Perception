/**
 * Transmitter private-key loader.
 * Prefers keys/local_tx_private.h (gitignored); falls back to DEV-ONLY key.
 */

#ifndef CVP_TX_KEY_LOAD_H
#define CVP_TX_KEY_LOAD_H

#include "crypto.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Load the configured TX private key into ctx. Returns CVP_CRYPTO_OK. */
CvpCryptoStatus cvp_tx_load_signing_key(CvpCryptoContext *ctx);

#ifdef __cplusplus
}
#endif

#endif /* CVP_TX_KEY_LOAD_H */
