"""Generates src/text/unicode_tables.h and src/text/bidi_tables.h from the Unicode Character Database,
pinned to UCD 16.0.0.

Dev-time tool only: it reads the UCD files and writes the committed table headers, nothing at
runtime depends on it. Usage:
  python tools/gen_unicode_tables.py <ucd dir>
<ucd dir> holds the files listed in SOURCES and BIDI_SOURCES (downloaded from those URLs, flat or in
the UCD layout with auxiliary/, emoji/ and extracted/ subdirectories). Each file's version header is
checked.

Output:
  unicode_tables.h: per code point properties below U+20000 in a two-stage table (128 code point
    blocks): line break class (UAX #14, resolved as text/linebreak.cpp uses it), grapheme cluster
    break property (UAX #29), Extended_Pictographic, letter (general category L*), East Asian wide;
    case mappings as runs of equal deltas (simple mappings plus SpecialCasing expansions);
    Emoji_Presentation ranges (color emoji fallback)
  bidi_tables.h: Bidi_Class of every code point (two-stage table), Bidi_Mirroring_Glyph pairs,
    Bidi_Paired_Bracket pairs with their type
  native_script_data.inc: the scripts shaped by the platform's shaper (text/shape.cpp): their
    OpenType tags, a probe letter of each, code point ranges with their primary script and
    Script_Extensions mask, and the syllable linkers (viramas)
"""
import os
import sys

VERSION = "16.0.0"
BASE = "https://www.unicode.org/Public/%s/ucd/" % VERSION
SOURCES = {
    "LineBreak.txt": BASE + "LineBreak.txt",
    "GraphemeBreakProperty.txt": BASE + "auxiliary/GraphemeBreakProperty.txt",
    "emoji-data.txt": BASE + "emoji/emoji-data.txt",
    "UnicodeData.txt": BASE + "UnicodeData.txt",
    "EastAsianWidth.txt": BASE + "EastAsianWidth.txt",
    "SpecialCasing.txt": BASE + "SpecialCasing.txt",
    "DerivedCoreProperties.txt": BASE + "DerivedCoreProperties.txt",
    "Scripts.txt": BASE + "Scripts.txt",
    "ScriptExtensions.txt": BASE + "ScriptExtensions.txt",
    "IndicSyllabicCategory.txt": BASE + "IndicSyllabicCategory.txt",
}
BIDI_SOURCES = {
    "DerivedBidiClass.txt": BASE + "extracted/DerivedBidiClass.txt",
    "BidiMirroring.txt": BASE + "BidiMirroring.txt",
    "BidiBrackets.txt": BASE + "BidiBrackets.txt",
}


def source(ucd, name):
    """Path of a UCD file (flat or UCD layout), after checking its version header."""
    sub = {"GraphemeBreakProperty.txt": "auxiliary", "emoji-data.txt": "emoji",
           "DerivedBidiClass.txt": "extracted"}.get(name)
    path = os.path.join(ucd, name)
    if sub and not os.path.exists(path):
        path = os.path.join(ucd, sub, name)
    with open(path, encoding="utf-8") as f:
        head = f.read(4096)
    if name == "emoji-data.txt":
        ok = "Emoji Version %s " % VERSION.rsplit(".", 1)[0] in head
    elif name == "UnicodeData.txt":
        ok = True  # no header: trust the pinned download
    else:
        ok = head.startswith("# %s-%s.txt" % (name[:-4], VERSION))
    if not ok:
        sys.exit("%s is not version %s (download it from %s)" % (path, VERSION, {**SOURCES, **BIDI_SOURCES}[name]))
    return path

# Line break classes after resolution (keep in sync with LineBreak in text/unicode.h).
LB = ["AL", "BK", "CR", "LF", "NL", "CM", "ZWJ", "WJ", "ZW", "GL", "SP", "B2", "BA", "BB", "HY", "CL", "CP",
      "EX", "IN", "NS", "OP", "QU", "IS", "NU", "PO", "PR", "SY", "EB", "EM", "H2", "H3", "HL", "ID", "JL",
      "JV", "JT", "RI"]
GCB = ["Other", "CR", "LF", "Control", "Extend", "ZWJ", "Regional_Indicator", "Prepend", "SpacingMark", "L", "V",
       "T", "LV", "LVT"]
LIMIT = 0x20000  # planes 2 and up are handled in code (ideographs, tags, variation selectors)
BLOCK = 128


def ranges(path, default=None):
    """Yields (first, last, value) from a UCD property file, including @missing defaults first."""
    missing, entries = [], []
    for line in open(path, encoding="utf-8"):
        if line.startswith("# @missing:"):
            rng, value = line[len("# @missing:"):].split(";")[:2]
            a, _, b = rng.strip().partition("..")
            missing.append((int(a, 16), int(b or a, 16), value.strip()))
            continue
        line = line.split("#")[0].strip()
        if not line:
            continue
        fields = [f.strip() for f in line.split(";")]
        a, _, b = fields[0].partition("..")
        entries.append((int(a, 16), int(b or a, 16), fields[1]))
    return missing, entries


def unicode_data(path):
    gc, upper, lower, title = {}, {}, {}, {}
    first = None
    for line in open(path, encoding="utf-8"):
        f = line.strip().split(";")
        cp = int(f[0], 16)
        if f[1].endswith(", First>"):
            first = cp
            continue
        if f[1].endswith(", Last>"):
            for c in range(first, cp + 1):
                gc[c] = f[2]
            continue
        gc[cp] = f[2]
        if f[12]:
            upper[cp] = [int(f[12], 16)]
        if f[13]:
            lower[cp] = [int(f[13], 16)]
        if f[14]:
            title[cp] = [int(f[14], 16)]
    return gc, upper, lower, title


def main(ucd):
    gc, upper, lower, title = unicode_data(source(ucd, "UnicodeData.txt"))
    for line in open(source(ucd, "SpecialCasing.txt"), encoding="utf-8"):
        line = line.split("#")[0].strip()
        if not line:
            continue
        f = [x.strip() for x in line.split(";")]
        if len(f) > 4 and f[4]:
            continue  # conditional (language or context) mappings are not applied
        cp = int(f[0], 16)
        lo, ti, up = ([int(x, 16) for x in v.split()] for v in f[1:4])
        if lo != [cp]:
            lower[cp] = lo
        if ti != [cp]:
            title[cp] = ti
        if up != [cp]:
            upper[cp] = up

    lb = ["XX"] * LIMIT
    missing, entries = ranges(source(ucd, "LineBreak.txt"))
    for a, b, v in missing + entries:
        for c in range(a, min(b, LIMIT - 1) + 1):
            lb[c] = v
    gcb = ["Other"] * LIMIT
    _, entries = ranges(source(ucd, "GraphemeBreakProperty.txt"))
    for a, b, v in entries:
        for c in range(a, min(b, LIMIT - 1) + 1):
            gcb[c] = v
    pict = [False] * LIMIT
    emoji_presentation = []
    _, entries = ranges(source(ucd, "emoji-data.txt"))
    for a, b, v in entries:
        if v == "Extended_Pictographic":
            for c in range(a, min(b, LIMIT - 1) + 1):
                pict[c] = True
        if v == "Emoji_Presentation":
            if emoji_presentation and emoji_presentation[-1][1] + 1 == a:
                emoji_presentation[-1] = (emoji_presentation[-1][0], b)
            else:
                emoji_presentation.append((a, b))
    assert emoji_presentation == sorted(emoji_presentation) and emoji_presentation[-1][1] < LIMIT
    wide = [False] * LIMIT
    missing, entries = ranges(source(ucd, "EastAsianWidth.txt"))
    for a, b, v in missing + entries:
        for c in range(a, min(b, LIMIT - 1) + 1):
            wide[c] = v in ("W", "F")

    def resolve(c):
        v = lb[c]
        if v in ("AI", "SG", "XX", "AK", "AP", "AS"):
            return "AL"
        if v == "SA":
            return "CM" if gc.get(c, "Cn") in ("Mn", "Mc") else "AL"
        if v in ("VF", "VI"):
            return "CM"
        if v == "CJ":
            return "NS"  # strict; CSS line-break normal relaxes it in code
        if v == "CB":
            return "ID"
        return v

    incb = bytearray(LIMIT)
    for line in open(source(ucd, "DerivedCoreProperties.txt"), encoding="utf-8"):
        fields = [v.strip() for v in line.split("#")[0].split(";")]
        if len(fields) == 3 and fields[1] == "InCB":
            a, _, b = fields[0].partition("..")
            for cp in range(int(a, 16), min(int(b or a, 16) + 1, LIMIT)):
                incb[cp] = ["None", "Consonant", "Extend", "Linker"].index(fields[2])
    words = []
    for c in range(LIMIT):
        w = LB.index(resolve(c)) | GCB.index(gcb[c]) << 6
        w |= pict[c] << 10
        w |= gc.get(c, "Cn").startswith("L") << 11
        w |= wide[c] << 12
        w |= (lb[c] == "CJ") << 13
        w |= incb[c] << 14
        words.append(w)
    values = sorted(set(words))
    assert len(values) < 256, len(values)
    index_of = {v: i for i, v in enumerate(values)}
    blocks, stage1 = {}, []
    stage2 = []
    for start in range(0, LIMIT, BLOCK):
        blk = tuple(index_of[w] for w in words[start:start + BLOCK])
        if blk not in blocks:
            blocks[blk] = len(blocks)
            stage2.extend(blk)
        stage1.append(blocks[blk])

    # Case mapping runs: single code point mappings with equal deltas at stride 1 or 2, and
    # expansions (up to 3 code points) listed separately.
    def runs(mapping):
        singles = sorted((c, m[0] - c) for c, m in mapping.items() if len(m) == 1 and c < 0x110000)
        out = []
        for c, d in singles:
            if out:
                s, n, stride, dd = out[-1]
                last = s + (n - 1) * stride
                if dd == d and n == 1 and c - s in (1, 2):
                    out[-1] = (s, 2, c - s, d)
                    continue
                if dd == d and n > 1 and c - last == stride:
                    out[-1] = (s, n + 1, stride, d)
                    continue
            out.append((c, 1, 1, d))
        return out

    def expansions(mapping):
        return sorted((c, m) for c, m in mapping.items() if len(m) > 1)

    upper_runs, lower_runs = runs(upper), runs(lower)
    title_only = {c: m for c, m in title.items() if upper.get(c) != m}
    title_runs = runs(title_only)
    up_exp, title_exp = expansions(upper), expansions(title_only)
    assert all(len(m) <= 3 for _, m in up_exp + title_exp + expansions(lower))

    out = []
    w = out.append
    w("#pragma once")
    w("// Generated by tools/gen_unicode_tables.py from the Unicode Character Database %s. Do not edit." % VERSION)
    w("// Sources:")
    for url in SOURCES.values():
        w("//   %s" % url)
    w("// Unicode data files are covered by the Unicode License v3 (https://www.unicode.org/license.txt).")
    w('#include "base/core.h"')
    w("")
    w("namespace iw::text::ucd {")
    w("")
    w("constexpr u32 kLimit = 0x%X;  // the tables cover U+0000..U+%X" % (LIMIT, LIMIT - 1))
    w("constexpr u32 kBlockShift = %d;" % (BLOCK.bit_length() - 1))
    w("")
    w("// Property words: bits 0..5 line break class, 6..9 grapheme cluster break, 10 Extended_Pictographic,")
    w("// 11 letter, 12 East Asian wide, 13 conditional Japanese starter, 14..15 Indic_Conjunct_Break.")
    w("inline constexpr u16 kValues[%d] = {" % len(values))
    for i in range(0, len(values), 16):
        w("    " + ", ".join("0x%04x" % v for v in values[i:i + 16]) + ",")
    w("};")
    w("inline constexpr u16 kStage1[%d] = {" % len(stage1))
    for i in range(0, len(stage1), 24):
        w("    " + ", ".join(str(v) for v in stage1[i:i + 24]) + ",")
    w("};")
    w("inline constexpr u8 kStage2[%d] = {" % len(stage2))
    for i in range(0, len(stage2), 32):
        w("    " + ", ".join(str(v) for v in stage2[i:i + 32]) + ",")
    w("};")
    w("")
    w("struct CaseRun {")
    w("  u32 start;")
    w("  u16 count;")
    w("  u8 stride;")
    w("  i32 delta;")
    w("};")
    w("struct CaseExpansion {")
    w("  u32 cp;")
    w("  u32 to[3];  // 0 terminated when shorter")
    w("};")
    for name, rr in (("kUpper", upper_runs), ("kLower", lower_runs), ("kTitle", title_runs)):
        w("inline constexpr CaseRun %s[%d] = {" % (name, len(rr)))
        for s, n, stride, d in rr:
            w("    {0x%X, %d, %d, %d}," % (s, n, stride, d))
        w("};")
    for name, ee in (("kUpperExpansions", up_exp), ("kTitleExpansions", title_exp)):
        w("inline constexpr CaseExpansion %s[%d] = {" % (name, len(ee)))
        for c, m in ee:
            w("    {0x%X, {%s}}," % (c, ", ".join("0x%X" % x for x in (m + [0, 0, 0])[:3])))
        w("};")
    w("")
    w("// Emoji_Presentation: sorted, disjoint, inclusive ranges (default emoji presentation).")
    w("struct CodeRange {")
    w("  u32 first, last;")
    w("};")
    w("inline constexpr CodeRange kEmojiPresentation[%d] = {" % len(emoji_presentation))
    for i in range(0, len(emoji_presentation), 6):
        w("    " + " ".join("{0x%X, 0x%X}," % r for r in emoji_presentation[i:i + 6]))
    w("};")
    w("")
    w("}  // namespace iw::text::ucd")
    w("")
    path = os.path.join(os.path.dirname(__file__), "..", "src", "text", "unicode_tables.h")
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(out))
    # Primary scripts and Script_Extensions for native shaping (reordering, conjuncts, joining and
    # mark positioning, left to right and right to left). Inherited combining marks with no
    # explicit extensions can join any supported base.
    scripts = dict(Devanagari="Deva", Bengali="Beng", Gurmukhi="Guru", Gujarati="Gujr",
                   Oriya="Orya", Tamil="Taml", Telugu="Telu", Kannada="Knda", Malayalam="Mlym",
                   Sinhala="Sinh", Thai="Thai", Lao="Laoo", Tibetan="Tibt", Myanmar="Mymr", Khmer="Khmr",
                   Arabic="Arab", Hebrew="Hebr", Syriac="Syrc", Thaana="Thaa", Nko="Nkoo")
    tags = list(scripts.values())
    assert len(tags) <= 32, "ScriptRange.mask is 32 bits"
    ot_tags = {"Nkoo": "nko "}  # OpenType script tags that are not the lowercase ISO 15924 code
    primary = bytearray(0x110000)
    masks = [0] * len(primary)
    for a, b, name in ranges(source(ucd, "Scripts.txt"))[1]:
        for cp in range(a, b + 1):
            if name in scripts:
                i = tags.index(scripts[name])
                primary[cp], masks[cp] = i + 1, 1 << i
            elif name in ("Inherited", "Common") and gc.get(cp, "").startswith("M"):
                masks[cp] = (1 << len(tags)) - 1
    for a, b, names in ranges(source(ucd, "ScriptExtensions.txt"))[1]:
        mask = sum(1 << tags.index(n) for n in names.split() if n in tags)
        for cp in range(a, b + 1):
            masks[cp] = mask
    out = ["// Generated by tools/gen_unicode_tables.py (UCD 16.0.0, Unicode License v3).",
           "constexpr u32 kScriptTags[] = {0, " + ", ".join("0x%08x" % int.from_bytes(ot_tags.get(t, t.lower()).encode(), "big") for t in tags) + "};",
           "constexpr u16 kProbeLetters[] = {0, " + ", ".join("0x%x" % next(cp for cp in range(0x10000) if primary[cp] == i and gc.get(cp) == "Lo") for i in range(1, len(tags) + 1)) + "};",
           "struct ScriptRange { u32 first, last; u32 mask; u8 primary; };",
           "constexpr ScriptRange kScriptRanges[] = {"]
    start = 0
    for cp in range(1, len(primary)):
        if primary[cp] != primary[start] or masks[cp] != masks[start]:
            if primary[start] or masks[start]:
                out.append("  {0x%x, 0x%x, 0x%x, %d}," % (start, cp - 1, masks[start], primary[start]))
            start = cp
    out += ["};", "", "constexpr bool syllable_linker(u32 cp) {", "  switch (cp) {"]
    for a, b, category in ranges(source(ucd, "IndicSyllabicCategory.txt"))[1]:
        if category in ("Virama", "Invisible_Stacker"):
            for cp in range(a, b + 1):
                if masks[cp]:
                    out.append("    case 0x%x:" % cp)
    out += ["      return true;", "    default: return false;", "  }", "}", ""]
    with open(os.path.join(os.path.dirname(path), "native_script_data.inc"), "w", newline="\n") as f:
        f.write("\n".join(out))
    size = len(values) * 2 + len(stage1) * 2 + len(stage2) + 12 * (len(upper_runs) + len(lower_runs) + len(title_runs))
    print("values %d, blocks %d, stage2 %d bytes, case runs %d/%d/%d, expansions %d/%d, ~%d KB" % (
        len(values), len(blocks), len(stage2), len(upper_runs), len(lower_runs), len(title_runs), len(up_exp),
        len(title_exp), size // 1024))


# Bidi classes in the order of text::BidiClass (text/bidi.h).
BIDI = ["L", "R", "AL", "EN", "ES", "ET", "AN", "CS", "NSM", "BN", "B", "S", "WS", "ON", "LRE", "LRO", "RLE",
        "RLO", "PDF", "LRI", "RLI", "FSI", "PDI"]
BIDI_BLOCK = 256


def bidi_main(ucd):
    long_names = {"Left_To_Right": "L", "Right_To_Left": "R", "Arabic_Letter": "AL", "European_Number": "EN",
                  "European_Separator": "ES", "European_Terminator": "ET", "Arabic_Number": "AN",
                  "Common_Separator": "CS", "Nonspacing_Mark": "NSM", "Boundary_Neutral": "BN",
                  "Paragraph_Separator": "B", "Segment_Separator": "S", "White_Space": "WS", "Other_Neutral": "ON",
                  "Left_To_Right_Embedding": "LRE", "Left_To_Right_Override": "LRO",
                  "Right_To_Left_Embedding": "RLE", "Right_To_Left_Override": "RLO",
                  "Pop_Directional_Format": "PDF", "Left_To_Right_Isolate": "LRI", "Right_To_Left_Isolate": "RLI",
                  "First_Strong_Isolate": "FSI", "Pop_Directional_Isolate": "PDI"}
    limit = 0x110000
    cls = ["L"] * limit
    missing, entries = ranges(source(ucd, "DerivedBidiClass.txt"))
    for a, b, v in missing + entries:
        for c in range(a, b + 1):
            cls[c] = long_names.get(v, v)
    stage1, stage2, blocks = [], [], {}
    for start in range(0, limit, BIDI_BLOCK):
        blk = tuple(BIDI.index(v) for v in cls[start:start + BIDI_BLOCK])
        if blk not in blocks:
            blocks[blk] = len(blocks)
            stage2.extend(blk)
        stage1.append(blocks[blk])
    assert len(blocks) < 256, len(blocks)

    mirror = []
    for line in open(source(ucd, "BidiMirroring.txt"), encoding="utf-8"):
        line = line.split("#")[0].strip()
        if line:
            a, b = (int(x.strip(), 16) for x in line.split(";")[:2])
            mirror.append((a, b))
    mirror.sort()
    brackets = []
    for line in open(source(ucd, "BidiBrackets.txt"), encoding="utf-8"):
        line = line.split("#")[0].strip()
        if line:
            f = [x.strip() for x in line.split(";")]
            brackets.append((int(f[0], 16), int(f[1], 16), f[2]))
    brackets.sort()
    assert all(t in ("o", "c") for _, _, t in brackets)

    out = []
    w = out.append
    w("#pragma once")
    w("// Generated by tools/gen_unicode_tables.py from the Unicode Character Database %s. Do not edit." % VERSION)
    w("// Sources:")
    for url in BIDI_SOURCES.values():
        w("//   %s" % url)
    w("// Unicode data files are covered by the Unicode License v3 (https://www.unicode.org/license.txt).")
    w('#include "base/core.h"')
    w("")
    w("namespace iw::text::ucd {")
    w("")
    w("// Bidi_Class of every code point (values: text::BidiClass), %d code point blocks." % BIDI_BLOCK)
    w("constexpr u32 kBidiBlockShift = %d;" % (BIDI_BLOCK.bit_length() - 1))
    w("inline constexpr u8 kBidiStage1[%d] = {" % len(stage1))
    for i in range(0, len(stage1), 32):
        w("    " + ", ".join(str(v) for v in stage1[i:i + 32]) + ",")
    w("};")
    w("inline constexpr u8 kBidiStage2[%d] = {" % len(stage2))
    for i in range(0, len(stage2), 32):
        w("    " + ", ".join(str(v) for v in stage2[i:i + 32]) + ",")
    w("};")
    w("")
    w("// Bidi_Mirroring_Glyph: code point and mirror, sorted by code point.")
    w("inline constexpr u32 kMirror[%d][2] = {" % len(mirror))
    for i in range(0, len(mirror), 6):
        w("    " + " ".join("{0x%04X, 0x%04X}," % m for m in mirror[i:i + 6]))
    w("};")
    w("// Bidi_Paired_Bracket and Bidi_Paired_Bracket_Type (1 open, 2 close), sorted by code point.")
    w("struct Bracket {")
    w("  u32 cp, pair;")
    w("  u8 type;")
    w("};")
    w("inline constexpr Bracket kBrackets[%d] = {" % len(brackets))
    for i in range(0, len(brackets), 4):
        w("    " + " ".join("{0x%04X, 0x%04X, %d}," % (a, b, 1 if t == "o" else 2) for a, b, t in brackets[i:i + 4]))
    w("};")
    w("")
    w("}  // namespace iw::text::ucd")
    w("")
    path = os.path.join(os.path.dirname(__file__), "..", "src", "text", "bidi_tables.h")
    with open(path, "w", newline="\n") as f:
        f.write("\n".join(out))
    print("bidi: %d blocks, stage2 %d bytes, %d mirrors, %d brackets" % (
        len(blocks), len(stage2), len(mirror), len(brackets)))


if __name__ == "__main__":
    main(sys.argv[1])
    bidi_main(sys.argv[1])
