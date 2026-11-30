/**
 * CVP ESP-NOW wire protocol (unsigned baseline).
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
 * Layout (42-byte unsigned payload):
 *   [0]      u8   protocol_version   (CVP_PROTOCOL_VERSION)
 *   [1]      u8   sender_id
 *   [2..3]   u16  flags              (bit0 reserved for future signature)
 *   [4..7]   u32  sequence
 *   [8..15]  u64  timestamp_ms
 *   [16]     u8   pedestrian_id
 *   [17]     u8   reserved (=0)
 *   [18..21] f32  position.x
 *   [22..25] f32  position.y
 *   [26..29] f32  velocity.x
 *   [30..33] f32  velocity.y
 *   [34..37] f32  acceleration.x
 *   [38..41] f32  acceleration.y
 *
 * Future Ed25519 signature (64 bytes) appends after offset 42 → 106 bytes total.
 * ESP-NOW practical max for broad compatibility: 250 bytes.
 */

#ifndef CVP_PACKET_H
#define CVP_PACKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CVP_PROTOCOL_VERSION 1u
#define CVP_UNSIGNED_PAYLOAD_SIZE 42u
#define CVP_SIGNATURE_SIZE 64u
#define CVP_SIGNED_PAYLOAD_SIZE (CVP_UNSIGNED_PAYLOAD_SIZE + CVP_SIGNATURE_SIZE)
#define CVP_MAX_PACKET_SIZE 250u

#define CVP_FLAG_HAS_SIGNATURE 0x0001u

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
  uint32_t sequence;
  uint64_t timestamp_ms;
  uint8_t pedestrian_id;
  CvpPedestrianData pedestrian;
} CvpTrajectoryPacket;

/** Serialized wire buffer passed between PacketEncoder and ESPNowSender. */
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
} CvpPacketStatus;

typedef enum {
  CVP_SEQ_OK = 0,
  CVP_SEQ_DUPLICATE = 1,
  CVP_SEQ_OUT_OF_ORDER = 2,
  CVP_SEQ_GAP = 3,
  CVP_SEQ_RESET = 4, /* sender restarted or wrapped (seq << last) */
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
 * Returns CVP_OK or an error code.
 */
CvpPacketStatus cvp_packet_encode(const CvpTrajectoryPacket *pkt, uint8_t *out_buf,
                                  size_t out_cap, size_t *out_len);

/**
 * Decode and validate. Rejects wrong version, short buffers, and non-finite floats.
 * Signature bytes (if present) are ignored by this unsigned decoder.
 */
CvpPacketStatus cvp_packet_decode(const uint8_t *buf, size_t len, CvpTrajectoryPacket *out);

/** Update per-sender sequence tracker. Returns classification for this sequence. */
CvpSeqStatus cvp_seq_tracker_update(CvpSeqTracker *tracker, uint8_t sender_id,
                                    uint32_t sequence);

/** Basic finite / magnitude checks aligned with TrajectoryTest units. */
bool cvp_pedestrian_fields_valid(const CvpPedestrianData *p);

#ifdef __cplusplus
}
#endif

#endif /* CVP_PACKET_H */
