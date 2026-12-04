#include "packet.h"

#include <math.h>
#include <string.h>

/* Reasonable bounds for course pedestrian kinematics (TrajectoryTest scale). */
#define CVP_MAX_ABS_POS_M 1000.0f
#define CVP_MAX_ABS_VEL_MPS 20.0f
#define CVP_MAX_ABS_ACC_MPS2 20.0f

static void write_u16_le(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
}

static void write_u32_le(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xffu);
  p[1] = (uint8_t)((v >> 8) & 0xffu);
  p[2] = (uint8_t)((v >> 16) & 0xffu);
  p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void write_u64_le(uint8_t *p, uint64_t v) {
  for (int i = 0; i < 8; i++) {
    p[i] = (uint8_t)((v >> (8 * i)) & 0xffu);
  }
}

static void write_f32_le(uint8_t *p, float v) {
  uint32_t u;
  memcpy(&u, &v, sizeof(u));
  write_u32_le(p, u);
}

static uint16_t read_u16_le(const uint8_t *p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t read_u32_le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t read_u64_le(const uint8_t *p) {
  uint64_t v = 0;
  for (int i = 0; i < 8; i++) {
    v |= ((uint64_t)p[i]) << (8 * i);
  }
  return v;
}

static float read_f32_le(const uint8_t *p) {
  uint32_t u = read_u32_le(p);
  float f;
  memcpy(&f, &u, sizeof(f));
  return f;
}

bool cvp_pedestrian_fields_valid(const CvpPedestrianData *p) {
  if (p == NULL) {
    return false;
  }
  const float vals[6] = {p->position.x,     p->position.y, p->velocity.x,
                         p->velocity.y,     p->acceleration.x, p->acceleration.y};
  const float limits[6] = {CVP_MAX_ABS_POS_M, CVP_MAX_ABS_POS_M, CVP_MAX_ABS_VEL_MPS,
                           CVP_MAX_ABS_VEL_MPS, CVP_MAX_ABS_ACC_MPS2, CVP_MAX_ABS_ACC_MPS2};
  for (int i = 0; i < 6; i++) {
    if (!isfinite(vals[i]) || fabsf(vals[i]) > limits[i]) {
      return false;
    }
  }
  return true;
}

CvpPacketStatus cvp_packet_encode(const CvpTrajectoryPacket *pkt, uint8_t *out_buf,
                                  size_t out_cap, size_t *out_len) {
  if (pkt == NULL || out_buf == NULL || out_len == NULL) {
    return CVP_ERR_NULL;
  }
  if (out_cap < CVP_UNSIGNED_PAYLOAD_SIZE) {
    return CVP_ERR_BUFFER;
  }
  if (pkt->protocol_version != CVP_PROTOCOL_VERSION) {
    return CVP_ERR_VERSION;
  }
  if (!cvp_pedestrian_fields_valid(&pkt->pedestrian)) {
    return CVP_ERR_FIELD;
  }

  out_buf[0] = pkt->protocol_version;
  out_buf[1] = pkt->sender_id;
  /* Signer sets HAS_SIGNATURE before signing; encoder always clears it. */
  write_u16_le(&out_buf[2], pkt->flags & (uint16_t)~CVP_FLAG_HAS_SIGNATURE);
  write_u32_le(&out_buf[4], pkt->session_id);
  write_u32_le(&out_buf[8], pkt->sequence);
  write_u64_le(&out_buf[12], pkt->timestamp_ms);
  out_buf[20] = pkt->pedestrian_id;
  out_buf[21] = 0;
  write_f32_le(&out_buf[22], pkt->pedestrian.position.x);
  write_f32_le(&out_buf[26], pkt->pedestrian.position.y);
  write_f32_le(&out_buf[30], pkt->pedestrian.velocity.x);
  write_f32_le(&out_buf[34], pkt->pedestrian.velocity.y);
  write_f32_le(&out_buf[38], pkt->pedestrian.acceleration.x);
  write_f32_le(&out_buf[42], pkt->pedestrian.acceleration.y);

  *out_len = CVP_UNSIGNED_PAYLOAD_SIZE;
  return CVP_OK;
}

CvpPacketStatus cvp_packet_decode(const uint8_t *buf, size_t len, CvpTrajectoryPacket *out) {
  if (buf == NULL || out == NULL) {
    return CVP_ERR_NULL;
  }
  if (len < CVP_UNSIGNED_PAYLOAD_SIZE || len > CVP_MAX_PACKET_SIZE) {
    return CVP_ERR_LENGTH;
  }
  if (buf[0] != CVP_PROTOCOL_VERSION) {
    return CVP_ERR_VERSION;
  }

  memset(out, 0, sizeof(*out));
  out->protocol_version = buf[0];
  out->sender_id = buf[1];
  out->flags = read_u16_le(&buf[2]);
  out->session_id = read_u32_le(&buf[4]);
  out->sequence = read_u32_le(&buf[8]);
  out->timestamp_ms = read_u64_le(&buf[12]);
  out->pedestrian_id = buf[20];
  out->pedestrian.position.x = read_f32_le(&buf[22]);
  out->pedestrian.position.y = read_f32_le(&buf[26]);
  out->pedestrian.velocity.x = read_f32_le(&buf[30]);
  out->pedestrian.velocity.y = read_f32_le(&buf[34]);
  out->pedestrian.acceleration.x = read_f32_le(&buf[38]);
  out->pedestrian.acceleration.y = read_f32_le(&buf[42]);

  if (!cvp_pedestrian_fields_valid(&out->pedestrian)) {
    return CVP_ERR_FIELD;
  }
  return CVP_OK;
}

CvpPacketStatus cvp_packet_set_signature_flag(uint8_t *body, size_t body_len) {
  if (body == NULL) {
    return CVP_ERR_NULL;
  }
  if (body_len < CVP_UNSIGNED_PAYLOAD_SIZE) {
    return CVP_ERR_LENGTH;
  }
  uint16_t flags = read_u16_le(&body[2]);
  flags = (uint16_t)(flags | CVP_FLAG_HAS_SIGNATURE);
  write_u16_le(&body[2], flags);
  return CVP_OK;
}

CvpPacketStatus cvp_packet_append_signature(uint8_t *buf, size_t buf_cap, size_t body_len,
                                            const uint8_t signature[CVP_SIGNATURE_SIZE],
                                            size_t *out_len) {
  if (buf == NULL || signature == NULL || out_len == NULL) {
    return CVP_ERR_NULL;
  }
  if (body_len != CVP_UNSIGNED_PAYLOAD_SIZE) {
    return CVP_ERR_LENGTH;
  }
  if (buf_cap < CVP_SIGNED_PAYLOAD_SIZE) {
    return CVP_ERR_BUFFER;
  }
  memcpy(buf + body_len, signature, CVP_SIGNATURE_SIZE);
  *out_len = CVP_SIGNED_PAYLOAD_SIZE;
  return CVP_OK;
}

bool cvp_packet_is_signed_frame(const uint8_t *buf, size_t len) {
  if (buf == NULL || len < CVP_SIGNED_PAYLOAD_SIZE) {
    return false;
  }
  if (buf[0] != CVP_PROTOCOL_VERSION) {
    return false;
  }
  uint16_t flags = read_u16_le(&buf[2]);
  return (flags & CVP_FLAG_HAS_SIGNATURE) != 0;
}

CvpSeqStatus cvp_seq_tracker_update(CvpSeqTracker *tracker, uint8_t sender_id,
                                    uint32_t sequence) {
  if (tracker == NULL) {
    return CVP_SEQ_OUT_OF_ORDER;
  }

  if (!tracker->initialized || tracker->sender_id != sender_id) {
    tracker->sender_id = sender_id;
    tracker->last_sequence = sequence;
    tracker->initialized = true;
    tracker->ok_count++;
    return CVP_SEQ_OK;
  }

  if (sequence == tracker->last_sequence) {
    tracker->duplicate_count++;
    return CVP_SEQ_DUPLICATE;
  }

  if (sequence + 1u == tracker->last_sequence || sequence < tracker->last_sequence) {
    /* Treat large backward jumps as sender restart (prefer session_id instead). */
    if (tracker->last_sequence - sequence > 16u) {
      tracker->last_sequence = sequence;
      tracker->reset_count++;
      tracker->ok_count++;
      return CVP_SEQ_RESET;
    }
    tracker->out_of_order_count++;
    return CVP_SEQ_OUT_OF_ORDER;
  }

  if (sequence > tracker->last_sequence + 1u) {
    tracker->gap_count++;
    tracker->gap_total += (sequence - tracker->last_sequence - 1u);
    tracker->last_sequence = sequence;
    tracker->ok_count++;
    return CVP_SEQ_GAP;
  }

  tracker->last_sequence = sequence;
  tracker->ok_count++;
  return CVP_SEQ_OK;
}
