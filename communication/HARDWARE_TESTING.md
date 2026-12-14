# ESP32-C6 hardware validation (ESP-NOW + Ed25519)

This guide is for **physical two-board tests**. It is separate from software/host tests:

| Kind | What | Command |
|------|------|---------|
| **Software** | Packet encode/decode, Ed25519, replay unit tests on the host | `make -C communication/tests test` |
| **Hardware** | Over-the-air ESP-NOW + auth on two SparkFun Qwiic Pocket ESP32-C6 boards | This document |

Both firmwares must already build; host tests must already pass before flashing.

---

## 1. Activate ESP-IDF and reactor-uc

```bash
source ~/esp/esp-idf/export.sh
source ~/reactor-uc/env.zsh   # exports REACTOR_UC_PATH
```

Confirm:

```bash
echo "$IDF_PATH"
echo "$REACTOR_UC_PATH"
idf.py --version
```

---

## 2. Generate keys (lab)

Committed DEV-ONLY keys work for lab builds with `CVP_ALLOW_DEV_KEYS=1` (default in `scripts/build_firmware.sh`).

Optional local keypair:

```bash
cd communication/keys
./generate_keys.sh
```

Production: `CVP_ALLOW_DEV_KEYS=0` and require `local_*.h` (see `keys/README.md`).

---

## 3. Identify serial ports

Boards: two **SparkFun Qwiic Pocket Development Board – ESP32-C6** (ESP32-C6-MINI-1, 4 MB flash).
Their single USB-C port is the chip's built-in USB-Serial/JTAG, so no USB-UART driver is needed
and the ports are `usbmodem` (macOS) / `ttyACM` (Linux) devices, not `usbserial`.
Use a USB-C cable that carries data, not a charge-only one.

Plug in **one** board, note the new device, then the second:

```bash
ls /dev/cu.usbmodem*        # macOS
ls /dev/ttyACM*             # Linux
```

Assign clearly, e.g.:

```bash
export TX_PORT=/dev/cu.usbmodem1101
export RX_PORT=/dev/cu.usbmodem1201
```

If a board does not appear or flashing cannot connect, put it in the bootloader by hand:
hold **BOOT**, tap **RESET**, release **BOOT**, then flash again. Press **RESET** afterwards
if the app does not start on its own.

---

## 4. Build both firmwares (NORMAL / production-safe default)

From repo root:

```bash
source ~/esp/esp-idf/export.sh
source ~/reactor-uc/env.zsh
cd communication

# NORMAL mode (default): no attack modes compiled in
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=0 \
  ./scripts/build_firmware.sh all
```

Images:

- `communication/transmitter/build/Main.bin`
- `communication/receiver/build/Main.bin`

### Transmitter input (TX only)

By default the transmitter simulates four pedestrians, which is what the tests below use.
To send what the Raspberry Pi provides over USB instead:

```bash
CVP_TX_SOURCE=PI ./scripts/build_firmware.sh transmitter
```

That firmware sends nothing until the Pi does. It logs `event=PI_LINK status=up` on the
first valid message and `status=down` after 0.5 s without one.

### Hardware test modes (TX only)

Non-`NORMAL` modes **require** `CVP_ENABLE_HW_TEST_MODES=1`. Without that flag, CMake refuses non-NORMAL modes so they cannot slip into production builds.

| Mode | Effect on air |
|------|----------------|
| `NORMAL` | Authentic signed packets |
| `TAMPER_PAYLOAD` | Flip trajectory byte after signing |
| `TAMPER_SIGNATURE` | Flip signature byte after signing |
| `REPLAY` | Retransmit the first signed frame forever |
| `WRONG_KEY` | Sign with an alternate private key |
| `UNSIGNED` | Strip signature / clear flag before send |

Rebuild TX only for a mode (RX stays NORMAL/trusted-key firmware):

```bash
CVP_ALLOW_DEV_KEYS=1 \
CVP_ENABLE_HW_TEST_MODES=1 \
CVP_HW_TEST_MODE=TAMPER_PAYLOAD \
  ./scripts/build_firmware.sh transmitter
```

Receiver rebuild (unchanged auth path):

```bash
CVP_ALLOW_DEV_KEYS=1 ./scripts/build_firmware.sh receiver
```

---

## 5. Flash each ESP32-C6

```bash
cd communication

./scripts/flash_tx.sh "$TX_PORT"
./scripts/flash_rx.sh "$RX_PORT"
```

Open the monitor after flash:

```bash
./scripts/flash_tx.sh "$TX_PORT" --monitor
# other terminal:
./scripts/flash_rx.sh "$RX_PORT" --monitor
```

Monitor exit: `Ctrl+]`.

---

## 6. Monitor and record serial logs

Two terminals (or one board at a time):

```bash
# Terminal A — transmitter
source ~/esp/esp-idf/export.sh
python "$IDF_PATH/tools/idf_monitor.py" -p "$TX_PORT" -b 115200 \
  communication/transmitter/build/Main.elf | tee /tmp/cvp_tx.log

# Terminal B — receiver
source ~/esp/esp-idf/export.sh
python "$IDF_PATH/tools/idf_monitor.py" -p "$RX_PORT" -b 115200 \
  communication/receiver/build/Main.elf | tee /tmp/cvp_rx.log
```

Structured lines begin with `CVP` and are parseable by the analyzer, e.g.:

```text
CVP side=TX event=TX_PKT sess=3 seq=10 t_ms=1234 size=123 sign_us=8100 mode=NORMAL result=SENT reason=none frame=10 count=4 people=1:100:-90:0:10;2:200:-90:0:10;3:300:-90:0:10;4:400:-90:0:10
CVP side=RX event=AUTH sess=3 seq=10 t_ms=1234 size=123 verify_us=23000 result=ACCEPT reason=none ...
CVP side=RX event=TRAJ sess=3 seq=10 ... frame=10 count=4 people=1:100:-90:0:10;2:200:-90:0:10;3:300:-90:0:10;4:400:-90:0:10
CVP side=RX event=PEOPLE_STATE status=unknown age_ms=512
```

`people` is `id:x:y:vx:vy` in cm and cm/s, separated by `;`, or `none`.
Fields include session, sequence, timestamp, packet size, sign/verify latency (µs), auth result, rejection reason, trajectory, and RX overflow / replay counters.

**Do not** treat `t_ms` differences between TX and RX as one-way latency (clocks are boot-relative and unsynchronized).

To check the default `SIM` trajectory on the receiver's computer, with the port closed elsewhere:

```bash
python3 communication/scripts/read_receiver.py PORT
```

Every packet must list people 1 to 4 with x = 100 × ID, y = frame mod 200 − 100, vx = 0, vy = 10 (cm and cm/s).

With the default `SIM` input, trajectory data is **deterministic** at **100 ms** intervals (no radar / Pi / robot required).

---

## 7. Run every authentication test mode (hardware)

For each mode: rebuild TX → flash TX → capture ~20–30 s of logs → analyze.

### 7.1 NORMAL (baseline)

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=0 CVP_HW_TEST_MODE=NORMAL \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
# Expect: RX AUTH ACCEPT + TRAJ lines; loss near 0 in quiet RF
```

### 7.2 TAMPER_PAYLOAD

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=1 CVP_HW_TEST_MODE=TAMPER_PAYLOAD \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
# Expect: RX result=REJECT reason=bad_signature
```

### 7.3 TAMPER_SIGNATURE

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=1 CVP_HW_TEST_MODE=TAMPER_SIGNATURE \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
# Expect: RX result=REJECT reason=bad_signature
```

### 7.4 REPLAY

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=1 CVP_HW_TEST_MODE=REPLAY \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
# Expect: first frame ACCEPT; later identical frames REJECT reason=replay_duplicate
```

### 7.5 WRONG_KEY

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=1 CVP_HW_TEST_MODE=WRONG_KEY \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
# Expect: RX result=REJECT reason=bad_signature
```

### 7.6 UNSIGNED

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=1 CVP_HW_TEST_MODE=UNSIGNED \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
# Expect: RX REJECT reason=unsigned_or_short or missing_signature
```

After attack-mode testing, rebuild and flash **NORMAL** TX again so the lab kit is left in a safe state:

```bash
CVP_ALLOW_DEV_KEYS=1 CVP_ENABLE_HW_TEST_MODES=0 CVP_HW_TEST_MODE=NORMAL \
  ./scripts/build_firmware.sh transmitter
./scripts/flash_tx.sh "$TX_PORT"
```

---

## 8. Analyze results

```bash
python3 communication/scripts/analyze_hw_logs.py \
  --tx /tmp/cvp_tx.log \
  --rx /tmp/cvp_rx.log \
  --json /tmp/cvp_hw_report.json
```

Reports:

- Signing / verification latency: average, median, p95, p99, max
- TX sent vs RX accepted counts
- Packet loss rate (matched by `sess`+`seq`)
- Auth accept / reject rates and reject reasons
- Max replay-reject and RX queue-overflow counters

---

## 9. Software tests (not hardware)

```bash
make -C communication/tests test
```

These do **not** exercise the radio.

---

## Architecture reminder

```text
TX: TrajectorySource → PacketEncoder → Signer(+hw mode) → ESPNowSender
RX: ESPNowReceiver → Verifier → PacketDecoder → TrajectoryOutput + PololuLink (UART to the car)
```

Wi-Fi callbacks only enqueue; crypto runs in LF reactions.
