#!/usr/bin/env bash
# Flash transmitter firmware to an ESP32-C6
# (SparkFun Qwiic Pocket ESP32-C6: native USB, port is /dev/cu.usbmodem* or /dev/ttyACM*).
# Usage:
#   ./flash_tx.sh /dev/cu.usbmodemXXXX
#   ./flash_tx.sh /dev/cu.usbmodemXXXX --monitor
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BUILD="$ROOT/transmitter/build"
PORT="${1:-}"
DO_MONITOR=0

if [[ -z "$PORT" ]]; then
  echo "Usage: $0 <serial-port> [--monitor]"
  echo "Example: $0 /dev/cu.usbmodem1101 --monitor   (Linux: /dev/ttyACM0)"
  echo "List ports: ls /dev/cu.usbmodem* (macOS) or ls /dev/ttyACM* (Linux)"
  exit 1
fi
shift || true
for arg in "$@"; do
  case "$arg" in
    --monitor|-m) DO_MONITOR=1 ;;
    *) echo "Unknown arg: $arg"; exit 1 ;;
  esac
done

if [[ ! -f "$BUILD/Main.bin" || ! -f "$BUILD/flash_args" ]]; then
  echo "Missing firmware at $BUILD/Main.bin — build first:"
  echo "  ./scripts/build_firmware.sh transmitter"
  exit 1
fi

if [[ -z "${IDF_PATH:-}" ]]; then
  # shellcheck disable=SC1090
  source "${HOME}/esp/esp-idf/export.sh"
fi

ESPTOOL=(python "$IDF_PATH/components/esptool_py/esptool/esptool.py")
if ! "${ESPTOOL[@]}" version >/dev/null 2>&1; then
  ESPTOOL=(esptool.py)
fi

echo "Flashing transmitter to $PORT ..."
(
  cd "$BUILD"
  "${ESPTOOL[@]}" --chip esp32c6 -p "$PORT" -b 460800 \
    --before default_reset --after hard_reset \
    write_flash @"$BUILD/flash_args" || {
      echo "Flash failed. If the board did not enter the bootloader, hold BOOT,"
      echo "tap RESET, release BOOT, then run this script again."
      exit 1
    }
)

if [[ "$DO_MONITOR" -eq 1 ]]; then
  echo "Opening serial monitor (Ctrl+] to exit) ..."
  python "$IDF_PATH/tools/idf_monitor.py" -p "$PORT" -b 115200 "$BUILD/Main.elf"
fi
