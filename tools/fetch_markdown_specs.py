"""Downloads the markdown conformance fixtures into build/ (not part of the repo).

Dev-time tool only. Usage:
  python tools/fetch_markdown_specs.py
Writes build/commonmark_spec.json (the CommonMark 0.31.2 examples, read by md_conformance) and
build/gfm_spec.txt (the GFM spec, pinned to a commit, read by md_gfm_conformance), and checks each
download against its SHA-256 so a changed upstream file is noticed rather than silently tested.
"""
import hashlib
import os
import sys
import urllib.request

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
SPECS = [
    (
        "commonmark_spec.json",
        "https://spec.commonmark.org/0.31.2/spec.json",
        "d431b29d97b6f73e69d547109cf5081578fac931e72afe95639ebe766c1b2a20",
    ),
    (
        "gfm_spec.txt",
        "https://raw.githubusercontent.com/github/cmark-gfm/828322d1ee4facdab56f0d3edccb13e9af90dcd2/test/spec.txt",
        "7d8e5814befec287ac116786d81ff14e0adc9b13295b4494649e995408fd871c",
    ),
]


def main():
    out_dir = os.path.join(ROOT, "build")
    os.makedirs(out_dir, exist_ok=True)
    for name, url, sha in SPECS:
        data = urllib.request.urlopen(url, timeout=60).read()
        got = hashlib.sha256(data).hexdigest()
        if got != sha:
            sys.exit(f"{url}: sha256 {got}, expected {sha}")
        with open(os.path.join(out_dir, name), "wb") as f:
            f.write(data)
        print(f"build/{name}: {len(data)} bytes")


if __name__ == "__main__":
    main()
