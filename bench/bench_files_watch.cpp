// bench_files_watch: the Files model (apps/files) on a folder of 100,000 files held in memory, as
// tests/test_files.cpp's files_watch_modified_in_place builds it (no disk, no listing, no window).
//   files_watch_deliver_1, files_watch_deliver_1000: one watch delivery of 1 or 1,000 files saved
//     over (an editor saves a.txt: Removed a.txt, then Added a.txt, in one batch), so the folder
//     keeps its 100,000 rows. Saved: item50000.txt, or every 100th file from item00050.txt to
//     item99950.txt.
//   files_watch_deliver_cut_1, files_watch_deliver_cut_1000: the same with all 100,000 rows cut
//     first (Ctrl+A, Ctrl+X, outside the timing).
//   files_cut_all_100000: Ctrl+A, then Ctrl+X on the 100,000 rows (the cut marking).
// Timed: the delivery (files::on_change) or the two commands only.
// Each delivery round starts, untimed, from the same state: a new view of the folder (the last one
// closed), marked cut for the cut rows, that has had the same files saved over once (so its name
// index and watcher entries exist, as after any earlier change). A new view each round because
// every delivery copies the files it saves into the view's watcher entries, which only grow: past
// 16 MB of them the model lists the folder again from disk.
// The clipboard is the bench's own (in memory), never the system's.
// Counted per round: cut_rows, the rows marked cut after it; cut_set_ops, the inserts into and
// lookups in the cut names a cut marking makes (IW_TEST_FILES_CUT_COMPARE, as the tests count them).
// On the reserved reference machine: build.bat bench, then build\release\bench\bench_files_watch.exe
// for the five rows, or with --filter files_watch_deliver_cut_1000 for one (--filter matches part of
// a name: files_watch_deliver_cut_1 runs both cut delivery rows).
#include "harness.h"

static unsigned long long g_cut_set_ops;
#define IW_TEST_FILES_CUT_COMPARE() (++g_cut_set_ops)

// Implementation files first (unity build): the cases call the model's internal functions
// (on_change, view_close, mark_cut_view). The UI stack goes before the files layer, which includes
// windows.h, as in tests/tests.cpp.
#include "unity_ui.inc"
#include "platform/fs.cpp"
#include "../apps/files/model.cpp"
#include "../apps/files/folder_path.cpp"

// No platform layer here (no window, no message loop): the two platform functions the files layer
// calls, as no-ops.
void iw::platform::post(iw::Fn<void()>) {}
iw::Str iw::platform::known_folder(iw::Arena&, iw::platform::Folder) { return {}; }

using namespace iw;
using namespace iw::bench;

namespace {

constexpr u32 kRows = 100000;
// What the warm-up and the timed delivery add to the size of each file saved over.
constexpr u64 kWarmGrowth = 1000000, kTimedGrowth = 2000000;

// The clipboard's file list as the model writes it (each path followed by a 0 byte), and the change
// count that another app's copy moves too.
struct Clipboard {
  String paths;
  u32 count = 0;
  bool cut = false;
  u64 seq = 1;
  void replace() {  // another app copies text
    paths.clear();
    count = 0;
    cut = false;
    seq++;
  }
};

files::Host host_of(Clipboard* c) {
  files::Host h;
  h.now = [] { return time_ns(); };
  h.clipboard_write = [c](Slice<const Str> paths, bool cut) {
    c->paths.clear();
    for (Str p : paths) {
      c->paths.append(p);
      c->paths.append('\0');
    }
    c->count = (u32)paths.len;
    c->cut = cut;
    c->seq++;
    return true;
  };
  h.clipboard_has_files = [c] { return c->count > 0; };
  h.clipboard_change_count = [c] { return c->seq; };
  return h;
}

// The model with one tab on the folder Studio: item00000.txt to item99999.txt, sizes 1 to 100,000,
// sorted by name. The model frees the tab and its view.
struct Bed {
  Array<fs::Entry> entries;
  Array<char> names;  // 16 bytes per name
  Clipboard clip;
  files::Model m;
  files::FolderView* v = nullptr;

  Bed() {
    entries.resize(kRows);
    names.resize(kRows * 16);
    for (u32 i = 0; i < kRows; i++) {
      char* name = names.data + 16 * i;
      int len = snprintf(name, 16, "item%05u.txt", i);
      entries[i] = {.name_ptr = name, .name_len = (u32)len, .size = i + 1};
    }
    files::model_init(&m, host_of(&clip));
    m.row_h = 20;
    m.list_h = 200;
    m.tabs.push(heap_new<files::Tab>());
  }

  // A new view of the folder in the tab (the last one closed), item90000.txt at the top, 5 pixels up.
  void fresh() {
    files::Tab* t = m.tabs[0];
    if (t->view) files::view_close(&m, t->view);
    v = t->view = heap_new<files::FolderView>();
    v->m = &m;
    v->tab = t;
    v->path.append("Studio");
    v->phase = files::Phase::Done;
    v->marks.resize(kRows);
    for (u32 i = 0; i < kRows; i++) {
      v->items.push(&entries[i]);
      v->view.push(i);
    }
    v->unfiltered = kRows;
    files::set_scroll(v, 90000 * 20 + 5);
  }

  // The rows still show the 100,000 files in name order.
  bool in_order() const {
    if (v->count() != kRows) return false;
    for (u32 r = 0; r < kRows; r++)
      if (v->row(r)->name() != entries[r].name()) return false;
    return true;
  }

  u32 cut_rows() const {
    u32 n = 0;
    for (u32 r = 0; r < v->count(); r++) n += (v->row_marks(r) & files::MarkCut) != 0;
    return n;
  }
};

// One delivery of k files saved over in a folder of 100,000, every (100,000 / k)th file from the
// middle of its stretch; with cut, all the rows are cut first.
void deliver(Bench& b, u32 k, bool cut) {
  Bed bed;
  Array<u32> saved;
  Array<fs::Change> warm, timed;
  for (u32 j = 0; j < k; j++) {
    u32 i = kRows / k * j + kRows / k / 2;
    saved.push(i);
    const fs::Entry& e = bed.entries[i];
    fs::Change gone{.kind = fs::ChangeKind::Removed, .entry = {.name_ptr = e.name_ptr, .name_len = e.name_len}};
    fs::Change back{.kind = fs::ChangeKind::Added, .entry = e};
    back.entry.size = e.size + kWarmGrowth;
    warm.push(gone);
    warm.push(back);
    back.entry.size = e.size + kTimedGrowth;
    timed.push(gone);
    timed.push(back);
  }
  if (cut) {
    bed.fresh();
    files::select_all(&bed.m);
    files::copy_selection(&bed.m, true);
    files::click_empty(&bed.m);
  }
  b.metric("rows", kRows);
  b.metric("saved", k);
  b.run(steps(
      [&] {
        bed.fresh();
        if (cut) files::mark_cut_view(&bed.m, bed.v);  // as a listing of the folder completes
        files::on_change(bed.v, {warm.data, warm.len});
        g_cut_set_ops = 0;
      },
      [&] { files::on_change(bed.v, {timed.data, timed.len}); },
      [&] {
        bool ordered = bed.in_order(), sizes = true;
        if (ordered)  // with rows lost, row(i) would read past them (unchecked in release)
          for (u32 i : saved) sizes &= bed.v->row(i)->size == bed.entries[i].size + kTimedGrowth;
        // Cut: #7's fix keeps all kRows marked, and kRows - k passes too for the A/B's base
        // (6b16b594), which unmarks the k files saved over.
        u32 cut_now = bed.cut_rows();
        b.require_work(ordered && sizes && (cut ? cut_now >= kRows - k : cut_now == 0),
                       "the rows lost a file, their order, a saved file's new size or their cut marks");
        b.count("cut_rows", cut_now);
        b.count("cut_set_ops", (f64)g_cut_set_ops);
      }));
}

}  // namespace

BENCH(files_watch_deliver_1) { deliver(b, 1, false); }
BENCH(files_watch_deliver_1000) { deliver(b, 1000, false); }
BENCH(files_watch_deliver_cut_1) { deliver(b, 1, true); }
BENCH(files_watch_deliver_cut_1000) { deliver(b, 1000, true); }

// Ctrl+A, then Ctrl+X on the 100,000 rows of a folder with nothing selected or cut (another app
// copied in between: the window's focus check drops the last round's cut).
BENCH(files_cut_all_100000) {
  Bed bed;
  bed.fresh();
  files::select_all(&bed.m);  // the cursor goes to the first row, where every round finds it
  files::click_empty(&bed.m);
  b.metric("rows", kRows);
  b.run(steps(
      [&] {
        if (bed.m.cut_paths.len) {
          bed.clip.replace();
          files::clipboard_check(&bed.m);
        }
        files::click_empty(&bed.m);
        g_cut_set_ops = 0;
      },
      [&] {
        files::select_all(&bed.m);
        files::copy_selection(&bed.m, true);
      },
      [&] {
        u32 cut = bed.cut_rows();
        b.require_work(bed.in_order() && cut == kRows && bed.clip.count == kRows && bed.clip.cut,
                       "the rows lost a file or their order, are not all cut, or the clipboard does not hold the 100,000 cut");
        b.count("cut_rows", cut);
        b.count("cut_set_ops", (f64)g_cut_set_ops);
      }));
}
