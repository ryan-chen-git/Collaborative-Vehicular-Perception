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
```

Wi-Fi callbacks only enqueue frames; `ESPNowReceiver` polls the queue on a 10 ms timer. Ed25519
sign/verify run inside LF reactions (`Signer` / `Verifier`).

## Packet format (v2)

| Offset | Size | Field |
|--------|------|-------|
| 0 | 1 | `protocol_version` (=2) |
| 1 | 1 | `sender_id` |
| 2 | 2 | `flags` (bit0 = has signature) |
| 4 | 4 | `session_id` (monotonic epoch) |
| 8 | 4 | `sequence` |
| 12 | 8 | `timestamp_ms` |
| 20 | 1 | `pedestrian_id` |
| 21 | 1 | reserved |
| 22 | 24 | trajectory floats (pos/vel/acc) |
| 46 | 64 | Ed25519 signature over bytes `[0..45]` |

**Signed packet size: 110 bytes** (ESP-NOW practical limit 250).

Signature encoding: RFC 8032 Ed25519 `R || S` (64 bytes). Library: Monocypher
4.0.2 (`crypto_ed25519_sign` / `crypto_ed25519_check`).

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
