#!/usr/bin/env bash
set -euo pipefail

# 固定版の Arduino 環境を .local/ に作り、確認ツールをビルドする。実機には触れない。
ROOT=$(CDPATH='' cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
# shellcheck source=../versions.env
source "$ROOT/versions.env"

export ARDUINO_DIRECTORIES_DATA="$ROOT/.local/arduino/data"
export ARDUINO_DIRECTORIES_DOWNLOADS="$ROOT/.local/arduino/downloads"
export ARDUINO_DIRECTORIES_USER="$ROOT/.local/arduino/user"
export ARDUINO_BOARD_MANAGER_ADDITIONAL_URLS="$M5_BOARD_INDEX_URL"

case "${1:-}" in
  setup)
    arduino-cli core update-index
    arduino-cli core install "m5stack:esp32@$M5_CORE_VERSION"
    arduino-cli lib install --no-deps "M5GFX@$M5GFX_VERSION" "M5Unified@$M5UNIFIED_VERSION" "M5Cardputer@$M5CARDPUTER_VERSION"
    ;;
  build)
    # StickC と StickC Plus は同じ SoC と Flash 容量。画面の違いは M5Unified が起動時に見分ける。
    build="$ROOT/.local/build/checker"
    arduino-cli compile --fqbn m5stack:esp32:m5stack_stickc_plus --build-path "$build" "$ROOT/firmware/BugChecker"
    cp "$ARDUINO_DIRECTORIES_DATA/packages/m5stack/hardware/esp32/$M5_CORE_VERSION/tools/partitions/boot_app0.bin" "$build/"
    ;;
  *)
    printf '使用方法: %s setup|build\n' "$0" >&2
    exit 2
    ;;
esac
