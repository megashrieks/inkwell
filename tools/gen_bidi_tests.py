"""Generates tests/data/bidi_test.zlib and tests/data/bidi_character_test.zlib, the UAX #9 conformance
tests of the Unicode Character Database 16.0.0 in a compact form (tests/test_text_bidi.cpp reads them).

Dev-time tool only. Usage:
  python tools/gen_bidi_tests.py <ucd dir>
<ucd dir> holds BidiTest.txt and BidiCharacterTest.txt (from the URLs below, flat or in the UCD
layout). Each file's version header is checked.

Both outputs are zlib streams of text lines (comments dropped, every case kept). Lines starting
with # are comments.
  bidi_test (BidiTest.txt): @Levels: and @Reorder: lines as in the source, then one line per case:
    "<p> <classes> <bits>": the case's Bidi_Class sequence is the first p classes of the previous
    case followed by <classes>, one letter per class ('a' + its index in BIDI below); <bits> is the
    paragraph level bitset of the source (1 auto, 2 LTR, 4 RTL).
  bidi_character_test (BidiCharacterTest.txt): one line per case:
    "<p> <code points>;<dir><level>;<levels>;<order>": the first p code points of the previous case
    followed by <code points> (hex, space separated); <dir> the paragraph direction (0 LTR, 1 RTL,
    2 auto), <level> the resolved paragraph level; <levels> one character per code point ('x' or
    the level digit); <order> the visual order as space separated items "i" or "i-j", where i-j is
    the run of indices from i to j, ascending or descending.
"""
import os
import sys
import zlib

VERSION = "16.0.0"
BASE = "https://www.unicode.org/Public/%s/ucd/" % VERSION
SOURCES = {
    "BidiTest.txt": BASE + "BidiTest.txt",
    "BidiCharacterTest.txt": BASE + "BidiCharacterTest.txt",
}
# Bidi classes in the order of text::BidiClass (text/bidi.h).
BIDI = ["L", "R", "AL", "EN", "ES", "ET", "AN", "CS", "NSM", "BN", "B", "S", "WS", "ON", "LRE", "LRO", "RLE",
        "RLO", "PDF", "LRI", "RLI", "FSI", "PDI"]
HEADER = ("# %s-%s.txt (%s) in the compact form of tools/gen_bidi_tests.py.\n"
          "# Unicode data files are covered by the Unicode License v3 (https://www.unicode.org/license.txt).\n")


def read(ucd, name):
    path = os.path.join(ucd, name)
    if not os.path.exists(path):
        path = os.path.join(ucd, "auxiliary", name)
    text = open(path, encoding="utf-8").read()
    if not text.startswith("# %s-%s.txt" % (name[:-4], VERSION)):
        sys.exit("%s is not version %s (download it from %s)" % (path, VERSION, SOURCES[name]))
    return text


def shared(a, b):
    n = 0
    while n < len(a) and n < len(b) and a[n] == b[n]:
        n += 1
    return n


def order_items(order):
    out, i = [], 0
    while i < len(order):
        j = i
        if i + 1 < len(order) and abs(order[i + 1] - order[i]) == 1:
            step = order[i + 1] - order[i]
            while j + 1 < len(order) and order[j + 1] - order[j] == step:
                j += 1
        out.append(str(order[i]) if i == j else "%d-%d" % (order[i], order[j]))
        i = j + 1
    return " ".join(out)


def bidi_test(text):
    out, prev = [HEADER % ("BidiTest", VERSION, SOURCES["BidiTest.txt"])], []
    for line in text.split("\n"):
        line = line.rstrip("\r")
        if not line or line.startswith("#"):
            continue
        if line.startswith("@"):
            out.append(line + "\n")
            continue
        seq, bits = line.split(";")
        cls = [BIDI.index(t) for t in seq.split()]
        p = shared(prev, cls)
        out.append("%d %s %d\n" % (p, "".join(chr(97 + c) for c in cls[p:]), int(bits)))
        prev = cls
    return "".join(out)


def bidi_character_test(text):
    out, prev = [HEADER % ("BidiCharacterTest", VERSION, SOURCES["BidiCharacterTest.txt"])], []
    for line in text.split("\n"):
        line = line.rstrip("\r")
        if not line or line.startswith("#"):
            continue
        f = line.split(";")
        cps = f[0].split()
        levels = f[3].split()
        assert all(v == "x" or int(v) < 10 for v in levels)
        order = [int(v) for v in f[4].split()]
        p = shared(prev, cps)
        out.append("%d %s;%s%s;%s;%s\n" % (p, " ".join(cps[p:]), f[1], f[2], "".join(levels), order_items(order)))
        prev = cps
    return "".join(out)


def main(ucd):
    data = os.path.join(os.path.dirname(__file__), "..", "tests", "data")
    for name, out, fn in (("BidiTest.txt", "bidi_test.zlib", bidi_test),
                          ("BidiCharacterTest.txt", "bidi_character_test.zlib", bidi_character_test)):
        text = fn(read(ucd, name)).encode("ascii")
        packed = zlib.compress(text, 9)
        with open(os.path.join(data, out), "wb") as f:
            f.write(packed)
        print("%s: %d bytes of text, %d compressed" % (out, len(text), len(packed)))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: python tools/gen_bidi_tests.py <ucd dir>")
    main(sys.argv[1])
