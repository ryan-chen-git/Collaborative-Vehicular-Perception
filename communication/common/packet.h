/**
 * CVP ESP-NOW wire protocol (authenticated v2).
 *
 * Trajectory payload matches TrajectoryTest PedestrianData:
 *   position/velocity/acceleration as Vector2D {x, y} in meters, m/s, m/s^2.
 * Coordinate frame: parked-vehicle / track frame from TrajectoryTest
 *   (x along vehicle path, y across the pedestrian crossing).
 *
 * Byte order: little-endian. Floats: IEEE-754 binary32.
 * Timestamps: sender boot-relative milliseconds (esp_timer). NOT synchronized
 * across devices — do not compare TX and RX timestamps as absolute time.
 *
 * Layout — signed body (46 bytes), then Ed25519 signature (64 bytes):
 *   [0]      u8   protocol_version   (CVP_PROTOCOL_VERSION = 2)
 *   [1]      u8   sender_id
 *   [2..3]   u16  flags              (bit0 = CVP_FLAG_HAS_SIGNATURE)
 *   [4..7]   u32  session_id         (monotonic epoch; see replay docs)
 *   [8..11]  u32  sequence
 *   [12..19] u64  timestamp_ms
 *   [20]     u8   pedestrian_id
 *   [21]     u8   reserved (=0)
 *   [22..25] f32  position.x
 *   [26..29] f32  position.y
 *   [30..33] f32  velocity.x
 *   [34..37] f32  velocity.y
 *   [38..41] f32  acceleration.x
 *   [42..45] f32  acceleration.y
 *   [46..109] u8[64] Ed25519 signature over bytes [0..45]
 *
 * Signature encoding: standard Ed25519 (RFC 8032) R || S, 64 bytes.
 * Total signed packet: 110 bytes (under ESP-NOW 250-byte practical limit).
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

#define CVP_PROTOCOL_VERSION 2u
#define CVP_UNSIGNED_PAYLOAD_SIZE 46u
#define CVP_SIGNATURE_SIZE 64u
#define CVP_SIGNED_PAYLOAD_SIZE (CVP_UNSIGNED_PAYLOAD_SIZE + CVP_SIGNATURE_SIZE)
#define CVP_MAX_PACKET_SIZE 250u

#define CVP_FLAG_HAS_SIGNATURE 0x0001u

#define CVP_PUBLIC_KEY_SIZE 32u
#define CVP_PRIVATE_KEY_SIZE 64u /* Monocypher Ed25519 secret: seed||pk */
#define CVP_SEED_SIZE 32u

/** Same layout as TrajectoryTest PedestrianData / Vector2D. */
typedef struct {
  float x;
  float y;
} CvpVector2D;

typedef struct {
  CvpVector2D position;
  CvpVector2D velocity;
  CvpVector2D acceleration;
} CvpPedestrianData;

typedef struct {
  uint8_t protocol_version;
  uint8_t sender_id;
  uint16_t flags;
  uint32_t session_id;
  uint32_t sequence;
  uint64_t timestamp_ms;
  uint8_t pedestrian_id;
  CvpPedestrianData pedestrian;
} CvpTrajectoryPacket;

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

/**
 * Serialize packet into out_buf. Writes exactly CVP_UNSIGNED_PAYLOAD_SIZE bytes.
 * Clears CVP_FLAG_HAS_SIGNATURE in the encoded flags (Signer sets it later).
 * Returns CVP_OK or an error code.
 */
CvpPacketStatus cvp_packet_encode(const CvpTrajectoryPacket *pkt, uint8_t *out_buf,
                                  size_t out_cap, size_t *out_len);

/**
 * Decode and validate the trajectory body. Accepts unsigned body length or a
 * longer buffer (signature trailer ignored). Rejects wrong version, short
 * buffers, and non-finite floats.
 */
CvpPacketStatus cvp_packet_decode(const uint8_t *buf, size_t len, CvpTrajectoryPacket *out);

/**
 * Append an Ed25519 signature to an already-encoded body.
 * Sets CVP_FLAG_HAS_SIGNATURE in the body flags before the caller signs;
 * use cvp_packet_set_signature_flag() then sign body, then this append.
 * Prefer cvp_packet_sign_body() in crypto.h for the full flow.
 */
CvpPacketStatus cvp_packet_set_signature_flag(uint8_t *body, size_t body_len);

CvpPacketStatus cvp_packet_append_signature(uint8_t *buf, size_t buf_cap, size_t body_len,
                                            const uint8_t signature[CVP_SIGNATURE_SIZE],
                                            size_t *out_len);

/** True if buffer looks like a signed v2 packet (length + flag). */
bool cvp_packet_is_signed_frame(const uint8_t *buf, size_t len);

/** Update per-sender sequence tracker. Returns classification for this sequence. */
CvpSeqStatus cvp_seq_tracker_update(CvpSeqTracker *tracker, uint8_t sender_id,
                                    uint32_t sequence);

/** Basic finite / magnitude checks aligned with TrajectoryTest units. */
bool cvp_pedestrian_fields_valid(const CvpPedestrianData *p);

#ifdef __cplusplus
}
#endif

#endif /* CVP_PACKET_H */
