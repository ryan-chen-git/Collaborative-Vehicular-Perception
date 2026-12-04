#include "espnow_transport.h"

#include <inttypes.h>
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "nvs_flash.h"

static const char *TAG = "cvp_espnow";

static const uint8_t s_broadcast_mac[ESP_NOW_ETH_ALEN] = {0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
static QueueHandle_t s_rx_queue = NULL;
static CvpEspNowRxNotifyFn s_notify_fn = NULL;
static void *s_notify_ctx = NULL;
static uint32_t s_rx_overflow = 0;
static bool s_inited = false;

uint64_t cvp_espnow_time_ms(void) { return (uint64_t)(esp_timer_get_time() / 1000ULL); }

static void wifi_init(uint8_t channel) {
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&cfg));
  ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
  ESP_ERROR_CHECK(esp_wifi_start());
  ESP_ERROR_CHECK(esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE));
}

static void send_cb(const esp_now_send_info_t *tx_info, esp_now_send_status_t status) {
  (void)tx_info;
  if (status != ESP_NOW_SEND_SUCCESS) {
    ESP_LOGW(TAG, "esp_now_send cb status=%d (not delivery proof)", (int)status);
  }
}

static void recv_cb(const esp_now_recv_info_t *recv_info, const uint8_t *data, int len) {
  if (recv_info == NULL || data == NULL || len <= 0 || s_rx_queue == NULL) {
    return;
  }
  if ((size_t)len > CVP_MAX_PACKET_SIZE) {
    ESP_LOGW(TAG, "drop oversized frame len=%d", len);
    return;
  }

  CvpEspNowFrame frame;
  memset(&frame, 0, sizeof(frame));
  memcpy(frame.mac, recv_info->src_addr, ESP_NOW_ETH_ALEN);
  frame.len = (uint16_t)len;
  memcpy(frame.data, data, (size_t)len);

  if (xQueueSend(s_rx_queue, &frame, 0) != pdTRUE) {
    s_rx_overflow++;
    ESP_LOGW(TAG, "RX queue overflow (dropped=%" PRIu32 ")", s_rx_overflow);
    return;
  }

  if (s_notify_fn != NULL) {
    s_notify_fn(s_notify_ctx);
  }
}

int cvp_espnow_init(uint8_t channel) {
  if (s_inited) {
    return 0;
  }

  esp_err_t ret = nvs_flash_init();
  if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    ret = nvs_flash_init();
  }
  ESP_ERROR_CHECK(ret);

  wifi_init(channel);
  ESP_ERROR_CHECK(esp_now_init());
  ESP_ERROR_CHECK(esp_now_register_send_cb(send_cb));

  s_inited = true;
  ESP_LOGI(TAG, "ESP-NOW ready on channel %u", (unsigned)channel);
  return 0;
}

int cvp_espnow_add_broadcast_peer(void) {
  esp_now_peer_info_t peer;
  memset(&peer, 0, sizeof(peer));
  memcpy(peer.peer_addr, s_broadcast_mac, ESP_NOW_ETH_ALEN);
  peer.channel = 0; /* use current channel */
  peer.encrypt = false;
  peer.ifidx = WIFI_IF_STA;

  if (esp_now_is_peer_exist(s_broadcast_mac)) {
    return 0;
  }
  esp_err_t err = esp_now_add_peer(&peer);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "add broadcast peer failed: %s", esp_err_to_name(err));
    return (int)err;
  }
  return 0;
}

int cvp_espnow_send_broadcast(const uint8_t *data, size_t len) {
  if (data == NULL || len == 0 || len > CVP_MAX_PACKET_SIZE) {
    return -1;
  }
  esp_err_t err = esp_now_send(s_broadcast_mac, data, len);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "esp_now_send failed: %s", esp_err_to_name(err));
    return (int)err;
  }
  return 0;
}

int cvp_espnow_start_receiver(CvpEspNowRxNotifyFn notify_fn, void *notify_ctx) {
  s_notify_fn = notify_fn;
  s_notify_ctx = notify_ctx;

  if (s_rx_queue == NULL) {
    s_rx_queue = xQueueCreate(CVP_ESPNOW_RX_QUEUE_LEN, sizeof(CvpEspNowFrame));
    if (s_rx_queue == NULL) {
      ESP_LOGE(TAG, "RX queue create failed");
      return -1;
    }
  }

  esp_err_t err = esp_now_register_recv_cb(recv_cb);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "register recv cb failed: %s", esp_err_to_name(err));
    return (int)err;
  }
  return 0;
}

bool cvp_espnow_rx_pop(CvpEspNowFrame *out) {
  if (out == NULL || s_rx_queue == NULL) {
    return false;
  }
  return xQueueReceive(s_rx_queue, out, 0) == pdTRUE;
}

uint32_t cvp_espnow_rx_waiting(void) {
  if (s_rx_queue == NULL) {
    return 0;
  }
  return (uint32_t)uxQueueMessagesWaiting(s_rx_queue);
}

uint32_t cvp_espnow_rx_overflow_count(void) { return s_rx_overflow; }
