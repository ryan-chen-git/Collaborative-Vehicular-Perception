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

/** Emit a TX transmit record after a frame is handed to ESP-NOW. */
static inline void cvp_log_tx_pkt(uint32_t session_id, uint32_t sequence, uint64_t timestamp_ms,
                                  uint16_t size, uint64_t sign_us, const char *mode,
                                  const char *result, const char *reason,
                                  const CvpPedestrianData *ped) {
  printf("CVP side=TX event=TX_PKT sess=%" PRIu32 " seq=%" PRIu32 " t_ms=%" PRIu64
         " size=%u sign_us=%" PRIu64 " mode=%s result=%s reason=%s"
         " pos_x=%.3f pos_y=%.3f vel_x=%.3f vel_y=%.3f acc_x=%.3f acc_y=%.3f\n",
         session_id, sequence, timestamp_ms, (unsigned)size, sign_us, mode ? mode : "NORMAL",
         result ? result : "SENT", reason ? reason : "none", ped ? ped->position.x : 0.f,
         ped ? ped->position.y : 0.f, ped ? ped->velocity.x : 0.f, ped ? ped->velocity.y : 0.f,
         ped ? ped->acceleration.x : 0.f, ped ? ped->acceleration.y : 0.f);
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

/** Emit decoded trajectory after successful auth+decode. */
static inline void cvp_log_rx_traj(const CvpTrajectoryPacket *p, uint32_t overflow) {
  if (p == NULL) {
    return;
  }
  printf("CVP side=RX event=TRAJ sess=%" PRIu32 " seq=%" PRIu32 " t_ms=%" PRIu64
         " sender=%u ped=%u overflow=%" PRIu32
         " pos_x=%.3f pos_y=%.3f vel_x=%.3f vel_y=%.3f acc_x=%.3f acc_y=%.3f\n",
         p->session_id, p->sequence, p->timestamp_ms, (unsigned)p->sender_id,
         (unsigned)p->pedestrian_id, overflow, p->pedestrian.position.x, p->pedestrian.position.y,
         p->pedestrian.velocity.x, p->pedestrian.velocity.y, p->pedestrian.acceleration.x,
         p->pedestrian.acceleration.y);
}

#ifdef __cplusplus
}
#endif

#endif /* CVP_LOG_H */
