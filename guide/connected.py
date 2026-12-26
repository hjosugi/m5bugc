"""Resolve both 303a:1001 devices by their prior local registration."""
import hashlib
import json
import os
from pathlib import Path
from serial.tools import list_ports


def device_path(core=False):
    sibling = Path(__file__).resolve().parents[2]
    if core:
        root = Path(os.getenv("CORE_ROOT", sibling / "m5cores3"))
        known = {json.loads(f.read_text())["device"] for f in (root / ".local/backups").glob("*/info.json")}
    else:
        root = Path(os.getenv("PAD_ROOT", sibling / "m5cardputer"))
        known = {row.split("=", 1)[1].strip() for row in (root / ".env").read_text().splitlines()
                 if row.startswith("M5_USB_SERIAL=")}
    found = []
    for port in list_ports.comports():
        if (port.vid, port.pid) != (0x303a, 0x1001) or not port.serial_number:
            continue
        ident = hashlib.sha256(port.serial_number.encode()).hexdigest() if core else port.serial_number
        if ident in known:
            found.extend(str(p) for p in Path("/dev/serial/by-id").glob("*") if p.resolve() == Path(port.device))
    if len(found) != 1:
        raise SystemExit(("CoreS3" if core else "Cardputer") + " の登録と USB 接続を確認してください")
    return found[0]
