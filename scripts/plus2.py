#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["esptool==5.3.1", "pyserial==3.5"]
# ///
"""K033-C: keep the verified WristClock in OTA0, install BugPilot in OTA1 only."""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
import time
import zlib
from contextlib import contextmanager
from datetime import datetime
from pathlib import Path

LOCAL = Path(__file__).resolve().parents[1] / ".local"
BACKUPS = LOCAL / "backups/plus2"
FLASH, SECTOR = 0x800000, 4096
TABLE, OTA, SELECT = 0x8000, 0xE000, 0xF000
CLOCK, PILOT, SIZE = 0x10000, 0x150000, 0x140000
END = PILOT + SIZE
# Tested WristClock build for StickC Plus2 (m5stick d16cd81).
UPDATED_CLOCK_SHA256 = "c4828edb99c1f03a44f95a1532e62ce8118eb59ace9d24fe235600f257043ab7"
LAYOUT = [
    (1, 2, 0x9000, 0x5000), (1, 0, OTA, 8192),
    (0, 16, CLOCK, SIZE), (0, 17, PILOT, SIZE),
    (1, 130, END, 0x160000), (1, 3, 0x3F0000, 0x10000),
]


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def selector(sequence):
    seq = struct.pack("<I", sequence)
    crc = zlib.crc32(seq, 0xFFFFFFFF)
    return (seq + b"\xff" * 24 + struct.pack("<I", crc)).ljust(SECTOR, b"\xff")


def check_original(data):
    require(len(data) == FLASH, "8 MiB の全体保存が必要です")
    entries = []
    for off in range(TABLE, TABLE + 0xC00, 32):
        if data[off:off+2] != b"\xaaP":
            break
        entries.append(struct.unpack_from("<BBII", data, off + 2))
    require(entries == LAYOUT, "Plus2 の区画構成が想定と異なります")
    require(data[OTA:SELECT] == selector(1) and data[SELECT:CLOCK] == bytes(4) + b"\xff" * (SECTOR-4),
            "WristClock の初期起動設定を確認できません")
    require(data[CLOCK] == 0xE9 and b'WC VOICE TIMER' in data[CLOCK:PILOT] and
            b'STICKC_PLUS2' in data[CLOCK:PILOT] and data[PILOT] != 0xE9,
            "時計または空きアプリ枠を確認できません")


def check_app(data):
    require(256 <= len(data) <= SIZE and data[0] == 0xE9 and data[3] >> 4 == 3 and
            data[12:14] == bytes(2) and b'BUG version=Pilot1' in data and b'StickCPlus2' in data,
            "Plus2 用 BugPilot のイメージまたはサイズを確認してください")
    require(hashlib.sha256(data[:-32]).digest() == data[-32:], "アプリの SHA-256 が不一致です")


def digest(data):
    return hashlib.sha256(data).hexdigest()


def original():
    files = sorted(BACKUPS.glob("*/flash.bin"))
    require(files, "Plus2 の時計を先に保存してください")
    file = files[-1]
    data = file.read_bytes()
    require(digest(data) == file.with_suffix(".bin.sha256").read_text().split()[0], "保存内容が一致しません")
    check_original(data)
    return data, (file.parent / "device.id").read_bytes()


def port():
    from serial.tools.list_ports import comports

    ports = [p.device for p in comports() if (p.vid, p.pid) == (0x1A86, 0x55D4)]
    require(len(ports) == 1, "StickC Plus2 の USB 接続を確認してください")
    return ports[0]


@contextmanager
def loader(identity=None):
    from esptool.cmds import attach_flash, detect_chip, detect_flash_size

    chip = detect_chip(port(), 115200, connect_attempts=4)
    try:
        require(chip.CHIP_NAME == "ESP32" and chip.get_chip_description().startswith("ESP32-PICO-V3-02 "),
                "StickC Plus2 の SoC ではありません")
        board = hashlib.sha256(bytes(chip.read_mac())).digest()
        require(identity is None or identity == board, "保存した機体と一致しません")
        require(not chip.get_flash_encryption_enabled() and not chip.get_secure_boot_enabled(), "保護された機体です")
        chip = chip.run_stub()
        attach_flash(chip)
        require(detect_flash_size(chip) == "8MB", "8 MiB の Plus2 が必要です")
        chip.change_baud(460800)
        chip._port.timeout = 5
        yield chip, board
    finally:
        try:
            chip.hard_reset()
        finally:
            chip._port.close()


def matches(chip, address, data):
    return chip.flash_md5sum(address, len(data)).lower() == hashlib.md5(data).hexdigest()


def backup():
    with loader() as (chip, identity):
        data = b"".join(chip.read_flash(pos, 65536) for pos in range(0, FLASH, 65536))
        require(matches(chip, 0, data), "全体の読み取り照合に失敗しました")
        check_original(data)
    folder = BACKUPS / datetime.now().strftime("%Y%m%d-%H%M%S")
    folder.mkdir(parents=True)
    (folder / "device.id").write_bytes(identity)
    (folder / "flash.bin").write_bytes(data)
    (folder / "flash.bin.sha256").write_text(digest(data) + "  flash.bin\n")
    print("時計と全 8 MiB を照合して保存しました", folder.name)


def install(mode):
    from esptool.cmds import write_flash

    data, identity = original()
    unused = data[SELECT:CLOCK]
    second = selector(2)
    app = None
    if mode != "clock":
        build = LOCAL / ("plus2-" + mode) / "BugPilot/build"
        app = (build / "BugPilot.ino.bin").read_bytes()
        check_app(app)
        table = (build / "BugPilot.ino.partitions.bin").read_bytes()
        settings = (build.parent / "Pair.h").read_text()
        match = re.search(r"constexpr bool MotorEnable = (true|false);", settings)
        require(match and (match.group(1) == "true") == (mode == "motors"), "出力モードを確認してください")
        require(len(table) == 0xC00 and table == data[TABLE:TABLE+len(table)], "ビルドと本体の区画表が違います")
    # Keep the original recovery image immutable. Accept exactly one tested
    # alternative OTA0, including the unchanged tail of this unit's slot.
    updated = LOCAL / "plus2" / "WristClock-StickC-Plus2.bin"
    with loader(identity) as (chip, _):
        if updated.is_file() and not matches(chip, CLOCK, data[CLOCK:PILOT]):
            clock = updated.read_bytes()
            require(0 < len(clock) <= SIZE and digest(clock) == UPDATED_CLOCK_SHA256,
                    "新版の時計アプリが一致しません")
            slot = clock.ljust((len(clock) + SECTOR - 1) // SECTOR * SECTOR, b"\xff")
            data = data[:CLOCK] + slot + data[CLOCK + len(slot):]

        def put(address, payload):
            require((address == PILOT and payload is app) or
                    (address == SELECT and payload in (unused, second)), "書き込み範囲が不正です")
            write_flash(chip, [(address, payload)], no_progress=True)
            require(matches(chip, address, payload), "書き込み照合に失敗しました")

        def check_fixed():
            for start, end in [(0, 0x9000), (OTA, SELECT), (CLOCK, PILOT)]:
                require(matches(chip, start, data[start:end]), "ブート設定、時計または区画が変更されています")

        check_fixed()
        active = chip.read_flash(SELECT, SECTOR)
        require(active in (unused, second), "未確認の起動設定です")
        # Keep the original first record valid, even if an upload loses power.
        record = LOCAL / "plus2" / "installed.json"
        if app is not None and not matches(chip, PILOT, app):
            if not matches(chip, PILOT, data[PILOT:END]):
                require(record.is_file(), "別のアプリが OTA1 にあります")
                saved = json.loads(record.read_text())
                require(256 <= saved["size"] <= SIZE and
                        chip.flash_md5sum(PILOT, saved["size"]).lower() == saved["md5"],
                        "OTA1 のアプリが変更されています")
            if active == second:
                put(SELECT, unused)
                active = unused
            print(f"BugPilot {mode} を OTA1 に保存中 ({len(app)} bytes)", flush=True)
            put(PILOT, app)
        if app is not None:
            record.parent.mkdir(exist_ok=True)
            tmp = record.with_suffix(".tmp")
            tmp.write_text(json.dumps({"size": len(app), "md5": hashlib.md5(app).hexdigest(), "mode": mode}))
            tmp.replace(record)
        target = unused if mode == "clock" else second
        if active != target:
            put(SELECT, target)
        check_fixed()
        require(matches(chip, SELECT, target), "起動設定が一致しません")
        print("時計・ブート設定・起動先を照合しました", flush=True)


def status(mode):
    import serial

    with serial.Serial(port(), 115200, timeout=.25, write_timeout=.5, exclusive=True) as link:
        link.dtr = link.rts = False
        deadline = time.monotonic() + 12
        while time.monotonic() < deadline:
            if mode == "clock":
                link.write(b"WC STATUS\n")
                time.sleep(.15)
            line = link.readline(300).decode("ascii", "replace").strip()
            if line.startswith("WC STATUS StickCPlus2 ") and mode == "clock":
                print(line)
                return
            if not line.startswith("BUG version=Pilot1 board=StickCPlus2 "):
                continue
            print(line, flush=True)
            if mode == "status":
                return
            require("armed=0 moving=0" in line and f"motors={int(mode=='motors')} " in line,
                    "起動した版かロック状態が違います")
            if "online=1" in line and "radio=1 link=1" in line:
                return
    raise ValueError("台座、無線または起動したアプリを確認してください")


def main():
    os.umask(0o077)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("mode", choices=["status", "backup", "preview", "motors", "clock"])
    parser.add_argument("--allow-flash", action="store_true")
    args = parser.parse_args()
    if args.mode == "backup":
        backup()
        return
    if args.mode != "status":
        require(args.allow_flash, "起動先の変更には --allow-flash が必要です")
        install(args.mode)
        time.sleep(1.5)
    status(args.mode)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError) as exc:
        sys.exit(str(exc))
