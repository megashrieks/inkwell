Multi-paragraph incremental text layout engine pairing one `TextLayout` per newline-delimited paragraph with O(log N) paragraph lookup, viewport-bounded line building, and edit-local re-shaping.

`text/text_block.h` manages multi-paragraph text for text inputs, text areas, and document editors in logical pixels relative to the block's top-left corner. Byte offsets span the full source string including line feeds (`\n` separates paragraphs; paired `\r\n` strips `\r` from `BlockPara::len` while keeping both bytes in block offsets). Every paragraph tracks its height via `text_height` without building lines until drawn or hit-tested, so large documents build lines only for the visible viewport.

Public signatures share `u32`, `f32`, and `usize` (`base/core.h`), `V2` and `Rect` (`base/math.h`), `Array` and `Slice` (`base/array.h`), `Str` (`base/str.h`), `FontCollection` (`text/fonts.h`), `ColorRun` (with `RunFamily` in `text_block_set.inc`, `text/color_run.h`), `TextLayout`, `TextParams`, `Caret`, and `TextDraw` (`text/text_layout.h`), `GlyphAtlas` (`text/glyph_atlas.h`), and `gpu::DrawList` and `gpu::Texture` (`gpu/gpu.h`).

## BlockPara

Per-paragraph entry inside `TextBlock::paras`: `TextLayout* layout = nullptr` (owned layout for this paragraph), `u32 start = 0` (byte offset of its first byte in the full block text), `u32 len = 0` (content byte length excluding the terminating `\n` or `\r\n`), `f32 top = 0` (vertical offset of its first line box from the block top), and `f32 height = 0` (paragraph height at `TextBlock::width`, at least one `line_height` for empty paragraphs).

## type_BlockPara.inc

Reads `value.layout` from a `BlockPara` entry to obtain the paragraph's underlying `TextLayout*` handle. Call `text_block_lines` first whenever you need that layout's `lines`, baselines, or visual runs populated at `b->width`.

## BlockChange

Damage and structural delta returned by `text_block_replace`: paragraphs `[first, first + count)` replaced `old_count` paragraphs; vertical band `[top, old_bottom)` became `[top, new_bottom)` (shifting everything below by `new_bottom - old_bottom`); and `[y0, y1)` marks the visual repaint band in logical pixels (narrowed to changed lines inside an in-place same-height edit, or extending to `1e30f` when paragraphs below shifted).

## type_BlockChange.inc

Reads `value.old_count` from a `BlockChange` returned by `text_block_replace`, telling callers how many prior paragraphs starting at `value.first` were replaced by `value.count` new paragraphs so parallel per-paragraph state can stay synchronized.

## TextBlock

Multi-paragraph container holding `FontCollection*`, `TextParams`, `Array<BlockPara>` (always at least one paragraph after `text_block_set`), total byte `size`, wrap `width` (negative for unwrapped), total `height`, single-line `line_height`, lazily cached `max_content`/`min_content`, up to `16` pooled spare `TextLayout*` instances, moving-window positioned-glyph tracking, and `shapes`/`splices` counters. Initialize with `text_block_init` and release with `text_block_free`.

## text_block_init

Initializes `b->fonts` to `fonts`, or to `fonts_system()` when `fonts` is null. Calling `text_block_set` on a zero-initialized `TextBlock` with null `fonts` invokes `text_block_init` automatically; pair every populated block with `text_block_free`.

## type_TextBlock.inc

Initializes a `TextBlock* b` via `text_block_init(b)` with the default `fonts = nullptr` argument, binding the block to the process-wide `fonts_system()` collection before populating paragraphs with `text_block_set` or setting wrap width.

## text_block_free

Frees every `TextLayout*` in `b->paras` and the `b->spare` reuse pool, releases both arrays, and resets `size`, `height`, and painted-window tracking fields to zero. Safe to call on an empty or already-freed `TextBlock`.

## text_block_free.inc

Releases all paragraph `TextLayout` instances, pooled spare layouts, and backing arrays owned by `b` via `text_block_free(b)`, resetting its byte size, vertical height, and painted-window indices to zero.

## text_block_set

Replaces the block's full `text` (copied per paragraph) and `TextParams p`, optionally shaping per-paragraph font spans from sorted non-overlapping `ColorRun` slice `runs` (block byte offsets). Paragraphs whose content, parameters, and font-field runs stay identical keep their existing shaping; color-only runs are ignored here and supplied to `TextDraw::color_runs` at draw time. Recomputes paragraph heights and restacks `top` and `b->height`, invalidating `max_content`/`min_content` and returning `true` when anything changed.

## text_block_set.inc

Sets `"Call\nprintf twice"` on `b` with `TextParams p` and a single `ColorRun` covering bytes `[5, 11)` (`"printf"`) with `RunFamily::Mono`, shaping `"printf"` in the monospace face while preserving unchanged paragraphs across updates.

## text_block_replace

Applies an incremental edit where bytes `[from, to)` of the prior text were replaced by `inserted` bytes to produce full new `text` (`from <= to <= b->size`, `text.len() == b->size - (to - from) + inserted`, asserted in debug builds). Splits or joins paragraphs when `\n` is inserted or removed; for a single-paragraph edit with no font-field runs before or after, calls `text_layout_splice` instead of a full reshape. Shifts downstream paragraph `start` offsets and `top` coordinates, preserves cached intrinsic widths when replaced paragraphs did not hold the extremes, and returns a `BlockChange` describing the structural and visual repaint band `[y0, y1)`.

## text_block_replace.inc

Applies an edit via `text_block_replace(b, 1, 1, "Notes", 1, {bold, 1})` with a bold `ColorRun` (`weight = 700`) over bytes `[0, 5)` of the new text; because a font-field run covers the paragraph, it shapes whole rather than splicing and returns a `BlockChange`.

## text_block_width

Sets the block's wrap width in logical pixels (normalizing any negative value to `-1` for unwrapped layout). No-op when unchanged; otherwise updates every paragraph's `height` via `text_height` without building lines and restacks paragraph `top` offsets and `b->height`.

## text_block_width.inc

Configures `b`'s wrap width to `1.f` logical px via `text_block_width(b, 1.f)`, recounting every paragraph's line boxes without building full `TextLine` arrays, restacking `BlockPara::top`, and updating `b->height` immediately.

## text_block_height_at

Returns the total block height in logical pixels at a hypothetical wrap `width` (negative values normalized to `-1` unwrapped) without altering `b->width` or building lines. Returns `b->height` immediately when `width == b->width`; otherwise sums each paragraph's `text_height` (using `line_height` for empty paragraphs).

## text_block_height_at.inc

Measures the total logical height of `b` if wrapped to `1.f` px via `text_block_height_at(b, 1.f)` during parent layout negotiation without mutating `b->width` or discarding any cached paragraph lines.

## text_block_max_content

Returns the maximum unwrapped paragraph width across `b->paras` in logical pixels, computing and caching `b->max_content` lazily on the first call after any content or style change (`-1` marks the cache dirty).

## text_block_max_content.inc

Queries `text_block_max_content(b)` to obtain the widest paragraph's unwrapped logical pixel width across all paragraphs in `b`, returning the cached value immediately when no edits have invalidated `b->max_content`.

## text_block_min_content

Returns the maximum `text_min_content` (widest unbreakable piece or cluster) across `b->paras` in logical pixels, computing and caching `b->min_content` lazily on the first call after any content or style change (`-1` marks the cache dirty).

## text_block_min_content.inc

Queries `text_block_min_content(b)` to obtain the block's minimum intrinsic width in logical pixels (the widest unbreakable word or grapheme cluster across all paragraphs), cached until the next invalidating edit.

## text_block_para

Binary-searches `b->paras` in O(log N) time to return the paragraph index owning block byte offset `index` (the last paragraph with `start <= index`, returning `0` when `index` precedes all paragraphs or `paras` is empty).

## text_block_para.inc

Calls `text_block_para(b, 0)` to map byte offset `0` to its owning paragraph index (`0`) in O(log N) binary-search time without shaping or building lines for any paragraph in the block.

## text_block_para_at_y

Binary-searches `b->paras` in O(log N) time to return the paragraph index covering vertical logical coordinate `y` (the last paragraph with `top <= y`, returning `0` for `y < 0` or an empty block).

## text_block_para_at_y.inc

Calls `text_block_para_at_y(b, 1.f)` to find the paragraph index at `y = 1.f` logical px from the top of `b` in O(log N) time for pointer hit-testing or viewport clipping.

## text_block_lines

Ensures paragraph `para`'s `TextLayout` has its lines built at `b->width` (via `text_layout`, accumulating any newly performed shapes into `b->shapes`) and returns that `TextLayout*`. Caller must pass `para < b->paras.len`.

## text_block_lines.inc

Calls `text_block_lines(b, 1)` to lazily build and return the `TextLayout*` for paragraph index `1` at `b->width`, leaving other off-screen paragraphs unlaid until drawn or queried.

## text_block_hit

Maps logical point `p` (relative to the block's top-left corner) to the nearest block-offset `Caret`, returning `{}` on an empty block. Binary-searches the paragraph at `p.y`, builds its lines on demand, calls `text_hit` with `p.y - para.top`, and adds `para.start` to `Caret::index`.

## text_block_hit.inc

Hit-tests logical point `p` against `b` via `text_block_hit(b, p)`, lazily laying out only the single paragraph at `p.y` and returning a block-offset `Caret` with upstream or downstream affinity.

## text_block_caret

Returns the zero-width caret `Rect` for block-offset `Caret c` in logical pixels relative to the block top-left corner (`{}` if `b->paras` is empty). Clamps the paragraph-local byte offset to `para.len`, builds that paragraph's lines, and translates `text_caret_rect` vertically by `para.top`.

## text_block_caret.inc

Computes the zero-width vertical caret `Rect` for `Caret c` via `text_block_caret(b, c)`, spanning the line's ascent and descent around the baseline translated to the paragraph's stacked `top` coordinate.

## text_block_selection

Appends selection highlight rectangles for block byte range `[from, to)` clipped to vertical band `[y0, y1)` into `out` (one or more rects per visible line). No-op when `to <= from`, `b->paras` is empty, or `!(y0 < y1)`. Within long paragraphs, restricts work to lines intersecting `[y0, y1)`; when `to` extends past a paragraph's content, appends or extends a one-space-wide highlight (`space_advance`, or `line_height * 0.25f` if zero) for the selected line feed on its last line (left side in RTL paragraphs).

## text_block_selection.inc

Calls `text_block_selection(b, 1, 1, 1.f, 1.f, out)` with an empty byte range `[1, 1)` and empty vertical band `[1.f, 1.f)`, returning immediately; pass `from < to` and `y0 < y1` matching the viewport to collect visible highlight rectangles.

## text_block_line_start

Returns the block-offset `Caret` at the start of the visual line displaying `c` (Home key behavior), returning `{}` if `b->paras` is empty. Locates `c`'s paragraph, builds its lines, queries `text_line_start`, and offsets `index` by `para.start`.

## text_block_line_start.inc

Calls `text_block_line_start(b, c)` to move `Caret c` to the beginning of its current visual wrapped line (Home navigation), returning a block-offset `Caret` with downstream affinity ready for caret rendering.

## text_block_line_end

Returns the block-offset `Caret` at the end of the visual line displaying `c` (End key behavior), returning `{}` if `b->paras` is empty. Locates `c`'s paragraph, builds its lines, queries `text_line_end`, and offsets `index` by `para.start`.

## text_block_line_end.inc

Calls `text_block_line_end(b, c)` to move `Caret c` to the end of its current visual wrapped line (End navigation), preserving upstream affinity at soft-wrap boundaries so the caret stays on that line.

## text_block_rtl

Returns `true` when the paragraph holding block byte offset `index` has a right-to-left base direction (`text_rtl` on that paragraph's layout, shaping and laying out the paragraph on demand), or `false` when `b->paras` is empty.

## text_block_rtl.inc

Queries `text_block_rtl(b, c.index)` to check whether the paragraph containing caret `c` has a right-to-left resolved base direction, shaping and laying out that paragraph lazily if needed.

## text_block_vertical

Moves `Caret c` vertically by `dy` logical pixels (negative up, positive down) from the vertical midpoint of `text_block_caret(b, c)` while targeting horizontal coordinate `x` (the persistent goal column for Up/Down navigation). Returns `{0, false}` above `y = 0`, `{b->size, false}` at or past `b->height`, and `text_block_hit(b, {x, y})` otherwise.

## text_block_vertical.inc

Moves `Caret c` downward by `1.f` px toward goal column `x = 1.f` via `text_block_vertical(b, c, 1.f, 1.f)`; pass `+/- b->line_height` for single-line Up/Down cursor movement across wrapped lines and paragraphs.

## text_block_draw

Draws only the non-empty paragraphs intersecting `d.clip` (offset by `d.origin`) into `dl` using `atlas` and `texture`, skipping draws when the clip is empty or `d.origin` is non-finite. Slices `d.color_runs` with `run_base += para.start`, clips up to `4` `d.spans` per paragraph into paragraph-local offsets, recycles positioned-glyph cache buffers across departing paragraphs in the scrolling viewport window (retaining them across isolated narrower damage repaints in the same frame), and returns `false` if any paragraph triggered `GlyphAtlas::redraw` eviction.

## text_block_draw.inc

Renders the visible paragraphs of `b` inside `d.clip` into `dl` using `atlas` and `texture` via `text_block_draw(b, dl, atlas, texture, d)`, returning `false` when callers must rebuild the frame due to atlas glyph eviction.

## text_block_bytes

Returns the total heap memory held by `b` in bytes: `sizeof(TextBlock)` plus `paras` and `spare` array capacities plus `text_layout_bytes` summed across every active paragraph layout and every pooled spare layout.

## text_block_bytes.inc

Queries `text_block_bytes(b)` to measure the total heap byte footprint of `b`, summing `sizeof(TextBlock)`, active paragraph `TextLayout` allocations, line arrays, positioned-glyph caches, and pooled spare layouts.
