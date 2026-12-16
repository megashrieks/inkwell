# From changed properties to pixels

[From input to a frame](frame.md) followed a click up to the moment the
frame resolves styles, lays out and paints. This page looks inside those
steps. It shows how the library turns the class names of an element into a
style, the style into a box with a size and a place, text into lines of
glyphs, and boxes into pixels. Read it when something draws in the wrong
place or the wrong color, when text wraps where you did not expect it to, or
before you change the cascade, layout, text or paint code.

## The example: a mail window with a sidebar

`Mailbox` draws the bare bones of a mail app: a sidebar on the left with
the word Inbox, and a pane on the right for the message you pick.
`div(classes, children...)` draws a box around its children, and
`txt(classes, text)` draws a piece of text. The
[class names](../guide/glossary.md#class-names) say how each one looks.

The outer box has `flex h-40 rounded-md border`. `flex` puts the sidebar and
the message pane side by side, `h-40` makes them 160 px high, `border` draws
a thin line around them, and `rounded-md` rounds the box's corners. The
sidebar has a line on its right (`border-r`), a shaded background
(`bg-muted`) and 16 px of space inside its edges (`p-4`). Its word Inbox is
in 14 px text (`text-sm`) and a little bold (`font-medium`). In the message
pane, `flex-1` takes the rest of the row, `p-4` leaves the same 16 px, and
`text-muted-foreground` draws the sentence in gray.

The sidebar's width comes from a custom property: a named value that every
box inside can read. `->var("--sidebar-width", "16rem")` sets it on the
outer box, and the class `w-(--sidebar-width)` reads it as a width.

```cpp preview=Mailbox width=640 alt="A box with a shaded sidebar that reads Inbox, and a message pane that reads Pick a message on the left to read it here"
Node* Mailbox() {
  return div("flex h-40 rounded-md border",
             div("w-(--sidebar-width) border-r bg-muted p-4",
                 txt("text-sm font-medium", "Inbox")),
             div("flex-1 p-4",
                 txt("text-sm text-muted-foreground",
                     "Pick a message on the left to read it here.")))
      ->var("--sidebar-width", "16rem");
}
```

The picture shows the box 640 px wide. The sidebar is 16rem wide, which is
256 px. An app that lets you drag the edge of the sidebar would change only
the custom property.

Each section below follows one stage of the work that put these pixels on
the screen: [styles](#styles-the-cascade),
[layout](#layout-sizes-and-places),
[text](#text-shape-once-break-for-each-width) and
[paint](#paint-and-damage). The last two sections follow the
[backend](#the-backend-cpu-first-then-the-gpu), which turns paint into
pixels, and the [render thread](#the-render-thread) it uses on Windows.

## Styles: the cascade

An element's style is everything that decides how it looks: colors, sizes,
spacing, font. The [cascade](../../src/ui/cascade.h) works it out from
these sources:

- the defaults of the element's tag, and the library's base styles;
- its class names, compiled once into rules;
- rules that an ancestor gives to the elements inside it, such as
  `space-x-2`, `[&_svg]:size-4` and `*:p-2`;
- what it inherits from its parent, such as the text color and the font;
- custom properties, such as `--sidebar-width`.

The cascade keeps one copy of each distinct style, shared by every element
that has it. Two styles are then the same exactly when they are the same
copy, which is quick to check. There is one exception. Numbers that an
element sets for itself with `->style_num`, such as the size of a resizable
panel while you drag its handle, stay with the element. A drag makes a new
number on every frame, and those numbers would fill the shared store.

When a custom property changes, the cascade resolves again only the
elements that read it, directly or through other custom properties. It does
not resolve everything inside the element that set it. In `Mailbox`,
setting `--sidebar-width` to 20rem restyles the outer box and the sidebar,
not the message pane or the two texts. Two more rules decide what resolves
again:

- A theme token, such as a color of the theme, set on an element below the
  root resolves that element's whole subtree again.
- Children resolve again when what they inherit changes. A parent that only
  changes how it looks, such as its background, leaves them alone.

The test
[`ui_style_variables_restyle_their_readers`](../../tests/test_ui_style.cpp)
builds a sidebar like this one, beside 300 other elements, and changes
`--sidebar-width` from 16rem to 20rem: from 256 to 320 px. Four elements
read it:

- one uses it as its width;
- one sets `--inner` from it, and its child uses `--inner` as its width;
- one uses `--outer`, the width plus 1rem, as its height, which goes from
  272 to 336 px.

The cascade resolves five styles: those four, and the box that set the
value. The 300 others keep theirs. So does an element with `p-1` beside
the readers: being inside the box that set a value is not reading it.
Setting the width back to 16rem computes no new style at all, because the
cascade still has the styles for 16rem in its store.

## Layout: sizes and places

[Layout](../../src/ui/layout.cpp) turns styles and the space available into
rectangles. It also finds baselines, the lines that letters sit on, so that
text in boxes side by side lines up. A parent offers its children some
space, and each child takes a width inside it. In `Mailbox`, the row offers
the sidebar its whole width, the sidebar takes 256 px, and `flex-1` gives
what is left to the message pane. Keep the two apart when you change how
text wraps or how boxes align: the space a parent offers is not the width
its child takes.

Text tells layout how wide it can be. It gives its width on one line, and
the width of its longest word, below which it cannot wrap. Given a width,
it tells layout how high it is.

The test
[`ui_layout_text_wrap_and_lines`](../../tests/test_ui_layout.cpp) lays out
the text `hello world foo` in a parent 100 px wide, with a test font in
which every character is 8 px wide. The text wraps into two lines,
`hello world` and `foo`, so its box is 88 by 40 px: 88 is the width of
`hello world`, 11 characters. The parent is 40 px high, and its first
baseline is 15 px from its top. At its narrowest, the text is as wide as
its longest words, `hello` and `world`: 40 px.

### The width a container query sees

[From input to a frame](frame.md#styles-that-depend-on-a-boxs-width) shows
how class names can depend on the width of a box marked `@container`. The
width they see is the box's final width without its borders, its padding,
and the room it keeps for a scrollbar. Layout checks that width again only
when one of those inputs changes. A padding given in percent counts too: it
depends on the width of the box around it.

The test
[`ui_layout_query_width_vertical_padding`](../../tests/test_ui_layout.cpp)
counts those checks. It changes only the top padding of 1,000 containers
of a fixed width. Layout runs, but it queues no width check, because a top
padding does not change a width.

## Text: shape once, break for each width

Drawing text takes three steps:

1. Shaping turns characters into glyphs, the pictures of a font, with their
   positions. The [shaper](../../src/text/shape.h) works with the faces of
   a font, such as its regular and bold faces.
2. Line breaking splits the shaped glyphs into lines that fit a width.
3. The [glyph atlas](../../src/text/glyph_atlas.h) keeps the image of each
   glyph, ready to draw.

Three things do not depend on the width: how white space folds, the shaped
glyphs, and the places where a line may break.
[Text layout](../../src/text/text_layout.h) keeps them apart from the
lines. A new width only breaks the lines again: wrapping a line does not
shape its glyphs again. A caret, the bar where you type, points at a byte
of the text at the edge of a cluster: a group of characters that draws as
one, such as a letter and its accent. It does not point into the glyphs.

The test
[`ui_runtime_list_text_reuses_shaping_not_lines`](../../tests/test_ui_runtime.cpp)
makes three labels that read `Edit this label`, as in a list where every
row has the same button. It measures one as wide as its text wants, and
another at 8 px. The library shapes the text once for both: a label copies
the shaped glyphs of a recent label with the same text and font. Then the
first label changes to `Changed`. The third label, measured after that, is
still as wide as `Edit this label`. Lines are not shared: the second and
third labels, laid out at 8 and 200 px, keep their own lines, more of them
at 8 px.

### Color glyphs

Some fonts draw their glyphs in color, such as the emoji in Segoe UI Emoji,
Apple Color Emoji and Noto Color Emoji. The library reads three formats of
them: COLR v0, which stacks layers of colored shapes, and sbix and CBDT,
which store a picture of each glyph at a few sizes.

- The glyph atlas puts color glyphs in a second atlas, which stores full
  color pixels (premultiplied RGBA). It creates that atlas for the first
  color glyph, so text without them allocates nothing for it.
- Color glyphs draw as images, in their own colors, at the text's opacity.
  Only the COLR layers that ask for the foreground color take the color of
  the text.
- A character that shows as an emoji by default looks for a color font
  before a plain outline font.

## Paint and damage

[Paint](../../src/ui/paint.cpp) turns the boxes and the parts that changed
into a [draw list](../../src/gpu/gpu.h): rectangles, glyphs and images, in
the order they cover each other. It also lists the damage: the parts of the
window whose pixels must change. The backend replaces only the damaged
pixels, and keeps the rest of the last frame. A rectangle that reaches
outside the damage does not allow the backend to overwrite the pixels
around it. When a part of the window shows old pixels, compare a pixel
inside the damage with one outside it.

The test [`cpu_raster_redraws_only_damage`](../../tests/test_gpu.cpp)
clears a canvas of 16 by 16 pixels to dark blue. The next frame clears it
to white and draws a red rectangle over all of it, but its damage is only
the square from (4,4) up to (8,8), not including (8,8). The pixel at (5,5)
turns red. The pixels at (3,5) and (8,8) lie outside the damage, and stay
dark blue: not even the white clear reaches them.

### Memory for paint data

Paint keeps a record, its paint data, for each element it paints, such as
the area its pixels cover. The records live in slots, which the document
of a window allocates in blocks, and keeps for reuse after elements go
away:

- Usually the pool of slots grows by 256 at a time.
- A menu, such as a menu bar, reserves 64 slots before paint when the pool
  has none yet. The pool is then compact. When it runs out, paint counts
  the new elements that this update still has to paint, up to 256, and
  allocates one block for them, rounded up to a multiple of 64. It follows
  only new subtrees and the branches that changed. So new children under
  several painted parents share one block, and paint scans no parent that
  did not change.
- With a menu bar, for example, 83 painted elements take 128 slots, and 257
  take 320. That holds whether they mount at once, or arrive in one update
  as 64, 64, 64 and 1 new children of four painted boxes. The elements
  inside a hidden element take no slots.
- If the menu's 64 slots come after an ordinary block of 256, the next
  block fills the pool up to a multiple of 256 again: 256 slots plus 64
  grow by 192, to 512, not to 576.
- A scroll record, the paint data of a scrolling box, lasts differently. The
  menus of a window keep at most one spare, for a menu that opens again,
  and the last menu to go frees it.

Three tests in [test_ui_menu.cpp](../../tests/test_ui_menu.cpp) check these
numbers: `ui_menubar_siblings_bound_paint_cache_growth`,
`ui_menubar_incremental_growth_across_parents` and
`ui_menu_late_reservation_counts_toward_ordinary_growth`.

## The backend: CPU first, then the GPU

A backend turns the draw list into pixels. A window's
[`Surface`](../../src/gpu/surface.h) starts with the CPU rasterizer, which
draws the first frame at once while the GPU device loads. Then a GPU
backend takes over: Direct3D 11 on Windows, OpenGL on Linux or Metal on
macOS. It draws the same pixels, so nothing visibly changes. When the
device is lost, for example by a driver update or a GPU reset, the surface
falls back to the CPU rasterizer until a new device is ready.

Textures, such as the glyph atlas and images, belong to the backend, and
do not survive a change of backend. The library creates them again on the
new one, and draws the whole window again from the paint data it kept. It
does not lay out or paint the element tree again.

Boxes and glyphs reach the GPU as quads: rectangles, with a few numbers
that describe their edges and corners. A change to how a quad covers its
pixels, such as the soft edge of a rounded corner, must match on every
backend. Compare the [CPU path](../../src/gpu/gpu_cpu.cpp) with the
[shaders](../../src/gpu/shaders): a fix in one shader does not fix the
others.

The test
[`ui_runtime_backend_handoff_reemits_without_rebuilding_geometry`](../../tests/test_ui_runtime.cpp)
replaces a CPU backend with a fresh one. The next frame paints the whole
window, recomputes the paint data of no element, and gives exactly the
same pixels, byte for byte. It checks the change of backend, not that the
GPU shaders match the CPU.

## The render thread

On Windows, the Direct3D 11 backend draws on a
[render thread](../../src/gpu/render_thread.cpp) of its own. The UI thread,
which runs your components and the frame, builds the draw list and hands
it over. Slow work then happens on the render thread, away from input:
compiling a shader the first time it is used, waiting for a busy GPU, and
waiting for the display's refresh (vsync). `SurfaceOptions::render_thread`
turns the render thread on, and it is on by default.

The device also runs without the driver's worker threads, because the
render thread already takes their work off the UI thread.
`SurfaceOptions::driver_threads` chooses. Its default, `DriverThreads::Auto`,
leaves them off while the render thread runs.

### How a frame is handed over

- The UI thread hands the draw list over without copying it: `submit`
  swaps its buffers with those of an older frame.
- At most one frame is on its way. While the last one has not reached the
  screen, `ready()` is false, and the app waits for the ready callback. It
  does not queue a frame behind the last one, which would show older input.
- Texture uploads, such as glyph atlas pages, color glyph pages and images,
  are copied when queued, and only the texels of the changed rectangle.
- `finish`, `read_pixels` and `memory` wait for everything queued. That
  way a screenshot, a run without a window, or an app that drives its own
  frames gets the same pixels, however fast the render thread is.

### After a resize

The first frame after a resize waits up to 2 ms for its present, the moment
the frame reaches the screen. So when the render thread is that fast, no
frame shows at the old size. A present that takes 0.5 ms is on screen
before `submit` returns. One that takes 5 ms shows when it is done.

The UI thread sleeps through that wait, until the render thread wakes it as
the frame is drawn. It does not spin, so the render thread keeps the
processor core and the power budget. A high-resolution timer ends the wait
at 2 ms, not the system scheduler's 15.6 ms tick.

### While the UI thread waits

- It answers the messages that Windows sends to its windows. A handler can
  close the window: the waiting call returns, and the frame goes on without
  a backend.
- Queries from such handlers do not wait. They return the last known
  answer, because the render thread may itself be waiting for that answer.
- Tasks posted meanwhile run after the frame (`platform::PostedHold`).

A texture the render thread could not create comes back from
`texture_failed`. The glyph atlas tries again at once, then after a
growing wait (`text::AtlasRecovery`). Frames call `texture_failed` only
while `texture_failures_pending()` is set, or while such a wait runs.
Other frames read two flags: 10 idle hover frames, for example, make no
call.

### Turning it off

`AppWindow` is the window of an app, and
[Build and run your app](../dev/building-apps.md) shows a whole one.
`app.open` creates the window. Its first argument describes the window, by
its title and size. Its second argument, a `gpu::SurfaceOptions`, chooses
how the window draws. These options draw each frame on the UI thread,
without the driver's worker threads:

```cpp
bool open_lean(AppWindow& app) {
  return app.open({.title = "Notes", .width = 800, .height = 600},
                  {.render_thread = false, .driver_threads = gpu::DriverThreads::Off});
}
```

With `.render_thread = false`, the UI thread renders and presents each
frame itself, as it did before the render thread existed. Then
`DriverThreads::Auto` keeps the driver's worker threads, since no render
thread takes their work. `DriverThreads::On` and `DriverThreads::Off`
choose either way, whatever the render thread does. The pair in the
example uses the least memory, and renders each frame more slowly, on the
UI thread.

The trade: without the driver's threads, the
[gallery app](../../apps/gallery/README.md) keeps about 10 MB less memory
of its own in use (its private working set), and reserves about 19 MB less
(its commit). But each frame takes longer to render on the thread that
renders: the render thread, by default. To try each setup, the gallery and
the spike take `--no-render-thread`, `--driver-threads` and
`--no-driver-threads`. The spike is a test app in
[apps/spike](../../apps/spike/spike.cpp) that draws 100,000 rounded
rectangles.

The test
[`render_thread_resize_waits_for_its_frame`](../../tests/test_gpu.cpp)
resizes three times. Each frame after a resize is drawn at the new size
before `submit` returns. For each frame, the UI thread blocks at most once
and checks its messages at most twice, where a spin would check about 1,000
times during a 20 ms frame. The very first frame does not wait, and a frame
the render thread still holds after the 2 ms wait follows on its own. The
test
[`ui_runtime_posted_tasks_wait_for_the_frame`](../../tests/test_ui_runtime.cpp)
posts a change of backend from inside a frame, and checks that it runs
after the frame ends.
