# Gallery

All components links to each demo. Use `example(title, content)` for a titled example and
`div(kExampleList, ...)` for a column of examples. The content starts at the heading's left
edge. Give a demo a width or a surface only where the component itself needs it.

On `/charts`, the Wetland survey compares nest counts and habitat visits with a stepped line,
signed horizontal bars, a two-series radar and radial bars. Hover the Pond bar to inspect its
change of -2. Capture all four with `gallery.exe --screenshot charts survey.png --element wetland-survey`.

On the Typography page (`/typography`), the Recipes section lets you copy the C++ that renders
the field notes and measurement table. Both use ordinary semantic elements, not component wrappers.

On the Drawer page (`/drawer`), open the panel and pull its grip down. Release at or beyond
half the panel height to dismiss and return focus to the trigger. Escape during a drag cancels
the movement; Escape without a drag closes the dialog. Drags on the content do not dismiss it.

The [Combobox example](combobox_page.h) at `/combobox` composes a controlled Popover with Command.
Enter or Space opens the workspace picker. Type `team`, then use Down and Enter to choose Team
research; Team archive is disabled. Escape closes without changing the choice. Reopening starts a
new search. The example uses Command's source-index callback; it does not define a new public API.

Call `gallery_picture()` for Coast or `gallery_portrait()` for Headland. At native gallery startup,
one idle-priority thread draws and encodes the two original progressive JPEGs in memory, Coast first.
The overview never waits. An early image route shows a placeholder until its stream is published,
then requests a frame through the UI task queue. Only mounted consumers are notified. Overlapping
mounts share a registration; the last unmount releases it. If the OS refuses the thread, the
overview still does no encoding: the first route requesting each stream generates it on the caller.
On exit the gallery cancels unfinished drawing or encoding before joining the worker.
Headless artwork captures wait for both streams before rendering. The playground starts its worker
when a demo first asks for artwork. There are no artwork files to build or deploy.

After a benchmark build, run
`build\release\bench\bench_images.exe --filter images_gallery_generate_pair --repeat 15`
to time uncached generation of both landscapes, excluding registration, decoding and painting.

The gallery's Scroll Area page (`/scroll-area`) shows a list of releases that scrolls up
and down and a strip of milestones that scrolls from side to side. Both are made with
`ScrollArea({.classes = ...}, children...)`. It draws a box with your classes and puts the
children in a second box inside it, the viewport. The viewport fills the box and
scrolls when the children do not fit in it. So give the box a fixed size, and put the
content that is too big for it inside.

`Releases` below draws a smaller, simpler copy of the two. `repeat(20, ...)` calls
the function you give it, `[](u32 i) { ... }`, once for each number `i` from 0 to 19,
and returns the 20 rows it makes together. `fmt` writes a number into a row's text
the way `printf` does, so the rows read v1.20.0, v1.19.0 and so on down to v1.1.0. A
row is 28 pixels tall: a 20-pixel line of `text-sm` with 4 pixels above and below it
(`py-1`). The list's box is 288 pixels tall and 192 wide (`h-72 w-48`), with a border
and rounded corners (`rounded-md border`), so the 20 rows, 560 pixels in all, need
about twice its height.

The strip's box is 96 pixels tall and 288 wide (`h-24 w-72`). `repeat(8, ...)`
makes its eight cards, each 112 pixels wide (`w-28`) on a gray background
(`bg-muted`). `flex` puts them side by side, 12 pixels apart (`gap-3`), and `w-max`
makes their row as wide as all eight together, about 1,000 pixels. `grid gap-6` puts
the strip 24 pixels below the list.

```cpp shots="Pointer over the list=Releases hover=text=v1.20.0, Pointer over the strip=Releases hover=text=Milestone 1" size=480x480 alt="A list of versions, v1.20.0 to v1.11.0 and cut off partway through v1.11.0, above a strip with the cards Milestone 1 and Milestone 2 and the start of a third. With the pointer over the list, a thin scroll bar shows at the list's right edge; with the pointer over the strip, one shows along the strip's bottom"
Node* Releases() {
  Node* rows = div("p-2", repeat(20, [](u32 i) {
    return div("px-2 py-1 text-sm", fmt("v1.%u.0", 20 - i));
  }));
  Node* cards = div("flex w-max gap-3 p-3", repeat(8, [](u32 i) {
    return div("w-28 rounded-md bg-muted p-3 text-sm", fmt("Milestone %u", i + 1));
  }));
  return div("grid gap-6",
             ScrollArea({.classes = "h-72 w-48 rounded-md border"}, rows),
             ScrollArea({.classes = "h-24 w-72 rounded-md border"}, cards));
}
```

In both pictures the list stops partway through v1.11.0 and the strip partway through
its third card: the rest is out of view until you scroll. A scroll bar shows only while
the pointer is over its box, as a thin rounded bar at the right edge of the list in the
first picture and along the bottom of the strip in the second. The bar is drawn over
the content, so it takes no room from it. The viewport has the same rounded corners as
its box. To scroll, drag the bar, or press Tab until the viewport has the keyboard focus
and use the arrow keys.

## Screenshots

From a debug build, capture a route without opening a window or creating a GPU device:

```powershell
$g = '.\build\debug\gallery.exe'
& $g --screenshot code-block light.png --mode light
& $g --screenshot /code-block dark.png --mode dark --size 1280x820 --scale 1.5
& $g --screenshot button blue-dark.png --theme blue --mode dark
& $g --screenshot accordion open.png --state 'open=role=button:Shipping Details' --at 100
& $g --screenshot context-menu menu.png --state 'right-click=context-demo'
& $g --screenshot date-picker presets.png --state 'open=role=button:Choose a due date' --at 200
& $g --screenshot menubar file.png --state 'open=role=menuitem:File'
& $g --screenshot code-block lines.png --state 'select=5-36:role=tabpanel' --element 'role=tabpanel'
& $g --screenshot code-block drag.png --state 'drag=text=def schedule(tasks, limit):' --element code-scrolling --frames '0,32,64,128'
& $g --screenshot spinner strip.png --element spinners --frames '0,100,200,300'
& $g --screenshot sidebar icons.png --element sidebar-icons --mode dark
& $g --screenshot all build\artifacts\routes
.\tools\shots.ps1 -Before HEAD~1 -After HEAD -Route code-block --mode dark
```

`--screenshot` must be the first argument. Use `/` (saved as `overview.png` in a batch) for the overview.
An unknown route lists valid routes.
Size is the logical viewport (default 1280x820); scale is device pixels per logical pixel (default 1).
The default is Inkwell, the library's theme, in light mode. `--theme ID` picks one of the 205 themes
of src/ui/themes_data.inc by id, for example `blue` or `graphite-lime`, and `--mode light|dark` its
mode. A theme with one mode keeps it: `--theme graphite-lime` is dark under `--mode light` too, and
`--theme dark` fails with a pointer to `--mode dark`. There is no stats panel. Given the same commit,
arguments and installed fonts, PNG bytes are deterministic on the same machine; font discovery and
metrics differ between OSes.
The Calendar capture and the Date Picker examples use June 12, 2025 as today's date regardless of the current day or time zone.

Selectors must match exactly one element: bare test id, `#id`, `[data-slot=value]`, `text=Exact label`,
or `role=button:Accessible name`. Use `--state hover=...`, `focus=...` (keyboard-visible focus)
or `open=...` (an enabled trigger with `aria-expanded`). Use `right-click=...` for a secondary
press and release at the selected element. `select=...` selects all text of a `select-text` element;
`select=FROM-TO:...` selects bytes FROM to TO of its text leaves in document order (a Code Block
counts its line numbers too). `drag=...` presses at the start of the element's text and holds the
primary button 24 px below its vertical scroller, which auto-scrolls the selection: use `--frames`.
Quote arguments containing spaces.
`--element` reveals the target before advancing time and crops its visible border box with a
four-logical-pixel margin, clipped to the viewport and ancestor scrollports. Hidden targets are errors.

Time starts at mount and state is applied at 0 ms. Without timestamps, finite animations finish,
images load and timers settle; perpetual keyframes alone do not keep the command running.
`--at` and `--frames` instead use the screen's fake clock, including timer firings between samples.
Give ascending integer milliseconds from 0 to 60000. Frame strips use equal-width cells
(transparent padding for differently sized crops). On Windows, pipe to `Out-Host` when a shell
would otherwise launch the GUI executable without waiting.

`shots.ps1` (Windows PowerShell) accepts two screenshot-capable commits or executable paths.
It builds commits in debug mode in detached worktrees under `build\`, removes those worktrees and writes
`before.png`, `after.png`, `side-by-side.png` and `diff.png` in a fresh
`build\artifacts\<route>\<run-id>\` directory printed at completion. Strips too wide to
place side by side are stacked with the before image on top.
Pink marks pixels changed or present on just one side. Review the images before attaching them
to the related issue.

### Files fixtures

From a debug build, `files --screenshot ROUTE OUT.png` accepts the same size, scale, theme, mode, state,
element and time options. Use `list`, `grid`, `empty`, `palette` or `theme` (an initial slash is
optional); `palette` is the list with the command palette open on the query "dow", and `theme` the
list with the theme dialog open on "lime", which previews Graphite Lime. The theme is Files' own,
Blue, in light mode unless `--theme` or `--mode` picks another, for example
`--theme graphite-lime`. These show
a synthetic folder, never a path from disk; the sibling folder popup offers Archive, Fixtures and
Shared without listing. Capture skips normal Files startup, saved settings,
folder listings and watchers. It uses a private CPU screen and clipboard, not a desktop window.
Repeatability is for the same build and fonts. On Linux the fixture uses the system
`/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf` rather than discovering per-user fonts.

```powershell
& .\build\debug\files.exe --screenshot list list.png --size 900x600 --scale 1.25 | Out-Host
& .\build\debug\files.exe --screenshot grid grid.png --mode dark | Out-Host
& .\build\debug\files.exe --screenshot empty empty.png --element empty-state --at 0 | Out-Host
& .\build\debug\files.exe --screenshot palette palette.png --mode dark | Out-Host
```

### Editor fixtures

From a debug build, `editor --screenshot ROUTE OUT.png` accepts the same options. The routes are
`/` (the sample document), `/dirty`, `/mention`, `/slash`, `/link`, `/find`, `/close`, `/changed`,
`/readonly`, `/wrap`, `/outline`, `/popover`, `/palette` and `/theme`; apps/editor/screenshot.h
says what each shows (an initial slash is optional except for `/`). Each route has its own default
size: 1366x768, except `/wrap` (420x360) and `/popover` (800x600). `--size` overrides it, but
`/outline` needs at least 900 px and `/popover` less, since the outline is a column from 900 px and
a button below. The document is installed in memory as `/Fixtures/Notes.md`: capture reads no file,
starts no watch and opens no dialog.

```powershell
& .\build\debug\editor.exe --screenshot / sample.png | Out-Host
& .\build\debug\editor.exe --screenshot /mention mention.png --mode dark | Out-Host
& .\build\debug\editor.exe --screenshot /popover popover.png --scale 1.25 | Out-Host
```

The Windows executable tests (`tests\test_gallery_cli.ps1`, `tests\test_files_cli.ps1`,
`tests\test_editor_cli.ps1`, `tests\test_playground_cli.ps1`) run only the images that `build.bat`
just linked. After the link jobs, `build.bat` passes their SHA-256 digests in its environment and
runs every test even when an earlier one fails. Each test checks the bytes and the app's versioned
guard before starting the process and keeps the image read-locked while it runs. Do not supply
hashes computed from unknown executables. With the child-only guard set, a missed screenshot
dispatch exits 3 before interactive startup. An invalid route still exits 2 and a failed PNG write
exits 1. `--screenshot` anywhere but first exits 2, including after an option that takes a value
(`--scale --screenshot ...`). Output paths may be longer than MAX_PATH.

## Scripted interaction benchmark

Run `build\release\gallery.exe --bench build\gallery.json | Out-Host` (add `--cpu` for software
rasterization). Check the exit code before recording the timings. Every interaction reports
`frames` and `empty_frames` (no elements restyled, laid out or repainted). Any empty frame fails
the run by default. A case that deliberately mixes work and idle frames must declare
`BenchWork::AllowSomeEmpty`; it still fails if no frame did work. Failing to reach idle also
fails the run. Native caption buttons that the gallery does not draw are explicitly skipped.
Only retry exit 1 with fresh JSON reporting `retry_quiet_only: true` (work and idle checks passed,
but frames ran in the quiet interval). Exit 2 is not retryable, even with quiet frames. Inspect
`first_error` for the first failed work check. A backend replacement invalidates the run.
Resize time belongs to that frame's sample: a rejected resize adds no sample and does not
change the preceding frame's total.
Nonempty frames alone are not sufficient. Each case checks its named effect after the timed frame:
for example, Tab must paint a ring at the expected link, navigation must replace the outlet content,
and the open popover must preserve its offset from its moving anchor. List hover uses the centers
of visible release rows and checks which row actually received the pointer.
The benchmark requests normal motion; each accordion toggle must show the opening content
at an intermediate height and then at its natural height, not just animate its chevron.
