#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Makes assets/fonts/Fallback-*.ttf, the subtitle letters Inter lacks.

    make-fallback-fonts.py DIR...        folders searched for the source fonts, e.g. /usr/share/fonts/truetype

Sources (Debian packages): Noto (OFL 1.1, fonts-noto-core), DroidSansFallbackFull.ttf for Chinese
and Japanese (Apache 2.0, fonts-droid-fallback), NanumGothicBold.ttf for Korean (OFL 1.1, fonts-nanum;
its names are reserved, so ours do not use them).

libass, without a font provider, looks for a missing letter only in fonts of the style's family and
of the family "sans-serif". So each font is changed in three ways:
  - its family is "sans-serif";
  - its character map keeps only its script, so Latin letters, digits and spaces stay Inter's;
  - its line metrics are Inter's, so libass sizes it like Inter.
The glyphs and the shaping tables are unchanged, except in the two large fonts (Chinese and Japanese,
Korean): the glyphs no kept character uses are emptied, and the substitution tables dropped.

Fallback-Latin.ttf is Inter itself, only renamed. libass's own last resort, the default font file,
gets no face ID, so libass can take it for a face it already has and draw boxes, spaces included.
Found as a "sans-serif" font, Inter never comes that way.
"""
import struct
import sys
from pathlib import Path

JOINERS = [(0x200C, 0x200F), (0x25CC, 0x25CC)]  # joiners, direction marks, the dotted circle
SCRIPTS = {
    "Arabic": [(0x0600, 0x06FF), (0x0750, 0x077F), (0x08A0, 0x08FF), (0xFB50, 0xFDFF), (0xFE70, 0xFEFF)],
    "Hebrew": [(0x0590, 0x05FF), (0xFB1D, 0xFB4F)],
    "Thai": [(0x0E00, 0x0E7F)],
    "Devanagari": [(0x0900, 0x097F), (0x1CD0, 0x1CFF), (0xA8E0, 0xA8FF)],
    "Bengali": [(0x0980, 0x09FF)],
    "Gurmukhi": [(0x0A00, 0x0A7F)],
    "Gujarati": [(0x0A80, 0x0AFF)],
    "Oriya": [(0x0B00, 0x0B7F)],
    "Tamil": [(0x0B80, 0x0BFF), (0x11FC0, 0x11FFF)],
    "Telugu": [(0x0C00, 0x0C7F)],
    "Kannada": [(0x0C80, 0x0CFF)],
    "Malayalam": [(0x0D00, 0x0D7F)],
    "Armenian": [(0x0530, 0x058F), (0xFB13, 0xFB17)],
    "Sinhala": [(0x0D80, 0x0DFF)],
    "Georgian": [(0x10A0, 0x10FF), (0x1C90, 0x1CBF), (0x2D00, 0x2D2F)],
    "Lao": [(0x0E80, 0x0EFF)],
    "Khmer": [(0x1780, 0x17FF), (0x19E0, 0x19FF)],
    "Myanmar": [(0x1000, 0x109F), (0xA9E0, 0xA9FF), (0xAA60, 0xAA7F)],
    "Ethiopic": [(0x1200, 0x139F), (0x2D80, 0x2DDF), (0xAB00, 0xAB2F)],
    "Thaana": [(0x0780, 0x07BF)],
    "Tibetan": [(0x0F00, 0x0FFF)],
    "CJK": [(0x2E80, 0x2FDF), (0x3000, 0x312F), (0x3190, 0x4DBF), (0x4E00, 0x9FFF), (0xF900, 0xFAFF),
            (0xFE30, 0xFE4F), (0xFF00, 0xFFEF)],
    "Korean": [(0x1100, 0x11FF), (0x3130, 0x318F), (0xA960, 0xA97F), (0xAC00, 0xD7FF)],
}
# The source file of each script, where it is not NotoSans<script>-Bold.ttf, and its style.
SOURCES = {
    "Tibetan": ("NotoSerifTibetan-Bold.ttf", "Bold"),
    "CJK": ("DroidSansFallbackFull.ttf", "Regular"),  # emboldened by the renderer
    "Korean": ("NanumGothicBold.ttf", "Bold"),
}
LARGE = ("CJK", "Korean")


def read_tables(data):
    count = struct.unpack_from(">H", data, 4)[0]
    tables = {}
    for i in range(count):
        tag, _, offset, length = struct.unpack_from(">4sIII", data, 12 + 16 * i)
        tables[tag] = data[offset:offset + length]
    return tables


def checksum(data):
    data += b"\0" * (-len(data) % 4)
    return sum(struct.unpack(">%dI" % (len(data) // 4), data)) & 0xFFFFFFFF


def write_font(tables):
    tables[b"head"] = tables[b"head"][:8] + b"\0\0\0\0" + tables[b"head"][12:]
    count = len(tables)
    power = count.bit_length() - 1
    header = struct.pack(">IHHHH", 0x00010000, count, 16 << power, power, 16 * count - (16 << power))
    records, body, offset, head_at = b"", b"", 12 + 16 * count, 0
    for tag in sorted(tables):
        table = tables[tag]
        if tag == b"head":
            head_at = offset
        records += struct.pack(">4sIII", tag, checksum(table), offset, len(table))
        padded = table + b"\0" * (-len(table) % 4)
        body += padded
        offset += len(padded)
    font = bytearray(header + records + body)
    struct.pack_into(">I", font, head_at + 8, (0xB1B0AFBA - checksum(bytes(font))) & 0xFFFFFFFF)
    return bytes(font)


def character_map(cmap):
    """Code point -> glyph, from the font's Unicode subtable (format 12, else 4)."""
    found = {}
    for i in range(struct.unpack_from(">H", cmap, 2)[0]):
        offset = struct.unpack_from(">I", cmap, 8 + 8 * i)[0]
        found[struct.unpack_from(">H", cmap, offset)[0]] = offset
    out = {}
    if 12 in found:
        at = found[12]
        for i in range(struct.unpack_from(">I", cmap, at + 12)[0]):
            first, last, glyph = struct.unpack_from(">III", cmap, at + 16 + 12 * i)
            out.update((c, glyph + c - first) for c in range(first, last + 1))
        return out
    at = found[4]
    segments = struct.unpack_from(">H", cmap, at + 6)[0] // 2
    ends = at + 14
    starts = ends + 2 * segments + 2
    deltas = starts + 2 * segments
    ranges = deltas + 2 * segments
    for i in range(segments):
        last = struct.unpack_from(">H", cmap, ends + 2 * i)[0]
        first = struct.unpack_from(">H", cmap, starts + 2 * i)[0]
        delta = struct.unpack_from(">H", cmap, deltas + 2 * i)[0]
        range_offset = struct.unpack_from(">H", cmap, ranges + 2 * i)[0]
        for c in range(first, min(last, 0xFFFE) + 1):
            if range_offset:
                glyph = struct.unpack_from(">H", cmap, ranges + 2 * i + range_offset + 2 * (c - first))[0]
                glyph = (glyph + delta) & 0xFFFF if glyph else 0
            else:
                glyph = (c + delta) & 0xFFFF
            if glyph:
                out[c] = glyph
    return out


def cmap_table(mapping):
    runs = []  # [first code, last code, first glyph]
    for c, g in sorted(mapping.items()):
        if runs and c == runs[-1][1] + 1 and g == runs[-1][2] + c - runs[-1][0]:
            runs[-1][1] = c
        else:
            runs.append([c, c, g])
    groups = b"".join(struct.pack(">III", *run) for run in runs)
    subtable = struct.pack(">HHIII", 12, 0, 16 + len(groups), 0, len(runs)) + groups
    # Two records, one subtable: Unicode (0, 4) and Windows full Unicode (3, 10).
    return struct.pack(">HHHHIHHI", 0, 2, 0, 4, 20, 3, 10, 20) + subtable


def prune_glyphs(tables, used):
    """Empties the glyphs outside `used` (and what their composites are made of); glyph IDs stay."""
    count = struct.unpack_from(">H", tables[b"maxp"], 4)[0]
    long_loca = struct.unpack_from(">h", tables[b"head"], 50)[0]
    if long_loca:
        at = struct.unpack_from(">%dI" % (count + 1), tables[b"loca"])
    else:
        at = [2 * o for o in struct.unpack_from(">%dH" % (count + 1), tables[b"loca"])]
    glyf = tables[b"glyf"]
    keep, todo = set(), [0, *used]
    while todo:
        glyph = todo.pop()
        if glyph in keep or glyph >= count:
            continue
        keep.add(glyph)
        data = glyf[at[glyph]:at[glyph + 1]]
        if len(data) < 10 or struct.unpack_from(">h", data)[0] >= 0:
            continue  # empty or simple
        offset, flags = 10, 0x20
        while flags & 0x20:  # MORE_COMPONENTS
            flags, component = struct.unpack_from(">HH", data, offset)
            todo.append(component)
            offset += 4 + (4 if flags & 0x1 else 2)
            offset += 2 if flags & 0x8 else 4 if flags & 0x40 else 8 if flags & 0x80 else 0
    out, offsets = bytearray(), [0]
    for glyph in range(count):
        if glyph in keep:
            out += glyf[at[glyph]:at[glyph + 1]]
            out += b"\0" * (-len(out) % 4)
        offsets.append(len(out))
    tables[b"glyf"] = bytes(out)
    tables[b"loca"] = struct.pack(">%dI" % (count + 1), *offsets)
    tables[b"head"] = tables[b"head"][:50] + struct.pack(">h", 1) + tables[b"head"][52:]
    for tag in (b"GSUB", b"GPOS", b"GDEF", b"kern", b"morx"):
        tables.pop(tag, None)


def name_table(name, script, style="Bold"):
    """The new names; the copyright (0) and licence (13, 14) notices stay."""
    kept = {}
    count, strings = struct.unpack_from(">HH", name, 2)
    for i in range(count):
        platform, _, language, ident, length, offset = struct.unpack_from(">6H", name, 6 + 12 * i)
        if platform == 3 and language == 0x409 and ident in (0, 5, 13, 14):
            kept[ident] = name[strings + offset:strings + offset + length].decode("utf-16-be")
    kept.update({1: "sans-serif", 2: style, 4: "Pylon Fallback " + script, 6: "PylonFallback-" + script})
    records, data = b"", b""
    for ident in sorted(kept):
        text = kept[ident].encode("utf-16-be")
        records += struct.pack(">6H", 3, 1, 0x409, ident, len(text), len(data))
        data += text
    return struct.pack(">HHH", 0, len(kept), 6 + len(records)) + records + data


def set_line_metrics(tables, inter):
    """Ascender and descender as Inter's, in this font's units (libass sizes text by them)."""
    units = struct.unpack_from(">H", tables[b"head"], 18)[0]
    inter_units = struct.unpack_from(">H", inter[b"head"], 18)[0]
    win_ascent, win_descent = struct.unpack_from(">HH", inter[b"OS/2"], 74)
    ascent = round(win_ascent * units / inter_units)
    descent = round(win_descent * units / inter_units)
    hhea = bytearray(tables[b"hhea"])
    struct.pack_into(">hhh", hhea, 4, ascent, -descent, 0)
    os2 = bytearray(tables[b"OS/2"])
    struct.pack_into(">hhhHH", os2, 68, ascent, -descent, 0, ascent, descent)
    tables[b"hhea"], tables[b"OS/2"] = bytes(hhea), bytes(os2)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)

    def source(name):
        for folder in sys.argv[1:]:
            for found in sorted(Path(folder).rglob(name)):
                return found
        sys.exit(f"{name} is not under {' '.join(sys.argv[1:])}")

    fonts = Path(__file__).resolve().parent.parent / "assets" / "fonts"
    inter = read_tables((fonts / "Inter-SemiBold.ttf").read_bytes())
    latin = dict(inter)
    latin[b"name"] = name_table(latin[b"name"], "Latin", "Regular")
    latin.pop(b"DSIG", None)
    (fonts / "Fallback-Latin.ttf").write_bytes(write_font(latin))
    for script, ranges in SCRIPTS.items():
        file_name, style = SOURCES.get(script, (f"NotoSans{script}-Bold.ttf", "Bold"))
        tables = read_tables(source(file_name).read_bytes())
        wanted = ranges if script in LARGE else ranges + JOINERS
        mapping = {c: g for c, g in character_map(tables[b"cmap"]).items() if any(a <= c <= b for a, b in wanted)}
        tables[b"cmap"] = cmap_table(mapping)
        tables[b"name"] = name_table(tables[b"name"], script, style)
        if script in LARGE:
            prune_glyphs(tables, mapping.values())
        set_line_metrics(tables, inter)
        tables.pop(b"DSIG", None)  # a signature of the unchanged font
        out = fonts / f"Fallback-{script}.ttf"
        out.write_bytes(write_font(tables))
        print(f"{out.name}: {len(mapping)} characters, {out.stat().st_size} bytes")


if __name__ == "__main__":
    main()
