import hashlib
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
import stick  # noqa: E402


class SysfsTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.sysfs = Path(temporary.name)

    def add(self, name, vendor, product, serial):
        device = self.sysfs / name
        device.mkdir()
        for key, value in {"idVendor": vendor, "idProduct": product, "serial": serial}.items():
            (device / key).write_text(value + "\n")
        return device

    def test_ignores_other_esp32_boards(self):
        self.add("1-2", "303a", "1001", "cardputer")
        device = self.add("3-1.2", "0403", "6001", "stick")
        self.assertEqual(stick.choose_stick("", self.sysfs), device)

    def test_rejects_ambiguous_or_different_stick(self):
        self.add("1-1", "0403", "6001", "one")
        self.add("1-2", "1a86", "55d4", "two")
        with self.assertRaises(stick.StickError):
            stick.choose_stick("", self.sysfs)
        with self.assertRaises(stick.StickError):
            stick.choose_stick("three", self.sysfs)

    def test_prefers_kernel_port_and_falls_back_to_libusb(self):
        device = self.add("3-1.2", "0403", "6001", "stick")
        self.assertEqual(stick.port_url(device), "ftdi://0x0403:0x6001:stick/1")
        (device / "3-1.2:1.0/ttyUSB0").mkdir(parents=True)
        self.assertEqual(stick.port_url(device), "/dev/ttyUSB0")


class BackupTest(unittest.TestCase):
    def test_skips_incomplete_and_corrupt_backups(self):
        with tempfile.TemporaryDirectory() as name:
            root = Path(name)
            good, corrupt, partial = root / "1", root / "2", root / "3"
            for directory in (good, corrupt, partial):
                directory.mkdir()
            image = good / "flash-4.bin"
            image.write_bytes(b"good")
            Path(f"{image}.sha256").write_text(hashlib.sha256(b"good").hexdigest() + "  flash-4.bin\n")
            (corrupt / "flash-4.bin").write_bytes(b"bad!")
            (corrupt / "flash-4.bin.sha256").write_text("0" * 64 + "  flash-4.bin\n")
            (partial / "flash.partial").write_bytes(b"go")
            self.assertEqual(stick.latest_backup(root), image)

    def test_reports_missing_backup(self):
        with tempfile.TemporaryDirectory() as name, self.assertRaises(stick.StickError):
            stick.latest_backup(Path(name))


class PermissionTest(unittest.TestCase):
    def test_flash_and_restore_need_explicit_flag(self):
        for command in ("flash", "restore"):
            result = subprocess.run(
                [sys.executable, str(ROOT / "scripts/stick.py"), command], capture_output=True, text=True, check=False
            )
            self.assertEqual(result.returncode, 1)
            self.assertIn("--allow-flash", result.stderr)


if __name__ == "__main__":
    unittest.main()
