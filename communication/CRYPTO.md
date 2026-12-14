# Authenticated ESP-NOW trajectory broadcast

## Architecture

**Transmitter**

```text
TrajectorySource -> PacketEncoder -> Signer -> ESPNowSender
```

**Receiver**

```text
ESPNowReceiver -> Verifier -> PacketDecoder -> TrajectoryOutput
                 \-> auth_reject --------------^
PacketDecoder.reject -------------------------> TrajectoryOutput.reject
PacketDecoder.packet -------------------------> PololuLink (UART to the car)
```

Wi-Fi callbacks only enqueue frames; `ESPNowReceiver` polls the queue on a 10 ms timer. Ed25519
sign/verify run inside LF reactions (`Signer` / `Verifier`).

## Input from the Raspberry Pi

With `CVP_TX_SOURCE=PI`, `TrajectorySource` reads the Pi-to-ESP32 message format
(v1) from the board's USB serial port: `A5 5A | 01 | length | payload | XOR check`.
`common/pi_link.c` removes that wrapper. One valid message produces one signed
packet, including messages with nobody in them. Nothing is sent while the Pi is
silent. The default, `SIM`, simulates four pedestrians every 100 ms.

The XOR check only catches corruption. Signing starts on the transmitting ESP32,
so the Pi and its USB cable are trusted.

Logs go out on the same USB port, so the Pi must read and discard them.

## Packet format (v3)

`n` is the number of people. The payload is the Pi's, byte for byte.

| Offset | Size | Field |
|--------|------|-------|
| 0 | 1 | `protocol_version` (=3) |
| 1 | 1 | `sender_id` |
| 2 | 2 | `flags` (bit0 = has signature) |
| 4 | 4 | `session_id` (monotonic epoch) |
| 8 | 4 | `sequence` |
| 12 | 8 | `timestamp_ms` |
| 20 | 2 | `frame` (radar frame number, wraps at 65535) |
| 22 | 1 | `count` (= n, may be 0) |
| 23 | 9n | per person: `id` u8, `x` `y` i16 (cm), `vx` `vy` i16 (cm/s) |
| 23+9n | 64 | Ed25519 signature over bytes `[0..22+9n]` |

**Signed packet size: 87 + 9n bytes** (141 for six people). ESP-NOW's 250-byte
limit allows at most 18 people. v2 packets are rejected, so both boards need
v3 firmware.

Coordinates are in the shared taped road frame; the Pi converts before sending.

The receiver logs `event=PEOPLE_STATE status=unknown` once no valid packet has
arrived for 0.5 s. That is different from `count=0`, which means the radar is
working and sees nobody.

Signature encoding: RFC 8032 Ed25519 `R || S` (64 bytes). Library: Monocypher
4.0.2 (`crypto_ed25519_sign` / `crypto_ed25519_check`).

## Output to the Pololu 3pi+

`PololuLink` forwards each verified people list over UART, wrapped exactly like the
Pi's message (`A5 5A | 01 | length | payload | XOR check`).

| ESP32 | 3pi+ 2040 |
|---|---|
| `16 (TX)` | `GP29` (UART0 RX) |
| `GND` | `GND` |

115200 baud, 8N1, 3.3 V. `TrajectoryTest/TrajectoryCARModule.lf` reads it. After
0.5 s without a message the car drives no faster than its caution speed, and a car
that has stopped for someone stays stopped until messages return. This cable is not
authenticated.

## Replay protection

See `common/replay.h`. Summary:

- Same session: strictly increasing `sequence`.
- New session: accepted only if `session_id > last_session_id`.
- TX allocates `session_id` from NVS (`cvp_session_next_id`).
- Limitation: RX RAM state is lost on reboot (first authentic packet accepted).

## Key provisioning

See `keys/README.md`. Lab DEV-ONLY keys are committed but linked **only** when
`CVP_ALLOW_DEV_KEYS=1`. Production builds omit that flag and require
`keys/local_*.h` from `keys/generate_keys.sh`.

Library: Monocypher **4.0.3** (`crypto_ed25519_sign` / `crypto_ed25519_check`).

## RX queue capacity

`CVP_ESPNOW_RX_QUEUE_LEN` is 8. Queue overflow drops frames (counted).
`ESPNowReceiver` drains one frame per 10 ms poll (up to 100 frames/s), so the
queue only fills if signature verification stays slower than the arrival rate.
A physical action is not used: reactor-uc's ESP-IDF mutex asserts when a
physical action is scheduled from the Wi-Fi task.

## Host tests

```bash
make -C communication/tests test
```

## Firmware build (ESP32-C6)

```bash
source ~/esp/esp-idf/export.sh
source ~/reactor-uc/env.zsh   # sets REACTOR_UC_PATH

# Lab (DEV keys): default
./communication/scripts/build_firmware.sh all

# Production: provision local keys, then:
CVP_ALLOW_DEV_KEYS=0 ./communication/scripts/build_firmware.sh all
```

Images: `communication/*/build/Main.bin`

## Metrics (on device)

Logged by `Signer` / `Verifier` / `TrajectoryOutput`:

- signing latency (µs)
- verification latency (µs)
- signed packet size
- signature verification failures
- replay rejection count

Host-test timings are **not** ESP32-C6 hardware results.
