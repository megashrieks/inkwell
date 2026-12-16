# Site map

The documentation site (`build.bat docs`, made by `tools/docsite`) shows the pages below in this order. Each `##` heading with a word in backticks is a section of the page tree: the word is the section's folder in the site (letters, digits, `-`, `_` and `.`, not a device name such as `nul` and not the path of a file: see Files below), and the paragraph under the heading describes the section on the home page. Each list item is a page: the link text is its label in the tree, and its address is the folder plus the label in lowercase with dashes, so [Build and run](dev/building-apps.md) becomes `start/build-and-run.html`. Renaming a label or moving a page to another section changes its address.

- [Home](README.md)

## Getting started `start`

Build the library and run a C++20 app of your own. The glossary explains the words the other pages use.

- [Build and run](dev/building-apps.md)
- [Glossary](guide/glossary.md)

## Tutorials `tutorials`

Build a complete window, one step at a time.

- [Your first app: a keyed list](guide/keyed-list.md)

## Concepts `concepts`

How a UI is built, themed and turned into frames.

- [Build a UI with the gallery](guide/gallery.md)
- [Theme](theme.md)
- [From input to a frame](internals/frame.md)
- [From changed properties to pixels](internals/rendering.md)

## API reference `api`

Every consumer header, and a compiled example for each of its symbols.

- [Find an API by task](guide/reference.md)
- [The API pages](../consumer-api.json): one page per header, grouped by the sections of the page above.

## Recipes and troubleshooting `recipes`

Copy checked components into your app and avoid the common mistakes.

- [Recipes](guide/recipes.md)

## Contributing `contributing`

Set up, verify and review a change to inkwell itself.

- [Contributing](../CONTRIBUTING.md)
- [Reviewing a change](dev/reviewing.md)
- [Ownership and verification](internals/verification.md)
- [Generating the API reference](dev/api-reference.md)
- [Component inventory](design/component-inventory.md)
- [The gallery app](../apps/gallery/README.md)
- [The playground app](../apps/playground/README.md)
- [Decision 0001: Bulk append](decisions/0001-bulk-append.md)
- [Decision 0002: Release instruction baseline](decisions/0002-release-isa.md)
- [PGO experiment](dev/pgo-experiment.md)

## Files

Copied into the site unchanged; the link text is the file's path in the site: letters, digits, `-`, `_` and `.` between single slashes, with no part named `con`, `prn`, `aux`, `nul`, `com0` to `com9` or `lpt0` to `lpt9`, alone or before a dot (these name devices, so the site would get no file `nul.txt`). No two files share a path, in any case. A file and another file or a page cannot be a file and a folder of one name either, in any case: `a` next to `a/b.txt` fails the build, and so does `index.html/x.txt`, as Home's page is `index.html`. A file cannot take the path of a page or of the images' folder, `img/`, and neither a file nor its first folder can take the path of a file the site makes itself: `site.css`, `site.js`, `search-index.js` or `.docsite`. A section's folder, and each folder above it, cannot have the path of one of these files, of a page or of a file the site makes itself either, in any case: a section `guide` next to the file `guide` fails the build, while `guide/data.txt` goes into the section's folder. A folder is spelled one way in this whole file, in the section headings and in these paths, because the disk keeps one spelling of a folder: `Notes/a.txt` and `notes/b.txt` fail the build.

- [internals/llms.txt](internals/llms.txt)
- [llms.txt](../llms.txt)
- [llms-full.txt](../llms-full.txt)

## Not on the site

Markdown under `docs/` that the site leaves out on purpose. Any other markdown file under `docs/` must be listed above, or the build fails.

- [api/](api/): the site makes the API pages from `consumer-api.json` instead.
- [api-notes/](api-notes/): the prose of the API pages, which the site shows on those pages, under the declarations and examples it explains.
- [nav.md](nav.md): this file.
