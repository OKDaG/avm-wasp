# SPDX-License-Identifier: GPL-2.0-only
"""Run with python3 tests/test_calibration.py and BusyBox (ash, awk, hexdump).

Only synthetic factory records are used. OpenWrt and a router are not required.
"""
import itertools
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[1] / "host/files/usr/sbin/wasp-push"
PREFIX = bytes(0x980)
BUSYBOX = shutil.which("busybox")


def fixture(order=(0, 2, 1), *, version=2, header=b"\x00\x44\x04\x04",
            marker1=b"AVM7490_CAL1_", marker2=b"AVM7490_CAL2_", length=0x844):
    low = bytearray((i * 13 + 19) % 256 for i in range(0x440))
    low[:8] = bytes([version, 2]) + bytes(6)
    low[8:21] = marker1
    record = header + low + struct.pack("<H", sum(low) & 0xffff)
    high = bytearray((i * 19 + 13) % 256 for i in range(0x844))
    high[:12] = struct.pack("<H", length) + bytes(10)
    high[45:58] = marker2
    checksum = 0xffff
    for word, in struct.iter_unpack("<H", high):
        checksum ^= word
    high[2:4] = struct.pack("<H", checksum)
    # Type 1 is an opaque placeholder. Its body must not be read.
    payloads = (record[::-1].rjust(4097, b"\0"), bytes(17), (b"\xff" + high).ljust(4097, b"\0"))
    data = bytearray(PREFIX)
    for tag in order:
        body = payloads[tag]
        data.extend(struct.pack(">BBH", 2, tag, len(body)) + body)
    return data, low.hex(), high.hex()


class CalibrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not BUSYBOX:
            raise RuntimeError("BusyBox with ash, hexdump and awk is required")
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        cls.work = Path(temp.name)
        subprocess.run([BUSYBOX, "ash", "-n", SCRIPT], check=True)
        text = SCRIPT.read_text()
        # Exercise the actual calibration helpers and command dispatch with
        # local stand-ins for the flash device, JSON library and RPC client.
        helpers = text[text.index("is_7490() {"):text.index("\nq() {")]
        dispatch = text[text.index('case "${1:-all}" in'):]
        cls.harness = """
board_name() { echo "$BOARD"; }
find_mtd_chardev() { [ "$1" = urlader ] && echo fixture; }
hexdump() { echo "$3 $5" >>reads; busybox hexdump "$@"; }
awk() { busybox awk "$@"; }
json_init() { payload=; }
json_add_string() { [ "$1" = hex ] || exit 99; payload=$2; }
json_dump() { printf '%s' "$payload"; }
call() { printf '%s %s' "$1" "$2"; }
push_wireless() { printf wireless; }
""" + helpers + "\n" + dispatch
        (cls.work / "busybox").symlink_to(BUSYBOX)

    def invoke(self, data, method, ok=True, board="avm,fritz7490"):
        (self.work / "fixture").write_bytes(data)
        (self.work / "reads").write_text("")
        result = subprocess.run([BUSYBOX, "ash", "-c", self.harness, "test", method],
                                cwd=self.work, env={"PATH": str(self.work), "LC_ALL": "C", "BOARD": board},
                                text=True, capture_output=True, timeout=5)
        self.assertEqual(result.returncode, 0 if ok else 1, result.stderr)
        if not ok:
            self.assertRegex(result.stdout, r'^\{"error":"no valid (2\.4|5) GHz calibration in urlader"\}\s*$')
        return result.stdout.strip()

    def test_all_orders_and_read_boundaries(self):
        for order in itertools.permutations((0, 1, 2)):
            data, low, high = fixture(order)
            dect = 0x980 + order.index(1) * 4101 + 4
            for name, expected in (("caldata", low), ("caldata5g", high)):
                with self.subTest(order=order, radio=name):
                    self.assertEqual(self.invoke(data, name), name + " " + expected)
                    reads = (self.work / "reads").read_text().splitlines()
                    self.assertEqual(len(reads), 4)
                    for line in reads:
                        off, n = (int(s, 0) for s in line.split())
                        self.assertTrue(off + n <= dect or off >= dect + 17)

    def test_known_offsets_and_validated_legacy_fallback(self):
        for order, a, b in [((0, 2, 1), 0x1541, 0x198a), ((1, 0, 2), 0x1556, 0x199f)]:
            data, low, high = fixture(order)
            self.assertEqual(data[a:a + 0x440][::-1].hex(), low)
            self.assertEqual(data[b:b + 0x844].hex(), high)
            data[0x980:0x984] = bytes(4)
            if a == 0x1556:
                self.assertEqual(self.invoke(data, "caldata"), "caldata " + low)
                self.assertEqual(self.invoke(data, "caldata5g"), "caldata5g " + high)
                data[a] ^= 1
                data[b + 80] ^= 1
            self.invoke(data, "caldata", False)
            self.invoke(data, "caldata5g", False)

    def test_both_7490_variants_follow_the_records(self):
        for order in ((1, 0, 2), (0, 2, 1)):
            data, low, high = fixture(order)
            for board in ("avm,fritz7490", "avm,fritz7490-micron"):
                with self.subTest(order=order, board=board):
                    self.assertEqual(self.invoke(data, "all", board=board),
                                     f"caldata {low}\ncaldata5g {high}\nwireless")

    def test_other_boards_keep_fixed_offsets_without_7490_markers(self):
        data, low, high = fixture((1, 0, 2), marker1=b"OTHER00_CAL1_", marker2=b"OTHER00_CAL2_")
        for board in ("avm,fritz3490", "avm,fritz5490"):
            with self.subTest(board=board):
                self.assertEqual(self.invoke(data, "all", board=board),
                                 f"caldata {low}\ncaldata5g {high}\nwireless")
                self.assertEqual((self.work / "reads").read_text().splitlines(),
                                 ["0x1556 1088", "0x199f 2116"])

    def test_corruption_length_and_board_markers(self):
        for method, change in (
                ("caldata", dict(version=1)), ("caldata", dict(marker1=b"OTHER00_CAL1_")),
                ("caldata", dict(header=b"\x20\x44\x04\x04")),
                ("caldata", dict(header=b"\x00\x44\x14\x04")),
                ("caldata5g", dict(length=0x840)), ("caldata5g", dict(marker2=b"OTHER00_CAL2_"))):
            with self.subTest(method=method, change=change):
                self.invoke(fixture(**change)[0], method, False)
        for method, offset in (("caldata", 0x153f), ("caldata", 0x1541),
                               ("caldata5g", 0x198c), ("caldata5g", 0x198a + 0x843)):
            data = fixture()[0]
            data[offset] ^= 1
            self.invoke(data, method, False)
            self.invoke(data[:offset], method, False)

    def test_unknown_duplicate_or_invalid_records(self):
        for order in ((1, 1, 0, 2), (0, 0, 2), (0, 2, 2)):
            data = fixture(order)[0]
            for method in ("caldata", "caldata5g"):
                self.invoke(data, method, False)
        for offset in (0x980, 0x995):
            data = fixture((1, 0, 2))[0]
            data[offset + 3] ^= 1
            self.invoke(data, "caldata", False)
            self.invoke(data, "caldata5g", False)
        data = fixture((1, 0, 2))[0]
        data[0x995] = 3
        self.invoke(data, "caldata", False)
        self.invoke(data, "caldata5g", False)

    def test_missing_or_bad_pcie_radio_keeps_wmac(self):
        for order in ((0,), (1, 0), (0, 1, 2)):
            data, low, _ = fixture(order)
            if 2 in order:
                data[0x199f + 32] ^= 1
            self.assertEqual(self.invoke(data, "caldata"), "caldata " + low)
            self.invoke(data, "caldata5g", False)
            result = self.invoke(data, "all")
            self.assertTrue(result.startswith("caldata " + low))
            self.assertNotIn("caldata5g ", result)
            self.assertTrue(result.endswith("wireless"))
        self.invoke(bytes(0x3000), "all", False)


if __name__ == "__main__":
    unittest.main()
