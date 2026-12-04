#include "crypto_metrics.h"

#include <string.h>

#if defined(ESP_PLATFORM)
#include "esp_timer.h"
#else
#include <time.h>
#endif

static CvpCryptoMetrics s_metrics;

void cvp_crypto_metrics_reset(CvpCryptoMetrics *m) {
  if (m == NULL) {
    m = &s_metrics;
  }
  memset(m, 0, sizeof(*m));
}

CvpCryptoMetrics *cvp_crypto_metrics_get(void) { return &s_metrics; }

uint64_t cvp_crypto_time_us(void) {
#if defined(ESP_PLATFORM)
  return (uint64_t)esp_timer_get_time();
#else
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
    return 0;
  }
  return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)ts.tv_nsec / 1000ULL;
#endif
}

void cvp_crypto_metrics_record_sign(uint64_t latency_us, int success, uint16_t packet_size) {
  CvpCryptoMetrics *m = &s_metrics;
  m->last_sign_latency_us = latency_us;
  if (success) {
    m->sign_count++;
    m->sign_latency_us_total += latency_us;
    if (latency_us > m->sign_latency_us_max) {
      m->sign_latency_us_max = latency_us;
    }
    m->last_signed_packet_size = packet_size;
  } else {
    m->sign_fail_count++;
  }
}

void cvp_crypto_metrics_record_verify(uint64_t latency_us, int success) {
  CvpCryptoMetrics *m = &s_metrics;
  m->last_verify_latency_us = latency_us;
  if (success) {
    m->verify_count++;
    m->verify_latency_us_total += latency_us;
    if (latency_us > m->verify_latency_us_max) {
      m->verify_latency_us_max = latency_us;
    }
  } else {
    m->verify_fail_count++;
  }
}

void cvp_crypto_metrics_record_replay_reject(void) { s_metrics.replay_reject_count++; }

void cvp_crypto_metrics_record_auth_reject(void) { s_metrics.auth_reject_count++; }
