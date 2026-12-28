#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 theghostonline
"""The icons Ghost VR 1.5.0 added, drawn here as white masks on a 24-unit grid: the Catalog's genres, the Library's views
and the menus' actions. Writes ghost-vr/assets/i (36 px) and ib (60 px), and ghost-vr/icons2.js that imports them.

  python3 app/tools/gen_icons.py      needs Pillow
"""
import math
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw

APP = Path(__file__).resolve().parent.parent / "ghost-vr"
W = 2.0   # the stroke, as the other icons have it


class Pen:
    """Draws on the 24 grid: strokes with round ends, fills, and cuts."""
    def __init__(self, size):
        self.u = size * 8 / 24
        self.m = Image.new("L", (size * 8, size * 8), 0)
        self.d = ImageDraw.Draw(self.m)

    def _pts(self, points):
        return [(x * self.u, y * self.u) for x, y in points]

    def line(self, *points, w=W, ink=255, close=False):
        points = [*points, points[0]] if close else points
        self.d.line(self._pts(points), fill=ink, width=round(w * self.u), joint="curve")
        for x, y in points:
            self.dot(x, y, w / 2, ink)

    def dot(self, x, y, r, ink=255):
        self.d.ellipse(self._pts([(x - r, y - r), (x + r, y + r)]), fill=ink)

    def ring(self, x, y, r, w=W, ink=255):
        self.dot(x, y, r + w / 2, ink)
        self.dot(x, y, r - w / 2, 255 - ink)

    def arc(self, x, y, r, a, b, w=W):
        o = r + w / 2
        self.d.arc(self._pts([(x - o, y - o), (x + o, y + o)]), a, b, fill=255, width=round(w * self.u))
        for t in (a, b):
            self.dot(x + r * math.cos(math.radians(t)), y + r * math.sin(math.radians(t)), w / 2)

    def poly(self, *points, ink=255):
        self.d.polygon(self._pts(points), fill=ink)

    def box(self, x0, y0, x1, y1, r=1.4, ink=255):
        self.d.rounded_rectangle(self._pts([(x0, y0), (x1, y1)]), radius=r * self.u, fill=ink)

    def frame(self, x0, y0, x1, y1, r=2.2, w=W):
        self.d.rounded_rectangle(self._pts([(x0, y0), (x1, y1)]), radius=r * self.u, outline=255, width=round(w * self.u))


def fire(p):
    p.poly(*curve([(12, 1.8), (13.4, 6.4), (18.6, 9.6), (19.4, 15.2), (16.4, 20.4), (12, 22), (7.6, 20.4), (4.6, 15.4), (6.0, 10.6), (8.4, 12.2), (8.6, 7.0)]))
    p.poly(*curve([(12.2, 12.4), (14.6, 15.4), (14.4, 18.4), (12, 19.8), (9.6, 18.4), (9.6, 15.8)]), ink=0)


def curve(points, steps=10):
    """A closed smooth line through the points (Catmull-Rom)."""
    out, n = [], len(points)
    for i in range(n):
        a, b, c, d = (points[(i + k) % n] for k in (-1, 0, 1, 2))
        for s in range(steps):
            t = s / steps
            out.append(tuple(0.5 * (2 * b[k] + (c[k] - a[k]) * t + (2 * a[k] - 5 * b[k] + 4 * c[k] - d[k]) * t * t
                                    + (3 * b[k] - a[k] - 3 * c[k] + d[k]) * t ** 3) for k in (0, 1)))
    return out


def target(p):
    p.ring(12, 12, 7)
    for a, b in (((12, 1.8), (12, 6.6)), ((12, 17.4), (12, 22.2)), ((1.8, 12), (6.6, 12)), ((17.4, 12), (22.2, 12))):
        p.line(a, b)
    p.dot(12, 12, 1.7)


def ghost(p):
    p.d.pieslice(p._pts([(4, 2), (20, 18)]), 180, 360, fill=255)
    p.poly((4, 10), (20, 10), (20, 21), (17.3, 18.9), (14.7, 21.4), (12, 18.9), (9.3, 21.4), (6.7, 18.9), (4, 21))
    p.dot(9.1, 10.2, 1.7, 0)
    p.dot(14.9, 10.2, 1.7, 0)


def compass(p):
    p.ring(12, 12, 9)
    p.poly((16.6, 7.4), (13.6, 13.6), (7.4, 16.6), (10.4, 10.4))
    p.dot(12, 12, 1.1, 0)


def puzzle(p):
    p.box(3, 8, 16, 21, 1.6)
    p.dot(9.5, 7.2, 2.7)
    p.dot(16.8, 14.5, 2.7)
    p.dot(9.5, 20.2, 2.4, 0)
    p.dot(3.8, 14.5, 2.4, 0)


def flag(p):
    p.line((5, 2.8), (5, 21.4))
    p.poly((6, 3.6), (20.4, 3.6), (17.6, 8.6), (20.4, 13.6), (6, 13.6))
    for x, y in ((8.6, 3.6), (13.6, 3.6), (6, 6.93), (11.1, 6.93), (8.6, 10.27), (13.6, 10.27)):
        p.poly((x, y), (x + 2.5, y), (x + 2.5, y + 3.33), (x, y + 3.33), ink=0)
    p.line((5, 3.6), (20, 3.6), w=1.2)
    p.line((5, 13.6), (20, 13.6), w=1.2)


def plane(p):
    p.poly((12, 1.6), (13.7, 4.6), (13.7, 9.4), (22, 14.4), (22, 16.8), (13.7, 14.2), (13.4, 18.6), (16.4, 20.8), (16.4, 22.4),
           (12, 21.2), (7.6, 22.4), (7.6, 20.8), (10.6, 18.6), (10.3, 14.2), (2, 16.8), (2, 14.4), (10.3, 9.4), (10.3, 4.6))


def cube(p):
    p.line((12, 2.6), (20.4, 7.2), (20.4, 16.8), (12, 21.4), (3.6, 16.8), (3.6, 7.2), close=True)
    p.line((3.6, 7.2), (12, 11.8), (20.4, 7.2))
    p.line((12, 11.8), (12, 21.4))


def ball(p):
    p.ring(12, 12, 9)
    p.arc(2.6, 12, 7.2, -52, 52)
    p.arc(21.4, 12, 7.2, 128, 232)


def chess(p):
    p.dot(12, 5.6, 3.5)
    p.poly((9.6, 8.4), (14.4, 8.4), (16.4, 17.4), (7.6, 17.4))
    p.box(7.4, 8.2, 16.6, 10.2, 1)
    p.box(4.8, 18.2, 19.2, 21.8, 1.2)


def sword(p):
    p.poly((21.6, 2.4), (21.2, 6.6), (10.4, 17.0), (7.0, 13.6), (17.4, 2.8))
    p.line((5.4, 12.2), (11.8, 18.6))
    p.line((7.6, 16.4), (3.6, 20.4), w=2.6)


def people(p):
    for x, y, r, w in ((8.4, 8, 3.3, 5.6), (17, 9, 2.6, 4.2)):
        p.dot(x, y, r)
        p.d.pieslice(p._pts([(x - w, y + 4.4), (x + w, y + 4.4 + 2 * w)]), 180, 360, fill=255)
    p.line((14.6, 20), (14.6, 13), w=1.1, ink=0)


def bolt(p):
    p.poly((13.8, 1.6), (4.4, 13.8), (11, 13.8), (9.8, 22.4), (19.6, 9.8), (12.8, 9.8))


def sort(p):
    for y, x in ((6, 20), (12, 15.4), (18, 10.8)):
        p.line((4, y), (x, y))


def grid(p):
    for x in (3, 13):
        for y in (3, 13):
            p.box(x, y, x + 8, y + 8, 1.8)


def rows(p):
    for y in (3.2, 9.9, 16.6):
        p.box(2.6, y, 7.2, y + 4.4, 1)
        p.line((10.4, y + 2.2), (20.6, y + 2.2))


def wide(p):
    for y in (4, 13.4):
        p.box(2.4, y, 11.2, y + 6.8, 1.5)
        p.box(12.8, y, 21.6, y + 6.8, 1.5)


def lens(p):
    p.ring(12, 12, 9.2)
    p.dot(12, 12, 4.6)
    p.arc(12, 12, 6.7, 200, 250, w=1.1)


def palette(p):
    p.dot(12, 12, 10)
    for x, y in ((8, 7.6), (13, 6), (17.2, 9.4), (6.4, 12.6)):
        p.dot(x, y, 1.6, 0)
    p.dot(16.4, 17.2, 3.6, 0)


def gift(p):
    p.box(3, 7.4, 21, 11.6, 1)
    p.box(4.4, 12.6, 19.6, 21.6, 1.4)
    p.line((12, 7), (12, 22), w=1.6, ink=0)
    p.line((12, 6.8), (7.4, 6.2), (7.6, 3.2), (10.4, 3.2), close=True, w=1.7)
    p.line((12, 6.8), (16.6, 6.2), (16.4, 3.2), (13.6, 3.2), close=True, w=1.7)


def heart(p):
    p.dot(7.6, 8.8, 5)
    p.dot(16.4, 8.8, 5)
    p.poly((3.3, 11.4), (20.7, 11.4), (12, 21.4))
    p.box(8, 7, 16, 13, 0)


def bell(p):
    p.d.pieslice(p._pts([(5.4, 2.6), (18.6, 15.8)]), 180, 360, fill=255)
    p.poly((5.4, 9), (18.6, 9), (18.6, 14), (20.8, 17.6), (3.2, 17.6), (5.4, 14))
    p.d.pieslice(p._pts([(9.4, 16.6), (14.6, 21.8)]), 0, 180, fill=255)


def move(p):
    for y in (6, 12, 18):
        p.dot(9, y, 1.7)
        p.dot(15, y, 1.7)


def trophy(p):
    p.poly((6.6, 2.6), (17.4, 2.6), (16.6, 10.6), (14, 13.6), (10, 13.6), (7.4, 10.6))
    p.arc(6.6, 6.8, 2.6, 90, 270, w=1.6)
    p.arc(17.4, 6.8, 2.6, -90, 90, w=1.6)
    p.line((12, 13), (12, 17.6))
    p.box(7.4, 18, 16.6, 21.4, 1)


def shield(p):
    p.poly((12, 1.8), (20.4, 5), (20.4, 11.6), (17.6, 17.6), (12, 22), (6.4, 17.6), (3.6, 11.6), (3.6, 5))
    p.line((8, 11.8), (11, 14.8), (16.2, 8.8), ink=0)


def note(p):
    p.frame(4, 2.4, 20, 21.6, 2.6)
    for y, x in ((7.6, 16), (12, 16), (16.4, 12.4)):
        p.line((8, y), (x, y), w=1.7)


ICONS = [fire, target, ghost, compass, puzzle, flag, plane, cube, ball, chess, sword, people, bolt, sort, grid, rows, wide, lens,
         palette, gift, heart, bell, move, trophy, shield, note]


def main():
    lines = ["// Generated by app/tools/gen_icons.py - do not edit. White icon masks, as icons.js."]
    for draw in ICONS:
        name = draw.__name__
        for folder, size in (("i", 36), ("ib", 60)):
            pen = Pen(size)
            draw(pen)
            mask = pen.m.resize((size, size), Image.Resampling.BOX)
            out = Image.new("RGBA", mask.size, (255, 255, 255, 0))
            out.putalpha(mask)
            out.save(APP / "assets" / folder / f"{name}.png", optimize=True)
        lines += [f"import {name} from './assets/i/{name}.png';", f"import {name}Big from './assets/ib/{name}.png';"]
    lines += ["export const ICONS2 = {"] + [f"  {draw.__name__}: [{draw.__name__}, {draw.__name__}Big]," for draw in ICONS] + ["};", ""]
    (APP / "icons2.js").write_text("\n".join(lines))


if __name__ == "__main__":
    main()
