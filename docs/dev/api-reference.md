# Generating a consumer reference

The generator takes a supplied UTF-8 JSON inventory. It does not discover
public API or decide which declarations belong in the reference. For example,
this **synthetic** input describes one declaration:

```json
{
  "pages": ["intro.md"],
  "headers": [
    {"header": "garden/seed.h", "symbols": [
      {"declaration": "struct Seed", "example": "examples/seed.cpp"}
    ]}
  ]
}
```

Each JSON object key must be unique; a repeated key is an error, not an override.
Paths use forward slashes. Consumer pages and example files are relative to the
inventory directory. Supply the complete declaration spelling (distinct signatures
for overloads) and one example source per entry. Examples may be shared. The
generator reads example text, not the implementation. Compiling examples and
verifying that the inventory matches the public headers are separate controls.

Run with Python 3.9 or later:

```sh
python tools/gen_api_reference.py path/to/inventory.json --out build/reference
python tools/gen_api_reference.py path/to/inventory.json --out build/reference --check
```

The first command writes UTF-8 with LF endings. The example produces
`docs/api/garden/seed.md` beneath the output root. The bundle (`llms-full.txt`)
contains the supplied consumer pages in input order, then the exact rendered API
pages sorted by output path. Each header retains its supplied symbol order.
Use a dedicated output directory. The generator does not delete obsolete pages:
remove them explicitly after checking the inventory. Check mode reports missing,
stale or unexpected pages and never writes. Run the independent synthetic
control with `powershell -File tests/test_api_reference.ps1`; pass
`-Compiler <path-to-clang-cl>` to type-check its examples as well.

## Notes for a header

A header can have notes: a markdown file that explains its symbols and
examples in prose. Both generators place each note on the header's page, under
the declaration or the example it explains. The file is
`docs/api-notes/<header without .h>.md` next to the inventory, so the notes of
`garden/seed.h` above are `docs/api-notes/garden/seed.md`:

```markdown
A seed is what a garden grows from: `Seed{7}` has the value 7.

## Seed

`Seed` holds the number a plant grows from.

## seed.cpp

The example plants `Seed{7}` and checks its value.
```

The file starts with an intro, one paragraph or more. The site shows it above
the list of symbols, and `docs/api/garden/seed.md`, which has no such list,
under the title. Each `##` heading names a symbol by the id of its heading on
the page, or an example by its file name, and the text under it, up to the next
`##`, is that symbol's or example's note. Two overloads of one name, such as
`hash_of`, have the ids `hash_of` and `hash_of-1`. The notes may come in any
order, but once a header has notes, each of its symbols and examples needs one.
A missing note fails both generators:
`## Seed is missing: once a header has notes, each symbol and example has one`.
The notes have no other headings and no code blocks: code belongs in the
example files, which a test compiles. A link in the notes reads as from the
page's markdown file, `docs/api/garden/seed.md`, so
`[the catalog](../../guide/reference.md)` leads to the header catalog. A link to
a heading of the same page, such as `[Seed](#Seed)`, works on the site only:
`docs/api/garden/seed.md` shows the declarations without headings, so it has no
`#Seed` to go to.

On the site, an example of a header with notes shows a picture above its code
when its function `example` takes no parameters (`example()` or `example(void)`)
and either:

- returns `Node*` or `const Node*`, as
  `const Node* example() { return Badge({}, "New"); }` does; or
- returns `auto` or `decltype(auto)`, draws UI and returns a value, as
  `auto example() { return Button({}, "Save"); }` does.

Drawing UI means calling a free node builder such as `div(...)` or `txt(...)`,
or calling a function whose name starts with a capital letter (other than value
types such as `Str` or `String`), such as `Button(...)`. Other lowercase
functions do not count, because many of them return no node: `href(r)` returns
a `Str`. An example that draws with another lowercase function names its return
type instead: `Node* example() { return img("gap-2", "Notes"); }` has a
picture, and the same function with `auto` in place of `Node*` has none. The
rule reads the code as text, so the C++ file that `build.bat docs` compiles for
the page's pictures also checks the type that each pictured `example` returns.
One that returns no node, such as
`auto example() { txt("", "x"); return 3; }`, stops the build with
`<example file>: example() is pictured, so it must return Node* or const Node*`.

The example's heading describes its picture with `alt=`, the text that a screen
reader says in its place: `## Button.inc alt="An outline button labeled Notes"`.
The heading may also take the words that set a fence's images, described below:
`size=`, `width=`, `screen` and one state, such as `hover=save`. The heading of
an example that draws nothing takes no words. A header without notes shows no
pictures, so each picture on the site is one that a person has looked at and
described.

Both generators refuse a notes file that breaks these rules, and they give the
same first message for it, such as the `## Seed is missing` message above. They
refuse three more things with the same message: a notes file of no header in
`consumer-api.json`, such as `docs/api-notes/garden/weed.md`, which both look
for before they read any notes; a line that is not valid UTF-8; and a junction
or a symbolic link, either `docs/api-notes` itself or one below it, such as
`docs/api-notes/garden`.

The first message is the same for each notes file, but with two broken files
the generators may name different ones first. `tools/gen_api_reference.py`
reads the headers in the order of `consumer-api.json`, and `tools/docsite` in
the order of the header catalog, `docs/guide/reference.md`. So when the first
lists `g/a.h` before `g/b.h` and the second lists them the other way, the
Python generator names `docs/api-notes/g/a.md` and `tools/docsite` names
`docs/api-notes/g/b.md`.

`tools/docsite` refuses every notes file that `tools/gen_api_reference.py`
refuses, and some more, because it also reads the notes as markdown and draws
their pictures. These rules are its own:

- No `##` inside an HTML comment or block. A `## Seed` line between `<!--` and
  `-->` gives
  `## Seed is not a top-level heading: put it outside lists and HTML blocks`.
- No heading inside a list or a quote, such as `- ## Seed`, and no underlined
  heading, such as `Seed` on the line above `----`.
- No code block that is indented, such as a line of 4 spaces and `int x;`
  after a blank line, or inside a quote, such as `> ~~~`:
  `notes hold no code blocks: put the code in an example file`.
- No raw HTML, such as `<b>Seed</b>`: `raw HTML (<b>): write it in markdown`.
- No directive of the pages, such as `<!-- docsite: cards -->`:
  `the docsite: cards directive is for pages, not notes`.
- No link that leads nowhere, such as `[Seed](#Sed)`:
  `#Sed: no heading on this page has that id`.
- No intro and no note that shows nothing on the page. An intro of only
  `<!-- todo -->` gives
  `the notes start with an intro, a paragraph or more before the first ##`,
  and a `## Seed` over only a link's definition, such as
  `[ref]: https://example.com`, gives `## Seed has no note under it`.
- No words after the name of an example without a picture, such as
  `## seed.cpp alt="A seed"`, and no picture without `alt=`.
- No example named as an id that every page has, such as `top`: a link to
  `#top` would go to the top of the page, not to the example.
- No two examples of one header that draw into one image, such as
  `type_Seed.inc` and `type-seed.inc`.
- No value of only spaces, such as `alt="   "`, and no quote inside a value
  without quotes around it, such as `alt=A"B`. A value in quotes cannot hold a
  quote, so alt text has no double quote: `alt="The "Save" button"` fails, and
  `alt="The Save button"` works.

`tools/docsite` also names the symbols of every header, and the Python
generator only those of a header with notes. So a declaration that neither can
name, such as `;;;` in `consumer-api.json`, stops `tools/docsite` on any header,
with `consumer-api.json: garden/seed.h: cannot name the symbol declared as: ;;;`.

`tests/test_api_reference.ps1 -Docsite build\docs\docsite.exe` runs both
generators on the notes of one synthetic header, and checks that both put each
note in the same place, which `tests/data/api-notes-outline.txt` lists. It then
runs `docsite check --noimages` on the synthetic site, which checks that each
link and search entry of its pages leads to an id. `build.bat docs` runs that
test as its `api_reference` job. A plain `build.bat` runs only the Python
generator, so a notes file that breaks only a rule of `tools/docsite` passes
it. CI runs `build.bat docs noimages` on every push and stops on that file.

## Updating the production reference

Edit `consumer-api.json`, the referenced snippets under
`docs/examples/reference/`, the header catalog in `docs/guide/reference.md` and,
when the header has notes, its notes file under `docs/api-notes/`.
After reviewing the declarations against the changed headers, run:

```sh
python tests/test_consumer_reference.py --update-reviewed
python tests/test_consumer_reference.py
```

The first command records reviewed surface hashes, updates the short catalog in
`llms.txt`, and renders the pages and bundle. Inspect the diff before committing.
The second command checks the rendered bytes, the reviewed inventory, and each
example in a translation unit for its header, in debug and release syntax
configurations. On Windows run it in an x64 developer prompt with clang-cl on
PATH (or pass `--compiler` and its full path). Elsewhere it defaults to clang++.
Normal local debug and release builds run this check with the build's compiler
and Python 3 (`python` on Windows, `python3` elsewhere). Tests-only builds
skip it. The check does not launch an application.

On Windows, `build.bat docs` compiles the C++ fences of every page on the site,
among them the [standalone app](../guide/keyed-list.md) and the
[recipes](../guide/recipes.md), with the `/W4 /WX` flags of both `build.bat debug`
and `build.bat release`. The fences of a page form one translation unit after
the public headers, and errors name the page and its line. Words after `cpp` in
a fence's info string change what compiles: `body` wraps statements in
`Node* Example()`, `continues` joins the fence above, `file=main.cpp` also
builds the fence alone as a linked program, `mark=1,3-5` highlights lines, and
`mistake="text"` must fail with an error containing the text, which the page
then shows. `preview=Variants` shows the function `Node* Variants()`
rendered above the code, and `shots="Rest=SaveDraft, Hover=SaveDraft hover=save"`
shows a row of renders, each with its label and, if any, a state as the
screenshot option `--state` takes it. Both need `alt="text"`, which describes
the images, and render on a 960 x 320 screen unless `size=1200x800` asks for
another. An image is as wide as what the function draws. A function that fills
its parent, like a progress bar of `w-[60%]`, needs `width=480`: a box 480
pixels wide for it to fill. A dialog opens over the page, outside what the
function draws, so its fence needs `screen`, which keeps the whole screen in
the images: `shots="Open=Delete open=role=button:Delete" screen`. Each image
renders in light and dark into
`build/site/img`, and again only when its fence or the files it compiles from
change. The build then reads the site back: every link, anchor and search
entry must resolve, and each image must have been rendered from the current
files. `build.bat docs noimages` skips
the images. The Windows job of `.github/workflows/ci.yml` runs
`build.bat docs noimages`. After a build,
`build\docs\docsite.exe check build\site --inventory` prints what a reader
meets on each page: its code blocks, how many of them have fewer than 25
words after them before the next block or heading, the blocks that draw UI
with no image, its words, and the names its code uses that its prose never
has, such as `unexplained=Switch div`.

The [consumer index](../guide/reference.md) describes the scope agreed in
[#264](https://github.com/megashrieks/inkwell/issues/264#issuecomment-7507933956).
Selection is by consumer use, not C++ linkage. For example, include
`button_classes`, not its precomputed lookup table. Include `AppWindow::open`
and its window descriptor, not native handles or backend loading. Plain
functions used only to implement a subsystem are not exported by this index.
One declaration may list the members of a record or the values of an enum;
examples can be shared by the types and calls that participate in a composition.

Review additions, removals, overloads, options and examples together. The
surface record in `tests/data/consumer-reference-surface.txt` stores a
SHA-256 of each reviewed header (CRLF normalized to LF), the number of entries
and a SHA-256 of their UTF-8 declaration strings joined by a single NUL.
Update a record only after checking the header against the inventory, including
if a source-only edit leaves the public surface unchanged. This gate flags
changes for human review; it does not infer a new public contract.
