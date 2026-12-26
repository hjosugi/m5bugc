#!/usr/bin/env bash
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
target=${1:-preview}
mode=$target
if [[ $target == pad ]]; then mode=preview; fi
case "$mode" in
  preview | motors | plus2-preview | plus2-motors) ;;
  *) exit 2 ;;
esac
mkdir -p ".local/$mode"
exec 9> ".local/$mode/build.lock"
flock -n 9 || exit 1
exec 8> .local/pair.lock
flock 8
python3 - "$mode" << 'PY'
from pathlib import Path
import secrets, sys
keys = Path(".local/radio.key")
if not keys.exists():
    with keys.open("xb") as out:
        out.write(secrets.token_bytes(42))
data = keys.read_bytes()
if len(data) != 42 or data[32:37] == data[37:]:
    raise SystemExit("Invalid local radio configuration")
# Private unicast addresses. No factory addresses or secrets enter the repository.
stick, pad = b"\x02"+data[32:37], b"\x02"+data[37:]
with (Path(".local") / sys.argv[1] / "Pair.h").open("w") as h:
    print("#pragma once", file=h)
    for name, raw in zip(("Stick","Pad","PMK","LMK"),(stick,pad,data[:16],data[16:32])):
        print("constexpr uint8_t " + name + "[] = {" + ",".join(map(str,raw)) + "};",file=h)
    print("constexpr bool MotorEnable = " + ("true" if sys.argv[1] in ("motors", "plus2-motors") else "false") + ";",file=h)
PY
flock -u 8
export ARDUINO_DIRECTORIES_DATA="$PWD/.local/arduino/data"
export ARDUINO_DIRECTORIES_DOWNLOADS="$PWD/.local/arduino/downloads"
export ARDUINO_DIRECTORIES_USER="$PWD/.local/arduino/user"
compile_board() {
  local sketch=$1 fqbn=$2
  local out="$PWD/.local/$mode/$sketch"
  mkdir -p "$out"
  local file
  for file in "firmware/$sketch/$sketch.ino" firmware/common/*.h; do
    if ! cmp -s "$file" "$out/${file##*/}"; then
      cp "$file" "$out/"
    fi
  done
  if ! cmp -s ".local/$mode/Pair.h" "$out/Pair.h"; then
    cp ".local/$mode/Pair.h" "$out/"
  fi
  arduino-cli compile --jobs 4 --fqbn "$fqbn" --build-path "$out/build" "$out"
  wc -c "$out/build/$sketch.ino.bin"
}
case "$mode" in
  preview)
    compile_board ControlPad m5stack:esp32:m5stack_cardputer:PartitionScheme=default_8MB
    ;;
esac
case "$target" in
  plus2-*)
    # Keep the two 0x140000-byte app slots found on the K033-C.
    compile_board BugPilot m5stack:esp32:m5stack_stickc_plus2:PartitionScheme=default
    ;;
  preview | motors) compile_board BugPilot m5stack:esp32:m5stack_stickc_plus ;;
esac
