#include "packet.h"

#include <string.h>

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

/* Values above INT16_MAX are negative (two's complement on the wire). */
static int16_t read_i16_le(const uint8_t *p) {
  int32_t v = (int32_t)read_u16_le(p);
  return (int16_t)(v > 32767 ? v - 65536 : v);
}

CvpPacketStatus cvp_people_encode(const CvpPeople *people, uint8_t *buf, size_t cap,
                                  size_t *out_len) {
  if (people == NULL || buf == NULL || out_len == NULL) {
    return CVP_ERR_NULL;
  }
  if (people->count > CVP_MAX_PEOPLE) {
    return CVP_ERR_FIELD;
  }
  if (cap < CVP_PEOPLE_SIZE(people->count)) {
    return CVP_ERR_BUFFER;
  }
  write_u16_le(&buf[0], people->frame);
  buf[2] = people->count;
  for (uint8_t k = 0; k < people->count; k++) {
    uint8_t *e = &buf[CVP_PEOPLE_SIZE(k)];
    e[0] = people->person[k].id;
    write_u16_le(&e[1], (uint16_t)people->person[k].x_cm);
    write_u16_le(&e[3], (uint16_t)people->person[k].y_cm);
    write_u16_le(&e[5], (uint16_t)people->person[k].vx_cms);
    write_u16_le(&e[7], (uint16_t)people->person[k].vy_cms);
  }
  *out_len = CVP_PEOPLE_SIZE(people->count);
  return CVP_OK;
}

CvpPacketStatus cvp_people_decode(const uint8_t *buf, size_t len, CvpPeople *out) {
  if (buf == NULL || out == NULL) {
    return CVP_ERR_NULL;
  }
  if (len < CVP_PEOPLE_FIXED_SIZE) {
    return CVP_ERR_LENGTH;
  }
  const uint8_t count = buf[2];
  if (count > CVP_MAX_PEOPLE) {
    return CVP_ERR_FIELD;
  }
  if (len != CVP_PEOPLE_SIZE(count)) {
    return CVP_ERR_LENGTH;
  }

  memset(out, 0, sizeof(*out));
  out->frame = read_u16_le(&buf[0]);
  out->count = count;
  for (uint8_t k = 0; k < count; k++) {
    const uint8_t *e = &buf[CVP_PEOPLE_SIZE(k)];
    out->person[k].id = e[0];
    out->person[k].x_cm = read_i16_le(&e[1]);
    out->person[k].y_cm = read_i16_le(&e[3]);
    out->person[k].vx_cms = read_i16_le(&e[5]);
    out->person[k].vy_cms = read_i16_le(&e[7]);
  }
  return CVP_OK;
}

CvpPacketStatus cvp_packet_encode(const CvpPeoplePacket *pkt, uint8_t *out_buf, size_t out_cap,
                                  size_t *out_len) {
  if (pkt == NULL || out_buf == NULL || out_len == NULL) {
    return CVP_ERR_NULL;
  }
  if (pkt->protocol_version != CVP_PROTOCOL_VERSION) {
    return CVP_ERR_VERSION;
  }
  if (pkt->people.count > CVP_MAX_PEOPLE) {
    return CVP_ERR_FIELD;
  }
  if (out_cap < CVP_BODY_SIZE(pkt->people.count)) {
    return CVP_ERR_BUFFER;
  }

  out_buf[0] = pkt->protocol_version;
  out_buf[1] = pkt->sender_id;
  /* Signer sets HAS_SIGNATURE before signing; encoder always clears it. */
  write_u16_le(&out_buf[2], pkt->flags & (uint16_t)~CVP_FLAG_HAS_SIGNATURE);
  write_u32_le(&out_buf[4], pkt->session_id);
  write_u32_le(&out_buf[8], pkt->sequence);
  write_u64_le(&out_buf[12], pkt->timestamp_ms);
  size_t people_len = 0;
  const CvpPacketStatus st = cvp_people_encode(&pkt->people, &out_buf[CVP_HEADER_SIZE],
                                               out_cap - CVP_HEADER_SIZE, &people_len);
  if (st != CVP_OK) {
    return st;
  }
  *out_len = CVP_HEADER_SIZE + people_len;
  return CVP_OK;
}

size_t cvp_packet_body_len(const uint8_t *buf, size_t len) {
  if (buf == NULL || len < CVP_MIN_BODY_SIZE || len > CVP_MAX_PACKET_SIZE) {
    return 0;
  }
  if (buf[0] != CVP_PROTOCOL_VERSION || buf[22] > CVP_MAX_PEOPLE) {
    return 0;
  }
  const size_t body_len = CVP_BODY_SIZE(buf[22]);
  return (body_len <= len) ? body_len : 0;
}

CvpPacketStatus cvp_packet_decode(const uint8_t *buf, size_t len, CvpPeoplePacket *out) {
  if (buf == NULL || out == NULL) {
    return CVP_ERR_NULL;
  }
  if (len < CVP_MIN_BODY_SIZE || len > CVP_MAX_PACKET_SIZE) {
    return CVP_ERR_LENGTH;
  }
  if (buf[0] != CVP_PROTOCOL_VERSION) {
    return CVP_ERR_VERSION;
  }
  if (buf[22] > CVP_MAX_PEOPLE) {
    return CVP_ERR_FIELD;
  }
  const size_t body_len = cvp_packet_body_len(buf, len);
  if (body_len == 0 || (len != body_len && len != body_len + CVP_SIGNATURE_SIZE)) {
    return CVP_ERR_LENGTH;
  }

  memset(out, 0, sizeof(*out));
  out->protocol_version = buf[0];
  out->sender_id = buf[1];
  out->flags = read_u16_le(&buf[2]);
  out->session_id = read_u32_le(&buf[4]);
  out->sequence = read_u32_le(&buf[8]);
  out->timestamp_ms = read_u64_le(&buf[12]);
  return cvp_people_decode(&buf[CVP_HEADER_SIZE], body_len - CVP_HEADER_SIZE, &out->people);
}

CvpPacketStatus cvp_packet_set_signature_flag(uint8_t *body, size_t body_len) {
  if (body == NULL) {
    return CVP_ERR_NULL;
  }
  if (body_len < CVP_MIN_BODY_SIZE || cvp_packet_body_len(body, body_len) != body_len) {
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
  if (body_len < CVP_MIN_BODY_SIZE || cvp_packet_body_len(buf, body_len) != body_len) {
    return CVP_ERR_LENGTH;
  }
  if (buf_cap < body_len + CVP_SIGNATURE_SIZE) {
    return CVP_ERR_BUFFER;
  }
  memcpy(buf + body_len, signature, CVP_SIGNATURE_SIZE);
  *out_len = body_len + CVP_SIGNATURE_SIZE;
  return CVP_OK;
}

bool cvp_packet_is_signed_frame(const uint8_t *buf, size_t len) {
  const size_t body_len = cvp_packet_body_len(buf, len);
  if (body_len == 0 || len != body_len + CVP_SIGNATURE_SIZE) {
    return false;
  }
  return (read_u16_le(&buf[2]) & CVP_FLAG_HAS_SIGNATURE) != 0;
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
