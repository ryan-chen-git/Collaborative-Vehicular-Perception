/**
 * Structured serial log helpers for hardware validation.
 *
 * Lines are single-line, space-separated key=value fields starting with "CVP".
 * Python analyzer (scripts/analyze_hw_logs.py) parses these lines.
 *
 * Do not derive one-way latency from TX/RX timestamps — clocks are unsynchronized.
 */

#ifndef CVP_LOG_H
#define CVP_LOG_H

#include <inttypes.h>
#include <stdio.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Finish a log line with the people list: "people=id:x:y:vx:vy;..." in cm and
 * cm/s, or "people=none".
 */
static inline void cvp_log_people(const CvpPeople *p) {
  if (p == NULL || p->count == 0) {
    printf(" people=none\n");
    return;
  }
  printf(" people=");
  for (unsigned k = 0; k < p->count && k < CVP_MAX_PEOPLE; k++) {
    const CvpPerson *q = &p->person[k];
    printf("%s%u:%d:%d:%d:%d", k ? ";" : "", (unsigned)q->id, (int)q->x_cm, (int)q->y_cm,
           (int)q->vx_cms, (int)q->vy_cms);
  }
  printf("\n");
}

/** Emit a TX transmit record after a frame is handed to ESP-NOW. */
static inline void cvp_log_tx_pkt(const CvpPeoplePacket *p, uint16_t size, uint64_t sign_us,
                                  const char *mode, const char *result, const char *reason) {
  printf("CVP side=TX event=TX_PKT sess=%" PRIu32 " seq=%" PRIu32 " t_ms=%" PRIu64
         " size=%u sign_us=%" PRIu64 " mode=%s result=%s reason=%s frame=%u count=%u",
         p->session_id, p->sequence, p->timestamp_ms, (unsigned)size, sign_us,
         mode ? mode : "NORMAL", result ? result : "SENT", reason ? reason : "none",
         (unsigned)p->people.frame, (unsigned)p->people.count);
  cvp_log_people(&p->people);
}

/** Emit an RX authentication decision (accept or reject). */
static inline void cvp_log_rx_auth(uint32_t session_id, uint32_t sequence, uint64_t timestamp_ms,
                                   uint16_t size, uint64_t verify_us, const char *result,
                                   const char *reason, uint32_t overflow, uint32_t replay_rej) {
  printf("CVP side=RX event=AUTH sess=%" PRIu32 " seq=%" PRIu32 " t_ms=%" PRIu64
         " size=%u verify_us=%" PRIu64 " result=%s reason=%s overflow=%" PRIu32
         " replay_rej=%" PRIu32 "\n",
         session_id, sequence, timestamp_ms, (unsigned)size, verify_us,
         result ? result : "REJECT", reason ? reason : "unknown", overflow, replay_rej);
}

/** Emit the decoded people list after successful auth+decode. */
static inline void cvp_log_rx_traj(const CvpPeoplePacket *p, uint32_t overflow) {
  if (p == NULL) {
    return;
  }
  printf("CVP side=RX event=TRAJ sess=%" PRIu32 " seq=%" PRIu32 " t_ms=%" PRIu64
         " sender=%u overflow=%" PRIu32 " frame=%u count=%u",
         p->session_id, p->sequence, p->timestamp_ms, (unsigned)p->sender_id, overflow,
         (unsigned)p->people.frame, (unsigned)p->people.count);
  cvp_log_people(&p->people);
}

#ifdef __cplusplus
}
#endif

#endif /* CVP_LOG_H */
