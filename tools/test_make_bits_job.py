"""Tests for make_bits_job. Run: python3 -m unittest discover -s tools"""

from __future__ import annotations

import base64
import re
import struct
import unittest
import zlib
from pathlib import Path

import make_bits_job as mb

ORDER = [
    "BEGIN",
    "SCHEMA",
    "MACHINE",
    "MATERIAL",
    "STOCK",
    "ORIGIN",
    "CAM",
    "UNIT",
    "MAXFEEDRATE",
    "TOOL",
    "TIME",
]
ORDER += ["TOOLPATH", "END"]


class JobTests(unittest.TestCase):
    def setUp(self) -> None:
        self.text = mb.job()
        self.lines = self.text.splitlines()

    def test_header_in_studio_order(self) -> None:
        tags = [ln[6:].split("|")[0] for ln in self.lines if ln.startswith(";@MKR|")]
        seen = [t for i, t in enumerate(tags) if i == 0 or tags[i - 1] != t]  # TOOL x6 -> TOOL
        self.assertEqual(seen, ORDER)
        self.assertEqual(self.lines[0], ";@MKR|BEGIN")
        self.assertEqual(tags.count("TOOL"), 6)

    def test_six_kinds_named_the_makera_way(self) -> None:
        names = re.findall(r";@MKR\|TOOL\|number=(\d)\|id=\|name=([^|]+)\|type=([^|]+)\|", self.text)
        self.assertEqual([n for n, _, _ in names], ["1", "2", "3", "4", "5", "6"])
        kinds = " ".join(name.lower() for _, name, _ in names)
        for word in ("drill", "corn", "chamfer", "single flute", "ball nose", "thread mill"):
            self.assertIn(word, kinds)
        self.assertTrue({t for _, _, t in names} <= {"Flat End", "Drill", "Engraving"})

    def test_tool_changes_written_t_then_m6(self) -> None:
        m6 = [ln for ln in self.lines if re.search(r"\bM0*6\b", ln) and not ln.startswith(("(", ";"))]
        self.assertEqual(m6, [f"T{n} M6" for n in range(1, 7)])

    def test_moves_stay_at_clearance(self) -> None:
        # No Z move but the machine-coordinate clearance, no spindle.
        code = [ln for ln in self.lines if ln and not ln.startswith((";", "("))]
        for ln in code:
            self.assertNotRegex(ln, r"\bM0*[345]\b")
            if "Z" in ln:
                self.assertEqual(ln, "G53 G0 Z-1")

    def test_thumbnail_is_an_800x600_png(self) -> None:
        i = self.lines.index(";(thumbnail_image_begin)")
        self.assertEqual(self.lines[i + 2], ";(thumbnail_image_end)")
        png = base64.b64decode(self.lines[i + 1][1:])
        self.assertEqual(png[:8], b"\x89PNG\r\n\x1a\n")
        w, h = struct.unpack(">II", png[16:24])
        self.assertEqual((w, h), (800, 600))
        # Every chunk's CRC holds.
        pos = 8
        while pos < len(png):
            (n,) = struct.unpack(">I", png[pos : pos + 4])
            tag, data = png[pos + 4 : pos + 8], png[pos + 8 : pos + 8 + n]
            self.assertEqual(struct.unpack(">I", png[pos + 8 + n : pos + 12 + n])[0], zlib.crc32(tag + data))
            pos += 12 + n

    def test_checked_in_file_is_current(self) -> None:
        path = Path(__file__).resolve().parent.parent / "gcode" / "z1mba-bits.nc"
        self.assertEqual(path.read_text(encoding="utf-8"), self.text, "run python3 tools/make_bits_job.py")


if __name__ == "__main__":
    unittest.main()
