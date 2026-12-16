#include "model/history.h"

namespace iw::model {

const PluginKey kHistoryKey{"history"};
// Set on the transactions that undo and redo dispatch: obj is the history state after them, num is
// 1 for redo and 0 for undo.
static const PluginKey kHistoryMeta{"history_meta"};

// Events a stack may hold past the depth before its oldest ones are dropped. Dropping copies the
// stack, so it happens once every kTrimSlack events rather than for each new one.
static constexpr u32 kTrimSlack = 20;

struct HistoryConfig {
  u32 depth;
  u32 new_group_delay;
};

// ------------------------------------------------------------------------------------------
// Entries

struct BookmarkBox {
  mutable u32 rc;
  Bookmark bm;
};
static void retain(const BookmarkBox* b) { b->rc++; }
static void release(const BookmarkBox* b) {
  if (--b->rc) return;
  b->~BookmarkBox();
  mem_free((void*)b, sizeof(BookmarkBox));
}
using BookmarkRef = Ref<const BookmarkBox>;

static BookmarkRef bookmark_box(Bookmark&& bm) {
  BookmarkBox* b = IW_NEW(mem_alloc(sizeof(BookmarkBox))) BookmarkBox{1, move(bm)};
  return BookmarkRef::adopt(b);
}

// One recorded change: its map and the inverted step that reverts it. A change kept out of the
// history has no inverse; its map lets older inverses be mapped over it. The first entry of an
// event holds the selection to restore when the event is reverted.
struct UndoEntry {
  StepMap map;
  Step inverse;
  BookmarkRef selection;
};
static_assert(sizeof(UndoEntry) <= 48, "an undo entry is a step map and two references");

// older and newer (recorded right after it) as one entry, when newer continues older's event and
// their inverses merge. Typing joins each keystroke into the entry before it this way.
static bool join_entries(const UndoEntry& older, const UndoEntry& newer, UndoEntry* out) {
  if (!older.inverse || !newer.inverse || newer.selection) return false;
  Step inverse = newer.inverse.merge(older.inverse);  // reverting runs the newer inverse first
  if (!inverse) return false;
  out->map = inverse.get_map().invert();
  out->inverse = move(inverse);
  out->selection = older.selection;
  return true;
}

// Undo and redo record a map entry for each inverse they apply while mapping an event over later
// changes. That entry (revert) undoes the change of the entry at index change, so a position one
// of them deleted comes back through the other when both are mapped over (Mapping mirrors).
struct RevertPair {
  u32 change;
  u32 revert;
};

// Entries shared by the stacks of successive states. The buffer is append-only: a stack that ends
// where the buffer ends appends in place, and one that ends earlier copies its entries first.
// starts holds the index of every entry that begins an event, reverts the pairs (by ascending
// revert); a stack sees those below its own length.
struct ItemBuffer {
  mutable u32 rc;
  Array<UndoEntry> items;
  Array<u32> starts;
  Array<RevertPair> reverts;
};
static void retain(const ItemBuffer* b) { b->rc++; }
static void release(const ItemBuffer* b) {
  if (--b->rc) return;
  b->~ItemBuffer();
  mem_free((void*)b, sizeof(ItemBuffer));
}

static ItemBuffer* buffer_new(u32 capacity) {
  ItemBuffer* b = IW_NEW(mem_alloc(sizeof(ItemBuffer))) ItemBuffer{1, {}, {}, {}};
  b->items.reserve(capacity);
  return b;
}

// ------------------------------------------------------------------------------------------
// Stacks

struct TakenEvent;

// The entries buf->items[0, length) followed by last when has_last. events counts the entries
// that hold a selection. The newest entry stays inline, so joining a keystroke into it neither
// copies nor grows the shared buffer.
struct UndoStack {
  Ref<ItemBuffer> buf;
  u32 length = 0;
  u32 events = 0;
  bool has_last = false;
  UndoEntry last;

  u32 size() const { return length + (has_last ? 1 : 0); }
  const UndoEntry& at(u32 i) const { return i < length ? buf->items[i] : last; }

  // Event starts among this stack's buffered entries.
  u32 buffered_starts() const {
    u32 lo = 0, hi = buf ? buf->starts.len : 0;
    while (lo < hi) {
      u32 mid = (lo + hi) / 2;
      if (buf->starts[mid] < length) lo = mid + 1;
      else hi = mid;
    }
    return lo;
  }
  // Index of the first entry of event k, 0 being the oldest (k < events).
  u32 event_start(u32 k) const {
    u32 buffered = buffered_starts();
    return k < buffered ? buf->starts[k] : length;
  }

  // A buffer holding this stack's buffered entries with their starts and pairs.
  Ref<ItemBuffer> buffered_copy() const {
    ItemBuffer* b = buffer_new(length + 16);
    for (u32 i = 0; i < length; i++) b->items.push(buf->items[i]);
    if (buf) {
      b->starts.append(buf->starts.data, buffered_starts());
      for (const RevertPair& p : buf->reverts)
        if (p.revert < length) b->reverts.push(p);
    }
    return Ref<ItemBuffer>::adopt(b);
  }

  void push(UndoEntry e) {
    if (has_last) {
      if (!buf || buf->items.len != length) buf = buffered_copy();
      if (last.selection) buf->starts.push(length);
      buf->items.push(move(last));
      length++;
    }
    last = move(e);
    has_last = true;
  }

  // Joins e into the newest entry when e continues that entry's event.
  bool join_newest(const UndoEntry& e) {
    UndoEntry joined;
    if (size() == 0 || !join_entries(at(size() - 1), e, &joined)) return false;
    if (!has_last) length--;  // the buffered entry stays for the stacks that share it
    last = move(joined);
    has_last = true;
    return true;
  }

  // This stack with the inverses of tr's steps on top. With a selection they start a new event,
  // without one they join the newest event. Past the depth (and the slack) the oldest events go.
  UndoStack recorded(const Transform& tr, BookmarkRef selection, const HistoryConfig& config) const {
    UndoStack r = *this;
    for (u32 i = 0; i < tr.steps.len; i++) {
      UndoEntry e;
      e.map = tr.mapping.maps[i];
      e.inverse = tr.steps[i].invert(tr.docs[i].get());
      if (i == 0 && selection) {
        e.selection = move(selection);
        r.events++;
      }
      if (!r.join_newest(e)) r.push(move(e));
    }
    if (r.events > config.depth + kTrimSlack) return r.trimmed(r.events - config.depth);
    return r;
  }

  // This stack with the maps of changes kept out of the history on top, so the inverses below can
  // be mapped over them. An empty stack has nothing to map.
  UndoStack record_maps(const Mapping& maps) const {
    UndoStack r = *this;
    if (events == 0) return r;
    for (const StepMap& m : maps.maps) {
      UndoEntry e;
      e.map = m;
      r.push(move(e));
    }
    return r;
  }

  // This stack without its oldest n events, in a buffer of its own. When there is no event to cut
  // at (n not below events, as with depth 0) every entry is kept.
  UndoStack trimmed(u32 n) const {
#ifdef IW_TEST_HISTORY_TRIM
    IW_TEST_HISTORY_TRIM();
#endif
    u32 cut = n < events ? event_start(n) : 0;
    UndoStack r;
    r.length = size() - cut;
    ItemBuffer* b = buffer_new(r.length + 16);
    r.buf = Ref<ItemBuffer>::adopt(b);
    for (u32 i = cut; i < size(); i++) {
      if (at(i).selection) b->starts.push(i - cut);
      b->items.push(at(i));
    }
    if (buf)
      for (const RevertPair& p : buf->reverts)
        if (p.change >= cut && p.revert < length) b->reverts.push(RevertPair{p.change - cut, p.revert - cut});
    r.events = b->starts.len;
    return r;
  }

  // The maps of the entries [from, to); a revert entry mirrors its change when both are in range.
  Mapping rebase_mapping(u32 from, u32 to) const {
    Mapping mapping;
    for (u32 i = from; i < to; i++) mapping.append_map(at(i).map);
    if (buf)
      for (const RevertPair& p : buf->reverts)
        if (p.change >= from && p.revert < to && p.revert < length) mapping.set_mirror(p.revert - from, p.change - from);
    return mapping;
  }

  bool take_event(const EditorState& state, TakenEvent* out) const;
};

struct TakenEvent {
  Transaction tr;
  Bookmark selection;
  UndoStack rest;
};

struct PosRange {
  i32 from;
  i32 to;
};

// Portion of a pure-deletion interval deleted by an earlier map that has a future mirror; it
// sleeps until the mirror restores those bytes and wakes up at the restored positions.
struct HibernatedRange {
  u32 wakeup;
  u32 edit;
  i32 into_from;
  i32 into_to;
};

static bool is_pure_deletion(const Step& s) {
  if (!s || s.kind() != StepKind::Replace) return false;
  const StepData& d = *s.d;
  return !d.structure && d.from < d.to && d.slice.content.empty() && d.slice.open_start == 0 && d.slice.open_end == 0;
}

// Maps the surviving sub-ranges of a pure deletion [from, to) across view, splitting around
// insertions and non-mirrored replacements so remote edits inside a merged typing run survive.
static void map_pure_deletion(i32 from, i32 to, const MapView& view, Array<PosRange>& out) {
  out.clear();
  if (from >= to) return;
  Array<PosRange> ranges;
  Array<PosRange> next;
  Array<HibernatedRange> hibernated;
  ranges.push(PosRange{from, to});

  for (u32 k = view.from; k < view.to; k++) {
    const StepMap& m = view.maps[k];
    bool has_wakeup = false;
    bool has_future_wakeup = false;
    for (const HibernatedRange& h : hibernated) {
      if (h.wakeup == k) has_wakeup = true;
      else if (h.wakeup > k) has_future_wakeup = true;
    }
    if (ranges.len == 0 && !has_wakeup) {
      if (!has_future_wakeup) break;
      continue;
    }
    if (m.count == 0 && !has_wakeup) continue;

    i32 partner = view.get_mirror(k);
    bool has_future_mirror = partner > (i32)k && partner < (i32)view.to;
    next.clear();

    for (const PosRange& r : ranges) {
      i32 cur = r.from;
      i32 drift = 0;
      for (u32 j = 0; j < m.count; j++) {
        i32 first = m.ranges[j * 3], removed = m.ranges[j * 3 + 1], added = m.ranges[j * 3 + 2];
        i32 last = first + removed;
        if (last <= cur) {
          drift += added - removed;
          continue;
        }
        if (first >= r.to) break;
        if (cur < first) next.push(PosRange{cur + drift, first + drift});
        i32 ov_a = max(cur, first);
        i32 ov_b = min(r.to, last);
        if (ov_a < ov_b && has_future_mirror)
          hibernated.push(HibernatedRange{(u32)partner, j, ov_a - first, ov_b - first});
        drift += added - removed;
        if (last > cur) cur = last;
      }
      if (cur < r.to) next.push(PosRange{cur + drift, r.to + drift});
    }

    if (has_wakeup) {
      for (const HibernatedRange& h : hibernated) {
        if (h.wakeup != k || h.edit >= m.count) continue;
        i32 base = m.ranges[h.edit * 3];
        for (u32 t = 0; t < h.edit; t++) base += m.ranges[t * 3 + 2] - m.ranges[t * 3 + 1];
        i32 limit = base + m.ranges[h.edit * 3 + 2];
        i32 rec_from = base + h.into_from;
        i32 rec_to = min(base + h.into_to, limit);
        if (rec_from < rec_to) next.push(PosRange{rec_from, rec_to});
      }
    }

    // Insertion sort and coalesce adjacent/overlapping ranges.
    for (u32 a = 1; a < next.len; a++) {
      PosRange key = next[a];
      u32 b = a;
      while (b > 0 && (next[b - 1].from > key.from || (next[b - 1].from == key.from && next[b - 1].to > key.to))) {
        next[b] = next[b - 1];
        b--;
      }
      next[b] = key;
    }
    u32 merged = 0;
    for (u32 a = 0; a < next.len; a++) {
      if (merged > 0 && next[merged - 1].to >= next[a].from)
        next[merged - 1].to = max(next[merged - 1].to, next[a].to);
      else next[merged++] = next[a];
    }
    next.len = merged;

    Array<PosRange> tmp = move(ranges);
    ranges = move(next);
    next = move(tmp);
  }
  out = move(ranges);
}

// Reverts the newest event on state: the transaction, the selection to restore and the stack
// without the event. Inverses newer than every map-only entry apply as they are. Older ones were
// recorded before changes kept out of the history: each is mapped over the maps after it first,
// and the rest of the stack keeps the event's maps followed by the maps of the inverses applied
// (paired with the changes they revert), so the events below can be mapped over this one in turn.
bool UndoStack::take_event(const EditorState& state, TakenEvent* out) const {
  if (events == 0) return false;
  u32 start = event_start(events - 1);
  const UndoEntry& first = at(start);
  if (!first.inverse) return false;
  u32 tail = size();  // after the newest map-only entry, or start
  while (tail > start && at(tail - 1).inverse) tail--;
  Transaction tr = state.tr();
  for (u32 i = size(); i-- > tail;) tr.maybe_step(at(i).inverse);
  UndoStack rest;
  rest.events = events - 1;
  if (tail == start) {
    out->selection = first.selection->bm.clone();
    rest.buf = buf;
    rest.length = start;
  } else {
    // A map-only entry follows the event's first entry, so that one is buffered (start < length).
    Mapping mapping = rebase_mapping(start, tail);
    ItemBuffer* b = buffer_new(tail + 16);
    rest.buf = Ref<ItemBuffer>::adopt(b);
    for (u32 i = 0; i < start; i++) b->items.push(at(i));
    for (u32 i = start; i < tail; i++) {
      UndoEntry e;
      e.map = at(i).map;
      b->items.push(move(e));
    }
    b->starts.append(buf->starts.data, events - 1);
    for (const RevertPair& p : buf->reverts)
      if (p.revert < tail && p.revert < length) b->reverts.push(p);
    Array<PosRange> ranges;
    for (u32 i = tail; i-- > start;) {
      const Step& inverse = at(i).inverse;
      if (!inverse) continue;
      MapView view = mapping.view(i + 1 - start);
      if (is_pure_deletion(inverse) && view.from < view.to) {
        map_pure_deletion(inverse.d->from, inverse.d->to, view, ranges);
        if (ranges.len == 0) continue;
        bool all_ok = true;
        if (ranges.len > 1) {
          NodeRef trial = tr.doc;
          for (u32 k = ranges.len; k-- > 0;) {
            StepResult res = replace_step(ranges[k].from, ranges[k].to, DocSlice{}).apply(trial.get());
            if (!res.ok()) {
              all_ok = false;
              break;
            }
            trial = move(res.doc);
          }
        }
        if (all_ok) {
          bool applied_any = false;
          for (u32 k = ranges.len; k-- > 0;) {
            Step sub = replace_step(ranges[k].from, ranges[k].to, DocSlice{});
            if (!tr.maybe_step(sub).ok()) {
              all_ok = false;
              break;
            }
            applied_any = true;
            const StepMap& applied = tr.mapping.maps.last();
            if (ranges.len == 1) {
              mapping.append_map(applied, (i32)(i - start));
              b->reverts.push(RevertPair{i, b->items.len});
            } else {
              mapping.append_map(applied);
            }
            UndoEntry e;
            e.map = applied;
            b->items.push(move(e));
          }
          if (all_ok || applied_any) continue;
        }
      }
      Step step = inverse.map(view);
      if (!step || !tr.maybe_step(step).ok()) continue;
      const StepMap& applied = tr.mapping.maps.last();
      mapping.append_map(applied, (i32)(i - start));
      b->reverts.push(RevertPair{i, b->items.len});
      UndoEntry e;
      e.map = applied;
      b->items.push(move(e));
    }
    out->selection = first.selection->bm.map(mapping.view(0));
    rest.length = b->items.len;
  }
  out->tr = move(tr);
  out->rest = move(rest);
  return true;
}

// ------------------------------------------------------------------------------------------
// History state

// A range the newest recorded change touched, in the document after it.
struct EditSpan {
  i32 from, to;
};

// The newest change the history recorded; it decides whether the next change joins its event.
struct LastChange {
  EditSpan spans[2] = {};
  i32 span_count = -1;  // -1: none, so the next change starts a new event
  i64 time = 0;         // 0: none, likewise
  i64 composition = 0;
  bool has_composition = false;
};

struct HistoryState : RcObject {
  UndoStack undo_stack;
  UndoStack redo_stack;
  LastChange last;
};

static void history_destroy(const RcObject* o) {
  const HistoryState* h = (const HistoryState*)o;
  h->~HistoryState();
  mem_free((void*)h, sizeof(HistoryState));
}

static HistoryState* history_new() {
  HistoryState* h = IW_NEW(mem_alloc(sizeof(HistoryState))) HistoryState();
  h->destroy = history_destroy;
  return h;
}

// The ranges of the newest map in mapping that changed anything.
static void record_spans(LastChange& last, const Mapping& mapping) {
  last.span_count = 0;
  for (u32 i = mapping.maps.len; i-- > 0 && last.span_count == 0;)
    mapping.maps[i].for_each([&](i32, i32, i32 from, i32 to) {
      if (last.span_count < 2) last.spans[last.span_count++] = EditSpan{from, to};
    });
}

// The spans of prev mapped through mapping into out; spans that collapse are dropped.
static void map_spans(const LastChange& prev, const Mapping& mapping, LastChange* out) {
  out->span_count = prev.span_count < 0 ? -1 : 0;
  for (i32 i = 0; i < prev.span_count; i++) {
    i32 from = mapping.map(prev.spans[i].from, 1), to = mapping.map(prev.spans[i].to, -1);
    if (from <= to) out->spans[out->span_count++] = EditSpan{from, to};
  }
}

// Whether the first map of tr changes a range that touches a span of the last change.
static bool touches_spans(const LastChange& last, const Transaction& tr) {
  bool touches = false;
  tr.mapping.maps[0].for_each([&](i32 start, i32 end, i32, i32) {
    for (i32 i = 0; i < last.span_count; i++)
      if (start <= last.spans[i].to && end >= last.spans[i].from) touches = true;
  });
  return touches;
}

static bool kept_out(const Transaction* tr) {
  const MetaValue* v = tr ? tr->get_meta(&kMetaAddToHistory) : nullptr;
  return v && v->set && v->num == 0;
}

enum class ChangeGroup : u8 { MapsOnly, JoinEvent, NewEvent };

// Where a change goes (tr has steps; root is the transaction it was appended to). Maps only when
// either keeps it out of the history. It joins the newest event when appended, within the same
// composition, or when it comes soon after the last change and touches it.
static ChangeGroup classify_change(const LastChange& last, const Transaction& tr, const Transaction* root, u32 new_group_delay) {
  if (kept_out(&tr) || kept_out(root)) return ChangeGroup::MapsOnly;
  if (last.time == 0) return ChangeGroup::NewEvent;
  if (root) return ChangeGroup::JoinEvent;
  const MetaValue* comp = tr.get_meta(&kMetaComposition);
  if (comp && last.has_composition && last.composition == comp->num) return ChangeGroup::JoinEvent;
  if (last.time < (i64)tr.time - (i64)new_group_delay) return ChangeGroup::NewEvent;
  return touches_spans(last, tr) ? ChangeGroup::JoinEvent : ChangeGroup::NewEvent;
}

static RcRef history_apply(const Plugin* plugin, const Transaction& tr, const RcObject* value, const EditorState& old_state,
                           const EditorState&) {
  const HistoryConfig& config = *(const HistoryConfig*)plugin->spec.data;
  if (const MetaValue* own = tr.get_meta(&kHistoryMeta)) return own->obj;
  const HistoryState* prev = (const HistoryState*)value;
  RcRef reset;
  if (tr.meta_num(&kMetaCloseHistory)) {
    // The stacks stay; forgetting the last change makes the next one start an event.
    HistoryState* h = history_new();
    h->undo_stack = prev->undo_stack;
    h->redo_stack = prev->redo_stack;
    reset = RcRef::adopt(h);
    prev = h;
  }
  if (tr.steps.len == 0) return reset ? reset : RcRef(value);
  const MetaValue* root_meta = tr.get_meta(&kMetaAppended);
  const Transaction* root = root_meta ? (const Transaction*)root_meta->ptr : nullptr;
  HistoryState* h = history_new();
  RcRef next = RcRef::adopt(h);
  h->last = prev->last;
  if (const MetaValue* reverted = root ? root->get_meta(&kHistoryMeta) : nullptr) {
    // A change appended to an undo (redo) belongs to the event that moved to the redo (undo) stack.
    if (reverted->num) {
      h->undo_stack = prev->undo_stack.recorded(tr, BookmarkRef(), config);
      h->redo_stack = prev->redo_stack;
      record_spans(h->last, tr.mapping);
    } else {
      h->undo_stack = prev->undo_stack;
      h->redo_stack = prev->redo_stack.recorded(tr, BookmarkRef(), config);
      h->last.span_count = -1;
    }
    return next;
  }
  ChangeGroup group = classify_change(prev->last, tr, root, config.new_group_delay);
  if (group == ChangeGroup::MapsOnly) {
    h->undo_stack = prev->undo_stack.record_maps(tr.mapping);
    h->redo_stack = prev->redo_stack.record_maps(tr.mapping);
    map_spans(prev->last, tr.mapping, &h->last);
    return next;
  }
  BookmarkRef selection;
  if (group == ChangeGroup::NewEvent) selection = bookmark_box(old_state.selection.bookmark());
  h->undo_stack = prev->undo_stack.recorded(tr, move(selection), config);  // and the redo stack stays empty
  if (root) map_spans(prev->last, tr.mapping, &h->last);
  else record_spans(h->last, tr.mapping);
  if (!root) h->last.time = (i64)tr.time;
  if (const MetaValue* comp = tr.get_meta(&kMetaComposition)) {
    h->last.composition = comp->num;
    h->last.has_composition = true;
  }
  return next;
}

static RcRef history_init(const Plugin*, const StateInit&, const EditorState&) { return RcRef::adopt(history_new()); }

// ------------------------------------------------------------------------------------------
// Commands

static const HistoryState* history_of(const EditorState& state, const HistoryConfig** config) {
  const Plugin* plugin = state.config->plugin_by_key(&kHistoryKey);
  if (!plugin) return nullptr;
  if (config) *config = (const HistoryConfig*)plugin->spec.data;
  return (const HistoryState*)state.field(&kHistoryKey);
}

bool cmd::history(const Command& self, const EditorState& state, const DispatchFn* dispatch, ViewLike*) {
  bool redo = self.a != 0;
  const HistoryConfig* config = nullptr;
  const HistoryState* hist = history_of(state, &config);
  if (!hist) return false;
  const UndoStack& from = redo ? hist->redo_stack : hist->undo_stack;
  const UndoStack& onto = redo ? hist->undo_stack : hist->redo_stack;
  if (from.events == 0) return false;
  if (!dispatch) return true;
  TakenEvent taken;
  if (!from.take_event(state, &taken)) return false;
  Selection selection = taken.selection.resolve(taken.tr.doc.get());
  UndoStack moved = onto.recorded(taken.tr, bookmark_box(state.selection.bookmark()), *config);
  HistoryState* h = history_new();
  RcRef next = RcRef::adopt(h);
  h->undo_stack = redo ? move(moved) : move(taken.rest);
  h->redo_stack = redo ? move(taken.rest) : move(moved);
  Transaction& tr = taken.tr;
  tr.set_selection(selection);
  tr.set_meta_obj(&kHistoryMeta, move(next));
  tr.set_meta(&kHistoryMeta, redo ? 1 : 0);
  tr.scroll_into_view();
  (*dispatch)(tr);
  return true;
}

Transaction& close_history(Transaction& tr) { return tr.set_meta(&kMetaCloseHistory, 1); }

u32 undo_depth(const EditorState& state) {
  const HistoryState* h = history_of(state, nullptr);
  return h ? h->undo_stack.events : 0;
}

u32 redo_depth(const EditorState& state) {
  const HistoryState* h = history_of(state, nullptr);
  return h ? h->redo_stack.events : 0;
}

HistoryMemory history_memory(const EditorState& state) {
  HistoryMemory m;
  const HistoryState* h = history_of(state, nullptr);
  if (!h) return m;
  const UndoStack* stacks[2] = {&h->undo_stack, &h->redo_stack};
  for (const UndoStack* s : stacks) {
    m.items += s->size();
    m.item_bytes += sizeof(UndoEntry);  // the inline entry
    if (const ItemBuffer* b = s->buf.get())
      m.item_bytes += sizeof(ItemBuffer) + (u64)b->items.cap * sizeof(UndoEntry) + (u64)b->starts.cap * sizeof(u32) +
                      (u64)b->reverts.cap * sizeof(RevertPair);
    for (u32 i = 0; i < s->size(); i++)
      if (s->at(i).inverse) m.step_bytes += sizeof(StepData);
  }
  return m;
}

// ------------------------------------------------------------------------------------------
// Plugin

static const KeyBinding kHistoryBindings[] = {
    {"Mod-z", undo()},
    {"Mod-Shift-z", redo()},
    {"Mod-y", redo()},
};

PluginRef history_plugin(const HistoryOptions& options) {
  HistoryConfig* config = heap_new<HistoryConfig>(HistoryConfig{options.depth, options.new_group_delay});
  PluginRef keys = keymap_plugin({kHistoryBindings, 3}, {.name = "history-keymap", .edit_only = true});
  PluginSpec spec{.name = "history", .key = &kHistoryKey};
  spec.plugins = {&keys, 1};
  spec.state.init = history_init;
  spec.state.apply = history_apply;
  static const NamedCommand kCommands[] = {{"undo", undo()}, {"redo", redo()}};
  spec.commands = {kCommands, 2};
  spec.data = config;
  spec.destroy_data = [](void* d) { heap_delete((HistoryConfig*)d); };
  return plugin_create(spec);
}

}  // namespace iw::model
