# ESP-NOW Communication Subsystem (ESP32-C6 + micro-LF)

Unsigned ESP-NOW transport for pedestrian trajectory predictions between a parked-vehicle transmitter and a moving-vehicle receiver. Application timing uses **micro-LF** (`reactor-uc` / `.ulf`); Wi-Fi and ESP-NOW use ESP-IDF.

This is an **unsigned baseline**. It is not authenticated, secure, or replay-protected. Ed25519 signing is a planned insertion point only.

## Trajectory representation (source of truth)

Discovered from groupmate code on `main` (not present in every local clone):

| Path | Role |
|------|------|
| `TrajectoryTest/TrajectoryTest.lf` | `PedestrianData` = position/velocity/acceleration (`Vector2D` x,y) |
| `TrajectoryTest/TrajectoryTest11.27Notes.txt` | Track geometry notes (pedestrian at ~100 in / 2.54 m) |
| `drivingTest/DrivingTest.lf` | Line-follow DRIVE/CAUTION/YIELD; does **not** yet consume trajectories |
| `basic_outline.lf` | High-level Python LF sketch (position + velocity dict) |

**Selected wire payload:** `CvpPedestrianData` mirrors `PedestrianData` exactly.

- **Units:** m, m/s, m/s²  
- **Frame:** TrajectoryTest track frame (x along vehicle path, y across crossing)  
- **Update rate:** 100 ms (10 Hz), same as `RADAR_DT` / `SimulatedRadar`  
- **No waypoint list** — continuous state, not a horizon polyline  
- **Adapter:** none required beyond renaming to `Cvp*` for the shared C header  

`drivingTest` currently ignores ESP-NOW data. `TrajectoryTest`’s `TrajectoryPredictor` is what eventually needs `PedestrianData`; `TrajectoryOutput` prints those fields and is the UART hook for the Pololu.

## Reactor architecture

**Transmitter** (insert future `Signer` between encoder and sender):

```text
TrajectorySource --packet--> PacketEncoder --wire--> ESPNowSender
```

**Receiver** (insert future `Verifier` between receiver and decoder):

```text
ESPNowReceiver --frame--> PacketDecoder --packet--> TrajectoryOutput
                              \--reject-->/
```

Periodic TX uses an LF timer (100 ms). RX uses a Wi-Fi callback → FreeRTOS queue → `physical action` schedule → LF reaction (no reactor state touched from the Wi-Fi task).

## Packet format

Little-endian, IEEE-754 `float32`. Total **unsigned payload = 42 bytes**. Optional future Ed25519 signature = +64 → **106 bytes** (under 250-byte ESP-NOW budget).

| Offset | Size | Field |
|-------:|-----:|-------|
| 0 | 1 | `protocol_version` (=1) |
| 1 | 1 | `sender_id` |
| 2 | 2 | `flags` (bit0 reserved for signature) |
| 4 | 4 | `sequence` (uint32) |
| 8 | 8 | `timestamp_ms` (sender boot-relative; **not** synced clocks) |
| 16 | 1 | `pedestrian_id` |
| 17 | 1 | reserved (=0) |
| 18 | 4 | `position.x` |
| 22 | 4 | `position.y` |
| 26 | 4 | `velocity.x` |
| 30 | 4 | `velocity.y` |
| 34 | 4 | `acceleration.x` |
| 38 | 4 | `acceleration.y` |

Sender restarts: large backward sequence jumps (>16) are classified as `CVP_SEQ_RESET` (future: bind to epoch / key rotation).

## Layout

```text
communication/
├── espnow-test/          # Unchanged official ESP-IDF ESP-NOW example
├── common/               # packet + espnow_transport (shared C)
├── transmitter/          # micro-LF app
├── receiver/             # micro-LF app
├── tests/                # Host serialization tests
└── README.md
```

## Dependencies

- ESP-IDF **v5.5.x** (already installed): `source ~/esp/esp-idf/export.sh`
- ESP32-C6 toolchain: `cd ~/esp/esp-idf && ./install.sh esp32c6`
- Java 17+ (for `ulfc`)
- [reactor-uc](https://github.com/lf-lang/reactor-uc) with submodules:

```bash
git clone https://github.com/lf-lang/reactor-uc.git --recurse-submodules
export REACTOR_UC_PATH=/path/to/reactor-uc
```

First `ulfc-dev` invocation builds the compiler via Gradle (one-time, several minutes).

## Build (macOS, ESP32-C6)

```bash
source ~/esp/esp-idf/export.sh
export REACTOR_UC_PATH=/path/to/reactor-uc
export ESP_BOARD=esp32c6

# Transmitter
cd communication/transmitter
rm -rf build src-gen
touch sdkconfig   # created/updated by first configure
cmake -Bbuild \
  -DESP_IDF_BOARD=$ESP_BOARD \
  -DCMAKE_TOOLCHAIN_FILE=$IDF_PATH/tools/cmake/toolchain-$ESP_BOARD.cmake \
  -GNinja
cmake --build build -j$(sysctl -n hw.ncpu)

# Receiver
cd ../receiver
rm -rf build src-gen
touch sdkconfig
cmake -Bbuild \
  -DESP_IDF_BOARD=$ESP_BOARD \
  -DCMAKE_TOOLCHAIN_FILE=$IDF_PATH/tools/cmake/toolchain-$ESP_BOARD.cmake \
  -GNinja
cmake --build build -j$(sysctl -n hw.ncpu)
```

Firmware ELF/binaries land under each app’s `build/`.

## Flash and monitor

```bash
# Two boards / two terminals
cd communication/transmitter/build && ninja flash monitor
cd communication/receiver/build && ninja flash monitor
# Exit monitor: Ctrl+]
```

Expected TX log lines: `[ESPNowSender] sent seq=...`  
Expected RX log lines: `[TrajectoryOutput] ok=... pos=(...) vel=(...)`

Successful `esp_now_send` is **not** proof the peer received the packet.

## Host tests

```bash
cd communication/tests
make test
```

Covers round-trip encode/decode, endianness, malformed length/version/NaN fields, duplicates, gaps, and restart classification. Does **not** test radio, UART, or on-device timing.

## Known limitations

- No physical ESP32-C6 hardware validation yet  
- No UART to Pololu yet  
- No Ed25519 Signer/Verifier yet  
- Timestamps are boot-relative per device  
- Broadcast ESP-NOW without encryption  
- `TrajectoryTest/` / `drivingTest/` left unmodified  
- Current `reactor-uc` `main` had a duplicate-line compile error in `src/federated.c` (bad merge in PR #421). The local clone used for these builds removes the stale 3-arg `deserialize_hooks` call so `-Werror` builds succeed. Re-apply that one-line cleanup if you refresh `reactor-uc` before upstream lands a fix.

## Future hooks

- **Signer** between `PacketEncoder` and `ESPNowSender`  
- **Verifier** between `ESPNowReceiver` and `PacketDecoder`  
- **UART** from `TrajectoryOutput` (or a dedicated reactor) to Pololu  
- Replace `TrajectorySource` with Raspberry Pi UART input  
