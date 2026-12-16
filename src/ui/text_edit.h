#pragma once
// Editable text: a text control's value, its selection, the edits made to it and their undo
// history, independent of layout, events and platforms. The text input module (ui/text_input.h)
// drives one for each Input and TextArea element; the editor's view follows the same model.
//
// The value is UTF-8. Positions are byte offsets on grapheme cluster boundaries (text/boundaries.h)
// with an affinity for soft line wraps (text::Caret: upstream puts a caret at a wrap on the end of
// the first line). The selection is an anchor, where it started, and a focus, the end that moves
// (Shift+Arrow, a drag); collapsed it is the caret.
//
//   TextEdit e;
//   edit_reset(&e, "hello");
//   edit_select(&e, text_caret(5));
//   edit_replace(&e, 5, 5, " world", EditKind::Typing, text_caret(11));
//   TextChange c;
//   edit_undo(&e, &c);  // "hello" again, the caret back at 5
//
// Undo: every edit records what it removed and inserted, and the selections before and after it.
// Typing extends the last record while it continues where that record ends (no caret move or other
// edit in between), and so do consecutive Backspace or Delete presses, so undo takes back a typed
// run at once, like browsers. Any other edit, or moving the caret, starts a new record. History is
// bounded (TextEdit::max_records and max_bytes, oldest records dropped first); redo is cleared by a
// new edit.
#include "text/boundaries.h"
#include "text/text_layout.h"

namespace iw::ui {

using text::Caret;

struct TextSelection {
  Caret anchor, focus;
  u32 start() const { return min(anchor.index, focus.index); }
  u32 end() const { return max(anchor.index, focus.index); }
  bool collapsed() const { return anchor.index == focus.index; }
  bool backward() const { return focus.index < anchor.index; }
};
inline bool operator==(TextSelection a, TextSelection b) {
  return a.anchor.index == b.anchor.index && a.focus.index == b.focus.index && a.anchor.upstream == b.anchor.upstream &&
         a.focus.upstream == b.focus.upstream;
}
inline TextSelection text_caret(u32 index, bool upstream = false) { return {{index, upstream}, {index, upstream}}; }
inline TextSelection text_range(u32 anchor, u32 focus) { return {{anchor, false}, {focus, false}}; }

// What an edit was, for coalescing undo records (and for the accessibility layer's announcements).
enum class EditKind : u8 {
  Typing,          // typed text, committed input method text, a typed line break
  DeleteBackward,  // Backspace
  DeleteForward,   // Delete
  Delete,          // word and line deletions, deleting a selection
  Paste,
  Cut,
  Composition,     // a selection replaced when a composition starts, a composition committed on blur
  Replace,         // anything else (number stepping, search clearing, an app's replacement)
};

// Most independent undo records are short keystrokes. Keep those bytes in the pointer
// slot instead of allocating two growable strings as typing and backspacing alternate.
struct EditBytes {
  EditBytes() = default;
  EditBytes(const EditBytes&) = delete;
  EditBytes(EditBytes&& other) noexcept;
  EditBytes& operator=(EditBytes&& other) noexcept;
  ~EditBytes() { if (cap_) heap_free(data_); }
  Str str() const { return {cap_ ? data_ : small_, len_}; }
  u32 len() const { return len_; }
  void clear() { len_ = 0; }
  void append(Str s) { insert(s, false); }
  void prepend(Str s) { insert(s, true); }
  void retain(u32 from, u32 count);

 private:
  void insert(Str s, bool prepend);
  u32 len_ = 0, cap_ = 0;
  union { char small_[sizeof(char*)]{}; char* data_; };
};
static_assert(sizeof(EditBytes) == sizeof(String));

// One undoable edit: [at, at + removed.len()) of the value before it became `inserted`.
struct TextRecord {
  u32 at = 0;
  EditBytes removed, inserted;
  TextSelection before, after;
  EditKind kind = EditKind::Replace;
};

// A change of the value: bytes [from, from + removed) became [from, from + inserted).
struct TextChange {
  u32 from = 0, removed = 0, inserted = 0;
};

struct TextEdit {
  String value;
  TextSelection sel;
  Array<TextRecord> undo, redo;
  Array<TextRecord> spare;     // dropped records whose buffers the next ones reuse (no steady-state allocation)
  bool open = false;           // the last undo record may still grow (typing, Backspace, Delete)
  u32 max_records = 1000;
  usize max_bytes = 4 << 20;   // removed and inserted text kept by the history
  usize history_bytes = 0;
  u32 records_made = 0;        // undo records created so far (EditMark tells new from extended)
};

// The history and selection before an edit, to take that one edit back exactly (edit_rollback): a
// controlled input whose owner did not accept the edit.
struct EditMark {
  u32 records_made = 0;
  u32 at = 0, inserted = 0, removed = 0;  // the last undo record's, then
  usize history_bytes = 0;
  TextSelection sel;
  bool open = false;
};

// A value set from outside (a render, the app): the history is cleared and the selection kept where
// it still fits (moved to a cluster boundary).
void edit_reset(TextEdit* e, Str value);
// Replaces [from, to) of the value with text (from <= to <= value size, cluster boundaries) and
// sets the selection to after. Records the edit for undo (record false: an app's change that undo
// should not take back).
TextChange edit_replace(TextEdit* e, u32 from, u32 to, Str text, EditKind kind, TextSelection after, bool record = true);
// Moves the selection (clamped to the value, snapped to clusters). A move ends the record that
// typing was extending.
void edit_select(TextEdit* e, TextSelection s);
// Undo and redo: false when there is nothing to undo or redo. out receives the change made. A record
// is checked against the value before it is applied: a history out of step with the value (a bug)
// is dropped (false), never spliced past the value's end.
bool edit_undo(TextEdit* e, TextChange* out);
bool edit_redo(TextEdit* e, TextChange* out);
// The next edit starts a new undo record.
inline void edit_break(TextEdit* e) { e->open = false; }
// Marks the state before an edit; edit_rollback(e, mark, value) after that one edit restores it:
// the value becomes `value`, which must be what it was before the edit, the selection the mark's, and
// the history the mark's (a record the edit created is dropped, a record it extended is cut back).
// Redo records the edit cleared and old records it trimmed stay gone.
EditMark edit_mark(const TextEdit* e);
void edit_rollback(TextEdit* e, const EditMark& m, Str value);
// The selected text.
inline Str edit_selected(const TextEdit* e) { return sub(e->value.str(), e->sel.start(), e->sel.end() - e->sel.start()); }

// Replaces bytes [from, to) of s with text (which must not point into s). A range past the end
// asserts (debug) or is clamped to the string (release).
void string_splice(String* s, u32 from, u32 to, Str text);
// Length in UTF-16 code units (HTML's maxlength counts them).
u32 utf16_length(Str s);

}  // namespace iw::ui
