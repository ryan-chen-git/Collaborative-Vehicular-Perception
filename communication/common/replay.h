/**
 * Replay protection for authenticated CVP packets.
 *
 * State machine (per sender_id):
 *   1. Cold start (no prior state): accept the first cryptographically valid
 *      packet and remember (session_id, sequence).
 *   2. Same session_id: accept only strictly increasing sequence numbers.
 *      Duplicates and stale (seq <= last) are rejected.
 *   3. New session_id: accept ONLY if session_id > last_session_id
 *      (monotonic epoch). Then reset sequence tracking for the new session.
 *      A lower or equal session_id is rejected as a possible replay of an
 *      older session — we do NOT treat "unseen session" alone as freshness.
 *
 * Transmitter duty: session_id must be a monotonic epoch across reboots
 * (NVS-backed counter via cvp_session_next_id). Random-only session IDs are
 * insufficient because a replayed old session could look "new".
 *
 * Guarantees (with monotonic TX sessions + in-RAM RX state):
 *   - Replayed packets from the current session are rejected.
 *   - Replayed packets from older sessions are rejected while RX stays up.
 *
 * Limitations:
 *   - RX reboot clears RAM state: the first valid signed packet after RX
 *     boot is accepted (could be a replay captured earlier). Stronger
 *     protection needs persistent last-(session,seq) in NVS and/or trusted
 *     time — not enabled by default.
 *   - Without monotonic TX session epochs, a TX reboot that rolls session_id
 *     backward will be rejected until session_id advances past the last seen.
 *   - Sequence gaps (loss) are allowed; only non-increasing seq is rejected.
 */

#ifndef CVP_REPLAY_H
#define CVP_REPLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  CVP_REPLAY_OK = 0,
  CVP_REPLAY_DUPLICATE = 1,
  CVP_REPLAY_STALE = 2,
  CVP_REPLAY_OLD_SESSION = 3,
  CVP_REPLAY_NEW_SESSION = 4, /* accepted: monotonic session advance */
  CVP_REPLAY_GAP = 5,         /* accepted: sequence skipped ahead */
} CvpReplayStatus;

typedef struct {
  uint8_t sender_id;
  uint32_t session_id;
  uint32_t last_sequence;
  bool initialized;
  uint32_t accept_count;
  uint32_t duplicate_count;
  uint32_t stale_count;
  uint32_t old_session_count;
  uint32_t new_session_count;
  uint32_t gap_count;
} CvpReplayTracker;

/** Initialize / clear tracker state. */
void cvp_replay_tracker_init(CvpReplayTracker *t);

/**
 * Apply replay rules for an already-authenticated packet.
 * Updates tracker counters. Returns status (OK / NEW_SESSION / GAP = accept).
 */
CvpReplayStatus cvp_replay_tracker_check(CvpReplayTracker *t, uint8_t sender_id,
                                         uint32_t session_id, uint32_t sequence);

/** True if status means the packet may be forwarded. */
bool cvp_replay_status_is_accept(CvpReplayStatus st);

/**
 * Allocate next monotonic session id (NVS-backed on ESP-IDF).
 * Host builds use an in-process counter starting at 1.
 */
int cvp_session_next_id(uint32_t *out_session_id);

#ifdef __cplusplus
}
#endif

#endif /* CVP_REPLAY_H */
