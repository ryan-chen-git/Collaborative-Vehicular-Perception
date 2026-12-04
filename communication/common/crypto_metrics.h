/**
 * Crypto / auth performance and failure counters for CVP.
 * Timing uses esp_timer on-target; host tests use clock_gettime.
 */

#ifndef CVP_CRYPTO_METRICS_H
#define CVP_CRYPTO_METRICS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t sign_count;
  uint32_t sign_fail_count;
  uint64_t sign_latency_us_total;
  uint64_t sign_latency_us_max;
  uint64_t last_sign_latency_us;
  uint32_t verify_count;
  uint32_t verify_fail_count;
  uint64_t verify_latency_us_total;
  uint64_t verify_latency_us_max;
  uint64_t last_verify_latency_us;
  uint32_t replay_reject_count;
  uint32_t auth_reject_count;
  uint16_t last_signed_packet_size;
} CvpCryptoMetrics;

void cvp_crypto_metrics_reset(CvpCryptoMetrics *m);
CvpCryptoMetrics *cvp_crypto_metrics_get(void);

uint64_t cvp_crypto_time_us(void);

void cvp_crypto_metrics_record_sign(uint64_t latency_us, int success, uint16_t packet_size);
void cvp_crypto_metrics_record_verify(uint64_t latency_us, int success);
void cvp_crypto_metrics_record_replay_reject(void);
void cvp_crypto_metrics_record_auth_reject(void);

#ifdef __cplusplus
}
#endif

#endif /* CVP_CRYPTO_METRICS_H */
