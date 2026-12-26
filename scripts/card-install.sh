#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
pad=${PAD_ROOT:-../m5cardputer}
app="$PWD/.local/preview/ControlPad/build/ControlPad.ino.bin"
if [[ ${1:-} != --allow-flash ]]; then
  echo 'Cardputer ADV の nemo32 に書き込むには --allow-flash が必要です' >&2
  exit 2
fi
python3 - "$app" << 'PY'
from pathlib import Path
import sys
app = Path(sys.argv[1]).read_bytes()
if (app[:1] != b"\xe9" or int.from_bytes(app[12:14], "little") != 9 or
        b"PAD v=1 radio=" not in app or len(app) > 0x230000):
    raise SystemExit("ControlPad のビルド結果を確認してください")
PY
cd "$pad"
uv run --no-project --python 3.12 --with esptool==5.3.1 python3 scripts/app_slot.py install --slot nemo32 --allow-flash "$app"
