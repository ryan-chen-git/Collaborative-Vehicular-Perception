#!/usr/bin/env bash
# Build transmitter and/or receiver firmware for ESP32-C6.
#
# Lab builds (default): CVP_ALLOW_DEV_KEYS=1 permits committed DEV-ONLY keys.
# Production: export CVP_ALLOW_DEV_KEYS=0 and provision keys/local_*.h first.
#
# Hardware test modes (TX only):
#   CVP_ENABLE_HW_TEST_MODES=1 CVP_HW_TEST_MODE=TAMPER_PAYLOAD ./scripts/build_firmware.sh transmitter
#
# Transmitter input (TX only): SIM (default) simulates four pedestrians, PI reads the
# Raspberry Pi's messages from the board's USB port:
#   CVP_TX_SOURCE=PI ./scripts/build_firmware.sh transmitter
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TARGET="${1:-all}"
ALLOW_DEV="${CVP_ALLOW_DEV_KEYS:-1}"
ENABLE_HW="${CVP_ENABLE_HW_TEST_MODES:-0}"
HW_MODE="${CVP_HW_TEST_MODE:-NORMAL}"
TX_SOURCE="${CVP_TX_SOURCE:-SIM}"

if [[ -z "${IDF_PATH:-}" ]]; then
  # shellcheck disable=SC1090
  source "${HOME}/esp/esp-idf/export.sh"
fi
if [[ -z "${REACTOR_UC_PATH:-}" ]]; then
  # shellcheck disable=SC1090
  source "${HOME}/reactor-uc/env.bash"
fi

build_one() {
  local app="$1"
  echo "=== Building $app (CVP_ALLOW_DEV_KEYS=${ALLOW_DEV} HW_MODE=${HW_MODE} ENABLE_HW=${ENABLE_HW} TX_SOURCE=${TX_SOURCE}) ==="
  rm -rf "$ROOT/$app/build"
  # sdkconfig is generated from sdkconfig.defaults only when it does not exist.
  # Delete it so board changes in sdkconfig.defaults (flash size, console) apply.
  rm -f "$ROOT/$app/sdkconfig"
  mkdir -p "$ROOT/$app/build"
  local cmake_args=(
    -S "$ROOT/$app" -B "$ROOT/$app/build" -G Ninja
    -DCMAKE_TOOLCHAIN_FILE="$IDF_PATH/tools/cmake/toolchain-esp32c6.cmake"
  )
  if [[ "$ALLOW_DEV" == "1" ]]; then
    cmake_args+=(-DCVP_ALLOW_DEV_KEYS=ON)
  else
    cmake_args+=(-DCVP_ALLOW_DEV_KEYS=OFF)
  fi
  if [[ "$app" == "transmitter" ]]; then
    cmake_args+=(-DCVP_HW_TEST_MODE="${HW_MODE}" -DCVP_TX_SOURCE="${TX_SOURCE}")
    if [[ "$ENABLE_HW" == "1" ]]; then
      cmake_args+=(-DCVP_ENABLE_HW_TEST_MODES=ON)
    else
      cmake_args+=(-DCVP_ENABLE_HW_TEST_MODES=OFF)
    fi
  fi
  cmake "${cmake_args[@]}"
  ninja -C "$ROOT/$app/build"
  ls -la "$ROOT/$app/build/Main.bin"
}

case "$TARGET" in
  transmitter|tx) build_one transmitter ;;
  receiver|rx) build_one receiver ;;
  all)
    build_one transmitter
    build_one receiver
    ;;
  *)
    echo "Usage: $0 [all|transmitter|receiver]"
    exit 1
    ;;
esac
