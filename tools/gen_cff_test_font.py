"""Generates the CFF test fonts embedded in tests/test_text.cpp (kCffFont, kCffCidFont).

Self-drawn glyphs (no third-party outlines), so the bytes can live in the repository:
  .notdef  empty
  'A'      a square with a square hole (rmoveto, hlineto, rlineto: two contours)
  'O'      a circle from four curves (rrcurveto, vhcurveto, hvcurveto)
  'S'      two rects drawn by a local and a global subroutine, then hflex and flex1
  ' '      empty, advance only
The CID-keyed variant puts the glyphs in two Font DICTs (FDSelect format 3) whose Private DICTs
have different local subroutines, so the right one must be picked per glyph.

The CFF tables are serialized here (fontTools only compiles the charstrings and the other sfnt
tables). Usage: python tools/gen_cff_test_font.py  (needs fontTools), prints the C++ arrays.
"""
import io
import struct

from fontTools.fontBuilder import FontBuilder
from fontTools.misc.psCharStrings import T2CharString
from fontTools.ttLib import TTFont

GLYPHS = [".notdef", "A", "O", "S", "space"]
CMAP = {ord("A"): "A", ord("O"): "O", ord("S"): "S", 32: "space"}
ADVANCES = {".notdef": 500, "A": 700, "O": 800, "S": 650, "space": 250}
BIAS = 107  # subroutine index bias for fewer than 1240 subroutines

# The first operand of the first stack-clearing operator is the advance width (nominalWidthX 0).
PROGRAMS = {
    ".notdef": [500, "endchar"],
    # Outer square 100..600 counterclockwise, inner 200..500 clockwise (a hole).
    "A": [700, 100, 0, "rmoveto", 500, 500, -500, "hlineto",
          100, -400, "rmoveto", 0, 300, 300, 0, 0, -300, "rlineto", "endchar"],
    # Circle of radius 300 centered at (400, 300), starting at the bottom.
    "O": [800, 400, 0, "rmoveto",
          166, 0, 134, 134, 0, 166, "rrcurveto",
          166, -134, 134, -166, "vhcurveto",
          -166, -134, -134, -166, "hvcurveto",
          -166, 134, -134, 166, "vhcurveto", "endchar"],
    # Rect 50..300 x 0..200 (local subroutine 0), rect 350..600 x 0..200 (global subroutine 0),
    # then a contour from (50, 300) with hflex, a line and flex1.
    "S": [650, 50, 0, "rmoveto", -BIAS, "callsubr",
          300, -200, "rmoveto", -BIAS, "callgsubr",
          -300, 100, "rmoveto",
          100, 50, 20, 100, 100, 50, 100, "hflex",
          0, 100, "rlineto",
          -100, 10, -100, 10, -100, 0, -100, -10, -100, -10, -50, "flex1",
          "endchar"],
    "space": [250, "endchar"],
}
RECT = [250, 0, "rlineto", 0, 200, "rlineto", -250, 0, "rlineto", "return"]
DECOY = [0, 500, "rlineto", "return"]  # the CID font's other local subroutine 0


def charstring(program):
    cs = T2CharString(program=list(program))
    cs.compile()
    return cs.bytecode


def index(items):
    if not items:
        return struct.pack(">H", 0)
    offsets = [1]
    for it in items:
        offsets.append(offsets[-1] + len(it))
    size = 1 if offsets[-1] < 0x100 else 2 if offsets[-1] < 0x10000 else 4
    out = struct.pack(">HB", len(items), size)
    for o in offsets:
        out += o.to_bytes(size, "big")
    return out + b"".join(items)


def op(n):
    return bytes([12, n - 1200]) if n >= 1200 else bytes([n])


def num(v):  # fixed size integers, so offsets can be patched without moving anything
    return b"\x1d" + struct.pack(">i", v)


def dict_bytes(entries):
    out = b""
    for operator, operands in entries:
        for v in operands:
            out += num(v)
        out += op(operator)
    return out


def cff_table(cid):
    strings = [b"Adobe", b"Identity", b"FD0", b"FD1"] if cid else []
    sid = lambda i: 391 + i  # first custom string id
    gsubrs = index([charstring(RECT)])
    charstrings = index([charstring(PROGRAMS[g]) for g in GLYPHS])
    header = bytes([1, 0, 4, 4])
    names = index([b"InkwellCffTest"])
    string_index = index(strings)

    # Format 0 charset (the parser ignores it; fontTools needs it): SIDs of A, O, S and space, or
    # CIDs 1..4 for the CID-keyed font.
    charset = bytes([0]) + b"".join(struct.pack(">H", v) for v in ([1, 2, 3, 4] if cid else [34, 48, 52, 1]))

    def top_entries(cs_off, extra):
        e = []
        if cid:
            e.append((1230, [sid(0), sid(1), 0]))  # ROS
        e.append((17, [cs_off]))  # CharStrings
        e.append((15, [cs_off + len(charstrings)]))  # charset, right after the charstrings
        e += extra
        return e

    if not cid:
        local = index([charstring(RECT)])
        private = dict_bytes([(19, [0])])  # Subrs offset patched below
        private = dict_bytes([(19, [len(private)])])  # local subroutines right after the dict
        top_len = len(dict_bytes(top_entries(0, [(18, [0, 0])])))
        start = len(header) + len(names) + len(index([b"x" * top_len])) + len(string_index) + len(gsubrs)
        cs_off = start
        priv_off = cs_off + len(charstrings) + len(charset)
        top = dict_bytes(top_entries(cs_off, [(18, [len(private), priv_off])]))
        assert len(top) == top_len
        return header + names + index([top]) + string_index + gsubrs + charstrings + charset + private + local

    # CID-keyed: glyphs 0..2 use Font DICT 0, glyphs 3..4 Font DICT 1 (FDSelect format 3).
    fdselect = bytes([3]) + struct.pack(">H", 2) + struct.pack(">HB", 0, 0) + struct.pack(">HB", 3, 1) + struct.pack(">H", len(GLYPHS))
    locals_ = [index([charstring(DECOY)]), index([charstring(RECT)])]
    private_len = len(dict_bytes([(19, [0])]))
    extra_len = [(1236, [0]), (1237, [0]), (1234, [len(GLYPHS)])]  # FDArray, FDSelect, CIDCount
    top_len = len(dict_bytes(top_entries(0, extra_len)))
    start = len(header) + len(names) + len(index([b"x" * top_len])) + len(string_index) + len(gsubrs)
    cs_off = start
    fdselect_off = cs_off + len(charstrings) + len(charset)
    fdarray_off = fdselect_off + len(fdselect)
    font_dict_len = len(dict_bytes([(1238, [0]), (18, [0, 0])]))  # FontName, Private
    fdarray_len = len(index([b"x" * font_dict_len] * 2))
    priv_off = [fdarray_off + fdarray_len]
    priv_off.append(priv_off[0] + private_len + len(locals_[0]))
    font_dicts = [dict_bytes([(1238, [sid(2 + k)]), (18, [private_len, priv_off[k]])]) for k in range(2)]
    privates = [dict_bytes([(19, [private_len])]) + locals_[k] for k in range(2)]
    top = dict_bytes(top_entries(cs_off, [(1236, [fdarray_off]), (1237, [fdselect_off]), (1234, [len(GLYPHS)])]))
    assert len(top) == top_len and all(len(d) == font_dict_len for d in font_dicts)
    return (header + names + index([top]) + string_index + gsubrs + charstrings + charset + fdselect
            + index(font_dicts) + privates[0] + privates[1])


def sfnt(tables):
    tags = sorted(tables)
    n = len(tags)
    entry_selector = n.bit_length() - 1
    search_range = (1 << entry_selector) * 16
    out = struct.pack(">4sHHHH", b"OTTO", n, search_range, entry_selector, n * 16 - search_range)
    offset = 12 + 16 * n
    body = b""
    for tag in tags:
        data = tables[tag]
        out += struct.pack(">4sIII", tag.encode(), 0, offset + len(body), len(data))
        body += data + b"\0" * (-len(data) % 4)
    return out + body


def build(cid):
    fb = FontBuilder(1000, isTTF=False)
    fb.setupGlyphOrder(GLYPHS)
    fb.setupCharacterMap(CMAP)
    fb.setupCFF("InkwellCffTest", {}, {g: T2CharString(program=list(PROGRAMS[".notdef"])) for g in GLYPHS}, {})
    fb.setupHorizontalMetrics({g: (ADVANCES[g], 0) for g in GLYPHS})
    fb.setupHorizontalHeader(ascent=800, descent=-200)
    fb.setupNameTable({"familyName": "Inkwell CFF Test", "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800, usWinDescent=200)
    fb.setupPost()
    buf = io.BytesIO()
    fb.font.save(buf)
    font = TTFont(io.BytesIO(buf.getvalue()))
    tables = {tag: font.reader[tag] for tag in font.reader.keys() if tag != "CFF "}
    tables["CFF "] = cff_table(cid)
    data = sfnt(tables)
    # fontTools must read it back and draw every glyph.
    from fontTools.pens.recordingPen import RecordingPen
    check = TTFont(io.BytesIO(data))
    gs = check.getGlyphSet()
    for g in check.getGlyphOrder():
        gs[g].draw(RecordingPen())
    return data


def emit(name, data):
    print("// %d bytes, generated by tools/gen_cff_test_font.py" % len(data))
    print("const u8 %s[] = {" % name)
    for i in range(0, len(data), 24):
        print("    " + ", ".join("0x%02x" % b for b in data[i:i + 24]) + ",")
    print("};")


if __name__ == "__main__":
    emit("kCffFont", build(False))
    emit("kCffCidFont", build(True))
