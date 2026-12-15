# Pi to ESP32 message format (v1)

This document specifies the messages the Raspberry Pi sends to the stationary ESP32-C6, which forwards them over ESP-NOW to the ESP32-C6 on the moving robot. Each message lists the people the radar is tracking, with their position and velocity.

```
radar --USB--> Raspberry Pi --USB-C--> ESP32-C6 (stationary) ~~ESP-NOW~~> ESP32-C6 (robot) --> 3pi+
```

Status: in use since 2026-12-14. Pi side: `radar-pi/esp32.py`, used by `radar-pi/run.py --send` and `radar-pi/bridge_pi.py --send`. Transmitter side: `communication/common/pi_link.c`, which reports `PI_LINK status=up/down` with counts of good messages and of messages dropped for a bad version, length or check.

## 1. Physical link

- Cable: USB-C from a Raspberry Pi USB port to the SparkFun Qwiic Pocket ESP32-C6. The board's USB-C port connects to the ESP32-C6's built-in USB serial interface, so the board appears on the Pi as a serial port (expected `/dev/ttyACM0`). The cable also powers the board.
- The baud rate setting has no effect on a native USB serial port. Any value may be configured on either side.
- Fallback link, if USB causes problems: UART on 3.3 V logic at 115200 baud, 8N1, using three wires.

| ESP32-C6 board pin | Raspberry Pi 3 header pin |
|---|---|
| TX (IO16) | pin 10 (GPIO15, RXD) |
| RX (IO17) | pin 8 (GPIO14, TXD) |
| GND | pin 6 (GND) |

The message format is the same on both links.

## 2. Timing

- One message per radar frame that reaches the Pi. The radar produces a frame every 55 ms (about 18 per second). About a third of the frames are lost between the radar and the Pi, so about 12 messages per second arrive on average, with occasional gaps of 1 to 7 frames.
- A message is sent for every frame, including frames where nobody is tracked (`count` = 0). This acts as a heartbeat, so "nobody is there" can be told apart from "the link is down".
- Recommendation for the robot: if no message has arrived for 0.5 s, treat the pedestrian state as unknown and act cautiously.

## 3. Wrapper (Pi to stationary ESP32 only)

The USB serial link is a continuous byte stream, so each message is wrapped so the ESP32 can find where it starts and ends and check that it arrived intact. The stationary ESP32 removes the wrapper and sends only the payload over ESP-NOW.

| Offset | Size | Field | Value / meaning |
|---|---|---|---|
| 0 | 2 | sync | `0xA5 0x5A`. Marks the start of a message. Lets the receiver find the next message after starting mid-stream or after a bad byte. |
| 2 | 1 | version | `0x01` for this format. A receiver ignores messages with a version it does not know. |
| 3 | 1 | length | Number of payload bytes that follow, equal to 3 + 9 × count. |
| 4 | length | payload | See section 4. Forwarded over ESP-NOW unchanged. |
| 4 + length | 1 | check | XOR of all payload bytes. A message whose check does not match is dropped. |

Total size on the wire: 8 + 9 × count bytes.

## 4. Payload (what the robot receives)

All multi-byte fields are little-endian. The ESP32-C6 and the Pi are both little-endian, so the payload can be read directly into a packed C struct.

| Offset | Size | Field | Type | Unit | Meaning |
|---|---|---|---|---|---|
| 0 | 2 | frame | uint16 | radar frames | Radar frame number. Increases by 1 every 55 ms and wraps from 65535 to 0. Used to compute the time between messages (difference × 55 ms, including frames lost on the Pi), to detect skipped or repeated messages, and to discard stale ones. |
| 2 | 1 | count | uint8 | people | Number of person entries that follow. At most 6 with the current radar settings (`people_pi.cfg`). |
| 3 + 9k | 1 | id | uint8 | none | Track ID assigned by the radar's tracker. Stays the same for a person while they are tracked, so the robot can follow one person across messages. A new ID means a new or re-acquired track. |
| 4 + 9k | 2 | x | int16 | cm | Position along the road, measured from the start of the track. |
| 6 + 9k | 2 | y | int16 | cm | Position across the road, measured from its center line, positive to the left. |
| 8 + 9k | 2 | vx | int16 | cm/s | Velocity along x. |
| 10 + 9k | 2 | vy | int16 | cm/s | Velocity along y. |

(k = 0 … count − 1.)

- Payload size: 3 + 9 × count bytes. Six people take 57 bytes, within ESP-NOW's 250-byte limit.
- Range of int16 in cm: ±327.67 m at 1 cm resolution, finer than the radar's accuracy.

### Coordinate frame

Positions and velocities are in the shared road frame taped on the floor, not relative to the radar. The Pi converts them using the radar's position and facing direction in that frame (`run.py --at X Y HEADING`: X and Y in metres, HEADING in degrees counterclockwise from the road's +x axis). The robot's driving code must use the same frame and axes, so that pedestrian positions and the robot's own position can be compared directly.

The default is `--at 0.762 -0.25 0`: the origin is the start of the track on the road's center line, +x runs down the track (along the road), +y runs across the road to the left, and the radar sits 30 in (0.762 m) past the start and 25 cm right of the center line, facing down the track. A person on the center line therefore has y = 0, and a person 2 m in front of the radar and 0.5 m to its right is sent as x = 276 cm, y = -75 cm.

## 5. Example

Frame 1234, one person with ID 3 at x = 1.20 m, y = 3.45 m, moving at vx = −0.10 m/s, vy = −0.95 m/s:

```
A5 5A | 01 | 0C | D2 04 | 01 | 03 | 78 00 | 59 01 | F6 FF | A1 FF | A3
sync   ver  len  frame   cnt  id    x=120   y=345   vx=-10  vy=-95  check
```

- length `0x0C` = 12 = 3 + 9 × 1
- check `0xA3` = XOR of the 12 payload bytes `D2 04 01 03 78 00 59 01 F6 FF A1 FF`

A frame with nobody tracked (frame 1235):

```
A5 5A | 01 | 03 | D3 04 | 00 | D7
```

## 6. C definitions for the ESP32

```c
#include <stdint.h>

#pragma pack(push, 1)
typedef struct {
    uint8_t id;
    int16_t x, y;      // cm, road frame
    int16_t vx, vy;    // cm/s, road frame
} person_t;            // 9 bytes

typedef struct {
    uint16_t frame;    // radar frame number, 55 ms apart, wraps at 65535
    uint8_t  count;    // number of entries in p[]
    person_t p[];      // count entries
} people_msg_t;        // 3 + 9 * count bytes
#pragma pack(pop)
```

The transmitter's parser for the wrapper is `communication/common/pi_link.c`.

## 7. Decisions and open points

Decided:

- This layout is the one the transmitter firmware implements; no other layout is in use.
- Road frame: origin at the start of the track on the road's center line, x along the road, y across it. The radar's position in that frame is `RADAR_AT` in `radar-pi/run.py`.

Open:

- y positive to the left is the usual right-handed choice. The driving and trajectory code must use the same sign.
- More fields per person (for example height, track confidence, or moving/stopped) would mean version 2 on both sides.
