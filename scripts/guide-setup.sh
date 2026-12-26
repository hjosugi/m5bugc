#!/usr/bin/env bash
set -euo pipefail
umask 077
cd "$(dirname "$0")/.."
envdir="$PWD/.local/guide-venv"
if [[ ! -x "$envdir/bin/python" ]]; then
  uv venv --python 3.12 "$envdir"
fi
uv pip install --python "$envdir/bin/python" -r guide/requirements.txt
# An isolated Hermes home for discovery and testing. Keep the default profile untouched.
export HERMES_HOME="$PWD/.local/hermes"
mkdir -p "$HERMES_HOME"
"$envdir/bin/python" - "$HERMES_HOME/config.yaml" "$PWD/guide/live_mcp.py" << 'PY'
from pathlib import Path
import sys, json
cfg = Path(sys.argv[1])
if not cfg.exists():
    cfg.write_text(json.dumps({"mcp_servers":{"bugc":{"command":sys.executable,"args":[sys.argv[2]]}}}) + "\n")
PY
if command -v hermes > /dev/null; then
  hermes mcp test bugc
fi
