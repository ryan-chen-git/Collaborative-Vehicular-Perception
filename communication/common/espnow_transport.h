/**
 * Thin ESP-IDF ESP-NOW helpers shared by transmitter and receiver LF apps.
 * Keep Wi-Fi / ESP-NOW details out of reactor reaction bodies where practical.
 */

#ifndef CVP_ESPNOW_TRANSPORT_H
#define CVP_ESPNOW_TRANSPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "packet.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifndef CVP_ESPNOW_CHANNEL
#define CVP_ESPNOW_CHANNEL 6
#endif

#define CVP_ESPNOW_RX_QUEUE_LEN 8

typedef struct {
  uint8_t mac[6];
  uint16_t len;
  uint8_t data[CVP_MAX_PACKET_SIZE];
} CvpEspNowFrame;

typedef void (*CvpEspNowRxNotifyFn)(void *ctx);

/** Initialize NVS, Wi-Fi STA, channel, and ESP-NOW. Returns 0 on success. */
int cvp_espnow_init(uint8_t channel);

/** Register broadcast peer FF:FF:FF:FF:FF:FF without encryption. */
int cvp_espnow_add_broadcast_peer(void);

/** Send raw bytes to the broadcast peer. Returns 0 on success. */
int cvp_espnow_send_broadcast(const uint8_t *data, size_t len);

/**
 * Enable receive path: copies frames into a bounded FreeRTOS queue and
 * optionally invokes notify_fn. notify_fn runs on the Wi-Fi task: do not
 * schedule a reactor-uc physical action from it (its ESP-IDF mutex asserts
 * when used from another task). Pass NULL and poll cvp_espnow_rx_pop().
 */
int cvp_espnow_start_receiver(CvpEspNowRxNotifyFn notify_fn, void *notify_ctx);

/** Non-blocking pop from the RX queue. Returns true if a frame was copied. */
bool cvp_espnow_rx_pop(CvpEspNowFrame *out);

/** Number of frames currently waiting in the RX queue. */
uint32_t cvp_espnow_rx_waiting(void);

/** Number of frames dropped because the RX queue was full. */
uint32_t cvp_espnow_rx_overflow_count(void);

/** Boot-relative milliseconds (esp_timer). */
uint64_t cvp_espnow_time_ms(void);

#ifdef __cplusplus
}
#endif

#endif /* CVP_ESPNOW_TRANSPORT_H */
