"""Checks that need no game files. Run with: python -m unittest discover -s tests"""
import struct
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import dat  # noqa: E402
import text  # noqa: E402


def sample():
    """A database with two buckets and three records."""
    out = bytearray(4 * 1024)
    struct.pack_into("<8I", out, 0, dat.MAGIC, 1024, 1024, 1024, 8, 1024, 48, 0)
    struct.pack_into("<I", out, 32, 122)
    struct.pack_into("<256I", out, 1024, *([2048] * 128 + [3072] * 128))
    for start in (2048, 3072):
        for i in range(48):
            struct.pack_into("<I", out, start + 60 + i * 20, dat.FREE)
    for start, slot, key, value in ((2048, 0, b"a\0", b"one \0"), (2048, 7, b"b\0", b"two \0"), (3072, 3, b"c\0", b"\1\0\0\0three\0")):
        struct.pack_into("<5I", out, start + 60 + slot * 20, slot + 1, 9, len(out), len(key), len(value))
        struct.pack_into("<I", out, start + 56, struct.unpack_from("<I", out, start + 56)[0] + 1)
        out += key + value
    return bytes(out)


class Database(unittest.TestCase):
    def test_round_trip(self):
        self.assertEqual(dat.read(dat.write(sample(), {})), {b"a\0": b"one \0", b"b\0": b"two \0", b"c\0": b"\1\0\0\0three\0"})

    def test_replace(self):
        longer = "很长的一段中文。".encode("gb2312") * 40 + b"\0"
        result = dat.read(dat.write(sample(), {b"b\0": longer}))
        self.assertEqual(result[b"b\0"], longer)
        self.assertEqual(result[b"a\0"], b"one \0")

    def test_rejects(self):
        self.assertRaises(ValueError, dat.write, sample(), {b"missing\0": b"x"})
        self.assertRaises(ValueError, dat.read, b"\0" * 4096)


class Encoding(unittest.TestCase):
    def test_both_bytes_are_high(self):
        for ch in "中文，。！？——……·“”《》（）、：；":
            code = text.encode(ch)
            self.assertEqual(len(code), 2)
            self.assertGreaterEqual(min(code), 0xA1)
            self.assertEqual(text.decode(code), ch)

    def test_outside(self):
        self.assertRaises(UnicodeEncodeError, text.encode, "啰")


if __name__ == "__main__":
    unittest.main()
