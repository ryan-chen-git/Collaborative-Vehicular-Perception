/**
 * CVP ESP-NOW wire protocol (authenticated v3).
 *
 * Carries the people list the Raspberry Pi sends over USB (see pi_link.h),
 * byte for byte, between a signed header and an Ed25519 signature.
 * Positions are centimetres and velocities cm/s in the shared taped road frame.
 *
 * Byte order: little-endian.
 * Timestamps: sender boot-relative milliseconds (esp_timer). NOT synchronized
 * across devices — do not compare TX and RX timestamps as absolute time.
 *
 * Layout (n = count, body = 23 + 9n bytes):
 *   [0]      u8   protocol_version   (CVP_PROTOCOL_VERSION = 3)
 *   [1]      u8   sender_id
 *   [2..3]   u16  flags              (bit0 = CVP_FLAG_HAS_SIGNATURE)
 *   [4..7]   u32  session_id         (monotonic epoch; see replay docs)
 *   [8..11]  u32  sequence
 *   [12..19] u64  timestamp_ms
 *   --- people payload, unchanged from the Pi (3 + 9n bytes) ---
 *   [20..21] u16  frame              (radar frame number, wraps at 65535)
 *   [22]     u8   count              (0 = nobody tracked; still sent)
 *   [23+9k]  u8   id                 (radar track ID)
 *   [24+9k]  i16  x                  (cm)
 *   [26+9k]  i16  y                  (cm)
 *   [28+9k]  i16  vx                 (cm/s)
 *   [30+9k]  i16  vy                 (cm/s)
 *   --- trailer ---
 *   [23+9n ..] u8[64] Ed25519 signature over the whole body
 *
 * Signature encoding: standard Ed25519 (RFC 8032) R || S, 64 bytes.
 * Signed size: 87 + 9n bytes. Six people = 141. At most 18 fit in ESP-NOW's
 * 250-byte limit.
 *
 * Only the serialized body bytes are signed — never raw C structs
 * (padding / alignment / endianness are unsafe to sign).
 */

#ifndef CVP_PACKET_H
#define CVP_PACKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CVP_PROTOCOL_VERSION 3u
#define CVP_HEADER_SIZE 20u
#define CVP_PEOPLE_FIXED_SIZE 3u /* frame + count */
#define CVP_PERSON_SIZE 9u
#define CVP_SIGNATURE_SIZE 64u
#define CVP_MAX_PACKET_SIZE 250u
#define CVP_MAX_PEOPLE 18u /* most that fit in 250 bytes with header + signature */

#define CVP_PEOPLE_SIZE(n) (CVP_PEOPLE_FIXED_SIZE + CVP_PERSON_SIZE * (n))
#define CVP_BODY_SIZE(n) (CVP_HEADER_SIZE + CVP_PEOPLE_SIZE(n))
#define CVP_SIGNED_SIZE(n) (CVP_BODY_SIZE(n) + CVP_SIGNATURE_SIZE)
#define CVP_MIN_BODY_SIZE CVP_BODY_SIZE(0u)
#define CVP_MAX_PEOPLE_SIZE CVP_PEOPLE_SIZE(CVP_MAX_PEOPLE)

#define CVP_FLAG_HAS_SIGNATURE 0x0001u

#define CVP_PUBLIC_KEY_SIZE 32u
#define CVP_PRIVATE_KEY_SIZE 64u /* Monocypher Ed25519 secret: seed||pk */
#define CVP_SEED_SIZE 32u

/** One tracked person, in the shared road frame. */
typedef struct {
  uint8_t id;
  int16_t x_cm;
  int16_t y_cm;
  int16_t vx_cms;
  int16_t vy_cms;
} CvpPerson;

/** The Pi's message: one radar frame and everyone tracked in it. */
typedef struct {
  uint16_t frame;
  uint8_t count;
  CvpPerson person[CVP_MAX_PEOPLE];
} CvpPeople;

typedef struct {
  uint8_t protocol_version;
  uint8_t sender_id;
  uint16_t flags;
  uint32_t session_id;
  uint32_t sequence;
  uint64_t timestamp_ms;
  CvpPeople people;
} CvpPeoplePacket;

/** Serialized wire buffer passed between PacketEncoder / Signer / ESPNowSender. */
typedef struct {
  uint16_t len;
  uint8_t data[CVP_MAX_PACKET_SIZE];
} CvpWireBuffer;

typedef enum {
  CVP_OK = 0,
  CVP_ERR_NULL = -1,
  CVP_ERR_BUFFER = -2,
  CVP_ERR_LENGTH = -3,
  CVP_ERR_VERSION = -4,
  CVP_ERR_FIELD = -5,
  CVP_ERR_SIGNATURE = -6,
  CVP_ERR_AUTH = -7,
  CVP_ERR_REPLAY = -8,
  CVP_ERR_SENDER = -9,
  CVP_ERR_CRYPTO = -10,
} CvpPacketStatus;

typedef enum {
  CVP_SEQ_OK = 0,
  CVP_SEQ_DUPLICATE = 1,
  CVP_SEQ_OUT_OF_ORDER = 2,
  CVP_SEQ_GAP = 3,
  CVP_SEQ_RESET = 4, /* legacy: large backward seq jump within a session */
} CvpSeqStatus;

typedef struct {
  uint8_t sender_id;
  uint32_t last_sequence;
  bool initialized;
  uint32_t ok_count;
  uint32_t duplicate_count;
  uint32_t out_of_order_count;
  uint32_t gap_count;
  uint32_t reset_count;
  uint32_t gap_total; /* sum of missing sequence numbers observed */
} CvpSeqTracker;

/** Write a bare people payload (3 + 9 * count bytes). */
CvpPacketStatus cvp_people_encode(const CvpPeople *people, uint8_t *buf, size_t cap, size_t *out_len);

/** Parse a bare people payload (3 + 9 * count bytes, exact length). */
CvpPacketStatus cvp_people_decode(const uint8_t *buf, size_t len, CvpPeople *out);

/**
 * Serialize packet into out_buf. Writes CVP_BODY_SIZE(count) bytes.
 * Clears CVP_FLAG_HAS_SIGNATURE in the encoded flags (Signer sets it later).
 * Returns CVP_OK or an error code.
 */
CvpPacketStatus cvp_packet_encode(const CvpPeoplePacket *pkt, uint8_t *out_buf, size_t out_cap,
                                  size_t *out_len);

/**
 * Decode a body, with or without its signature trailer. Rejects a wrong
 * version, too many people, and any length that does not match count.
 */
CvpPacketStatus cvp_packet_decode(const uint8_t *buf, size_t len, CvpPeoplePacket *out);

/**
 * Body length implied by the count field, or 0 if the buffer is not a v3
 * packet long enough to hold that body. Does not check the signature.
 */
size_t cvp_packet_body_len(const uint8_t *buf, size_t len);

/**
 * Append an Ed25519 signature to an already-encoded body.
 * Sets CVP_FLAG_HAS_SIGNATURE in the body flags before the caller signs;
 * use cvp_packet_set_signature_flag() then sign body, then this append.
 * Prefer cvp_crypto_sign_packet() in crypto.h for the full flow.
 */
CvpPacketStatus cvp_packet_set_signature_flag(uint8_t *body, size_t body_len);

CvpPacketStatus cvp_packet_append_signature(uint8_t *buf, size_t buf_cap, size_t body_len,
                                            const uint8_t signature[CVP_SIGNATURE_SIZE],
                                            size_t *out_len);

/** True if buffer is laid out as a signed v3 packet (exact length + flag). */
bool cvp_packet_is_signed_frame(const uint8_t *buf, size_t len);

/** Update per-sender sequence tracker. Returns classification for this sequence. */
CvpSeqStatus cvp_seq_tracker_update(CvpSeqTracker *tracker, uint8_t sender_id,
                                    uint32_t sequence);

#ifdef __cplusplus
}
#endif

#endif /* CVP_PACKET_H */
