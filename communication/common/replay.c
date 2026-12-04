#include "replay.h"

#include <inttypes.h>
#include <string.h>

#include "crypto_metrics.h"

#if defined(ESP_PLATFORM)
#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"
static const char *TAG = "cvp_replay";
#endif

void cvp_replay_tracker_init(CvpReplayTracker *t) {
  if (t == NULL) {
    return;
  }
  memset(t, 0, sizeof(*t));
}

bool cvp_replay_status_is_accept(CvpReplayStatus st) {
  return st == CVP_REPLAY_OK || st == CVP_REPLAY_NEW_SESSION || st == CVP_REPLAY_GAP;
}

CvpReplayStatus cvp_replay_tracker_check(CvpReplayTracker *t, uint8_t sender_id,
                                         uint32_t session_id, uint32_t sequence) {
  if (t == NULL) {
    return CVP_REPLAY_STALE;
  }

  /* Cold start: accept first authentic packet for this tracker slot. */
  if (!t->initialized || t->sender_id != sender_id) {
    t->sender_id = sender_id;
    t->session_id = session_id;
    t->last_sequence = sequence;
    t->initialized = true;
    t->accept_count++;
    return CVP_REPLAY_OK;
  }

  if (session_id < t->session_id) {
    t->old_session_count++;
    cvp_crypto_metrics_record_replay_reject();
    return CVP_REPLAY_OLD_SESSION;
  }

  if (session_id > t->session_id) {
    /* Monotonic session advance — treat as TX restart with fresh epoch. */
    t->session_id = session_id;
    t->last_sequence = sequence;
    t->new_session_count++;
    t->accept_count++;
    return CVP_REPLAY_NEW_SESSION;
  }

  /* Same session: require strictly increasing sequence. */
  if (sequence == t->last_sequence) {
    t->duplicate_count++;
    cvp_crypto_metrics_record_replay_reject();
    return CVP_REPLAY_DUPLICATE;
  }
  if (sequence < t->last_sequence) {
    t->stale_count++;
    cvp_crypto_metrics_record_replay_reject();
    return CVP_REPLAY_STALE;
  }

  CvpReplayStatus st = CVP_REPLAY_OK;
  if (sequence > t->last_sequence + 1u) {
    t->gap_count++;
    st = CVP_REPLAY_GAP;
  }
  t->last_sequence = sequence;
  t->accept_count++;
  return st;
}

#if defined(ESP_PLATFORM)
int cvp_session_next_id(uint32_t *out_session_id) {
  if (out_session_id == NULL) {
    return -1;
  }

  /* Ensure NVS is ready (espnow_transport also inits it; safe to retry). */
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "nvs init failed (%s); session_id=1 fallback", esp_err_to_name(err));
    *out_session_id = 1;
    return -1;
  }

  nvs_handle_t h;
  err = nvs_open("cvp", NVS_READWRITE, &h);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "nvs_open failed (%s); session_id=1 fallback", esp_err_to_name(err));
    *out_session_id = 1;
    return -1;
  }

  uint32_t epoch = 0;
  err = nvs_get_u32(h, "sess", &epoch);
  if (err == ESP_ERR_NVS_NOT_FOUND) {
    epoch = 0;
  } else if (err != ESP_OK) {
    nvs_close(h);
    *out_session_id = 1;
    return -1;
  }

  if (epoch == UINT32_MAX) {
    epoch = 1; /* wrap; documented limitation */
  } else {
    epoch++;
  }

  err = nvs_set_u32(h, "sess", epoch);
  if (err == ESP_OK) {
    err = nvs_commit(h);
  }
  nvs_close(h);

  *out_session_id = epoch;
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "nvs write failed (%s); using ephemeral session %" PRIu32,
             esp_err_to_name(err), epoch);
    return -1;
  }
  ESP_LOGI(TAG, "session_id=%" PRIu32, epoch);
  return 0;
}
#else
int cvp_session_next_id(uint32_t *out_session_id) {
  static uint32_t s_host_epoch = 0;
  if (out_session_id == NULL) {
    return -1;
  }
  if (s_host_epoch == UINT32_MAX) {
    s_host_epoch = 1;
  } else {
    s_host_epoch++;
  }
  *out_session_id = s_host_epoch;
  return 0;
}
#endif
