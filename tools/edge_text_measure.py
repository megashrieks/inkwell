"""Measures text in headless Edge (Chromium) and writes tests/test_text_layout_data.h.

Dev-time tool (Windows, Edge installed): python tools/edge_text_measure.py
It builds a page that measures strings with canvas measureText (unrounded advances), spans
(text-transform), min-content/max-content boxes, line boxes and baselines (an empty inline-block on
the baseline), and wrapped paragraphs (each word in a span, grouped by line), runs
  msedge --headless=new --disable-gpu --dump-dom <page>
with a temporary profile, screenshots text decorations at device scale factors 1 and 2 (read with
the PNG decoder below), and writes the numbers as C++ tables for test_text_layout.cpp.
"""
import json
import os
import struct
import subprocess
import tempfile
import time
import zlib

EDGE = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
FAMILIES = ["Segoe UI", "Georgia", "Consolas"]  # Windows defaults for sans, serif and mono
OUT = os.path.join(os.path.dirname(__file__), "..", "tests", "test_text_layout_data.h")

STRINGS = [
    "Hello, World!",
    "The quick brown fox jumps over the lazy dog.",
    "AV To Ta Yo WA LT P. r.",
    "1234567890 $1,024.50 -42%",
    "Settings",
    "Dashboard overview",
    "\u00e9l\u00e8ve caf\u00e9 na\u00efve \u00c5ngstr\u00f6m",
    "\u041f\u0440\u0438\u0432\u0435\u0442, \u043c\u0438\u0440",
    "\u0391\u03b2\u03b3\u03b4 \u03b5\u03b6\u03b7\u03b8",
    "office affine waffle",
    "#$%&'()*+,-./:;<=>?@[\\]^_`{|}~",
    "iiiiiiiiii WWWWWWWWWW",
    "\u65e5\u672c\u8a9e\u306e\u30c6\u30ad\u30b9\u30c8",
    "Sign in \u2192 \u2713 \u2022 \u00a9 2026",
]
SIZES = [12, 14, 16, 20, 32]
STYLES = [(400, False), (600, False), (700, False), (400, True)]
INK_TEXT = "Hamburgefonstiv 0123456789 The quick brown fox"


def cases():
    widths = []
    for fam in range(3):
        for weight, italic in STYLES:
            for size in SIZES:
                for s in STRINGS:
                    widths.append({"family": fam, "weight": weight, "italic": italic, "size": size, "ls": 0,
                                   "transform": 0, "text": s})
    for fam in range(3):  # letter spacing (canvas letterSpacing) and transforms (spans)
        for ls in [-0.5, 1, 2.5]:
            for s in ["Hello, World!", "Settings", "office"]:
                widths.append({"family": fam, "weight": 400, "italic": False, "size": 14, "ls": ls, "transform": 0,
                               "text": s})
        for tr in [1, 2, 3]:
            for s in ["Settings and more", "stra\u00dfe don't stop", "\u00c9COLE \u00e9cole"]:
                widths.append({"family": fam, "weight": 400, "italic": False, "size": 14, "ls": 0, "transform": tr,
                               "text": s})
    boxes = []
    for fam in range(3):
        for size in [11, 12, 13, 14, 15, 16, 18, 20, 24, 30, 36, 48]:
            for lh in [0, 16, 20, 24, 28, 1.25, 1.5]:
                boxes.append({"family": fam, "size": size, "lh": lh})
    paragraph = ("Inkwell lays out text like a browser does: it breaks lines at spaces, after hyphens "
                 "and slashes (well-known and/or), keeps punctuation with its word, and wraps long "
                 "paragraphs greedily. Numbers like $1,024.50 stay whole.")
    wraps = []
    for fam in range(3):
        for size, width in [(13, 120), (14, 200), (16, 300), (16, 333.5), (20, 260)]:
            wraps.append({"family": fam, "size": size, "width": width, "text": paragraph})
    intrinsic = []
    for fam in range(3):
        for size in [12, 16]:
            for s in [paragraph, "Short label", "a b c", "supercalifragilistic expialidocious"]:
                intrinsic.append({"family": fam, "size": size, "text": s})
    ink = [{"color": color, "size": size} for color in ["#000000", "#808080", "#ffffff"] for size in [12, 14, 16, 20, 32]]
    return {"widths": widths, "boxes": boxes, "wraps": wraps, "intrinsic": intrinsic, "ink": ink,
            "ink_text": INK_TEXT}


PAGE = """<!doctype html><html><head><meta charset="utf-8"><style>
body { margin: 0; } .m { position: absolute; left: 0; top: 0; white-space: pre; }
</style></head><body><pre id="out"></pre><script>
const C = %s;
const FAM = %s;
const TR = ['none', 'uppercase', 'lowercase', 'capitalize'];
const ctx = document.createElement('canvas').getContext('2d');
function font(c) { return `${c.italic ? 'italic' : 'normal'} ${c.weight || 400} ${c.size}px '${FAM[c.family]}'`; }
const out = {widths: [], boxes: [], wraps: [], intrinsic: []};
for (const c of C.widths) {
  let w;
  if (c.transform) {
    const s = document.createElement('span');
    s.className = 'm'; s.style.font = font(c); s.style.textTransform = TR[c.transform]; s.textContent = c.text;
    document.body.appendChild(s); w = s.getBoundingClientRect().width; s.remove();
  } else {
    ctx.font = font(c); ctx.letterSpacing = c.ls + 'px'; w = ctx.measureText(c.text).width;
  }
  out.widths.push(w);
}
ctx.letterSpacing = '0px';
for (const c of C.boxes) {
  // The line box height without anything else on the line, the baseline from an empty inline
  // block on it (which can extend a line box shorter than the text, so it is a second div).
  const res = [];
  for (const marker of [false, true]) {
    const d = document.createElement('div');
    d.style.cssText = `position:absolute;left:0;top:0;font:${c.size}px '${FAM[c.family]}';line-height:${c.lh ? (c.lh < 5 ? c.lh : c.lh + 'px') : 'normal'}`;
    d.innerHTML = 'Hxg' + (marker ? '<span style="display:inline-block;width:0;height:0;vertical-align:baseline"></span>' : '');
    document.body.appendChild(d);
    const r = d.getBoundingClientRect();
    res.push(marker ? d.lastChild.getBoundingClientRect().bottom - r.top : r.height);
    d.remove();
  }
  out.boxes.push(res);
}
for (const c of C.wraps) {
  const d = document.createElement('div');
  d.style.cssText = `position:absolute;left:0;top:0;width:${c.width}px;font:${c.size}px '${FAM[c.family]}';line-height:1.5`;
  const tn = document.createTextNode(c.text);
  d.appendChild(tn);
  document.body.appendChild(d);
  const range = document.createRange(), lines = [];
  let cur = '', top = null;
  for (let i = 0; i < c.text.length; i++) {  // the line of each character
    range.setStart(tn, i); range.setEnd(tn, i + 1);
    const rects = range.getClientRects();
    if (rects.length) {
      if (top !== null && Math.abs(rects[0].top - top) > 1) { lines.push(cur); cur = ''; }
      top = rects[0].top;
    }
    cur += c.text[i];
  }
  lines.push(cur);
  out.wraps.push([lines.map(l => l.trim()).join('|'), d.getBoundingClientRect().height]);
  d.remove();
}
for (const c of C.intrinsic) {
  const res = [];
  for (const w of ['min-content', 'max-content']) {
    const d = document.createElement('div');
    d.style.cssText = `position:absolute;left:0;top:0;width:${w};font:${c.size}px '${FAM[c.family]}'`;
    d.textContent = c.text;
    document.body.appendChild(d);
    res.push(d.getBoundingClientRect().width);
    d.remove();
  }
  out.intrinsic.push(res);
}
out.ua = navigator.userAgent;
// Grayscale antialiasing: black, gray and white text on a transparent canvas; the total coverage
// ("ink") of the alpha channel and the number of touched pixels.
out.ink = [];
for (const c of C.ink) {
  const cv = document.createElement('canvas'); cv.width = 900; cv.height = 80;
  const g = cv.getContext('2d');
  g.font = c.size + "px 'Segoe UI'"; g.fillStyle = c.color;
  g.fillText(C.ink_text, 10, 50);
  const d = g.getImageData(0, 0, 900, 80).data;
  let ink = 0, n = 0;
  for (let i = 3; i < d.length; i += 4) if (d[i]) { ink += d[i] / 255; n++; }
  out.ink.push([ink, n]);
}
document.getElementById('out').textContent = JSON.stringify(out);
</script></body></html>"""


def cstr(s):
    out = '"'
    for b in s.encode("utf-8"):
        c = chr(b)
        if c in '"\\':
            out += "\\" + c
        elif 32 <= b < 127:
            # A hex escape swallows following hex digits: split the literal after it.
            if out.endswith(tuple("\\x%02x" % v for v in range(128, 256))) and c in "0123456789abcdefABCDEF":
                out += '" "'
            out += c
        else:
            out += "\\x%02x" % b
    return out + '"'


# Text decorations: underline, overline and line-through under no-break spaces (no glyph ink) in
# black on white, screenshot at device scale factors 1 and 2. Each sample starts with a 2 x 1 px
# inline block on the baseline, so the screenshot shows the baseline row; the decoration rows are
# measured relative to it.
DECO_LINES = {1: "underline", 2: "overline", 4: "line-through"}


def decoration_cases():
    out = []
    for dsf in [1, 2]:
        for fam in range(3):
            for size in [11, 12, 13, 14, 15, 16, 18, 20, 24, 28, 32]:
                for line in [1, 2, 4]:
                    out.append({"dsf": dsf, "family": fam, "size": size, "line": line, "thickness": 0, "offset": 0})
        for size in [12, 16, 24]:
            for t in [1, 1.25, 1.5, 1.75, 2, 2.5, 3]:
                out.append({"dsf": dsf, "family": 0, "size": size, "line": 1, "thickness": t, "offset": 0})
            for t in [1.5, 3]:
                out.append({"dsf": dsf, "family": 0, "size": size, "line": 4, "thickness": t, "offset": 0})
            for o in [0.5, 1, 2, 4]:
                out.append({"dsf": dsf, "family": 0, "size": size, "line": 1, "thickness": 0, "offset": o})
        for fam in range(3):
            for size in [12, 16, 24, 32]:
                out.append({"dsf": dsf, "family": fam, "size": size, "line": 1, "thickness": -1, "offset": 0})
                out.append({"dsf": dsf, "family": fam, "size": size, "line": 1, "thickness": 0, "offset": -1})
    return out


def read_png(path):
    """Rows of an 8-bit PNG (gray, RGB or RGBA) as bytearrays, and the bytes per pixel."""
    data = open(path, "rb").read()
    assert data[:8] == b"\x89PNG\r\n\x1a\n", path
    pos, idat = 8, []
    while pos < len(data):
        n, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if kind == b"IHDR":
            w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            assert depth == 8, depth
        elif kind == b"IDAT":
            idat.append(body)
    raw = zlib.decompress(b"".join(idat))
    bpp = {0: 1, 2: 3, 4: 2, 6: 4}[ctype]
    stride, rows, prev, i = w * bpp, [], bytearray(w * bpp), 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        if f == 1:
            for x in range(bpp, stride):
                line[x] = (line[x] + line[x - bpp]) & 255
        elif f == 2:
            for x in range(stride):
                line[x] = (line[x] + prev[x]) & 255
        elif f == 3:
            for x in range(stride):
                line[x] = (line[x] + ((line[x - bpp] if x >= bpp else 0) + prev[x]) // 2) & 255
        elif f == 4:
            for x in range(stride):
                a, b, c = (line[x - bpp] if x >= bpp else 0), prev[x], (prev[x - bpp] if x >= bpp else 0)
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return rows, bpp


def measure_decorations(cases, tmp):
    results = [None] * len(cases)
    for dsf in [1, 2]:
        # Blocks of 3 font sizes stacked in columns; the text sits a font size below the block top
        # so overlines stay inside.
        cells, items, x, y, col_h = [], [], 10, 10, 1300
        for i, c in enumerate(cases):
            if c["dsf"] != dsf:
                continue
            h = 3 * c["size"] + 12
            if y + h > col_h:
                x, y = x + 150, 10
            top = y + c["size"] + 4
            style = "text-decoration:%s solid #000" % DECO_LINES[c["line"]]
            if c["thickness"]:
                style += ";text-decoration-thickness:" + ("from-font" if c["thickness"] < 0 else "%gpx" % c["thickness"])
            if c["offset"] > 0:
                style += ";text-underline-offset:%gpx" % c["offset"]
            if c["offset"] < 0:
                style += ";text-underline-position:from-font"
            cells.append('<div style="position:absolute;left:%dpx;top:%dpx;font:%dpx \'%s\';white-space:pre">'
                         '<span style="display:inline-block;width:2px;height:1px;background:#000;vertical-align:baseline">'
                         '</span><span style="%s">%s</span></div>' % (x, top, c["size"], FAMILIES[c["family"]], style,
                                                                       "\u00a0" * 5))
            items.append((i, x, y, h))
            y += h
        page = os.path.join(tmp, "decorations%d.html" % dsf)
        with open(page, "w", encoding="utf-8") as f:
            f.write('<!doctype html><html><head><meta charset="utf-8"><style>body{margin:0;background:#fff}</style>'
                    "</head><body>%s</body></html>" % "".join(cells))
        shot = os.path.join(tmp, "decorations%d.png" % dsf)
        width = x + 160
        # Headless Edge sometimes stays alive after writing the screenshot: wait for the file.
        p = subprocess.Popen([EDGE, "--headless=new", "--disable-gpu", "--hide-scrollbars",
                              "--user-data-dir=" + os.path.join(tmp, "profile%d" % dsf),
                              "--force-device-scale-factor=%d" % dsf, "--window-size=%d,%d" % (width, col_h + 20),
                              "--screenshot=" + shot, "file:///" + page.replace("\\", "/")],
                             stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            for _ in range(600):
                if p.poll() is not None or (os.path.exists(shot) and os.path.getsize(shot) > 0):
                    break
                time.sleep(0.1)
            time.sleep(1)
        finally:
            if p.poll() is None:
                if os.name == "nt":
                    subprocess.run(["taskkill", "/T", "/F", "/PID", str(p.pid)], capture_output=True)
                else:
                    p.terminate()
            try:
                p.wait(timeout=10)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()
        rows, bpp = read_png(shot)

        def dark(col, r):
            return rows[r][col * bpp] < 128

        for i, x0, y0, h in items:
            c = cases[i]
            span = range(y0 * dsf, (y0 + h) * dsf)
            marker = [r for r in span if dark((x0 + 1) * dsf, r)]
            line = [r for r in span if dark(int((x0 + 2 + 0.5 * c["size"]) * dsf), r)]
            assert marker and line and line[-1] - line[0] + 1 == len(line), (c, marker, line)
            baseline = marker[-1] + 1
            results[i] = (line[0] - baseline, len(line))
    return results


def run_page(c, tmp, dsf):
    page = os.path.join(tmp, "measure.html")
    with open(page, "w", encoding="utf-8") as f:
        f.write(PAGE % (json.dumps(c), json.dumps(FAMILIES)))
    proc = subprocess.run([EDGE, "--headless=new", "--disable-gpu", "--force-device-scale-factor=" + dsf,
                           "--user-data-dir=" + os.path.join(tmp, "profile-" + dsf), "--dump-dom",
                           "file:///" + page.replace("\\", "/")], capture_output=True, text=True, encoding="utf-8")
    if proc.returncode != 0:
        raise RuntimeError("headless browser failed (dsf=%s, exit %d): %s" %
                           (dsf, proc.returncode, (proc.stderr or "").strip()))
    dom = proc.stdout
    start = dom.index('<pre id="out">') + len('<pre id="out">')
    return json.loads(dom[start:dom.index("</pre>", start)].replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">"))


# Line boxes depend on the device scale factor (Chromium rounds font metrics in device pixels).
BOX_DSF = ["1", "1.25", "1.5", "2"]


def main():
    c = cases()
    deco = decoration_cases()
    with tempfile.TemporaryDirectory(dir=os.path.join(os.path.dirname(__file__), "..", "build"),
                                     ignore_cleanup_errors=True) as tmp:
        tmp = os.path.abspath(tmp)
        data = run_page(c, tmp, "1")
        boxes = {dsf: (data if dsf == "1" else run_page(c, tmp, dsf))["boxes"] for dsf in BOX_DSF}
        deco_rows = measure_decorations(deco, tmp)
    lines = ["#pragma once",
             "// Generated by tools/edge_text_measure.py from headless Edge on Windows. Do not edit.",
             "// %s" % data["ua"],
             "// Families: 0 Segoe UI, 1 Georgia, 2 Consolas. Widths are canvas measureText (unrounded) except for",
             "// text-transform rows (span widths, 1/64 px). Boxes: line box height and baseline from its top.",
             '#include "base/base.h"',
             "",
             "namespace iw::test_text_layout {",
             "",
             "struct EdgeWidth {",
             "  u8 family;",
             "  u16 weight;",
             "  bool italic;",
             "  f32 size, letter_spacing;",
             "  u8 transform;  // 0 none, 1 uppercase, 2 lowercase, 3 capitalize",
             "  Str text;",
             "  f64 width;",
             "};",
             "const EdgeWidth kEdgeWidths[] = {"]
    for case, w in zip(c["widths"], data["widths"]):
        lines.append("    {%d, %d, %s, %g, %g, %d, %s, %r}," % (case["family"], case["weight"], "true" if case["italic"] else "false",
                                                             case["size"], case["ls"], case["transform"], cstr(case["text"]), w))
    lines += ["};", "", "struct EdgeBox {", "  f32 dsf;  // device scale factor", "  u8 family;",
              "  f32 size, line_height;  // line_height: 0 normal, < 5 a number, else px",
              "  f64 height, baseline;", "};", "const EdgeBox kEdgeBoxes[] = {"]
    for dsf in BOX_DSF:
        for case, (h, b) in zip(c["boxes"], boxes[dsf]):
            lines.append("    {%s, %d, %g, %g, %r, %r}," % (dsf, case["family"], case["size"], case["lh"], h, b))
    lines += ["};", "", "struct EdgeWrap {", "  u8 family;", "  f32 size, width;  // line-height 1.5", "  Str text, lines;  // lines joined with '|'",
              "  f64 height;", "};", "const EdgeWrap kEdgeWraps[] = {"]
    for case, (ls, h) in zip(c["wraps"], data["wraps"]):
        lines.append("    {%d, %g, %g, %s, %s, %r}," % (case["family"], case["size"], case["width"], cstr(case["text"]), cstr(ls), h))
    lines += ["};", "", "struct EdgeIntrinsic {", "  u8 family;", "  f32 size;", "  Str text;", "  f64 min_content, max_content;  // 1/64 px",
              "};", "const EdgeIntrinsic kEdgeIntrinsic[] = {"]
    for case, (mn, mx) in zip(c["intrinsic"], data["intrinsic"]):
        lines.append("    {%d, %g, %s, %r, %r}," % (case["family"], case["size"], cstr(case["text"]), mn, mx))
    lines += ["};", "", "// Grayscale antialiasing: %s in Segoe UI on a transparent canvas, pen at (10, 50)." % cstr(INK_TEXT),
              "constexpr Str kEdgeInkText = %s;" % cstr(INK_TEXT),
              "struct EdgeInk {", "  u32 color;  // 0xRRGGBB", "  f32 size;", "  f64 ink;  // sum of the alpha channel / 255",
              "  u32 pixels;  // touched pixels", "};", "const EdgeInk kEdgeInk[] = {"]
    for case, (ink, n) in zip(c["ink"], data["ink"]):
        lines.append("    {0x%s, %g, %r, %d}," % (case["color"][1:], case["size"], ink, n))
    lines += ["};", "",
              "// Text decorations under no-break spaces (no ink), black on white, screenshot at device scale",
              "// factors 1 and 2: the decoration rows relative to the baseline (the first row below it is 0).",
              "struct EdgeDecoration {", "  u8 dsf, family;", "  f32 size;", "  u8 line;  // ui::DecorationLine",
              "  f32 thickness;  // px, 0 auto, -1 from-font", "  f32 offset;     // underline px, 0 auto, -1 from-font position",
              "  i32 top;", "  u32 rows;", "};", "const EdgeDecoration kEdgeDecorations[] = {"]
    for case, (top, rows) in zip(deco, deco_rows):
        lines.append("    {%d, %d, %g, %d, %g, %g, %d, %d}," % (case["dsf"], case["family"], case["size"], case["line"],
                                                             case["thickness"], case["offset"], top, rows))
    lines += ["};", "", "}  // namespace iw::test_text_layout", ""]
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines))
    print("%d widths, %d boxes, %d wraps, %d intrinsic -> %s" % (len(data["widths"]), len(data["boxes"]), len(data["wraps"]),
                                                                len(data["intrinsic"]), OUT))


if __name__ == "__main__":
    main()
