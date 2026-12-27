import hashlib
import struct
import sys
import unittest
from contextlib import nullcontext
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
import plus2 as p


def sample_clock():
    image = bytearray(b"\xff" * p.FLASH)
    for i, (type_, sub, addr, size) in enumerate(p.LAYOUT):
        struct.pack_into("<HBBII", image, p.TABLE + i * 32, 0x50AA, type_, sub, addr, size)
    image[p.OTA:p.SELECT] = p.selector(1)
    image[p.SELECT:p.SELECT+4] = bytes(4)
    start = b"\xe9STICKC_PLUS2 WC VOICE TIMER"
    image[p.CLOCK:p.CLOCK+len(start)] = start
    return image


class Plus2(unittest.TestCase):
    def test_selector(self):
        self.assertEqual(p.selector(1)[28:32], bytes.fromhex("9a984347"))
        self.assertEqual(len(p.selector(2)), p.SECTOR)
        self.assertEqual(p.selector(2)[:4], bytes([2, 0, 0, 0]))
        self.assertEqual(p.PILOT, p.CLOCK+p.SIZE)
        self.assertEqual(p.PILOT+p.SIZE, 0x290000)

    def test_original_and_conflicts(self):
        image = sample_clock()
        p.check_original(image)
        for offset, value in ((p.TABLE+64+4, 1), (p.OTA+28, 0), (p.SELECT, 2),
                              (p.CLOCK, 0), (p.PILOT, 0xE9)):
            changed = image.copy()
            changed[offset] = value
            with self.assertRaises(ValueError):
                p.check_original(changed)
        with self.assertRaises(ValueError):
            p.check_original(image[:0x400000])

    def test_reject_bad_image(self):
        body = bytearray(512)
        body[0], body[3] = 0xE9, 0x3F
        body.extend(b"BUG version=Pilot1 board=StickCPlus2")
        image = body + hashlib.sha256(body).digest()
        p.check_app(image)
        for pos in (0, 3, 12, 200, -1):
            damaged = image.copy()
            damaged[pos] ^= 1
            with self.assertRaises(ValueError):
                p.check_app(damaged)
        with self.assertRaises(ValueError):
            p.check_app(image + bytes(p.SIZE))

    def test_updated_clock_requires_exact_file_and_unchanged_tail(self):
        saved = sample_clock()
        saved[p.PILOT - 1] = 0x42
        saved = bytes(saved)
        clock = b"\xe9STICKC_PLUS2 WC VOICE TIMER updated"
        device = bytearray(saved)
        device[p.SELECT:p.CLOCK] = p.selector(2)
        device[p.CLOCK:p.CLOCK+p.SECTOR] = clock.ljust(p.SECTOR, b"\xff")
        chip = Mock()
        chip.flash_md5sum.side_effect = lambda a, n: hashlib.md5(device[a:a+n]).hexdigest()
        chip.read_flash.side_effect = lambda a, n: bytes(device[a:a+n])

        def program(chip, pieces, **kwargs):
            for offset, data in pieces:
                device[offset:offset+len(data)] = data

        write = Mock(side_effect=program)
        with (TemporaryDirectory() as tmp, patch.object(p, "LOCAL", Path(tmp)),
              patch.object(p, "UPDATED_CLOCK_SHA256", p.digest(clock)),
              patch.object(p, "original", return_value=(saved, b"")),
              patch.object(p, "loader", return_value=nullcontext((chip, b""))),
              patch.dict(sys.modules, {"esptool.cmds": Mock(write_flash=write)}),
              patch("builtins.print")):
            file = Path(tmp) / "plus2" / "WristClock-StickC-Plus2.bin"
            file.parent.mkdir()
            with self.assertRaises(ValueError):
                p.install("clock")
            file.write_bytes(clock + b"corrupt")
            with self.assertRaises(ValueError):
                p.install("clock")
            file.write_bytes(clock)
            for offset in (p.CLOCK + 1, p.CLOCK + len(clock), p.PILOT - 1):
                device[offset] ^= 1
                with self.assertRaises(ValueError):
                    p.install("clock")
                device[offset] ^= 1
            write.assert_not_called()
            before = bytes(device)
            p.install("clock")
            write.assert_called_once_with(chip, [(p.SELECT, saved[p.SELECT:p.CLOCK])], no_progress=True)
            self.assertEqual(device[p.CLOCK:], before[p.CLOCK:])

    def test_clock_slot_survives_switches(self):
        saved = bytes(sample_clock())
        device = bytearray(saved)
        chip = Mock()
        chip.flash_md5sum.side_effect = lambda a, n: hashlib.md5(device[a:a+n]).hexdigest()
        chip.read_flash.side_effect = lambda a, n: bytes(device[a:a+n])
        addresses = []

        def program(chip, pieces, **kwargs):
            for offset, data in pieces:
                addresses.append(offset)
                device[offset:offset+len(data)] = data

        with TemporaryDirectory() as tmp:
            root = Path(tmp)
            for mode in ("preview", "motors"):
                build = root / ("plus2-" + mode) / "BugPilot/build"
                build.mkdir(parents=True)
                firmware = bytearray(512)
                firmware[0], firmware[3] = 0xE9, 0x3F
                firmware.extend(b"BUG version=Pilot1 board=StickCPlus2 " + mode.encode())
                (build / "BugPilot.ino.bin").write_bytes(firmware + hashlib.sha256(firmware).digest())
                (build / "BugPilot.ino.partitions.bin").write_bytes(saved[p.TABLE:p.TABLE+0xC00])
                (build.parent / "Pair.h").write_text(
                    f"constexpr bool MotorEnable = {str(mode == 'motors').lower()};")
            with (patch.object(p, "LOCAL", root), patch.object(p, "original", return_value=(saved, b"")),
                  patch.object(p, "loader", return_value=nullcontext((chip, b""))),
                  patch.dict(sys.modules, {"esptool.cmds": Mock(write_flash=program)}),
                  patch("builtins.print")):
                p.install("preview")
                self.assertEqual(addresses, [p.PILOT, p.SELECT])
                p.install("motors")
                self.assertEqual(addresses[-3:], [p.SELECT, p.PILOT, p.SELECT])
                self.assertEqual(device[p.SELECT:p.CLOCK], p.selector(2))
                p.install("clock")
                self.assertEqual(device[:p.PILOT], saved[:p.PILOT])
                self.assertEqual(device[p.END:], saved[p.END:])
                previous = len(addresses)
                device[p.PILOT+42] ^= 1
                with self.assertRaises(ValueError):
                    p.install("preview")
                self.assertEqual(len(addresses), previous)
