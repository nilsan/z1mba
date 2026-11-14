"""Tests for screen_presets. Run: python3 -m unittest discover -s tools"""

from __future__ import annotations

import pathlib
import tempfile
import unittest

import screen_presets

REPO = pathlib.Path(__file__).resolve().parent.parent


class PresetTests(unittest.TestCase):
    def test_reads_substitutions(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            pathlib.Path(d, "tiny.yaml").write_text(
                'substitutions:\n  screen_width: "250"  # after rotation\n  screen_height: "122"\n'
                '  font_small: "12"\n  font_medium: 18\n  font_big: "60"\n\ndisplay:\n  - rotation: 90\n'
            )
            self.assertEqual(screen_presets.presets(pathlib.Path(d)), [("tiny", [250, 122, 12, 18, 60])])

    def test_missing_key_is_an_error(self) -> None:
        with tempfile.TemporaryDirectory() as d:
            pathlib.Path(d, "bad.yaml").write_text('substitutions:\n  screen_width: "250"\n')
            with self.assertRaisesRegex(ValueError, "screen_height"):
                screen_presets.presets(pathlib.Path(d))

    def test_every_shipped_preset_reads(self) -> None:
        found = screen_presets.presets(REPO / "screens")
        self.assertIn("weact-2.9in-3c", [name for name, _ in found])
        for name, (w, h, small, medium, big) in found:
            with self.subTest(name):
                self.assertTrue(w > 0 and h > 0)
                self.assertLess(small, medium)
                self.assertLess(medium, big)


if __name__ == "__main__":
    unittest.main()
