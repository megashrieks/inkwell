"""Verify the checked-in reference and compile its exact example files with clang."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
from tempfile import TemporaryDirectory


ROOT = Path(__file__).resolve().parents[1]
GALLERY_GUIDE = Path("docs/guide/gallery.md")
# Each named section quotes one C++ fence from its mapped source.
GALLERY_EXCERPTS = {
    "A switch and its label": "apps/gallery/switch_demo.h",
    "Timers and callbacks": "apps/gallery/progress_demo.h",
}
# A comment, a directive line, a string or character literal, or a run of other characters up to a space, a literal or
# a comment.
CODE_TOKEN = re.compile(r"""//[^\n]*|/\*.*?\*/|^[ \t]*\#[^\n]*|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'"""
                        r"""|(?:[^\s"'/]|/(?![/*]))+""", re.M | re.S)
# Quotes with the words of their source but not its code, each rejected (#392 review 2, MEDIUM-1): what, source, quote.
DRIFTED_QUOTES = [
    ("a comment joined with the next line", "// Start the timer.\nuse_timeout(f, 500);\n",
     "// Start the timer. use_timeout(f, 500);\n"),
    ("a comment broken in two", "return g(); // not h()\n", "return g(); // not\nh()\n"),
    ("spaces added in a string literal", '"Airplane Mode"\n', '"Airplane    Mode"\n'),
    ("a directive joined with the next line", "#if IW_DEBUG\nlog_tree();\n#endif\nreturn Bar();\n",
     "#if IW_DEBUG log_tree();\n#endif return Bar();\n"),
    ("a quote that starts mid-line", "if (!ready) return Empty();\nreturn Bar();\n",
     "return Empty();\nreturn Bar();\n"),
    ("a comment glued to code, broken in two", "return g();// not h()\n", "return g();// not\nh()\n"),
]


def code_tokens(text):
    # Each token, with whether it starts its line and whether it ends it. A comment's and a directive's spaces are one.
    out = []
    for m in CODE_TOKEN.finditer(text):
        tok = m.group().strip()
        if tok.startswith(("//", "/*", "#")):
            tok = " ".join(tok.split())
        first = not text[text.rfind("\n", 0, m.start()) + 1:m.start()].strip()
        end = text.find("\n", m.end())
        last = not text[m.end():len(text) if end < 0 else end].strip()
        out.append((tok, first, last))
    return out


def gallery_excerpt_matches(section, source):
    # The quote may break its lines at other spaces than the source does, so it compares tokens; it starts and ends
    # where source lines do.
    fences = re.findall(r"^```cpp(?:[ \t][^\n]*)?\n(.*?)^```[ \t]*$", section, re.M | re.S)
    if len(fences) != 1:
        return False
    quote = [t for t, _, _ in code_tokens(fences[0])]
    words = code_tokens(source)
    n = len(quote)
    return bool(quote) and any(words[i][1] and words[i + n - 1][2] and [t for t, _, _ in words[i:i + n]] == quote
                               for i in range(len(words) - n + 1))


def test_gallery_excerpts():
    guide = GALLERY_GUIDE.read_text(encoding="utf-8")
    for heading, path in GALLERY_EXCERPTS.items():
        where = f"{GALLERY_GUIDE.as_posix()} / {heading}"
        sections = re.findall(rf"^## {re.escape(heading)}[ \t]*\n(.*?)(?=^## |\Z)", guide, re.M | re.S)
        if len(sections) != 1:
            sys.exit(f"{where}: expected one section for {path}")
        section = sections[0]
        source = Path(path).read_text(encoding="utf-8")
        if not gallery_excerpt_matches(section, source):
            sys.exit(f"{where}: expected one C++ fence copied word for word from {path}")

        # Negative control: add one line inside the quote, leaving its source unchanged.
        changed = re.sub(r"^(```cpp[^\n]*\n)", r"\1// Line only in the guide.\n", section, count=1, flags=re.M)
        if gallery_excerpt_matches(changed, source):
            raise AssertionError(f"{where}: accepted a quoted line absent from {path}")
    # The whole source matches, so each rejection comes from the drift.
    failures = []
    for what, source, quote in DRIFTED_QUOTES:
        if not gallery_excerpt_matches(f"```cpp\n{source}```\n", source):
            failures.append(f"rejected the whole source of {what}")
        if gallery_excerpt_matches(f"```cpp\n{quote}```\n", source):
            failures.append(f"accepted {what}")
    if failures:
        raise AssertionError("gallery quotes: " + "; ".join(failures))
    print(f"{len(GALLERY_EXCERPTS)} gallery excerpts match; quote-only drift and {len(DRIFTED_QUOTES)} drifted quotes "
          "rejected")


def compile_error_quotes_verified(docs, expectations):
    quotes = re.findall(r"Compile error: `([^`]+)`", docs)
    return quotes, [q for q in quotes if not any(q in e for e in expectations)]


def test_compile_error_quotes():
    # Every compile error a guide quotes must be checked by a clang -verify test, so a changed message fails here.
    docs = "\n".join(p.read_text(encoding="utf-8") for p in sorted(Path("docs").rglob("*.md")))
    expectations = [e for p in sorted(Path("tests/compile_fail").glob("*.cpp"))
                    for e in re.findall(r"expected-error\S* \{\{(.*?)\}\}", p.read_text(encoding="utf-8"))]
    quotes, stale = compile_error_quotes_verified(docs, expectations)
    if not quotes:
        sys.exit("docs: no quoted compile errors found; the check lost its input")
    if stale:
        sys.exit("docs quote compile errors no tests/compile_fail expectation checks: " + "; ".join(stale))
    # Negative control: a quote edited away from its checked message is rejected.
    if not compile_error_quotes_verified(docs.replace(quotes[0], quotes[0] + " (stale)", 1), expectations)[1]:
        raise AssertionError("accepted a compile error quote absent from tests/compile_fail")
    print(f"{len(quotes)} quoted compile errors match tests/compile_fail expectations")


THEME_GUIDE = Path("docs/theme.md")
ANIMATION_BEGIN = ("<!-- Animation classes: generated from src/ui/classes.cpp and src/ui/theme.cpp by "
                   "tests/test_consumer_reference.py --update-reviewed. Do not edit by hand. -->")
ANIMATION_END = "<!-- End of the generated animation classes. -->"


def source_part(text, pattern, where):
    match = re.search(pattern, text, re.M | re.S)
    if not match:
        sys.exit(f"animation classes: {where} not found; update the generator in tests/test_consumer_reference.py")
    return match[1] if match.groups() else match[0]


def animation_classes_table():
    classes = Path("src/ui/classes.cpp").read_text(encoding="utf-8")
    class_check = Path("src/ui/class_check.h").read_text(encoding="utf-8")
    theme = Path("src/ui/theme.cpp").read_text(encoding="utf-8")
    defaults = Path("src/ui/theme.h").read_text(encoding="utf-8")

    def case(root):
        return source_part(classes, rf"^    case {root}: \{{\n(.*?)^    (?:case R\w+:|default:)", f"case {root}")

    def words(pattern, text, where):
        found = re.findall(pattern, text)
        if not found:
            sys.exit(f"animation classes: no {where} found; update the generator in tests/test_consumer_reference.py")
        return found

    def listed(names):
        return ", ".join(f"`{n}`" for n in names)

    transitions = words(r'c\.value == "([\w-]+)"', case("RTransition"), "transition values")
    for fixed in ("transition-none", "duration-initial"):
        source_part(classes, rf'b\.u\("{fixed}"', fixed)
    ms = source_part(defaults, r"kDefaultTransitionMs = (\d+);", "kDefaultTransitionMs")
    ease = source_part(defaults, r"kDefaultEase = \{([^}]*)\}", "kDefaultEase")
    eases = words(r'name == "([\w-]+)"', source_part(theme, r"^bool theme_ease\(.*?^\}", "theme_ease"), "ease names")
    eases += words(r'c\.value == "([\w-]+)"', source_part(classes, r"^bool ease_value\(.*?^\}", "ease_value"),
                   "ease keywords")
    animations = words(r'\{"([\w-]+)", AnimationName::', case("RAnimate"), "animate presets")
    roots = source_part(class_check, r'(X\(FadeIn, "fade-in"\).*?X\(FillMode, "fill-mode"\))', "the preset roots")
    presets = words(r'X\(\w+, "([\w-]+)"\)', roots, "preset roots")
    fades = [p for p in presets if p.startswith(("fade-", "zoom-", "spin-"))]
    slides = [p for p in presets if p.startswith("slide-")]
    others = [p for p in presets if p not in fades and p not in slides]
    if others != ["animation-duration", "repeat", "direction", "fill-mode"]:
        sys.exit(f"animation classes: new preset roots {others}; describe them in tests/test_consumer_reference.py")
    directions = words(r'"([\w-]+)"', source_part(classes, r"kDirections\[\] = \{(.*?)\}", "kDirections"),
                       "directions")
    fills = words(r'"([\w-]+)"', source_part(classes, r"kFills\[\] = \{(.*?)\}", "kFills"), "fill modes")
    ease_css = "cubic-bezier(" + ", ".join(v.strip().rstrip("f") for v in ease.split(",")) + ")"
    rows = [
        ("Transition: animate style changes",
         listed(["transition"] + [f"transition-{v}" for v in transitions] + ["transition-none"]) +
         ", `transition-[opacity,scale]`",
         f"Which properties ease to their new value; {ms} ms and {ease_css} unless `duration-*` or `ease-*` "
         "is set."),
        ("Duration", "`duration-<ms>`, `duration-[0.3s]`, `duration-(--name)`, `duration-initial`",
         "Bare numbers are milliseconds (`duration-200`). Also sets the enter and exit length."),
        ("Delay", "`delay-<ms>`, `delay-[0.1s]`, `delay-(--name)`", "Waits before the transition or animation."),
        ("Easing", listed([f"ease-{v}" for v in eases]) + ", `ease-[cubic-bezier(0.2,0,0,1)]`",
         "The timing curve of transitions and of the enter and exit presets."),
        ("Animation", listed([f"animate-{v}" for v in animations]) + ", `animate-[spin_2s_linear_infinite]`",
         "`animate-in` and `animate-out` play an enter or exit built from the parameters below; the others "
         "are complete keyframe animations."),
        ("Enter and exit parameters", listed(fades),
         "Starting (enter) or ending (exit) opacity, scale or rotation: `fade-in-0`, `zoom-in-95` (95 percent), "
         "`spin-in-6` (degrees). Bare `fade-in` starts at 0."),
        ("Enter and exit offsets", listed(slides),
         "Translate from or to a side: bare is 100 percent; `-2` spacing steps, `-1/2`, `-full` or `-[10px]`."),
        ("Animation timing", "`animation-duration-<ms>`, `repeat-<n>`, `repeat-infinite`, " +
         listed([f"direction-{d}" for d in directions]) + ", " + listed([f"fill-mode-{f}" for f in fills]),
         "Length, iteration count, direction and fill of the current animation."),
    ]
    lines = ["| Family | Classes | Meaning |", "|---|---|---|"]
    lines += [f"| {family} | {names} | {meaning} |" for family, names, meaning in rows]
    return "\n".join(lines)


def check_animation_classes(update):
    guide = THEME_GUIDE.read_text(encoding="utf-8").replace("\r\n", "\n")
    begin, end = guide.find(ANIMATION_BEGIN), guide.find(ANIMATION_END)
    if begin < 0 or end < begin:
        sys.exit(f"{THEME_GUIDE.as_posix()}: missing the generated animation class markers")
    expected = guide[:begin] + ANIMATION_BEGIN + "\n" + animation_classes_table() + "\n" + guide[end:]
    if expected != guide:
        if not update:
            sys.exit(f"{THEME_GUIDE.as_posix()}: stale animation classes; run "
                     "python tests/test_consumer_reference.py --update-reviewed")
        THEME_GUIDE.write_bytes(expected.encode("utf-8"))


def verify_surface(headers, update):
    ledger_path = Path("tests/data/consumer-reference-surface.txt")
    ledger = ledger_path.read_text().splitlines()
    reviewed = ["# header | normalized header SHA-256 | reviewed declaration count | sequence SHA-256"]
    entries = {h["header"]: h["symbols"] for h in headers}
    components = {p.relative_to("src").as_posix() for p in Path("src/ui/components").glob("*.h")}
    helpers = {"ui/components/" + h for h in ("common.h", "numeric_attr.h", "overlay_parts.h")}
    if components - helpers != {h for h in entries if h.startswith("ui/components/")}:
        sys.exit("review the component header boundary")
    for header, symbols in entries.items():
        source = (Path("src") / header).read_bytes().replace(b"\r\n", b"\n")
        declarations = "\0".join(s["declaration"] for s in symbols).encode()
        reviewed.append(f"{header} {hashlib.sha256(source).hexdigest()} {len(symbols)} "
                        f"{hashlib.sha256(declarations).hexdigest()}")
    icons = Path("src/ui/icons_data.inc").read_text(encoding="utf-8")
    ids = set(re.findall(r"^IW_ICON(?:_ALIAS)?\((\w+),", icons, re.M))
    icon_decls = "\n".join(s["declaration"] for s in entries["ui/icons.h"])
    missing = ids - set(re.findall(r"\b\w+\b", icon_decls))
    if missing:
        sys.exit(f"missing named icons: {sorted(missing)}")
    if reviewed != ledger:
        if not update:
            stale = sorted({line.split()[0] for line in set(ledger) ^ set(reviewed) if line.strip()})
            sys.exit("review the inventory and surface record: " + (", ".join(stale) or "record order differs"))
        ledger_path.write_bytes(("\n".join(reviewed) + "\n").encode())


def check_index(headers, update):
    # Keep the short introductory links in llms.txt; derive its catalog from the human index.
    path = Path("llms.txt")
    short = path.read_text(encoding="utf-8")
    guide = Path("docs/guide/reference.md").read_text(encoding="utf-8")
    catalog = []
    listed = []
    for line in guide[guide.index("## Values and storage"):].splitlines():
        if line.startswith("## "):
            catalog.append("#" + line)
        elif not line:
            catalog.append("")
        else:
            match = re.fullmatch(r"- \[`([\w/]+\.h)`\]\(\.\./api/(.*?)\.md\): (.+) \[Header\]\(\.\./\.\./src/(.*?)\)", line)
            if not match or match[1] != match[4] or match[1][:-2] != match[2]:
                sys.exit(f"invalid consumer header link: {line}")
            listed.append(match[1])
            catalog.append(f"- [{match[1]}](docs/api/{match[2]}.md): {match[3]}")
    if sorted(listed) != sorted(h["header"] for h in headers):
        sys.exit("consumer index and inventory cover different headers")
    expected = short[:short.index("### Values and storage")] + "\n".join(catalog) + "\n"
    if short != expected:
        if not update:
            sys.exit("stale header catalog in llms.txt")
        path.write_bytes(expected.encode("utf-8"))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", default="clang-cl" if os.name == "nt" else "clang++")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--gallery-only", action="store_true", help="check the guide excerpts without compiling the reference")
    mode.add_argument("--update-reviewed", action="store_true",
                      help="record reviewed surfaces and regenerate indexes and pages before compiling")
    args = parser.parse_args()
    os.chdir(ROOT)
    test_gallery_excerpts()
    test_compile_error_quotes()
    if args.gallery_only:
        return
    check_animation_classes(args.update_reviewed)
    inventory = Path("consumer-api.json")
    headers = json.loads(inventory.read_text(encoding="utf-8"))["headers"]
    check_index(headers, args.update_reviewed)
    verify_surface(headers, args.update_reviewed)
    subprocess.run([sys.executable, "tools/gen_api_reference.py", inventory, "--out", ".",
                    *([] if args.update_reviewed else ["--check"])], check=True)
    sources = {}
    for entry in headers:
        header = entry["header"]
        if not (Path("src") / header).is_file():
            sys.exit(f"missing header: {header}")
        for symbol in entry["symbols"]:
            name = symbol["example"]
            lines = (ROOT / name).read_text(encoding="utf-8").splitlines()
            includes = []
            for line in lines:
                if not line.startswith("#include "):
                    break
                includes.append(line)
            if f'#include "{header}"' not in includes:
                sys.exit(f"{name}: include the documented header")
            sources.setdefault((header, tuple(includes)), set()).add(name)
    listed = {name for names in sources.values() for name in names}
    actual = {p.as_posix() for p in Path("docs/examples/reference").rglob("*.inc")}
    if actual != listed:
        sys.exit(f"unlisted or missing example files: {sorted(actual ^ listed)}")
    Path("build").mkdir(exist_ok=True)
    with TemporaryDirectory(prefix="consumer-reference-", dir="build") as directory:
        gallery = Path("docs/guide/gallery.md").read_text(encoding="utf-8")
        # The first C++ fence of the section, before any other heading: a whole file.
        keyed_rows = re.search(r"^## Lists and keys\n(?:(?!^#{1,6} ).)*?^```cpp[^\n]*\n(.+?)^```$", gallery,
                               re.M | re.S)
        if not keyed_rows:
            sys.exit("missing the C++ example of ## Lists and keys in docs/guide/gallery.md")
        guide_unit = Path(directory) / "keyed_rows.cpp"
        guide_unit.write_bytes(keyed_rows[1].encode("utf-8"))
        # A separate translation unit per header prevents unrelated headers from
        # satisfying an example's includes. Its snippets have isolated name scopes.
        units = [guide_unit]
        for i, ((header, includes), examples) in enumerate(sources.items()):
            unit = Path(directory) / f"header_{i}.cpp"
            body = list(includes)
            for j, example in enumerate(sorted(examples)):
                body.extend([f"namespace example_{j} {{", f'#include "{example}"', "}"])
            unit.write_bytes(("\n".join(body) + "\n").encode())
            units.append(unit)
        cl = Path(args.compiler).stem.lower() == "clang-cl"
        for debug in (1, 0):
            flags = (["/nologo", "/Zs", "/std:c++20", "/utf-8", "/Isrc", "/I.",
                      "/Od" if debug else "/O2"] if cl else
                     ["-fsyntax-only", "-std=c++20", "-Isrc", "-I.", "-O0" if debug else "-O2"])
            if subprocess.run([args.compiler, *flags, f"-DIW_DEBUG={debug}", *units]).returncode:
                sys.exit(f"example compilation failed (IW_DEBUG={debug})")
    print(f"{len(headers)} headers, {sum(len(e['symbols']) for e in headers)} entries, "
          f"{len(listed)} example files plus the keyed-row guide example: fresh; debug and release syntax checks passed")


if __name__ == "__main__":
    main()
