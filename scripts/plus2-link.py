#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["pyserial==3.5"]
# ///
"""Read both USB consoles during a stationary radio test. Never arm the robot."""
import re
import sys
import time
from pathlib import Path

import serial
import plus2

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "guide"))
from connected import device_path  # noqa: E402


def read_packet(link, prefix):
    until = time.monotonic() + 4
    while time.monotonic() < until:
        line = link.readline(300)
        if line.startswith(prefix) and line.endswith(b"\n"):
            return dict(re.findall(r"(\w+)=([\w-]+)", line.decode("ascii")))
    raise SystemExit("USB 応答なし")


def test():
    # The serial adapter can reset the Plus2. Use only while stationary.
    with serial.Serial(device_path(), 115200, timeout=.2, exclusive=True) as pad:
        pad.write(b"\nstatus\n")
        state = read_packet(pad, b"PAD v=1 ")
        if state["remote"] != "0" or state["guide"] != "0":
            raise SystemExit("先に Stick の B を押してください")
        with serial.Serial(plus2.port(), 115200, timeout=.25, exclusive=True) as stick:
            stick.dtr = stick.rts = False
            start = None
            good = 0
            for _ in range(8):
                s = read_packet(stick, b"BUG version=Pilot1 board=StickCPlus2 ")
                if s["armed"] != "0" or s["moving"] != "0":
                    raise SystemExit("機体を止めてください")
                pad.reset_input_buffer()
                pad.write(b"status\n")
                p = read_packet(pad, b"PAD v=1 ")
                if start is None:
                    start = int(s["rx"])
                ok = (p["joy"] == p["link"] == s["link"] == s["online"] == p["base"] == "1"
                      and p["motors"] == s["motors"] and p["remote"] == "0")
                good += int(ok)
                print(f"Stick {s['rx']} 件  台座 {s['online']}  {s['base_mv']} mV  "
                      f"入力 {s['input']}  Cardputer 返信 {p['link']}  "
                      f"X {p['x']}  Y {p['y']}  ロック中", flush=True)
            count = int(s["rx"]) - start
            print(f"相互通信 {good}/8、観測中に {count} 件受信")
            if good < 7 or count < 100:
                raise SystemExit("台座と電波を確認してください")


if __name__ == "__main__":
    test()
