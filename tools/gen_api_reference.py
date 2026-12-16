"""Generate consumer reference pages and their bundle from an explicit inventory."""

import argparse
import json
import os
import re
import sys
from pathlib import Path


def relative_name(value, where):
    # Use portable paths even when generating on a case-sensitive filesystem.
    if not isinstance(value, str) or not all(
        re.fullmatch(r"[a-zA-Z0-9_-][a-zA-Z0-9_.-]*", part)
        and not part.endswith(".")
        and not re.fullmatch(r"(con|prn|aux|nul|com[1-9]|lpt[1-9])(\..*)?", part, re.I)
        for part in value.split("/")
    ):
        raise ValueError(f"{where}: expected a portable relative path")
    return value


def array(value, where):
    if not isinstance(value, list):
        raise ValueError(f"{where}: expected an array")
    return value


def fields(value, names, where):
    if not isinstance(value, dict) or set(value) != set(names.split()):
        raise ValueError(f"{where}: expected fields: {names}")


def source(root, name):
    path = (root / name).resolve()
    if not path.is_relative_to(root):
        raise ValueError(f"{name}: source outside inventory directory")
    content = path.read_text(encoding="utf-8").rstrip("\n")
    if not content.strip():
        raise ValueError(f"{name}: empty source")
    return content


def cpp(code):
    longest = max((len(run) for run in re.findall(r"`+", code)), default=0)
    fence = "`" * max(3, longest + 1)
    return f"{fence}cpp\n{code}\n{fence}"


def reserve_output(names, target):
    parts = target.split("/")
    for end in range(1, len(parts) + 1):
        prefix = "/".join(parts[:end])
        entry = (prefix, end == len(parts))
        existing = names.setdefault(prefix.casefold(), entry)
        if existing != entry:
            raise ValueError(f"{target}: output collides with {existing[0]}")


def unique_fields(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate JSON key {key!r}")
        result[key] = value
    return result


# Notes: docs/api-notes/<header without .h>.md explains a header's symbols and examples in prose. The
# docsite (tools/docsite/api.cpp, scan_notes) reads the same file by the same rules, and gives the same
# first message for a file these rules refuse. It also reads the file as markdown and refuses what only
# that shows: an underlined heading, a heading or a code block inside a list or a quote ("- ## Button"),
# an indented code block, and a "##" line that is not a heading of the top level (inside an HTML block).
NOTES = "docs/api-notes"
NOTE_SPLIT = re.compile(r" {0,3}##(?:[ \t]+(.*))?")
NOTE_HEADING = re.compile(r" {0,3}(#{1,6})(?:[ \t].*)?")
# 3 or more ` or ~ open a code block, and no other ` after the `s: "``` `foo` ``` in prose." is a paragraph that
# starts with inline code.
NOTE_FENCE = re.compile(r" {0,3}(?:`{3,}[^`]*|~{3,}.*)")


# A port of tools/docsite/api.cpp's name_symbol, which names each symbol's heading on the site: a note
# names its symbol by that heading's id. Keep the two in step.
def word_char(c):
    return "a" <= c <= "z" or "A" <= c <= "Z" or "0" <= c <= "9" or c == "_"


def space_char(c):
    return c in (" ", "\t", "\n", "\r")


def trim(s):
    return s.strip(" \t\n\r")


def skip_spaces(s):
    return s.lstrip(" \t\n\r")


def keyword(s, kw):
    return s.startswith(kw) and (len(s) == len(kw) or not word_char(s[len(kw)]))


def word_at(s):
    n = 0
    while n < len(s) and word_char(s[n]):
        n += 1
    return s[:n]


def has_word(s, w):
    return any((i == 0 or not word_char(s[i - 1])) and keyword(s[i:], w) for i in range(len(s)))


def last_word(s, tilde):
    end = len(s)
    while end and space_char(s[end - 1]):
        end -= 1
    start = end
    while start and word_char(s[start - 1]):
        start -= 1
    if tilde and start and start < end and s[start - 1] == "~":
        start -= 1
    return s[start:end]


def skip_balanced(s, i, opening, closing):
    depth = 0
    while i < len(s):
        if s[i] == opening:
            depth += 1
        elif s[i] == closing:
            depth -= 1
            if depth == 0:
                return i + 1
        i += 1
    return len(s)


def strip_prefix(s):
    while True:
        s = skip_spaces(s)
        if keyword(s, "template"):
            lt = s.find("<")
            if lt < 0:
                return s
            s = s[skip_balanced(s, lt, "<", ">"):]
        elif keyword(s, "requires"):
            t = skip_spaces(s[8:])
            if t.startswith("("):
                t = t[skip_balanced(t, 0, "(", ")"):]
            else:
                n = 0
                while n < len(t) and (word_char(t[n]) or t[n] == ":"):
                    n += 1
                t = t[n:]
                if t.startswith("<"):
                    t = t[skip_balanced(t, 0, "<", ">"):]
            s = t
        elif s.startswith("[["):
            end = s.find("]]")
            if end < 0:
                return s
            s = s[end + 2:]
        else:
            return s


def owner_of(line):
    if not line.startswith("//"):
        return ""
    t = skip_spaces(line[2:])
    owner = word_at(t)
    return owner if owner and keyword(t[len(owner):], " member") else ""


def name_symbol(declaration):
    """The heading of a symbol and whether it is an #include: "Array::push", "operator==", "Seed"."""
    def named(owner, name):
        return f"{owner}::{name}" if owner and name else name

    s = trim(declaration)
    nl = s.find("\n")
    owner = owner_of(s if nl < 0 else s[:nl])
    while s.startswith("//"):
        nl = s.find("\n")
        s = "" if nl < 0 else trim(s[nl + 1:])
    if s.startswith("#define"):
        return word_at(skip_spaces(s[7:])), False
    if s.startswith("#include"):
        nl = s.find("\n")
        return trim(s if nl < 0 else s[:nl]), True
    s = strip_prefix(s)
    t = None
    if keyword(s, "enum"):
        t = skip_spaces(s[4:])
        if keyword(t, "class"):
            t = skip_spaces(t[5:])
        elif keyword(t, "struct"):
            t = skip_spaces(t[6:])
    elif keyword(s, "struct") or keyword(s, "class") or keyword(s, "union"):
        t = skip_spaces(s[len(word_at(s)):])
    if t is not None:
        if keyword(t, "alignas"):
            opening = t.find("(")
            if opening >= 0:
                t = skip_spaces(t[skip_balanced(t, opening, "(", ")"):])
        if t.startswith("[["):
            end = t.find("]]")
            if end >= 0:
                t = skip_spaces(t[end + 2:])
        name = word_at(t)
        if not name:
            brace = t.find("{")
            if brace >= 0:
                name = word_at(skip_spaces(t[brace + 1:]))
        return named(owner, name), False
    if keyword(s, "using"):
        u = skip_spaces(s[5:])
        name = word_at(u)
        if name and skip_spaces(u[len(name):]).startswith("="):
            return named(owner, name), False
    depth = 0
    i = 0
    while i < len(s):
        if (i == 0 or not word_char(s[i - 1])) and keyword(s[i:], "operator"):
            j = i + 8
            if s[j:].startswith("()"):
                j += 2
            else:
                while j < len(s) and s[j] != "(":
                    j += 1
            op = trim(s[i + 8:j])
            name = "operator" + (" " if op and word_char(op[0]) else "")
            gap = False
            for ch in op:
                if space_char(ch):
                    gap = True
                    continue
                if gap:
                    name += " "
                gap = False
                name += ch
            return named(owner, name), False
        ch = s[i]
        if ch == "<":
            depth += 1
        elif ch == ">" and depth > 0:
            depth -= 1
        elif depth == 0 and ch == "(":
            return named(owner, last_word(s[:i], True)), False
        elif depth == 0 and ch in (";", "=", "{", "[", ","):
            break
        i += 1
    head = s[:i]
    if i < len(s) and s[i] == "{" and (has_word(head, "struct") or has_word(head, "class")):
        name = word_at(skip_spaces(s[skip_balanced(s, i, "{", "}"):]))
        if name:
            return named(owner, name), False
    return named(owner, last_word(head, False)), False


# The ids of the docsite's page frame (tools/docsite/docsite.h, kFrameIds), which a symbol's id skips. Its
# other ids, "i-" and an icon's name or "search-hit-" and a number, cannot be a symbol's.
FRAME_IDS = {"top", "content", "side", "palette-menu", "search-hits"}


def symbol_ids(header, declarations):
    """The id of each symbol's heading on the site: its name, a space made '-', then -1, -2... once taken."""
    ids = []
    taken = set(FRAME_IDS)
    for declaration in declarations:
        name, include = name_symbol(declaration)
        if not name:
            raise ValueError(f"{header}: cannot name the symbol declared as: {declaration[:60]}")
        base = "include" if include else name.replace(" ", "-")
        found, n = base, 1
        while found in taken:
            found = f"{base}-{n}"
            n += 1
        ids.append(found)
        taken.add(found)
    return ids


def heading_text(text):
    """A "##" line's text without its closing #s: "## Seed.inc ##" gives "Seed.inc"."""
    text = text.rstrip(" \t")
    if not text.strip("#"):
        return ""
    return re.sub(r"[ \t]+#+$", "", text).rstrip(" \t")


def read_notes(root, path, header, ids, labels):
    """The intro of a header's notes and each note, by its "##" name: "" for the intro, a symbol's id or an
    example's file name. Raises at the first mistake."""
    data = (root / path).read_bytes()
    if data.startswith(b"\xef\xbb\xbf"):
        data = data[3:]
    # A lone CR ends a line too, as in the markdown: "Intro.\r## Seed" is two lines. Neither CR nor LF is part of
    # a longer UTF-8 sequence, so this changes no character.
    data = data.replace(b"\r\n", b"\n").replace(b"\r", b"\n")
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError as error:
        line = data.count(b"\n", 0, error.start) + 1
        raise ValueError(f"{path}({line}): this line is not valid UTF-8: save the notes as UTF-8") from None
    symbols = set(ids)
    for label in labels:
        if label in symbols:
            raise ValueError(f"{path}: the example {label} has the id of a symbol of {header}: rename the example file")
    sections = [("", 1, [])]
    first = {}
    for number, line in enumerate(text.split("\n"), 1):
        where = f"{path}({number})"
        if NOTE_FENCE.fullmatch(line):
            raise ValueError(f"{where}: notes hold no code blocks: put the code in an example file")
        split = NOTE_SPLIT.fullmatch(line)
        if not split:
            other = NOTE_HEADING.fullmatch(line)
            if other:
                raise ValueError(f"{where}: a {other.group(1)} heading: the notes have only ## headings, each naming"
                                 " a symbol or an example")
            sections[-1][2].append(line)
            continue
        content = heading_text(split.group(1) or "")
        name = re.split(r"[ \t]", content, maxsplit=1)[0]
        if not name:
            raise ValueError(f"{where}: ## names nothing: give it a symbol's id or an example's file name")
        if name not in symbols and name not in labels:
            raise ValueError(f"{where}: ## {name} names no symbol or example of {header}")
        if name in symbols and content != name:
            raise ValueError(f"{where}: ## {name} names a symbol: its heading has no other words")
        if name in first:
            raise ValueError(f"{where}: ## {name} is on line {first[name]} already")
        first[name] = number
        sections.append((name, number, []))
    notes = {}
    for name, number, body in sections:
        while body and not body[0].strip(" \t"):
            body.pop(0)
        while body and not body[-1].strip(" \t"):
            body.pop()
        if not body and name:
            raise ValueError(f"{path}({number}): ## {name} has no note under it")
        if not body:
            raise ValueError(f"{path}(1): the notes start with an intro, a paragraph or more before the first ##")
        notes[name] = "\n".join(body)
    return notes


def linked(path):
    """True when path is a junction or a symbolic link, as docsite tells them apart (folder.cpp, is_link): a reparse
    point whose tag is a name surrogate, the bit 0x20000000 that Win32's IsReparseTagNameSurrogate tests. The files
    of a cloud-synced folder are reparse points of other tags, files like any other. os.path.isjunction came in
    Python 3.12, and this runs on 3.9; st_reparse_tag is Windows' alone."""
    return path.is_symlink() or (getattr(os.lstat(path), "st_reparse_tag", 0) & 0x20000000) != 0


def notes_files(root):
    """The paths of the files below the notes folder, as the disk spells them: docs/api-notes/UI/button.md is not
    ui/button.h's. A junction or a symbolic link there is refused, as docsite refuses it: docsite neither enters
    nor lists one, so the notes past it would reach docs/api and miss the site. So is the notes folder itself when it
    is one: both generators entered it, and with a junction to a folder outside the repository, that folder's g/h.md
    became docs/api/g/h.md and site/api/g/h.html."""
    found = set()

    def refused(name):
        return ValueError(f"{name}: a junction or a symbolic link, which docsite neither enters nor removes: remove it")

    # Depth first, as docsite lists the disk.
    def walk(folder):
        for path in sorted(folder.iterdir(), key=lambda path: path.name.upper()):
            name = path.relative_to(root).as_posix()
            if linked(path):
                raise refused(name)
            if path.is_dir():
                walk(path)
            elif path.is_file():
                found.add(name)

    notes = root / NOTES
    if os.path.lexists(notes) and linked(notes):
        raise refused(NOTES)
    if notes.is_dir():
        walk(notes)
    return found


def render(inventory):
    root = inventory.resolve().parent
    data = json.loads(inventory.read_text(encoding="utf-8"), object_pairs_hook=unique_fields)
    fields(data, "pages headers", "inventory")
    bundle = []
    seen = set()
    for item in array(data["pages"], "pages"):
        page = relative_name(item, "pages")
        if page.casefold() in seen:
            raise ValueError(f"{page}: repeated consumer page")
        seen.add(page.casefold())
        bundle.append(source(root, page))

    outputs = {}
    names = {}
    seen.clear()
    listed = notes_files(root)
    headers = []
    for header in array(data["headers"], "headers"):
        fields(header, "header symbols", "header entry")
        name = relative_name(header["header"], "header")
        if not name.endswith(".h") or name.casefold() in seen:
            raise ValueError(f"{name}: expected a unique .h header")
        seen.add(name.casefold())
        headers.append((name, header))
    # A notes file of no header fails before any notes are read, as docsite fails it: weed.md with no garden/weed.h
    # comes before a mistake in seed.md.
    orphans = listed - {f"{NOTES}/{name[:-2]}.md" for name, _ in headers}
    if orphans:
        raise ValueError(f"{min(orphans)}: no header of {inventory.name} has these notes: a header's notes are"
                         f" {NOTES}/<header without .h>.md")
    for name, header in headers:
        parts = [f"# `{name}`"]
        declarations = set()
        entries = []
        files = {}
        for symbol in array(header["symbols"], name):
            fields(symbol, "declaration example", name)
            declaration = symbol["declaration"]
            if isinstance(declaration, str):
                declaration = declaration.replace("\r\n", "\n").replace("\r", "\n").strip()
            if not isinstance(declaration, str) or not declaration.strip() or declaration in declarations:
                raise ValueError(f"{name}: expected a unique nonempty declaration")
            declarations.add(declaration)
            example = relative_name(symbol["example"], f"{name}: {declaration}")
            # The page names an example by its file name.
            label = example.rsplit("/", 1)[-1]
            if files.setdefault(label, example) != example:
                raise ValueError(f"{name}: two examples are named {label}: {files[label]} and {example}")
            entries.append((declaration, example, label))
        notes_path = f"{NOTES}/{name[:-2]}.md"
        notes = None
        if notes_path in listed:
            ids = symbol_ids(name, [declaration for declaration, _, _ in entries])
            notes = read_notes(root, notes_path, name, ids, files)

        def note(key):
            if notes is None:
                return
            if key not in notes:
                raise ValueError(f"{notes_path}: ## {key} is missing: once a header has notes, each symbol and example"
                                 " has one")
            parts.append(notes[key])

        note("")
        shown = set()
        for i, (declaration, example, label) in enumerate(entries):
            parts.append(cpp(declaration))
            if notes is not None:
                note(ids[i])
            # A run of declarations that share an example shows it after the last of them.
            if i + 1 < len(entries) and entries[i + 1][1] == example:
                continue
            if example in shown:
                parts.append(f"Example: `{label}`, above.")
            else:
                shown.add(example)
                parts.extend([f"Example (`{label}`):", cpp(source(root, example))])
                note(label)
        target = f"docs/api/{name[:-2]}.md"
        reserve_output(names, target)
        outputs[target] = "\n\n".join(parts)
    for target in sorted(outputs):
        bundle.append(outputs[target])
    outputs["llms-full.txt"] = "\n\n".join(bundle)
    return {path: (body + "\n").encode("utf-8") for path, body in outputs.items()}


def generate(inventory, output, check):
    outputs = render(inventory)
    output = output.resolve()
    reference = output / "docs/api"
    extra = sorted(path.relative_to(output).as_posix() for path in reference.rglob("*.md")
                   if path.relative_to(output).as_posix() not in outputs
                   and not (path.is_dir() and path.resolve() == path))
    if extra:
        raise ValueError("unexpected reference page (remove it or correct the inventory): " + extra[0])
    changed = []
    for name, content in outputs.items():
        path = output / name
        if path.resolve() != path:
            raise ValueError(f"{name}: refusing redirected output")
        if path.exists() and not path.is_file():
            raise ValueError(f"{name}: expected a regular output file")
        if not path.exists() or path.read_bytes() != content:
            changed.append(name)
    if check and changed:
        raise ValueError("missing or stale output: " + ", ".join(sorted(changed)))
    for name in changed:
        path = output / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(outputs[name])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("inventory", type=Path)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--check", action="store_true", help="compare without writing")
    args = parser.parse_args()
    try:
        generate(args.inventory, args.out, args.check)
    except (ValueError, OSError, RuntimeError) as error:
        sys.exit(f"reference: {error}")
