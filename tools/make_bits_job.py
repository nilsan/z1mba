#!/usr/bin/env python3
"""Make gcode/z1mba-bits.nc: an air job that asks for six different bits.

    python3 tools/make_bits_job.py [gcode/z1mba-bits.nc]

For seeing z1mba's bit names and pictograms on the panel: a drill, a corn, a
chamfer, a single flute, a ball nose and a thread mill, each with a Makera tool
table line (;@MKR|TOOL), so the screen can say "insert Drill 1 mm" and draw the
bit. No spindle and no cutting: every move is at the machine's top clearance
(G53 Z-1) around machine X-100 Y-100, as in z1mba-toolchange.nc. Each change
parks the head, waits for the front button and measures the bit on the sensor.

What the file follows, from the cnc-facing project's machine tests:
  - the ;@MKR| header in Makera Studio's field order (TOOL before TIME), with
    STOCK and ORIGIN so Studio draws a stock box;
  - tool changes written `T<n> M6` (the `M6 T<n>` form blanks Studio's preview);
  - Makera's thumbnail trailer: one base64 800x600 PNG line between
    ;(thumbnail_image_begin) and ;(thumbnail_image_end), the job list's tile.
Studio only knows a few tool types, so the kind of bit is in its name (the way
Makera names them, "2mm Corn") and the type is one Studio is known to accept.
"""

from __future__ import annotations

import argparse
import base64
import struct
import zlib
from dataclasses import dataclass
from pathlib import Path

VERSION = "0.5.0"


@dataclass(frozen=True)
class Bit:
    number: int
    name: str
    type: str  # Makera Studio's type: Flat End, Drill, Engraving
    kind: str  # for the thumbnail's pictogram
    diameter: float
    tip: float
    half_angle: float = 0.0


BITS = [
    Bit(1, "1*10mm Drill", "Drill", "drill", 1, 1),
    Bit(2, "2mm Corn", "Flat End", "corn", 2, 2),
    Bit(3, "3.175mm*90° Chamfering", "Engraving", "chamfer", 3.175, 0.1, 45),
    Bit(4, "3.175*12mm Single Flute", "Flat End", "single", 3.175, 3.175),
    Bit(5, "2*12mm ball nose", "Flat End", "ball", 2, 2),
    Bit(6, "M3*0.5 Thread Mill", "Flat End", "thread", 2.4, 2.4),
]

SECONDS_PER_BIT = 40  # the change, measuring, a small square and a dwell


def g(v: float) -> str:
    """%g, as Makera writes numbers."""
    return f"{v:g}"


def header() -> list[str]:
    lines = [
        ";@MKR|BEGIN",
        ";@MKR|SCHEMA|v=1.0.0",
        ";@MKR|MACHINE|id=Z1|name=Makera Z1",
        ";@MKR|MATERIAL|id=|name3=other|name1=Other|name2=Air",
        ";@MKR|STOCK|id=cuboid|length=60|width=40|height=10|diameter=50",
        ";@MKR|ORIGIN|id=0|type_name=topFrontLeft|x=-30|y=-20|z=5",
        f";@MKR|CAM|id=z1mba|name=z1mba|v={VERSION}",
        ";@MKR|UNIT|value=mm",
        ";@MKR|MAXFEEDRATE|value=600",
    ]
    for b in BITS:
        lines.append(
            f";@MKR|TOOL|number={b.number}|id=|name={b.name} - z1mba test|type={b.type}"
            f"|sticklength=0|handlediameter=3.175|flutelength=10|diameter={g(b.diameter)}"
            f"|tipdiameter={g(b.tip)}|cornerradius=0|angle=0|halfAngle={g(b.half_angle)}"
        )
    lines.append(f";@MKR|TIME|seconds={len(BITS) * SECONDS_PER_BIT:.2f}")
    for b in BITS:
        lines.append(
            f";@MKR|TOOLPATH|number={b.number}|tool_number={b.number}|name=[T{b.number}]{b.kind} test"
        )
    lines.append(";@MKR|END")
    return lines


def body() -> list[str]:
    lines = [
        "; z1mba bits test: six tool changes, T1 to T6. No spindle, no cutting.",
        "; Every move is at the top clearance (G53 Z-1), around machine X-100 Y-100.",
        "; At each change: put any bit in (or keep the one you have), press the button.",
        "G21",
        "G90",
        "G53 G0 Z-1",
        "G53 G0 X-100 Y-100",
    ]
    for b in BITS:
        lines += [
            f"(T{b.number}: {b.name})",
            f"T{b.number} M6",
            "G53 G0 Z-1",
            "G53 G0 X-100 Y-100",
            "G91",
            "G1 X-10 F600",
            "G1 Y-10",
            "G1 X10",
            "G1 Y10",
            "G90",
            "G4 S3",
        ]
    lines += ["G53 G0 Z-1", "M2"]
    return lines


# --- the thumbnail: the six bits side by side, with their T-numbers ---------

W, H = 800, 600
PAPER, INK, RED = (255, 255, 255), (24, 24, 24), (200, 34, 34)


class Image:
    def __init__(self, w: int, h: int, bg: tuple[int, int, int]) -> None:
        self.w, self.h = w, h
        self.px = [bytearray(bytes(bg) * w) for _ in range(h)]

    def dot(self, x: int, y: int, c: tuple[int, int, int]) -> None:
        if 0 <= x < self.w and 0 <= y < self.h:
            self.px[y][3 * x : 3 * x + 3] = bytes(c)

    def box(self, x: int, y: int, w: int, h: int, c: tuple[int, int, int]) -> None:
        for yy in range(max(0, y), min(self.h, y + h)):
            x0, x1 = max(0, x), min(self.w, x + w)
            if x1 > x0:
                self.px[yy][3 * x0 : 3 * x1] = bytes(c) * (x1 - x0)

    def disc(self, cx: int, cy: int, r: int, c: tuple[int, int, int]) -> None:
        for yy in range(cy - r, cy + r + 1):
            dx = int((r * r - (yy - cy) ** 2) ** 0.5)
            self.box(cx - dx, yy, 2 * dx + 1, 1, c)

    def poly(self, pts: list[tuple[float, float]], c: tuple[int, int, int]) -> None:
        """A filled convex or concave polygon, by scanlines."""
        ys = [p[1] for p in pts]
        for yy in range(int(min(ys)), int(max(ys)) + 1):
            y = yy + 0.5
            xs = []
            for (x0, y0), (x1, y1) in zip(pts, pts[1:] + pts[:1]):
                if (y0 <= y < y1) or (y1 <= y < y0):
                    xs.append(x0 + (y - y0) * (x1 - x0) / (y1 - y0))
            xs.sort()
            for a, b in zip(xs[::2], xs[1::2]):
                self.box(round(a), yy, round(b) - round(a), 1, c)

    def png(self) -> bytes:
        raw = b"".join(b"\x00" + bytes(row) for row in self.px)

        def chunk(tag: bytes, data: bytes) -> bytes:
            return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

        ihdr = struct.pack(">IIBBBBB", self.w, self.h, 8, 2, 0, 0, 0)
        return (
            b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", ihdr)
            + chunk(b"IDAT", zlib.compress(raw, 9))
            + chunk(b"IEND", b"")
        )


def draw_bit(im: Image, kind: str, x: int, y: int, w: int, h: int) -> None:
    """The same side views as the screen (z1_screen.h, draw_bit), bigger."""
    cx, bottom = x + w // 2, y + h
    shank_h = h * 2 // 5
    top = y + shank_h
    body_h = h - shank_h

    def flutes(bx: int, by: int, bw: int, bh: int, band: int, pitch: int) -> None:
        rise = bw // 2
        yy = by + pitch // 2
        while yy + rise + band < by + bh:
            im.poly([(bx, yy + rise), (bx + bw, yy), (bx + bw, yy + band), (bx, yy + rise + band)], PAPER)
            yy += pitch

    if kind != "drill":
        im.box(cx - w // 4, y, w // 2, shank_h + 1, INK)
    if kind == "drill":
        dw, point = w * 3 // 5, w * 9 // 25
        im.box(cx - dw // 2, y, dw, h - point, INK)
        im.poly([(cx - dw / 2, bottom - point), (cx + dw / 2, bottom - point), (cx, bottom)], INK)
        flutes(cx - dw // 2, top, dw, body_h - point, max(3, h // 40), max(8, dw * 4 // 5))
    elif kind in ("corn", "single"):
        im.box(x, top, w, body_h, INK)
        if kind == "corn":
            cell = max(6, w // 5)
            for row, yy in enumerate(range(top + cell // 2, bottom - cell // 2, cell)):
                for xx in range(x + (cell if row % 2 else cell // 2), x + w - 3, cell):
                    im.box(xx, yy, cell // 3, cell // 3, PAPER)
        else:
            flutes(x, top, w, body_h, max(6, body_h // 6), w + body_h // 3)
    elif kind == "chamfer":
        collar = body_h // 4
        im.box(x, top, w, collar, INK)
        im.poly([(x, top + collar), (x + w, top + collar), (cx, min(bottom, top + collar + w // 2))], INK)
    elif kind == "ball":
        r = w // 2
        im.box(x, top, w, body_h - r, INK)
        im.disc(cx, bottom - r, r, INK)
        flutes(x, top, w, body_h - r, max(3, h // 40), max(8, w * 4 // 5))
    elif kind == "thread":
        neck, core, head = max(4, w // 4), max(4, w // 3), body_h // 2
        im.box(cx - neck // 2, top, neck, body_h - head + 1, INK)
        im.box(cx - core // 2, bottom - head, core, head, INK)
        pitch = head // 3
        for i in range(3):
            ty = bottom - head + i * pitch
            im.poly([(cx - core / 2, ty), (cx - core / 2, ty + pitch - 1), (x, ty + pitch / 2)], INK)
            im.poly([(cx + core / 2, ty), (cx + core / 2, ty + pitch - 1), (x + w, ty + pitch / 2)], INK)


# A blocky 3x5 font, just for "T" and the digits.
GLYPHS = {
    "T": ["###", ".#.", ".#.", ".#.", ".#."],
    "1": [".#.", "##.", ".#.", ".#.", "###"],
    "2": ["##.", "..#", ".#.", "#..", "###"],
    "3": ["##.", "..#", ".#.", "..#", "##."],
    "4": ["#.#", "#.#", "###", "..#", "..#"],
    "5": ["###", "#..", "##.", "..#", "##."],
    "6": [".##", "#..", "###", "#.#", "###"],
}


def text(im: Image, s: str, x: int, y: int, cell: int, c: tuple[int, int, int]) -> None:
    for i, ch in enumerate(s):
        for r, row in enumerate(GLYPHS[ch]):
            for k, on in enumerate(row):
                if on == "#":
                    im.box(x + (i * 4 + k) * cell, y + r * cell, cell, cell, c)


def thumbnail() -> bytes:
    im = Image(W, H, PAPER)
    im.box(0, 0, W, 70, RED)  # the tool-change red
    slot = W // len(BITS)
    for i, b in enumerate(BITS):
        x0 = i * slot
        bw = slot * 2 // 5
        draw_bit(im, b.kind, x0 + (slot - bw) // 2, 110, bw, 330)
        label = f"T{b.number}"
        cell = 9
        text(im, label, x0 + (slot - (len(label) * 4 - 1) * cell) // 2, 480, cell, INK)
    return im.png()


def job() -> str:
    png = thumbnail()
    trailer = [
        ";(thumbnail_image_begin)",
        ";" + base64.b64encode(png).decode("ascii"),
        ";(thumbnail_image_end)",
    ]
    return "\n".join(header() + body() + trailer) + "\n"


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument(
        "out", nargs="?", default=str(Path(__file__).resolve().parent.parent / "gcode" / "z1mba-bits.nc")
    )
    a = ap.parse_args(argv)
    Path(a.out).write_text(job(), encoding="utf-8")
    print(f"wrote {a.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
