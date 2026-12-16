// Editable text: value, selection, edits and undo history (see text_edit.h).
#include "ui/text_edit.h"

namespace iw::ui {

EditBytes::EditBytes(EditBytes&& other) noexcept { *this = move(other); }

EditBytes& EditBytes::operator=(EditBytes&& other) noexcept {
  if (this == &other) return *this;
  if (cap_) heap_free(data_);
  len_ = other.len_;
  cap_ = other.cap_;
  if (cap_) data_ = other.data_;
  else memcpy(small_, other.small_, len_);
  other.cap_ = other.len_ = 0;
  return *this;
}

void EditBytes::insert(Str s, bool prepend) {
  if (!s.len()) return;
  IW_CHECK(s.len() <= UINT32_MAX - len_);
  u32 need = len_ + (u32)s.len();
  if (need > (cap_ ? cap_ : sizeof(small_))) {
    u32 cap = max(need, cap_ && cap_ <= UINT32_MAX / 2 ? cap_ * 2 : 16u);
    char* data = (char*)heap_realloc(cap_ ? data_ : nullptr, cap);
    if (!cap_) memcpy(data, small_, len_);
    data_ = data;
    cap_ = cap;
  }
  char* dst = cap_ ? data_ : small_;
  if (prepend) memmove(dst + s.len(), dst, len_);
  memcpy(dst + (prepend ? 0 : len_), s.ptr, s.len());
  len_ = need;
}

void EditBytes::retain(u32 from, u32 count) {
  IW_ASSERT(from <= len_ && count <= len_ - from);
  char* dst = cap_ ? data_ : small_;
  if (from && count) memmove(dst, dst + from, count);
  len_ = count;
}

namespace {
namespace tex {

IW_INLINE usize record_bytes(const TextRecord& r) { return r.removed.len() + r.inserted.len() + sizeof(TextRecord); }

constexpr u32 kSpareRecords = 32;

// A record leaving the history keeps its buffers for a later one.
void recycle(TextEdit* e, TextRecord& r) {
  if (e->spare.len >= kSpareRecords) return;
  e->spare.push(move(r));
}

// A record for a new edit, with a recycled record's buffers when there is one.
TextRecord& new_record(TextEdit* e) {
  if (!e->spare.len) return e->undo.emplace();
  TextRecord& r = e->undo.push(move(e->spare.last()));
  e->spare.pop();
  r.removed.clear();
  r.inserted.clear();
  return r;
}

Caret clamp_caret(Str v, Caret c) {
  if (c.index >= v.len()) return {(u32)v.len(), c.index == v.len() && c.upstream};
  u32 i = text::cluster_snap(v, c.index, -1);
  return {i, i == c.index && c.upstream};
}

void forget(TextEdit* e) {
  e->undo.clear();
  e->redo.clear();
  e->history_bytes = 0;
  e->open = false;
}

// Bytes [at, at + piece.len()) of the value are piece: a record's text where it says it is. A record
// that does not fit means the history went out of step with the value; it is dropped, never spliced.
bool holds(const TextEdit* e, u32 at, Str piece) {
  Str v = e->value.str();
  return at <= v.len() && piece.len() <= v.len() - at && sub(v, at, piece.len()) == piece;
}

void clear_redo(TextEdit* e) {
  for (TextRecord& r : e->redo) {
    e->history_bytes -= record_bytes(r);
    recycle(e, r);
  }
  e->redo.clear();
}

// Drops the oldest records beyond the limits.
void trim(TextEdit* e) {
  u32 drop = 0;
  usize bytes = e->history_bytes;
  while (drop + 1 < e->undo.len && (e->undo.len - drop > e->max_records || bytes > e->max_bytes)) {
    bytes -= record_bytes(e->undo[drop]);
    recycle(e, e->undo[drop]);
    drop++;
  }
  if (!drop) return;
  e->undo.remove_range(0, drop);
  e->history_bytes = bytes;
}

// Typing, Backspace and Delete extend the last record when they continue where it ends.
bool extend(TextEdit* e, u32 from, u32 to, Str text, Str removed, EditKind kind, TextSelection after) {
  if (!e->open || !e->undo.len) return false;
  TextRecord& r = e->undo.last();
  if (r.kind != kind) return false;
  if (kind == EditKind::Typing) {
    if (from != to || from != r.at + r.inserted.len()) return false;
    e->history_bytes += text.len();
    r.inserted.append(text);
  } else if (kind == EditKind::DeleteBackward) {
    if (text.len() || to != r.at || r.inserted.len()) return false;
    r.removed.prepend(removed);
    r.at = from;
    e->history_bytes += removed.len();
  } else if (kind == EditKind::DeleteForward) {
    if (text.len() || from != r.at || r.inserted.len()) return false;
    r.removed.append(removed);
    e->history_bytes += removed.len();
  } else {
    return false;
  }
  r.after = after;
  return true;
}

}  // namespace tex
}  // namespace

void string_splice(String* s, u32 from, u32 to, Str text) {
  Array<char>& b = s->buf;
  u32 len = (u32)s->len();
  IW_ASSERT(from <= to && to <= len);
  if (to > len) to = len;  // release builds: a bad range clamps instead of writing out of bounds
  if (from > to) from = to;
  u32 n = len - (to - from) + (u32)text.len();
  b.grow_for(n + 1);
  if (len > to) memmove(b.data + from + text.len(), b.data + to, len - to);
  if (text.len()) memcpy(b.data + from, text.ptr, text.len());
  b.data[n] = 0;
  b.len = n + 1;
}

u32 utf16_length(Str s) {
  u32 n = 0;
  for (usize i = 0; i < s.len();) {
    u8 c = (u8)s[i];
    if (c < 0x80) {
      n++;
      i++;
      continue;
    }
    u32 cp;
    i += utf8_decode(s.ptr + i, s.len() - i, &cp);
    n += cp >= 0x10000 ? 2 : 1;
  }
  return n;
}

void edit_reset(TextEdit* e, Str value) {
  if (e->value.str() != value) {
    e->value.clear();
    e->value.append(value);
  }
  tex::forget(e);
  Str v = e->value.str();
  e->sel = {tex::clamp_caret(v, e->sel.anchor), tex::clamp_caret(v, e->sel.focus)};
}

TextChange edit_replace(TextEdit* e, u32 from, u32 to, Str text, EditKind kind, TextSelection after, bool record) {
  IW_ASSERT(from <= to && to <= e->value.len());
  Str removed = sub(e->value.str(), from, to - from);
  if (!record) {
    tex::forget(e);  // positions of older records no longer hold
  } else if (!tex::extend(e, from, to, text, removed, kind, after)) {
    tex::clear_redo(e);
    TextRecord& r = tex::new_record(e);
    r.at = from;
    r.removed.append(removed);
    r.inserted.append(text);
    r.before = e->sel;
    r.after = after;
    r.kind = kind;
    e->history_bytes += tex::record_bytes(r);
    e->records_made++;
    tex::trim(e);
  }
  if (record) e->open = kind == EditKind::Typing || kind == EditKind::DeleteBackward || kind == EditKind::DeleteForward;
  string_splice(&e->value, from, to, text);
  Str v = e->value.str();
  e->sel = {tex::clamp_caret(v, after.anchor), tex::clamp_caret(v, after.focus)};
  return {from, to - from, (u32)text.len()};
}

void edit_select(TextEdit* e, TextSelection s) {
  Str v = e->value.str();
  s = {tex::clamp_caret(v, s.anchor), tex::clamp_caret(v, s.focus)};
  if (!(s == e->sel)) e->open = false;
  e->sel = s;
}

bool edit_undo(TextEdit* e, TextChange* out) {
  if (!e->undo.len) return false;
  if (!tex::holds(e, e->undo.last().at, e->undo.last().inserted.str())) {
    tex::forget(e);
    return false;
  }
  TextRecord r = move(e->undo.last());
  e->undo.pop();
  u32 from = r.at, to = r.at + (u32)r.inserted.len();
  string_splice(&e->value, from, to, r.removed.str());
  e->sel = r.before;
  if (out) *out = {from, to - from, (u32)r.removed.len()};
  e->redo.push(move(r));
  e->open = false;
  return true;
}

bool edit_redo(TextEdit* e, TextChange* out) {
  if (!e->redo.len) return false;
  if (!tex::holds(e, e->redo.last().at, e->redo.last().removed.str())) {
    tex::forget(e);
    return false;
  }
  TextRecord r = move(e->redo.last());
  e->redo.pop();
  u32 from = r.at, to = r.at + (u32)r.removed.len();
  string_splice(&e->value, from, to, r.inserted.str());
  e->sel = r.after;
  if (out) *out = {from, to - from, (u32)r.inserted.len()};
  e->undo.push(move(r));
  e->open = false;
  return true;
}

EditMark edit_mark(const TextEdit* e) {
  EditMark m;
  m.records_made = e->records_made;
  if (e->undo.len) {
    const TextRecord& r = e->undo.last();
    m.at = r.at;
    m.inserted = (u32)r.inserted.len();
    m.removed = (u32)r.removed.len();
  }
  m.history_bytes = e->history_bytes;
  m.sel = e->sel;
  m.open = e->open;
  return m;
}

void edit_rollback(TextEdit* e, const EditMark& m, Str value) {
  if (e->records_made != m.records_made) {
    if (e->undo.len) e->undo.pop();  // the record the edit made (older ones it trimmed stay gone)
    e->records_made = m.records_made;
  } else if (e->undo.len) {
    // The edit extended the last record: typing appended to inserted, Backspace prepended to removed
    // (moving at back), Delete appended to removed.
    TextRecord& r = e->undo.last();
    if (r.removed.len() > m.removed) r.removed.retain(r.at < m.at ? r.removed.len() - m.removed : 0, m.removed);
    if (r.inserted.len() > m.inserted) r.inserted.retain(0, m.inserted);
    r.at = m.at;
    r.after = m.sel;
  }
  // Counted again: the edit may also have cleared redo records or trimmed old ones.
  e->history_bytes = 0;
  for (const TextRecord& r : e->undo) e->history_bytes += tex::record_bytes(r);
  for (const TextRecord& r : e->redo) e->history_bytes += tex::record_bytes(r);
  if (e->value.str() != value) {
    e->value.clear();
    e->value.append(value);
  }
  Str v = e->value.str();
  e->sel = {tex::clamp_caret(v, m.sel.anchor), tex::clamp_caret(v, m.sel.focus)};
  e->open = m.open;
}

}  // namespace iw::ui
