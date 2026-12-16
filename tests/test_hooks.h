#pragma once
// Counting hooks inside the implementations, for the tests only (shipped binaries never define them).
// Every test translation unit (tests/tests*.cpp) includes this file first, before any other header:
// base/hash.h tests IW_TEST_HASH_SLOT when HashMap is defined, so a unit that included it earlier would
// instantiate a different HashMap and the linker would keep either one. tests.cpp defines the
// variables; any unit can read them (EXPECT_EQ(iw_test_anim_deadline_walks - walks, 1u)).
namespace iw::fs { struct Op; }
namespace iw::test_base { void pool_waiting_for_helper(); }

// An impossible virtual stack exercises native thread creation refusal on the calling thread.
inline thread_local bool iw_test_refuse_thread;
#define IW_TEST_THREAD_RESERVE (iw_test_refuse_thread ? SIZE_MAX : 0)

namespace gallery::art { class SceneCancel; }
namespace gallery::test_art { void block_row(const art::SceneCancel& cancel); }
#define IW_TEST_ART_BLOCK_ROW(cancel) ::gallery::test_art::block_row(cancel)

extern thread_local unsigned long long iw_test_line_segment_visits;
extern thread_local unsigned iw_test_native_face_lookups;
#ifdef _WIN32
extern thread_local unsigned iw_test_native_files_released, iw_test_native_loader_refs;
#endif
extern thread_local unsigned long long iw_test_anim_deadline_walks;
extern thread_local unsigned iw_test_gutter_width_checks, iw_test_gutter_row_inspections;
extern thread_local const void* iw_test_layout_row_parent;
extern thread_local unsigned iw_test_layout_row_visits;
extern thread_local unsigned iw_test_query_width_settlements;
extern thread_local unsigned long long iw_test_ink_lines;
extern thread_local unsigned long long iw_test_positioned_admissions;
extern thread_local unsigned long long iw_test_paint_update_visits;
extern thread_local unsigned long long iw_test_paint_frames;
extern thread_local unsigned long long iw_test_scrollbar_parts;
extern thread_local unsigned iw_test_glyph_mappings;
extern thread_local unsigned iw_test_scroll_move_bars;  // scrollbar rects the last pixel move damaged
extern thread_local unsigned iw_test_fade_group_visits;
extern thread_local unsigned iw_test_group_policy_visits;
extern thread_local unsigned iw_test_paint_index_bounds;
extern thread_local unsigned iw_test_paint_child_contributions;
extern thread_local unsigned long long iw_test_ellipse_pixels, iw_test_ellipse_steps;
extern thread_local unsigned long long iw_test_clear_slots;
extern thread_local unsigned long long iw_test_hit_walks;
extern thread_local unsigned iw_test_hit_checks, iw_test_hit_stores;
extern thread_local unsigned long long iw_test_shown_slots;
extern thread_local const void* iw_test_shown_map;
extern thread_local unsigned iw_test_edit_probes;
// Command palette candidates ranked, and the folded bytes its substring matcher compared.
extern thread_local unsigned long long iw_test_command_candidates, iw_test_command_byte_comparisons;
extern thread_local unsigned iw_test_owns_ids;
extern thread_local unsigned iw_test_library_node_misuses;  // element modifiers refused on a component node
extern thread_local unsigned long long iw_test_utf8_decodes;
extern thread_local unsigned iw_test_style_memo_probes, iw_test_style_memo_entries;
extern thread_local unsigned long long iw_test_dir_auto_visits;  // elements the style's dir=auto prepass visited
extern thread_local unsigned iw_test_chart_mask_builds;
extern thread_local unsigned iw_test_chart_slot_reserves;
extern thread_local unsigned long long iw_test_chart_path_points, iw_test_chart_sample_copies;
extern thread_local unsigned long long iw_test_chart_compared;
extern thread_local const void* iw_test_chart_expected_model;
extern thread_local unsigned iw_test_chart_current_picks, iw_test_chart_superseded_picks;
extern thread_local unsigned iw_test_motion_visibility, iw_test_runtime_wake_arms;
extern thread_local unsigned long long iw_test_paint_slot_grows;
extern thread_local unsigned long long iw_test_popup_visits;
extern thread_local unsigned iw_test_table_segment_visits;
extern thread_local unsigned iw_test_table_bg_checks[2], iw_test_edge_scan, iw_test_edge_clear;
extern thread_local unsigned iw_test_table_layout_paths;
extern thread_local unsigned iw_test_box_collections[2];
extern thread_local unsigned iw_test_table_paint_walks;
extern thread_local unsigned iw_test_run_route_build_steps;
extern thread_local unsigned iw_test_run_anchor_steps;
extern thread_local unsigned iw_test_grid_skip_notes;
extern thread_local unsigned iw_test_edge_owner_probes;
extern thread_local unsigned iw_test_editability_visits;
extern thread_local unsigned long long iw_test_selection_order_steps;  // sibling steps ordering selected text
extern thread_local unsigned long long iw_test_static_selection_paints;
extern thread_local unsigned long long iw_test_color_glyph_checks;
extern thread_local unsigned long long iw_test_color_plot_checks;
extern thread_local unsigned long long iw_test_positioned_probe_writes;
extern thread_local unsigned iw_test_history_trims;  // undo or redo stacks cut down to the history's depth
// The glyph whose outline extraction fails (-1: none), and the bytes a COLR page bake reads back.
extern thread_local int iw_test_refuse_mask;
extern thread_local unsigned long long iw_test_colr_readback_bytes;
// Called by profile.cpp between reading ThreadLog::count and checking ThreadLog::epoch
// (test_base.cpp opens the old count/epoch race window there), and in profile_write_chrome after
// releasing ThreadLog::lock (test_base.cpp checks that concurrent record() does not stall).
extern void (*iw_test_profile_after_count)(unsigned long long count);
extern void (*iw_test_profile_writing)();
// Called by fs.cpp when an operation starts (test_fs.cpp parks a cancellation there).
extern void (*iw_test_op_started)(iw::fs::Op*);
// Called by fs.cpp (Windows) when an operation waits for a stopped watch or a listing to close its
// folder, under the lock it waits on (test_fs.cpp lets the watcher thread or the listing go there).
extern void (*iw_test_op_waits_for_watch)();
// fs.cpp (Windows): an operation on folders we have open waits up to 2 s for our listings below them to
// let go (listings), and for the watcher thread to pause (pause) and restart (resume) our watches there.
// A rename refused while another program has something below the folder open is tried again for up to
// 2 s too, the checks after each wait included (not counted). ns replaces that bound when set
// (IwTestOpWaitBound); each wait that ran out counts. The operation's worker reads and counts, so every
// access is atomic.
struct IwTestOpWaits {
  unsigned long long ns;
  unsigned listings, pause, resume;
};
extern IwTestOpWaits iw_test_op_waits;
// fs_win32.cpp: the volume serial number and file id (a FILE_ID_INFO) and the volume device
// ("\Device\HarddiskVolume3") found for a handle, rewritten when set (test_fs.cpp: a folder that looks
// like one on a mounted copy of the disk, which keeps the ids; check_open_below takes its time or
// cancels at an identity read). The watcher thread and operations call them: set them atomically.
extern void (*iw_test_file_id)(void* handle, void* file_id_info);
extern void (*iw_test_volume_device)(void* handle, wchar_t* device, unsigned long long cap);
// fs_win32.cpp: whether a folder just opened at path (a watch's, a listing's, an operation's) is on a
// network share, rewritten when set (test_fs.cpp: a local folder that passes for one on a share).
// Called by workers and the watcher thread: set it atomically.
extern void (*iw_test_remote)(const char* path, unsigned long long len, bool* remote);
// fs_win32.cpp: called before an operation or the watcher thread looks up, by identity, whether the
// folder of a watch or listing at path is below a folder the operation takes (test_fs.cpp counts).
extern void (*iw_test_pause_lookup)(const char* path, unsigned long long len);
// fs_win32.cpp: called before an operation whose rename of the folder at path was refused (something
// below it open) waits to try it again (test_fs.cpp lets go there, or changes the folder or cancels
// meanwhile). Called by workers: set it atomically.
extern void (*iw_test_op_refused_below)(iw::fs::Op* op, const char* path, unsigned long long len);
// fs.cpp: called when an operation that waited (a conflict prompt, a rename refused for a moment)
// checks again what its undo or merge goes by, before it reads anything (test_fs.cpp counts, takes
// its time or cancels there; for an undone rename, whose check op_expected comes after this, at the
// check's first identity read: iw_test_file_id). Called by workers: set it atomically.
extern void (*iw_test_op_recheck)(iw::fs::Op* op);
// fs_win32.cpp: called under the operation's lock just before each sleep of its wait to try again a
// rename refused while something below the folder is open (test_fs.cpp counts, and cancels from
// another thread there). Called by workers: set it atomically.
extern void (*iw_test_op_refused_sleep)(iw::fs::Op* op);
// fs_win32.cpp: when set, the length of each of those waits instead of the library's (test_fs.cpp: 30
// s, which only a cancel ends sooner). Read by workers: set it atomically.
extern unsigned long long iw_test_op_refused_wait_ns;
// Called by fs.cpp instead of a trash batch when set (test_fs.cpp guards the real trash).
extern void (*iw_test_guarded_trash)(iw::fs::Op*);
// Set: fs.cpp reports no volumes (test_fs.cpp).
extern bool iw_test_empty_volumes;
// Run once by fs.cpp's listing worker before it opens or finishes a folder, or after a read of it with
// the folder still open (test_files.cpp and test_fs.cpp park it).
using IwTestListGate = void (*)();
extern IwTestListGate iw_test_next_open, iw_test_next_read, iw_test_next_done;
// Set: ui/images.cpp's pool leaves queued jobs queued (test_files.cpp). Changed under the pool mutex by
// iw_test_hold_image_queue_set (tests_gallery.cpp, next to ui/images.cpp), which wakes the workers on release.
extern bool iw_test_hold_image_queue;
void iw_test_hold_image_queue_set(bool hold);
// Reads fs::g_fs_test_post from another test translation unit (tests.cpp, next to platform/fs.cpp).
namespace iw {
template<typename Sig, decltype(sizeof(0)) Cap>
struct Fn;
}
using IwTestFsPost = void (*)(iw::Fn<void(), 32>);
IwTestFsPost iw_test_fs_get_post();
extern thread_local unsigned long long iw_test_image_plan_visits;
// Direct3D 11 frames whose upload (quads, clips, gradients) or Present1 fails next, as when the
// driver refuses it, and the presents that succeeded: counted on the thread that renders (a render
// thread's), so atomic, not thread_local (test_gpu_win32.cpp).
extern unsigned iw_test_d3d11_fail_uploads, iw_test_d3d11_fail_presents, iw_test_d3d11_presents;
// fs::save_file, on its worker, once the temporary is written and before the file is checked against
// expect and replaced: a test writes to the file there as another program would, or returns true to
// fail the save with NoSpace as a volume that fills up then (fs.cpp; test_fs.cpp).
extern bool (*iw_test_fs_save_written)();
// Set: fs::save_file's write check (os_may_write, fs_posix.cpp) sees faccessat answer EPERM, as a
// seccomp profile older than faccessat2 makes it (test_fs.cpp).
extern bool iw_test_fs_faccessat_eperm;
// Frames that polled the textures a render thread could not create and the atlas's recovery wait
// (ui/runtime.cpp: Backend::texture_failed until 0, then text::atlas_may_upload).
extern thread_local unsigned long long iw_test_texture_recovery_polls;
inline bool iw_test_take(unsigned* n) {
  for (unsigned v = __atomic_load_n(n, __ATOMIC_ACQUIRE); v;)
    if (__atomic_compare_exchange_n(n, &v, v - 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return true;
  return false;
}

#define IW_TEST_LINE_SEGMENT_VISIT() (++iw_test_line_segment_visits)
#define IW_TEST_NATIVE_FACE_LOOKUP() (++iw_test_native_face_lookups)
#ifdef _WIN32
#define IW_TEST_NATIVE_LOADER_RELEASE(files, refs) do { iw_test_native_files_released += (files); iw_test_native_loader_refs += (refs); } while (0)
#endif
// The Mac line-box rule of text layout, also on other hosts (it changes text::Font, so every unit has it).
#define IW_TEST_MAC_ASCENT 1
#define IW_TEST_ANIM_DEADLINE_WALK() (++iw_test_anim_deadline_walks)
#define IW_TEST_GUTTER_WIDTH_CHECK() (++iw_test_gutter_width_checks)
#define IW_TEST_GUTTER_ROW_INSPECTION() (++iw_test_gutter_row_inspections)
#define IW_TEST_LAYOUT_VISIT(el) do { if (iw_test_layout_row_parent && (el)->parent == iw_test_layout_row_parent) ++iw_test_layout_row_visits; } while (0)
#define IW_TEST_QUERY_WIDTH_SETTLED() (++iw_test_query_width_settlements)
#define IW_TEST_INK_LINE() (++iw_test_ink_lines)
#define IW_TEST_POSITIONED_ADMISSION() (++iw_test_positioned_admissions)
#define IW_TEST_PAINT_UPDATE_VISIT() (++iw_test_paint_update_visits)
#define IW_TEST_PAINT_FRAME_COMPLETE() (++iw_test_paint_frames)
#define IW_TEST_SCROLLBAR_PARTS() (++iw_test_scrollbar_parts)
#define IW_TEST_GLYPH_MAPPING() (++iw_test_glyph_mappings)
#define IW_TEST_SCROLL_MOVE_BARS(n) (iw_test_scroll_move_bars = (n))
#define IW_TEST_FADE_GROUP_VISIT() (++iw_test_fade_group_visits)
#define IW_TEST_GROUP_POLICY_VISIT() (++iw_test_group_policy_visits)
#define IW_TEST_PAINT_INDEX_BOUNDS() (++iw_test_paint_index_bounds)
#define IW_TEST_PAINT_CHILD_CONTRIBUTION() (++iw_test_paint_child_contributions)
#define IW_TEST_ELLIPSE_PIXEL() (++iw_test_ellipse_pixels)
#define IW_TEST_ELLIPSE_STEP() (++iw_test_ellipse_steps)
#define IW_TEST_HASH_CLEAR(slots) (iw_test_clear_slots += (slots))
#define IW_TEST_HIT_CHECK() (++iw_test_hit_checks)
#define IW_TEST_HIT_STORE() (++iw_test_hit_stores)
#define IW_TEST_HIT_WALK() (++iw_test_hit_walks)
#define IW_TEST_STYLE_MEMO_PROBE() (++iw_test_style_memo_probes)
#define IW_TEST_STYLE_MEMO_ENTRY() (++iw_test_style_memo_entries)
#define IW_TEST_DIR_AUTO_VISIT() (++iw_test_dir_auto_visits)
#define IW_TEST_HASH_SLOT(map) do { if ((map) == iw_test_shown_map) ++iw_test_shown_slots; } while (0)
struct IwTestShownScope {
  explicit IwTestShownScope(const void* map) { iw_test_shown_map = map; }
  ~IwTestShownScope() { iw_test_shown_map = nullptr; }
};
#define IW_TEST_SHOWN_MAP(map) IwTestShownScope iw_test_scope(map)
#define IW_TEST_EDIT_PROBE() (++iw_test_edit_probes)
#define IW_TEST_COMMAND_CANDIDATE() (++iw_test_command_candidates)
#define IW_TEST_COMMAND_BYTE_COMPARE() (++iw_test_command_byte_comparisons)
#define IW_TEST_OWNS_ID() (++iw_test_owns_ids)
#define IW_TEST_LIBRARY_NODE_MISUSE() (++iw_test_library_node_misuses)
#define IW_TEST_UTF8_DECODE() (++iw_test_utf8_decodes)
#define IW_TEST_EDITABILITY_VISIT() (++iw_test_editability_visits)
#define IW_TEST_SELECTION_ORDER_STEP() (++iw_test_selection_order_steps)
#define IW_TEST_STATIC_SELECTION_PAINT() (++iw_test_static_selection_paints)
#define IW_TEST_COLOR_GLYPH_CHECK() (++iw_test_color_glyph_checks)
#define IW_TEST_COLOR_PLOT_CHECK() (++iw_test_color_plot_checks)
#define IW_TEST_POSITIONED_PROBE_WRITE() (++iw_test_positioned_probe_writes)
#define IW_TEST_HISTORY_TRIM() (++iw_test_history_trims)
#define IW_TEST_MASK_ALLOWED(glyph) ((glyph) != iw_test_refuse_mask)
#define IW_TEST_COLR_READBACK(bytes) (iw_test_colr_readback_bytes += (bytes))
#define IW_TEST_CHART_PICK(model) do { if (iw_test_chart_expected_model) \
  ++((model) == iw_test_chart_expected_model ? iw_test_chart_current_picks : iw_test_chart_superseded_picks); } while (0)
#define IW_TEST_CHART_COMPARE(n) (iw_test_chart_compared += (n))
#define IW_TEST_CHART_POINTS(n) (iw_test_chart_path_points += (n))
#define IW_TEST_CHART_SNAPSHOT(n) (iw_test_chart_sample_copies += (n))
#define IW_TEST_CHART_MASK_BUILD() (++iw_test_chart_mask_builds)
#define IW_TEST_CHART_SLOT_RESERVE() (++iw_test_chart_slot_reserves)
#define IW_TEST_MOTION_VISIBILITY() (++iw_test_motion_visibility)
#define IW_TEST_RUNTIME_WAKE_ARM() (++iw_test_runtime_wake_arms)
#define IW_TEST_PAINT_SLOT_GROW() (++iw_test_paint_slot_grows)
#define IW_TEST_POPUP_VISIT() (++iw_test_popup_visits)
#define IW_TEST_BOX_COLLECTION(el) (++iw_test_box_collections[(el)->first == nullptr])
#define IW_TEST_TABLE_LAYOUT_PATH() (++iw_test_table_layout_paths)
#define IW_TEST_TABLE_PAINT_WALK() (++iw_test_table_paint_walks)
#define IW_TEST_RUN_ROUTE_BUILD_STEP() (++iw_test_run_route_build_steps)
#define IW_TEST_RUN_ANCHOR_STEP() (++iw_test_run_anchor_steps)
#define IW_TEST_GRID_SKIP_NOTE() (++iw_test_grid_skip_notes)
#define IW_TEST_EDGE_OWNER_PROBE() (++iw_test_edge_owner_probes)
#define IW_TEST_TABLE_SEGMENT_VISIT() (++iw_test_table_segment_visits)
#define IW_TEST_TABLE_BG_CHECK(column) (++iw_test_table_bg_checks[column])
#define IW_TEST_TABLE_EDGE_SCAN(n) (iw_test_edge_scan += (n))
#define IW_TEST_TABLE_EDGE_CLEAR(n) (iw_test_edge_clear += (n))
#define IW_TEST_POOL_WAITING() ::iw::test_base::pool_waiting_for_helper()
#define IW_TEST_PROFILE_AFTER_COUNT(count)                                                                                       \
  do {                                                                                                                           \
    if (iw_test_profile_after_count) iw_test_profile_after_count(count);                                                         \
  } while (0)
#define IW_TEST_PROFILE_WRITING()                                                                                                \
  do {                                                                                                                           \
    if (iw_test_profile_writing) iw_test_profile_writing();                                                                      \
  } while (0)
#define IW_TEST_FS_OP_STARTED(op) do { if (iw_test_op_started) iw_test_op_started(op); } while (0)
#define IW_TEST_FS_OP_WAITS_FOR_WATCH() do { if (iw_test_op_waits_for_watch) iw_test_op_waits_for_watch(); } while (0)
inline unsigned long long iw_test_op_wait_ns(unsigned long long ns) {
  unsigned long long set = __atomic_load_n(&iw_test_op_waits.ns, __ATOMIC_SEQ_CST);
  return set ? set : ns;
}
#define IW_TEST_FS_OP_WAIT_NS(ns) ::iw_test_op_wait_ns(ns)
inline unsigned long long iw_test_op_refused_wait(unsigned long long ns) {
  unsigned long long set = __atomic_load_n(&iw_test_op_refused_wait_ns, __ATOMIC_SEQ_CST);
  return set ? set : ns;
}
#define IW_TEST_FS_OP_REFUSED_WAIT_NS(ns) ::iw_test_op_refused_wait(ns)
#define IW_TEST_FS_OP_WAIT_RAN_OUT(what) __atomic_add_fetch(&::iw_test_op_waits.what, 1u, __ATOMIC_SEQ_CST)
#define IW_TEST_FS_FILE_ID(h, id) do { if (auto f = __atomic_load_n(&::iw_test_file_id, __ATOMIC_SEQ_CST)) f(h, id); } while (0)
#define IW_TEST_FS_VOLUME_DEVICE(h, out, cap) do { \
  if (auto f = __atomic_load_n(&::iw_test_volume_device, __ATOMIC_SEQ_CST)) f(h, out, cap); } while (0)
#define IW_TEST_FS_REMOTE(path, remote) do { \
  if (auto f = __atomic_load_n(&::iw_test_remote, __ATOMIC_SEQ_CST)) f((path).ptr, (path).len(), remote); } while (0)
#define IW_TEST_FS_PAUSE_LOOKUP(path) do { \
  if (auto f = __atomic_load_n(&::iw_test_pause_lookup, __ATOMIC_SEQ_CST)) f((path).ptr, (path).len()); } while (0)
#define IW_TEST_FS_OP_REFUSED_BELOW(op, path) do { \
  if (auto f = __atomic_load_n(&::iw_test_op_refused_below, __ATOMIC_SEQ_CST)) f(op, (path).ptr, (path).len()); } while (0)
#define IW_TEST_FS_OP_RECHECK(op) do { if (auto f = __atomic_load_n(&::iw_test_op_recheck, __ATOMIC_SEQ_CST)) f(op); } while (0)
#define IW_TEST_FS_OP_REFUSED_SLEEP(op) do { \
  if (auto f = __atomic_load_n(&::iw_test_op_refused_sleep, __ATOMIC_SEQ_CST)) f(op); } while (0)
// Shortens that bound for a test that runs it out on purpose, and counts the waits that ran out since:
//   IwTestOpWaitBound bound(100'000'000);  // 100 ms
//   ... an operation that waits for a listing that never lets go ...
//   EXPECT_EQ(bound.ran_out().listings, 1u);
struct IwTestOpWaitBound {
  IwTestOpWaits from;
  explicit IwTestOpWaitBound(unsigned long long ns) : from(counts()) {
    __atomic_store_n(&iw_test_op_waits.ns, ns, __ATOMIC_SEQ_CST);
  }
  ~IwTestOpWaitBound() { __atomic_store_n(&iw_test_op_waits.ns, 0ull, __ATOMIC_SEQ_CST); }
  static IwTestOpWaits counts() {
    return {0, __atomic_load_n(&iw_test_op_waits.listings, __ATOMIC_SEQ_CST),
            __atomic_load_n(&iw_test_op_waits.pause, __ATOMIC_SEQ_CST),
            __atomic_load_n(&iw_test_op_waits.resume, __ATOMIC_SEQ_CST)};
  }
  IwTestOpWaits ran_out() const {
    IwTestOpWaits now = counts();
    return {0, now.listings - from.listings, now.pause - from.pause, now.resume - from.resume};
  }
};
#define IW_TEST_FS_VOLUME_WATCH 1
#define IW_TEST_FS_EMPTY_VOLUMES iw_test_empty_volumes
#define IW_TEST_FS_SAVE_WRITTEN() (iw_test_fs_save_written && iw_test_fs_save_written())
#define IW_TEST_FS_FACCESSAT_EPERM iw_test_fs_faccessat_eperm
#define IW_TEST_FS_LIST_GATE(at) do { if (auto f = fs_swap(&iw_test_next_##at, IwTestListGate{})) f(); } while (0)
#define IW_TEST_FS_TRASH_BATCH(op) (iw_test_guarded_trash ? (iw_test_guarded_trash(op), true) : false)
#define IW_TEST_HOLD_IMAGE_QUEUE iw_test_hold_image_queue
#define IW_TEST_IMAGE_PLAN_VISIT() (++iw_test_image_plan_visits)
#define IW_TEST_D3D11_FAIL(what) iw_test_take(&iw_test_d3d11_fail_##what)
#define IW_TEST_D3D11_PRESENTED() __atomic_add_fetch(&iw_test_d3d11_presents, 1u, __ATOMIC_ACQ_REL)
#define IW_TEST_TEXTURE_RECOVERY_POLL() (++iw_test_texture_recovery_polls)

#if IW_DEBUG
extern thread_local void (*iw_test_log_observer)(const char*);
#define IW_TEST_OBSERVE_LOG(msg) do { if (iw_test_log_observer) iw_test_log_observer(msg); } while (0)
#endif
