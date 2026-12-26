import subprocess
import tempfile
import unittest
from pathlib import Path


class DriveTest(unittest.TestCase):
    def test_drive(self):
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / "drive"
            test = Path(__file__).with_name("drive.cpp")
            subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror", str(test), "-o", str(binary)], check=True)
            subprocess.run([str(binary)], check=True)
