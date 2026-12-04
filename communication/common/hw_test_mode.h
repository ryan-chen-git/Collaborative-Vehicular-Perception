/**
 * Transmitter hardware-validation attack / stress modes.
 *
 * Selection (compile-time):
 *   -DCVP_ENABLE_HW_TEST_MODES=1
 *   -DCVP_HW_TEST_MODE=<id>
 *
 * Mode IDs:
 *   0 NORMAL           (default) — authentic signed packets
 *   1 TAMPER_PAYLOAD   — flip a trajectory byte after signing
 *   2 TAMPER_SIGNATURE — flip a signature byte after signing
 *   3 REPLAY           — retransmit the first signed frame repeatedly
 *   4 WRONG_KEY        — sign with an alternate private key
 *   5 UNSIGNED         — send unsigned body (no signature)
 *
 * Non-NORMAL modes require CVP_ENABLE_HW_TEST_MODES. Production builds must
 * omit that flag so modes cannot be enabled accidentally.
 */

#ifndef CVP_HW_TEST_MODE_H
#define CVP_HW_TEST_MODE_H

#include <stddef.h>
#include <stdint.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CVP_HW_TEST_NORMAL 0
#define CVP_HW_TEST_TAMPER_PAYLOAD 1
#define CVP_HW_TEST_TAMPER_SIGNATURE 2
#define CVP_HW_TEST_REPLAY 3
#define CVP_HW_TEST_WRONG_KEY 4
#define CVP_HW_TEST_UNSIGNED 5

#if !defined(CVP_ENABLE_HW_TEST_MODES)
#  undef CVP_HW_TEST_MODE
#  define CVP_HW_TEST_MODE CVP_HW_TEST_NORMAL
#elif !defined(CVP_HW_TEST_MODE)
#  define CVP_HW_TEST_MODE CVP_HW_TEST_NORMAL
#endif

#if (CVP_HW_TEST_MODE != CVP_HW_TEST_NORMAL) && !defined(CVP_ENABLE_HW_TEST_MODES)
#  error "Non-NORMAL CVP_HW_TEST_MODE requires -DCVP_ENABLE_HW_TEST_MODES=1"
#endif

/** Active mode id (compile-time constant). */
static inline int cvp_hw_test_mode(void) { return (int)CVP_HW_TEST_MODE; }

/** Human-readable mode name for logs. */
const char *cvp_hw_test_mode_name(void);

/**
 * Apply the configured hardware test mode to a buffer that may already be
 * signed. May replace the buffer entirely (REPLAY / UNSIGNED / WRONG_KEY).
 *
 * Returns 0 on success (frame ready to send), non-zero to drop / reject.
 */
int cvp_hw_test_apply(uint8_t *buf, size_t buf_cap, size_t *inout_len);

#ifdef __cplusplus
}
#endif

#endif /* CVP_HW_TEST_MODE_H */
