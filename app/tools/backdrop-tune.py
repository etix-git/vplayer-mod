#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""The accents' glows (app/ui/backdrop.cpp): how bright each theme's may be.

Mirrors backdrop.cpp's formula and tests/test_backdrop.cpp's floors: on the brightest spot every text
colour 7:1 bare, 5.5:1 under the focused glass, its muted shade 4.5:1 under a glass card. For each
theme it scales the glow colours below (the hues, at any brightness) to the brightest that keeps the
floors with a small margin, and prints them for kGlows. Edit HUES, run, copy the output.

    app/tools/backdrop-tune.py
"""

PLACES = [(0.80, 0.10, 1.00, 0.85), (0.14, 1.08, 1.05, 0.75), (0.52, 0.60, 0.62, 0.42)]  # x, y, rx, ry
GLASS_SURFACE, GLASS_FOCUSED = 0.06, 0.13
MARGIN = 1.02  # over the test's floors

# id: (background, glow hues: top right, bottom left, between)
HUES = {
    "graphite": (0x0B0B0F, [0x7A3A08, 0x4A1838, 0x2A1A10]),
    "midnight": (0x090D16, [0x1C40B8, 0x46209A, 0x14256A]),
    "indigo": (0x0A0A1C, [0x3442D8, 0x1A52CC, 0x22268E]),
    "emerald": (0x07100C, [0x0E6A48, 0x0B4A5A, 0x0A3326]),
    "amethyst": (0x0D0A14, [0x5A28B0, 0x8A1E78, 0x2A1858]),
    "crimson": (0x110A0B, [0x9A1C28, 0x5A1650, 0x40101A]),
    "scarlet": (0x0C0B0B, [0xB41814, 0x7C0C12, 0x7A1A0E]),
    "ocean": (0x061114, [0x0C6A66, 0x163E8E, 0x0A3036]),
    "gold": (0x0F0D08, [0x7A5A08, 0x6A2A0C, 0x382A08]),
    "sakura": (0x110A0F, [0xA0285C, 0x5A2490, 0x3A1428]),
    "oled": (0x000000, [0x0A3A5C, 0x1C1048, 0x061826]),
    "lime": (0x0A0C09, [0x4A6A0C, 0x0C5A40, 0x22300A]),
}
# ui/palette.cpp text_colours(): text and muted.
TEXT = [(0xFFFFFF, 0xD4D4DE), (0xFFF4E0, 0xDAD0BD), (0xEAF2FF, 0xC5D0E2), (0xFFEBC2, 0xDCC9A2), (0xFFF3A0, 0xDCD086),
        (0xD4F5FF, 0xB2D3DF), (0xD4FAE6, 0xB2D8C4), (0xE9DFFF, 0xC6BCDE)]


def channels(rgb):
    return [((rgb >> s) & 255) / 255 for s in (16, 8, 0)]


def pack(c):
    return sum(round(min(1, max(0, v)) * 255) << s for v, s in zip(c, (16, 8, 0)))


def luminance(rgb):
    lin = [v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4 for v in channels(rgb)]
    return 0.2126 * lin[0] + 0.7152 * lin[1] + 0.0722 * lin[2]


def contrast(a, b):
    la, lb = luminance(a), luminance(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def mix(a, b, t):
    return pack([x * t + y * (1 - t) for x, y in zip(channels(a), channels(b))])


def colour_at(bg, glows, x, y):
    c = channels(bg)
    for (gx, gy, rx, ry), rgb in zip(PLACES, glows):
        dx, dy = (x - gx) * 16 / 9 / rx, (y - gy) / ry
        t2 = dx * dx + dy * dy
        if t2 >= 1:
            continue
        f = (1 - t2) ** 2
        c = [1 - (1 - a) * (1 - g * f) for a, g in zip(c, channels(rgb))]  # screen
    return pack(c)


def peak(bg, glows):
    spots = (colour_at(bg, glows, i / 64, j / 36) for j in range(37) for i in range(65))
    return max(spots, key=luminance)


def readable(bg, glows):
    p = peak(bg, glows)
    focused, card = mix(0xFFFFFF, p, GLASS_FOCUSED), mix(0xFFFFFF, p, GLASS_SURFACE)
    return all(contrast(t, p) >= 7 * MARGIN and contrast(t, focused) >= 5.5 * MARGIN and contrast(m, card) >= 4.5 * MARGIN
               for t, m in TEXT), p


def main():
    for pid, (bg, hues) in HUES.items():
        k = 1.6
        while k > 0.2:
            glows = [pack([min(1, v * k) for v in channels(h)]) for h in hues]
            ok, p = readable(bg, glows)
            if ok:
                break
            k -= 0.02
        print('    {"%s", {%s}},  // peak #%06X, L %.3f' % (pid, ", ".join("0x%06X" % g for g in glows), p, luminance(p)))


if __name__ == "__main__":
    main()
