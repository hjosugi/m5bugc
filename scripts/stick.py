#!/usr/bin/env -S uv run --script
# /// script
# requires-python = ">=3.11"
# dependencies = ["esptool==5.3.1", "pyftdi==0.57.2", "pyserial==3.5"]
# ///
"""BugC に載せた M5StickC 系を USB で保存、書き込み、確認する。

/dev/ttyUSB* があればそれを使う。ftdi_sio が読み込めない環境では、
同じ USB 機器を libusb (pyftdi) で直接開く。
"""

from __future__ import annotations

import argparse
import hashlib
import os
import struct
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BACKUPS = ROOT / ".local/backups/stickc"
SYSFS = Path("/sys/bus/usb/devices")
# StickC / StickC Plus は FTDI 互換、StickC Plus2 は CH9102。
USB_IDS = {("0403", "6001"), ("1a86", "55d4")}
BAUD = 115200
CHUNK = 0x4000


class StickError(RuntimeError):
    pass


def attribute(device: Path, name: str) -> str:
    try:
        return (device / name).read_text().strip()
    except OSError:
        return ""


def choose_stick(serial: str, sysfs: Path = SYSFS) -> Path:
    sticks = [
        device
        for device in sorted(sysfs.iterdir())
        if (attribute(device, "idVendor"), attribute(device, "idProduct")) in USB_IDS
        and (not serial or attribute(device, "serial") == serial)
    ]
    if not sticks:
        raise StickError("対象の Stick が見つかりません。電源と USB ケーブルを確認してください。")
    if len(sticks) > 1:
        raise StickError("候補が複数あります。1 台だけつないでください。")
    return sticks[0]


def port_url(device: Path) -> str:
    ttys = [*device.glob(f"{device.name}:*/ttyUSB*"), *device.glob(f"{device.name}:*/tty/ttyACM*")]
    if ttys:
        return f"/dev/{sorted(ttys)[0].name}"
    if attribute(device, "idVendor") == "0403":
        return f"ftdi://0x0403:0x6001:{attribute(device, 'serial')}/1"
    raise StickError("シリアルポートがありません。USB を挿し直してください。")


def current_port() -> str:
    path = ROOT / ".env"
    lines = path.read_text().splitlines() if path.exists() else []
    serial = next((text.split("=", 1)[1].strip() for text in lines if text.startswith("STICK_USB_SERIAL=")), "")
    if not serial:
        raise StickError("対象が未登録です。Stick を 1 台だけつないで bind を実行してください。")
    return port_url(choose_stick(serial))


def open_loader(port: str):
    import esptool.loader
    import esptool.reset
    from esptool.cmds import attach_flash, detect_chip

    if port.startswith("ftdi://"):
        import pyftdi.serialext  # noqa: F401  ftdi:// を pyserial に登録する

        # 仮想ポートには fileno がないので、DTR/RTS を 1 本ずつ動かす手順を使う。
        esptool.loader.UnixTightReset = esptool.reset.ClassicReset
    loader = detect_chip(port, BAUD)
    if loader.CHIP_NAME != "ESP32":
        raise StickError(f"M5StickC 系ではありません: {loader.CHIP_NAME}")
    loader = loader.run_stub()
    attach_flash(loader)
    # 既定では無期限に待つため、取りこぼしが起きると再試行に進めない。
    loader._port.timeout = 3
    return loader


def flash_bytes(loader) -> int:
    from esptool.cmds import detect_flash_size

    size = detect_flash_size(loader)
    if size not in ("4MB", "8MB"):
        raise StickError(f"想定外の Flash 容量です: {size}")
    return int(size[:-2]) * 1024 * 1024


def read_chunk(loader, offset: int, size: int) -> bytes:
    # USB チップの受信バッファーが小さいため、1 KiB ごとに応答を返して読む。
    loader.check_command("read flash", loader.ESP_CMDS["READ_FLASH"], struct.pack("<IIII", offset, size, 1024, 2))
    data = b""
    while len(data) < size:
        data += loader.read()
        loader.write(struct.pack("<I", len(data)))
    if hashlib.md5(data).digest() != loader.read():
        raise StickError("読み出しの MD5 が一致しません。")
    return data


def finish(loader) -> None:
    loader.hard_reset()
    loader._port.close()


def backup(_arguments: argparse.Namespace) -> None:
    port = current_port()
    os.umask(0o077)
    directory = BACKUPS / datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ")
    directory.mkdir(parents=True)
    partial = directory / "flash.partial"
    loader = open_loader(port)
    size = flash_bytes(loader)
    offset = attempts = 0
    with partial.open("wb") as stream:
        while offset < size:
            try:
                chunk = read_chunk(loader, offset, CHUNK)
            except Exception as error:  # USB の一時的な失敗は、つなぎ直して同じ位置から読む
                attempts += 1
                if attempts > 4:
                    raise StickError(f"{offset:#x} を読めません: {error}") from error
                loader._port.close()
                time.sleep(1)
                loader = open_loader(port)
                continue
            stream.write(chunk)
            offset += CHUNK
            attempts = 0
            if offset % 0x40000 == 0:
                print(f"{offset * 100 // size}%", flush=True)
    data = partial.read_bytes()
    if loader.flash_md5sum(0, size).lower() != hashlib.md5(data).hexdigest():
        raise StickError("Flash 全体の MD5 が一致しません。もう一度実行してください。")
    finish(loader)
    target = directory / f"flash-{size}.bin"
    partial.rename(target)
    Path(f"{target}.sha256").write_text(f"{hashlib.sha256(data).hexdigest()}  {target.name}\n")
    print(f"保存と照合が完了しました: {target.relative_to(ROOT)}")


def latest_backup(directory: Path = BACKUPS) -> Path:
    for target in sorted(directory.glob("*/flash-*.bin"), reverse=True):
        expected = Path(f"{target}.sha256")
        if expected.exists() and expected.read_text().split()[0] == hashlib.sha256(target.read_bytes()).hexdigest():
            return target
    raise StickError("照合済みの全 Flash バックアップがありません。backup を先に実行してください。")


def write(images: list[tuple[int, Path]]) -> None:
    from esptool.cmds import write_flash

    loader = open_loader(current_port())
    size = flash_bytes(loader)
    if any(offset + path.stat().st_size > size for offset, path in images):
        raise StickError("イメージが Flash より大きいです。機種の指定を確認してください。")
    write_flash(loader, [(offset, str(path)) for offset, path in images])
    for offset, path in images:
        data = path.read_bytes()
        if loader.flash_md5sum(offset, len(data)).lower() != hashlib.md5(data).hexdigest():
            raise StickError(f"{offset:#x} の照合に失敗しました。もう一度書き込んでください。")
    finish(loader)
    print("書き込みと照合が完了しました。")


def flash(arguments: argparse.Namespace) -> None:
    latest_backup()
    names = {
        0x1000: "BugChecker.ino.bootloader.bin",
        0x8000: "BugChecker.ino.partitions.bin",
        0xE000: "boot_app0.bin",
        0x10000: "BugChecker.ino.bin",
    }
    images = [(offset, arguments.build / name) for offset, name in names.items()]
    missing = [str(path) for _, path in images if not path.exists()]
    if missing:
        raise StickError(f"ビルド結果がありません: {', '.join(missing)}")
    write(images)


def pilot(arguments: argparse.Namespace) -> None:
    """Update only BugChecker's confirmed single-app partition."""
    from esptool.cmds import write_flash

    if latest_backup().stat().st_size != 0x400000:
        raise StickError("4 MiB のバックアップを確認してください。")
    build = ROOT / ".local" / arguments.mode / "BugPilot/build"
    app = build / "BugPilot.ino.bin"
    table = (build / "BugPilot.ino.partitions.bin").read_bytes()
    data = app.read_bytes()
    if (data[:1] != b"\xe9" or len(data) > 0x300000 or b"BUG version=Pilot1" not in data
            or table[64:76] != struct.pack("<HBBII", 0x50AA, 0, 16, 0x10000, 0x300000)):
        raise StickError("BugPilot のイメージまたは区画を確認してください。")
    loader = open_loader(current_port())
    try:
        if flash_bytes(loader) != 0x400000 or loader.flash_md5sum(0x8000, len(table)).lower() != hashlib.md5(table).hexdigest():
            raise StickError("本体と区画が違います。BugChecker の環境が必要です。")
        write_flash(loader, [(0x10000, str(app))])
        if loader.flash_md5sum(0x10000, len(data)).lower() != hashlib.md5(data).hexdigest():
            raise StickError("BugPilot の照合に失敗しました。")
    finally:
        finish(loader)
    print(f"BugPilot ({arguments.mode}) の書き込みと照合が完了しました。")


def locked_status() -> str:
    import serial

    port = current_port()
    if port.startswith("ftdi://"):
        import pyftdi.serialext  # noqa: F401
    with serial.serial_for_url(port, baudrate=BAUD, timeout=0.3, write_timeout=1) as link:
        link.dtr = link.rts = False
        deadline = time.monotonic() + 9
        while time.monotonic() < deadline:
            line = link.readline(256).decode("ascii", errors="replace").strip()
            if line.startswith(("BUG version=1.0.0 board=StickC Plus ", "BUG version=Pilot1 board=StickC+ ")):
                if "armed=0 moving=0" not in line:
                    raise StickError("操作中です。Stick の B で停止してください。")
                print(line, flush=True)
                return line
    raise StickError("停止中の BugChecker または BugPilot が見つかりません。")


def commission(arguments: argparse.Namespace) -> None:
    """Check the registered electronics, then test radio with motor output disabled first."""
    if not 0 <= arguments.wait <= 600:
        raise StickError("待ち時間は 0 から 600 秒です。")
    latest_backup()
    for mode in ("preview", "motors"):
        build = ROOT / ".local" / mode / "BugPilot/build"
        if not (build / "BugPilot.ino.bin").exists():
            raise StickError("先に task radio:build と task pilot:build を実行してください。")
    deadline = time.monotonic() + arguments.wait
    while True:
        try:
            current_port()
            break
        except StickError:
            if time.monotonic() >= deadline:
                raise
            time.sleep(2)
    time.sleep(1)
    locked_status()
    pilot(argparse.Namespace(mode="preview"))
    time.sleep(2)
    state = locked_status()
    if "motors=0 radio=1 link=1" not in state:
        raise StickError("確認版のまま停止します。Cardputer の電源とペア設定を確認してください。")
    pilot(argparse.Namespace(mode="motors"))
    time.sleep(2)
    state = locked_status()
    if "motors=1 radio=1 link=1" not in state:
        raise StickError("実走版で無線の応答がありません。")
    if "online=0" in state:
        raise StickError("書き込み済み。台座 0x38 が応答しないためロック中です。")
    print("Stick の書き込み、台座、無線受信、起動時のロックを確認しました。")


def restore(arguments: argparse.Namespace) -> None:
    write([(0, arguments.backup or latest_backup())])


def bind(_arguments: argparse.Namespace) -> None:
    device = choose_stick("")
    path = ROOT / ".env"
    path.write_text(f"STICK_USB_SERIAL={attribute(device, 'serial')}\n")
    path.chmod(0o600)
    print("この Stick を書き込み対象として .env に登録しました。")


def send(arguments: argparse.Namespace) -> None:
    import serial

    port = current_port()
    if port.startswith("ftdi://"):
        import pyftdi.serialext  # noqa: F401
    link = serial.serial_for_url(port, baudrate=BAUD, timeout=0.2)
    try:
        # DTR と RTS が片方だけ有効だとリセットや書き込み待ちになるため、両方を無効にする。
        link.dtr = False
        link.rts = False
        # ポートを開くと Stick が再起動することがある。確認ツールの最初の報告を待ってから送る。
        received = b""
        deadline = time.monotonic() + 6
        while b"BUG version=" not in received:
            if time.monotonic() > deadline:
                raise StickError("確認ツールから応答がありません。checker:install:run を先に実行してください。")
            received += link.read(256)
        for text in arguments.text:
            link.write(f"{text}\n".encode())
            time.sleep(0.3)
        deadline = time.monotonic() + arguments.seconds
        while time.monotonic() < deadline:
            sys.stdout.write(link.read(256).decode("utf-8", "replace"))
            sys.stdout.flush()
    finally:
        link.close()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    commands.add_parser("bind", help="接続中の 1 台を対象として登録する")
    commands.add_parser("backup", help="全 Flash を保存して照合する (4 MB で約 7 分)")
    flash_parser = commands.add_parser("flash", help="確認ツールを書き込む")
    flash_parser.add_argument("--build", type=Path, default=ROOT / ".local/build/checker")
    restore_parser = commands.add_parser("restore", help="バックアップから全体を戻す")
    restore_parser.add_argument("backup", type=Path, nargs="?")
    pilot_parser = commands.add_parser("pilot", help="BugPilot をアプリ区画に書き込む")
    pilot_parser.add_argument("mode", choices=("preview", "motors"))
    setup_parser = commands.add_parser("commission", help="登録済みの Stick に確認版と実走版を書き込む")
    setup_parser.add_argument("--wait", type=int, default=0, help="USB の接続を待つ秒数")
    for item in (flash_parser, restore_parser, pilot_parser, setup_parser):
        item.add_argument("--allow-flash", action="store_true")
    send_parser = commands.add_parser("send", help="コマンドを送り、応答を表示する")
    send_parser.add_argument("text", nargs="*")
    send_parser.add_argument("--seconds", type=float, default=5)
    arguments = parser.parse_args()
    actions = {
        "bind": bind, "backup": backup, "flash": flash, "pilot": pilot, "commission": commission,
        "restore": restore, "send": send,
    }
    try:
        if arguments.command in ("flash", "restore", "pilot", "commission") and not arguments.allow_flash:
            raise StickError("Flash を書き換えます。対象を確認して --allow-flash を付けてください。")
        actions[arguments.command](arguments)
    except StickError as error:
        print(f"エラー: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
