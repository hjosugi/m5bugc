#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname -- "${BASH_SOURCE[0]}")/.."
shellcheck -x scripts/*.sh
shfmt -d -i 2 -ci -sr scripts/*.sh
actionlint .github/workflows/*.yml
task --list-all > /dev/null
python3 scripts/check-markdown-links.py
python3 -m unittest discover -s tests
if git grep -nE '^STICK_USB_SERIAL=.+' -- . ':!scripts/check.sh'; then
  echo "公開対象に USB シリアルがあります。" >&2
  exit 1
fi
echo "検査が完了しました。"
