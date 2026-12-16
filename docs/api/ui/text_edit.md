# `ui/text_edit.h`

Editable UTF-8 text buffer, grapheme-aligned selection, splicing, and bounded undo/redo history in `namespace iw::ui`, independent of layout, events, and platform code. Public signatures share `u8`, `u32`, and `usize` (`base/core.h`); `Str` and `String` (`base/str.h`); and `Caret` (`text/text_layout.h`, re-exported into `iw::ui`), with cluster snapping via `text/boundaries.h`.

Used by `ui/text_input.h` for single-line and multi-line text controls as well as standalone editor views. Byte offsets stay on grapheme cluster boundaries with soft-wrap affinity (`Caret::upstream`), and consecutive typing, Backspace, or Delete runs coalesce into a single undo step until the caret moves or another edit intervenes.

```cpp
struct TextSelection {
  Caret anchor, focus;
  u32 start() const;
  u32 end() const;
  bool collapsed() const;
  bool backward() const;
};
```

Oriented selection spanning `Caret anchor` (where the selection started) to `Caret focus` (the moving end during keyboard extension or pointer drags). Byte offsets lie on UTF-8 grapheme cluster boundaries (`text/boundaries.h`), and each `Caret` carries an `upstream` affinity flag so a position at a soft line wrap can attach to the end of the preceding line.

Example (`type_TextSelection.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const TextSelection& self) {
  return self.end();
}
```

Calls `self.end()` on a `const TextSelection& self` to read the upper UTF-8 byte offset (`max(anchor.index, focus.index)`) regardless of whether the selection was dragged forward or backward.

```cpp
// TextSelection member
u32 start() const;
```

Returns `min(anchor.index, focus.index)`, the inclusive starting byte offset of the selected UTF-8 range in `TextEdit::value` whether the selection is forward (`anchor <= focus`) or backward (`focus < anchor`).

Example (`TextSelection_start.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const TextSelection& self) {
  return self.start();
}
```

Calls `self.start()` on a `const TextSelection& self` to read the normalized inclusive lower UTF-8 byte offset (`min(anchor.index, focus.index)`) regardless of drag direction before slicing, inspecting, or splicing `TextEdit::value`.

```cpp
// TextSelection member
u32 end() const;
```

Returns `max(anchor.index, focus.index)`, the exclusive ending byte offset of the selected UTF-8 range in `TextEdit::value` regardless of selection orientation, matching `start()` when the selection is collapsed.

Example: `type_TextSelection.inc`, above.

```cpp
// TextSelection member
bool collapsed() const;
```

Returns `anchor.index == focus.index`, indicating a zero-width caret selection with no selected bytes. Compares byte offsets only and ignores any difference in `upstream` wrap affinity.

Example (`TextSelection_collapsed.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const TextSelection& self) {
  return self.collapsed();
}
```

Calls `self.collapsed()` on a `const TextSelection& self` to test whether the selection is an empty caret (`anchor.index == focus.index`) before deciding between deleting a selection or deleting one adjacent cluster.

```cpp
// TextSelection member
bool backward() const;
```

Returns `focus.index < anchor.index`, distinguishing a right-to-left or upward drag where `focus` precedes `anchor` from a forward or collapsed selection. Always returns `false` when `collapsed()` is `true`.

Example (`TextSelection_backward.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

decltype(auto) example(const TextSelection& self) {
  return self.backward();
}
```

Calls `self.backward()` on a `const TextSelection& self` to check whether the moving `focus` end sits at a smaller byte offset than `anchor` (useful when collapsing to a directional edge).

```cpp
inline bool operator==(TextSelection a, TextSelection b);
```

Inline equality operator comparing `TextSelection a` and `b` across all four fields (`anchor.index`, `focus.index`, `anchor.upstream`, and `focus.upstream`), so two carets at the same byte offset with opposite soft-wrap affinities compare unequal.

Example (`operator.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextSelection a, TextSelection b) {
  return operator==(a, b);
}
```

Invokes `operator==(a, b)` on two `TextSelection` values, returning `true` only when both their `anchor` and `focus` UTF-8 byte offsets and both `upstream` line-wrap affinity flags match exactly.

```cpp
inline TextSelection text_caret(u32 index, bool upstream = false);
```

Inline factory returning a collapsed `TextSelection` `{{index, upstream}, {index, upstream}}` at UTF-8 byte offset `index`. Setting `upstream = true` binds a caret located at a soft line wrap to the end of the first line rather than the start of the wrapped line.

Example (`text_caret.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return text_caret(0);
}
```

Calls `text_caret(0)` to create a collapsed caret selection at byte offset `0` with default downstream affinity (`upstream == false`), ready to pass to `edit_select` or `edit_replace`.

```cpp
inline TextSelection text_range(u32 anchor, u32 focus);
```

Inline factory returning `{{anchor, false}, {focus, false}}` with downstream affinity on both ends. Passing `focus < anchor` creates a backward selection whose `start()` is `focus` and `end()` is `anchor`.

Example (`text_range.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return text_range(1, 1);
}
```

Calls `text_range(1, 1)` to build a `TextSelection` with both `anchor` and `focus` at byte offset `1` and `upstream == false` (a collapsed selection at index `1`).

```cpp
enum class EditKind : u8 {
  Typing, DeleteBackward, DeleteForward, Delete, Paste, Cut, Composition, Replace
};
```

Scoped `u8` enum classifying an edit for undo coalescing and accessibility announcements: `Typing` (typed characters, committed IME text, typed line breaks), `DeleteBackward` (Backspace), `DeleteForward` (Delete), `Delete` (word/line/selection deletion), `Paste`, `Cut`, `Composition` (selection replaced on composition start or committed on blur), and `Replace` (other programmatic or stepper changes). Only `Typing`, `DeleteBackward`, and `DeleteForward` coalesce consecutive edits into an open undo record.

Example (`type_EditKind.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, TextSelection after) {
  return edit_replace(e, 1, 1, "Notes", EditKind::Typing, after);
}
```

Calls `edit_replace(e, 1, 1, "Notes", EditKind::Typing, after)` to insert `"Notes"` at byte offset `1` as a recorded `EditKind::Typing` edit, returning the resulting `TextChange` and leaving undo coalescing open for subsequent contiguous typing.

```cpp
struct EditBytes {
  EditBytes() = default;
  EditBytes(const EditBytes&) = delete;
  EditBytes(EditBytes&& other) noexcept;
  EditBytes& operator=(EditBytes&& other) noexcept;
  ~EditBytes();
  Str str() const;
  u32 len() const;
  void clear();
  void append(Str s);
  void prepend(Str s);
  void retain(u32 from, u32 count);
};
```

Move-only small-buffer byte store (`sizeof(EditBytes) == sizeof(String)`) used by `TextRecord` so short keystroke records (up to `sizeof(char*)` bytes, `8` bytes on 64-bit targets) stay inline without heap allocations, spilling to a heap buffer that grows from `16` bytes by doubling (`u32` length cap checked at runtime). `str()` returns a `Str` view valid until the next mutating call or destruction; `clear()` resets `len()` to `0` while retaining heap capacity; `append(s)` and `prepend(s)` ignore empty `s`; `retain(from, count)` keeps `[from, from + count)` in place (`from <= len()` and `count <= len() - from` asserted in debug builds).

Example (`type_EditBytes.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

Str example(const TextRecord& record) { return record.inserted.len() ? record.inserted.str() : record.removed.str(); }
```

Inspects a `const TextRecord& record` and returns `record.inserted.str()` when `record.inserted.len()` is non-zero or `record.removed.str()` otherwise, yielding a borrowed `Str` view valid while `record` remains unmodified and alive.

```cpp
struct TextRecord {
  u32 at = 0;
  EditBytes removed, inserted;
  TextSelection before, after;
  EditKind kind = EditKind::Replace;
};
```

One recorded undo/redo step storing the UTF-8 byte offset `at` (`0` default), move-only `EditBytes removed` and `inserted` (meaning `[at, at + removed.len())` became `inserted`), the `TextSelection` `before` and `after` the edit, and `EditKind kind = EditKind::Replace`.

Example (`type_TextRecord.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(const TextRecord& value) { return value.at; }
```

Reads `value.at` from a `const TextRecord& value` to obtain the starting UTF-8 byte offset where that undo or redo step removed `value.removed` and inserted `value.inserted`.

```cpp
struct TextChange {
  u32 from = 0, removed = 0, inserted = 0;
};
```

Minimal byte-diff descriptor returned by `edit_replace` and populated by `edit_undo` / `edit_redo`: bytes `[from, from + removed)` of `TextEdit::value` were replaced by `[from, from + inserted)`. All three `u32` fields default to `0`.

Example (`type_TextChange.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, TextChange* out) {
  return edit_undo(e, out);
}
```

Calls `edit_undo(e, out)` on `TextEdit* e` with `TextChange* out`, reverting the top undo record if present and writing its byte-range diff (`from`, `removed`, `inserted`) into `*out`.

```cpp
struct TextEdit {
  String value;
  TextSelection sel;
  u32 max_records = 1000;
  usize max_bytes = 4 << 20;
  usize history_bytes = 0;
};
```

Mutable editing model holding the UTF-8 `String value`, current `TextSelection sel`, bounded undo/redo history governed by `max_records = 1000` and `max_bytes = 4 << 20` (`4` MiB), and tracked `history_bytes` (`removed.len() + inserted.len() + sizeof(TextRecord)` summed across stored undo and redo entries). When history exceeds either limit, oldest undo records are dropped first while keeping at least the newest record, and up to `32` dropped or cleared records' buffers are recycled to avoid steady-state allocations.

Example (`type_TextEdit.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e) {
  return edit_break(e);
}
```

Calls `edit_break(e)` on `TextEdit* e` to close the current undo-coalescing run so the next `edit_replace` begins a fresh undo record rather than extending the previous typing or deletion entry.

```cpp
struct EditMark {
  u32 records_made = 0;
  u32 at = 0, inserted = 0, removed = 0;
  usize history_bytes = 0;
  TextSelection sel;
  bool open = false;
};
```

Lightweight snapshot returned by `edit_mark` before a single edit and consumed by `edit_rollback` to undo that exact edit cleanly (for example when a controlled input rejects a proposed value). Captures `records_made`, the latest undo record's `at`, `inserted`, and `removed` lengths, `history_bytes`, `sel`, and whether coalescing was `open`.

Example (`type_EditMark.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, const EditMark& m) {
  return edit_rollback(e, m, "Notes");
}
```

Calls `edit_rollback(e, m, "Notes")` to restore `TextEdit* e` to its pre-edit state captured in `EditMark m` using the original text `"Notes"`, rolling back either a newly pushed undo record or a coalesced extension.

```cpp
void edit_reset(TextEdit* e, Str value);
```

Replaces `e->value` with `value` (skipping buffer rewrite when `e->value.str() == value`), clears all undo and redo history (`history_bytes = 0`), ends any open coalescing run, and clamps both `e->sel.anchor` and `e->sel.focus` to `[0, value.len()]` snapped backward to grapheme cluster boundaries (`text/boundaries.h`), preserving each caret's `upstream` affinity only when its byte index did not move.

Example (`edit_reset.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e) {
  return edit_reset(e, "Notes");
}
```

Calls `edit_reset(e, "Notes")` to synchronize `TextEdit* e` with an external value `"Notes"`, clearing undo/redo history and clamping the existing selection onto valid grapheme boundaries within the new text.

```cpp
TextChange edit_replace(TextEdit* e, u32 from, u32 to, Str text, EditKind kind, TextSelection after, bool record = true);
```

Replaces UTF-8 bytes `[from, to)` of `e->value` with `text` (caller precondition `from <= to <= e->value.len()`, asserted in debug builds; `text` must not alias `e->value`), updates `e->sel` to `after` clamped and snapped backward to cluster boundaries, and returns `TextChange{from, to - from, (u32)text.len()}`. When `record` is `false`, clears all undo/redo history because older offsets no longer match. When `record` is `true`, coalesces into the latest undo record if coalescing is open and `kind` matches (`Typing` with `from == to` at the end of `inserted`; `DeleteBackward` with empty `text` and empty `inserted` ending at `r.at`; `DeleteForward` with empty `text` and empty `inserted` starting at `r.at`); otherwise clears redo, records a new undo entry, and trims oldest entries beyond `max_records` or `max_bytes`. Coalescing remains open afterward only for `Typing`, `DeleteBackward`, and `DeleteForward`.

Example: `type_EditKind.inc`, above.

```cpp
void edit_select(TextEdit* e, TextSelection s);
```

Moves `e->sel` to `s` after clamping both `anchor` and `focus` to `e->value` and snapping backward to grapheme cluster boundaries (`upstream` preserved only if the byte offset did not change). Ends any open undo-coalescing run whenever the resulting selection differs from the previous `e->sel`, and leaves coalescing open when the selection is unchanged.

Example (`edit_select.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, TextSelection s) {
  return edit_select(e, s);
}
```

Calls `edit_select(e, s)` to clamp and cluster-snap `TextSelection s` against `e->value` on `TextEdit* e`, closing any open typing or deletion undo-coalescing run if the selection moved.

```cpp
bool edit_undo(TextEdit* e, TextChange* out);
```

Reverts the most recent undo record on `e` and returns `true`, or returns `false` when the undo stack is empty. Before splicing, verifies that `e->value` still contains the record's `inserted` bytes at `r.at`; if history is out of sync with `e->value`, drops all history and returns `false` without mutating `e->value`. On success, splices `r.removed` back in, restores `r.before`, writes `{from, to - from, removed.len()}` to `*out` if `out` is non-null, pushes the record onto redo, and closes undo coalescing.

Example: `type_TextChange.inc`, above.

```cpp
bool edit_redo(TextEdit* e, TextChange* out);
```

Reapplies the most recent undone record on `e` and returns `true`, or returns `false` when the redo stack is empty. Verifies that `e->value` still contains the record's `removed` bytes at `r.at` before splicing; if out of sync, clears all history and returns `false` without mutating `e->value`. On success, splices `r.inserted` in, restores `r.after`, writes `{from, to - from, inserted.len()}` to `*out` if `out` is non-null, moves the record back to undo, and closes undo coalescing.

Example (`edit_redo.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(TextEdit* e, TextChange* out) {
  return edit_redo(e, out);
}
```

Calls `edit_redo(e, out)` on `TextEdit* e` to reapply the top undone record if available, writing the applied `TextChange` byte diff into `*out` when `out` is non-null.

```cpp
inline void edit_break(TextEdit* e);
```

Closes the open undo-coalescing flag on `e` so the next recorded `edit_replace` starts a new undo record even if it continues typing or deleting at the exact same offset.

Example: `type_TextEdit.inc`, above.

```cpp
EditMark edit_mark(const TextEdit* e);
```

Captures the current undo record count, top undo record bounds (`at`, `inserted`, `removed`, all `0` when undo is empty), `history_bytes`, `sel`, and open-coalescing flag of `e` into an `EditMark` for rollback after a single tentative edit.

Example (`edit_mark.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(const TextEdit* e) {
  return edit_mark(e);
}
```

Calls `edit_mark(e)` on `const TextEdit* e` before applying a tentative `edit_replace`, capturing the `EditMark` snapshot needed by `edit_rollback` if a controlled owner rejects the proposed change.

```cpp
void edit_rollback(TextEdit* e, const EditMark& m, Str value);
```

Reverses the single edit applied since `m = edit_mark(e)`: pops the top undo record if the edit created a new one, or trims back the top record's `removed` (from the front if `r.at < m.at` after `DeleteBackward`, or from the back after `DeleteForward`) and `inserted` (from the back after `Typing`) and restores `r.at` and `r.after = m.sel` if the edit extended it. Recomputes `history_bytes` across remaining undo and redo records, restores `e->value` to `value` (caller must supply the exact pre-edit text), clamps and cluster-snaps `m.sel`, and restores coalescing state. Redo entries cleared or old undo entries trimmed by that edit stay gone.

Example: `type_EditMark.inc`, above.

```cpp
inline Str edit_selected(const TextEdit* e);
```

Returns a borrowed `Str` slice covering `[e->sel.start(), e->sel.end())` of `e->value` (empty when `e->sel.collapsed()` is `true`). The view remains valid until `e->value` is mutated or `e` is destroyed.

Example (`edit_selected.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(const TextEdit* e) {
  return edit_selected(e);
}
```

Calls `edit_selected(e)` on `const TextEdit* e` to borrow a non-owning `Str` view covering the currently selected UTF-8 byte range of `e->value` (or an empty slice when collapsed) without allocating a copy.

```cpp
void string_splice(String* s, u32 from, u32 to, Str text);
```

Replaces UTF-8 bytes `[from, to)` of `String* s` in place with `text`, growing `s` if needed and preserving its trailing NUL byte. `text` must not point inside `s` (overlapping buffers are not supported). Asserts `from <= to && to <= s->len()` in debug builds and clamps out-of-range indices to `[0, s->len()]` in release builds.

Example (`string_splice.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example(String* s) {
  return string_splice(s, 1, 1, "Notes");
}
```

Calls `string_splice(s, 1, 1, "Notes")` to insert `"Notes"` into `String* s` at byte offset `1` with zero bytes removed (`from == to == 1`), shifting the trailing bytes right in place.

```cpp
u32 utf16_length(Str s);
```

Counts the UTF-16 code units needed to represent UTF-8 string `s` (matching HTML `maxlength` counting): ASCII bytes (`< 0x80`) count as `1`, and decoded non-ASCII scalar values count as `2` when `cp >= 0x10000` (surrogate pair) or `1` otherwise. Runs in `O(s.len())` time with no allocations.

Example (`utf16_length.inc`):

```cpp
#include "ui/text_edit.h"

using namespace iw;
using namespace iw::ui;

auto example() {
  return utf16_length("Notes");
}
```

Calls `utf16_length("Notes")` and returns `5`, counting one UTF-16 code unit per ASCII byte (whereas supplementary code points such as `U+1F600` each contribute `2` code units).
