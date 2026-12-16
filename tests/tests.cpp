// Test runner, plus the base, perf and platform tests (the Windows fixture runner below is what the
// platform tests check, so they share this translation unit). The other tests are split by module into
// tests_<module>.cpp, compiled in parallel and linked with this file into one tests executable (see
// build.bat and build.sh). Most tests are headless (no window; GPU backends render offscreen and skip
// where a platform has none), so they run anywhere (CI included); platform tests that need a display or
// a session skip without one.
#include "test_hooks.h"
#include "test.h"

// The counting hooks of test_hooks.h, shared by every unit.
thread_local unsigned long long iw_test_line_segment_visits;
thread_local unsigned iw_test_native_face_lookups;
#ifdef _WIN32
thread_local unsigned iw_test_native_files_released, iw_test_native_loader_refs;
#endif
thread_local unsigned long long iw_test_anim_deadline_walks;
thread_local unsigned iw_test_gutter_width_checks, iw_test_gutter_row_inspections;
thread_local const void* iw_test_layout_row_parent;
thread_local unsigned iw_test_layout_row_visits;
thread_local unsigned iw_test_query_width_settlements;
thread_local unsigned long long iw_test_ink_lines;
thread_local unsigned long long iw_test_positioned_admissions;
thread_local unsigned long long iw_test_paint_update_visits;
thread_local unsigned long long iw_test_paint_frames;
thread_local unsigned long long iw_test_scrollbar_parts;
thread_local unsigned iw_test_glyph_mappings;
thread_local unsigned iw_test_scroll_move_bars;
thread_local unsigned iw_test_fade_group_visits;
thread_local unsigned iw_test_group_policy_visits;
thread_local unsigned iw_test_paint_index_bounds;
thread_local unsigned iw_test_paint_child_contributions;
thread_local unsigned long long iw_test_ellipse_pixels, iw_test_ellipse_steps;
thread_local unsigned long long iw_test_clear_slots;
thread_local unsigned long long iw_test_hit_walks;
thread_local unsigned iw_test_hit_checks, iw_test_hit_stores;
thread_local unsigned long long iw_test_shown_slots;
thread_local const void* iw_test_shown_map;
thread_local unsigned iw_test_edit_probes;
thread_local unsigned long long iw_test_command_candidates, iw_test_command_byte_comparisons;
thread_local unsigned iw_test_owns_ids;
thread_local unsigned iw_test_library_node_misuses;
thread_local unsigned long long iw_test_utf8_decodes;
thread_local unsigned iw_test_style_memo_probes, iw_test_style_memo_entries;
thread_local unsigned long long iw_test_dir_auto_visits;
thread_local unsigned iw_test_chart_mask_builds;
thread_local unsigned iw_test_chart_slot_reserves;
thread_local unsigned long long iw_test_chart_path_points, iw_test_chart_sample_copies;
thread_local unsigned long long iw_test_chart_compared;
thread_local const void* iw_test_chart_expected_model;
thread_local unsigned iw_test_chart_current_picks, iw_test_chart_superseded_picks;
thread_local unsigned iw_test_motion_visibility, iw_test_runtime_wake_arms;
thread_local unsigned long long iw_test_paint_slot_grows;
thread_local unsigned long long iw_test_popup_visits;
thread_local unsigned iw_test_table_segment_visits;
thread_local unsigned iw_test_table_bg_checks[2], iw_test_edge_scan, iw_test_edge_clear;
thread_local unsigned iw_test_table_layout_paths;
thread_local unsigned iw_test_box_collections[2];
thread_local unsigned iw_test_table_paint_walks;
thread_local unsigned iw_test_run_route_build_steps;
thread_local unsigned iw_test_run_anchor_steps;
thread_local unsigned iw_test_grid_skip_notes;
thread_local unsigned iw_test_edge_owner_probes;
thread_local unsigned iw_test_editability_visits;
thread_local unsigned long long iw_test_selection_order_steps;
thread_local unsigned long long iw_test_static_selection_paints;
thread_local unsigned long long iw_test_color_glyph_checks;
thread_local unsigned long long iw_test_color_plot_checks;
thread_local unsigned long long iw_test_positioned_probe_writes;
thread_local unsigned iw_test_history_trims;
thread_local int iw_test_refuse_mask = -1;
thread_local unsigned long long iw_test_colr_readback_bytes;
void (*iw_test_profile_after_count)(unsigned long long count);
void (*iw_test_profile_writing)();
void (*iw_test_op_started)(iw::fs::Op*);
void (*iw_test_op_waits_for_watch)();
IwTestOpWaits iw_test_op_waits;
void (*iw_test_file_id)(void*, void*);
void (*iw_test_volume_device)(void*, wchar_t*, unsigned long long);
void (*iw_test_remote)(const char*, unsigned long long, bool*);
void (*iw_test_pause_lookup)(const char*, unsigned long long);
void (*iw_test_op_refused_below)(iw::fs::Op*, const char*, unsigned long long);
void (*iw_test_op_recheck)(iw::fs::Op*);
void (*iw_test_op_refused_sleep)(iw::fs::Op*);
unsigned long long iw_test_op_refused_wait_ns;
void (*iw_test_guarded_trash)(iw::fs::Op*);
bool iw_test_empty_volumes;
IwTestListGate iw_test_next_open, iw_test_next_read, iw_test_next_done;
bool iw_test_hold_image_queue;
thread_local unsigned long long iw_test_image_plan_visits;
unsigned iw_test_d3d11_fail_uploads, iw_test_d3d11_fail_presents, iw_test_d3d11_presents;
bool (*iw_test_fs_save_written)();
bool iw_test_fs_faccessat_eperm;
thread_local unsigned long long iw_test_texture_recovery_polls;
#if IW_DEBUG
thread_local void (*iw_test_log_observer)(const char*);
#endif

#include <stdio.h>
#include <stdlib.h>
#if IW_OS_WINDOWS
#include <io.h>
#include <fcntl.h>
namespace iw::test_platform_win32 { static bool enter_clipboard_station(); }
#else
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <errno.h>
#include <signal.h>
#include <unistd.h>
extern char** environ;
#endif

// Child-process probes of other units, run by main.
namespace iw::test_gpu {
int render_thread_rect_probe();
#if IW_DEBUG
int raster_rounding_probe();
int render_thread_misuse_probe();
#endif
}

#include "test_base.cpp"
#include "test_platform.cpp"
#include "test_wayland_window.cpp"
#include "test_atspi.cpp"  // Shares its headless controls with the private bus fixture below.

#if IW_ASAN
// Stack use after return too (a Str over a returned function's buffer): ASan checks it only when asked.
extern "C" const char* __asan_default_options() { return "detect_stack_use_after_return=1"; }
#endif

namespace iw::test {

namespace {

Case* g_first = nullptr;
Case* g_last = nullptr;
Case* g_current = nullptr;
u32 g_failures = 0;  // in the current test
bool g_verbose = false;
int g_child_fd = -1;
constexpr int kChildFailed = 76, kChildSkipped = 77, kChildTimeout = 124;
constexpr int kChildQueueTimeout = 125, kChildStuck = 126;  // Windows launcher: bounded queue, unreapable child
bool g_skipped = false;
Mutex g_failure_lock;
String g_failure_summary;
#if !IW_OS_WINDOWS
const char* test_exe = nullptr;
#endif

#if IW_OS_WINDOWS
static int launch_child(const char* flag, const Case* c, String& records);
static void run_windows_case(const Case& c);
static int inherited_fd(const char* argument);
#else
static bool diagnostic_pipe(int fd[2]) {
#if IW_OS_LINUX
  if (pipe2(fd, O_CLOEXEC)) return false;
#else
  if (pipe(fd)) return false;
  if (fcntl(fd[0], F_SETFD, FD_CLOEXEC) || fcntl(fd[1], F_SETFD, FD_CLOEXEC)) {
    close(fd[0]); close(fd[1]);
    return false;
  }
#endif
  if (fcntl(fd[0], F_SETFL, O_NONBLOCK) != -1) return true;
  close(fd[0]); close(fd[1]);
  return false;
}

static int launch_child(const char* flag, const Case* c, String& records) {
  int fd[2] = {-1, -1};
  if (c && !diagnostic_pipe(fd)) return -1;
  char descriptor[24];
  // Only the fixture receives a writer: dup it over its copy of the read end for this exec.
  snprintf(descriptor, sizeof descriptor, "%d", fd[0]);
  char* args[] = {const_cast<char*>(test_exe), const_cast<char*>(flag), c ? const_cast<char*>(c->name) : nullptr,
                  descriptor, g_verbose ? const_cast<char*>("-v") : nullptr, nullptr};
  pid_t pid;
  posix_spawn_file_actions_t actions;
  int err = posix_spawn_file_actions_init(&actions);
  if (!err) {
    if (c) err = posix_spawn_file_actions_adddup2(&actions, fd[1], fd[0]);
    if (!err) err = posix_spawnp(&pid, test_exe, &actions, nullptr, args, environ);
    posix_spawn_file_actions_destroy(&actions);
  }
  if (c) close(fd[1]);
  if (err) {
    if (c) close(fd[0]);
    return -1;
  }
  u64 drain_until = 0;
  Thread* reader = c ? thread_start([&] {
    char buf[4096];
    pollfd p{fd[0], POLLIN, 0};
    for (;;) {
      u64 end = __atomic_load_n(&drain_until, __ATOMIC_ACQUIRE);
      if (end && time_ns() >= end) break;  // even a fork-only helper cannot keep the join alive
      int ready = poll(&p, 1, 50);
      if (!ready || (ready < 0 && errno == EINTR)) continue;
      if (ready < 0) break;
      ssize_t n = read(fd[0], buf, sizeof buf);
      if (n > 0) records.append(Str(buf, (usize)n));
      else if (!n || (errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) break;
    }
    close(fd[0]);
  }, "test diagnostics") : nullptr;
  int status;
  int code = -1;
  u64 end = time_ns() + (c ? kWatchdogNs : 30'000'000'000ull);
  for (;;) {
    pid_t result = waitpid(pid, &status, WNOHANG);
    if (result == pid) {
      code = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
      break;
    }
    if (result < 0 && errno != EINTR) break;
    if (time_ns() >= end) {
      kill(pid, SIGKILL);
      while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
      code = kChildTimeout;
      break;
    }
    usleep(10000);
  }
  if (reader) {
    __atomic_store_n(&drain_until, time_ns() + 2'000'000'000ull, __ATOMIC_RELEASE);
    thread_join(reader);
  }
  return code;
}
#endif

int run_probe(const char* flag) {
  String unused;
  return launch_child(flag, nullptr, unused);
}

TEST(parked_pool_waits_for_non_caller_helper) {
  int code = run_probe("--pool-gate-probe");
  EXPECTF(code == 0, "pool gate probe: %s (exit %d)", code == kChildTimeout ? "no completion within 30 s" : "bad barrier", code);
}
#if IW_DEBUG
TEST(cpu_raster_rejects_upward_rounding_after_warmup) { EXPECT_EQ(run_probe("--raster-rounding-probe"), 0); }
TEST(render_thread_panics_when_called_from_another_thread) { EXPECT_EQ(run_probe("--render-thread-misuse-probe"), 0); }
#endif
TEST(render_thread_rejects_an_update_outside_its_texture) { EXPECT_EQ(run_probe("--render-thread-rect-probe"), 0); }

static void send_record(const char* p, usize n) {
  while (n) {
#if IW_OS_WINDOWS
    int sent = _write(g_child_fd, p, (unsigned)n);
#else
    ssize_t sent = write(g_child_fd, p, n);
    if (sent < 0 && errno == EINTR) continue;
#endif
    if (sent <= 0) _Exit(2);
    p += sent;
    n -= (usize)sent;
  }
}

void on_panic(const char* msg) {
  if (!g_current) return;
  char record[4096];
  snprintf(record, sizeof record, "FAIL %s: %s\n", g_current->name, msg);
  if (g_child_fd >= 0) send_record(record, strlen(record));
  fputs(record, stderr);
}

bool selected(const Case& c, int argc, char** argv) {
  if (g_child_fd >= 0) {
    return c.mode != Case::Normal && !strcmp(c.name, argv[2]);
  }
  bool filtered = false;
  for (int i = 1; i < argc; i++) {
    if (argv[i][0] == '-') continue;
    filtered = true;
    if (find(cstr(c.name), cstr(argv[i])) >= 0) return true;
  }
  return !filtered;
}

void run_child(const Case& c) {
  String records;
  int code = launch_child("--fixture", &c, records);
  if (records.len()) {
    MutexLock lock(g_failure_lock);
    g_failure_summary.append(records.str());
    g_failures++;
  }
  if (code == kChildTimeout) fail(c.file, c.line, "fixture watchdog expired outside mutex queue: %s", c.name);
  else if (code == kChildQueueTimeout) fail(c.file, c.line, "fixture never left its mutex queue: %s", c.name);
  else if (code == kChildStuck) {}  // the launcher reported the process that would not exit
  else if (code == kChildSkipped) g_skipped = true;
  else if (code != 0 && (code != kChildFailed || !records.len()))
    fail(c.file, c.line, "abnormal child exit 0x%08x (%d)", (unsigned)code, code);
}

int run(int argc, char** argv) {
#if !IW_OS_WINDOWS
  test_exe = argv[0];
#endif
  bool verbose = false;
  for (int i = 1; i < argc; i++)
    if (strcmp(argv[i], "-v") == 0) verbose = true;
  g_verbose = verbose;
  set_panic_hook(on_panic);
  u32 passed = 0, failed = 0, skipped = 0, filtered = 0;
  u64 t_all = time_ns();
  for (Case* c = g_first; c; c = c->next) {
    if (!selected(*c, argc, argv)) {
      filtered++;
      continue;
    }
    g_current = c;
    g_failures = 0;
    g_skipped = false;
    u64 t0 = time_ns();
#if IW_OS_WINDOWS
    run_windows_case(*c);
#else
    if (c->mode == Case::Isolated && g_child_fd < 0) run_child(*c);
    else c->fn();
#endif
    f64 ms = ms_since(t0);
    if (scratch().pos != 0) {
      fail(c->file, c->line, "scratch arena not released (%zu bytes still allocated)", scratch().pos);
      arena_reset(scratch(), 0);
    }
    if (g_failures) failed++;
    else if (g_skipped) skipped++;
    else passed++;
    if (verbose && g_child_fd < 0 && !g_failures && !g_skipped) printf("ok   %8.2f ms  %s\n", ms, c->name);
    g_current = nullptr;
  }
  if (g_child_fd >= 0) {
    return failed ? kChildFailed : passed ? 0 : kChildSkipped;
  }
  fputs(g_failure_summary.c_str(), stdout);
  if (filtered) printf("%u filtered out\n", filtered);
  printf("%u passed, %u failed, %u skipped (%.1f ms)\n", passed, failed, skipped, ms_since(t_all));
  fflush(stdout);
  return failed ? 1 : 0;
}

}  // namespace

Register::Register(Case* c) {
  (g_last ? g_last->next : g_first) = c;
  g_last = c;
}

bool verbose() { return g_verbose; }

void skip(const char* why) {
  g_skipped = true;
  printf("SKIP %s: %s\n", g_current->name, why);
}

void fail(const char* file, int line, const char* fmt, ...) {
  char msg[4096];
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg, sizeof msg, fmt, args);
  va_end(args);
  MutexLock lock(g_failure_lock);
  const char* name = g_current ? g_current->name : "?";
  printf("%s:%d: %s: %s\n", file, line, name, msg);
  String record;
  record.appendf("FAIL %s: %s:%d %.*s\n", name, file, line, (int)strcspn(msg, "\r\n"), msg);
  if (g_child_fd >= 0) {
    // Send each check immediately: a subsequent crash or watchdog still preserves its source.
    send_record(record.c_str(), record.len());
  } else
    g_failure_summary.append(record.str());
  g_failures++;
}

bool check_near(const char* file, int line, const char* ea, const char* eb, double a, double b, double eps) {
  if (fabs(a - b) <= eps) return true;  // false for NaN
  fail(file, line, "expected %s == %s within %g\n    left:  %.9g\n    right: %.9g", ea, eb, eps, a, b);
  return false;
}

void show(String& o, bool v) { o.append(v ? Str("true") : Str("false")); }
void show(String& o, char v) {
  if (v >= 0x20 && v < 0x7F) o.appendf("'%c'", v);
  else o.appendf("'\\x%02x'", (unsigned)(u8)v);
}
void show(String& o, int v) { o.appendf("%d", v); }
void show(String& o, unsigned v) { o.appendf("%u", v); }
void show(String& o, long v) { o.appendf("%ld", v); }
void show(String& o, unsigned long v) { o.appendf("%lu", v); }
void show(String& o, long long v) { o.appendf("%lld", v); }
void show(String& o, unsigned long long v) { o.appendf("%llu", v); }
void show(String& o, double v) { o.appendf("%.9g", v); }
void show(String& o, const char* v) {
  if (v) show(o, cstr(v));
  else o.append("null");
}
void show(String& o, const void* v) {
  if (v) o.appendf("%p", v);
  else o.append("null");
}
void show(String& o, decltype(nullptr)) { o.append("null"); }
void show(String& o, Str v) {
  usize n = min<usize>(v.len(), 200);
  o.append('"');
  for (usize i = 0; i < n; i++) {
    u8 c = (u8)v.ptr[i];
    if (c == '"' || c == '\\') {
      o.append('\\');
      o.append((char)c);
    } else if (c >= 0x20 && c < 0x7F) {
      o.append((char)c);
    } else {
      o.appendf("\\x%02x", (unsigned)c);
    }
  }
  o.append('"');
  if (v.len() > n) o.appendf("... (%zu bytes)", v.len());
}
void show(String& o, V2 v) { o.appendf("(%g, %g)", (f64)v.x, (f64)v.y); }
void show(String& o, Rect r) { o.appendf("[%g, %g, %g, %g]", (f64)r.x0, (f64)r.y0, (f64)r.x1, (f64)r.y1); }
void show(String& o, RectI r) { o.appendf("[%d, %d, %d, %d]", r.x0, r.y0, r.x1, r.y1); }
void show(String& o, Color c) {
  o.appendf("#%02x%02x%02x%02x", (unsigned)c.r, (unsigned)c.g, (unsigned)c.b, (unsigned)c.a);
}

}  // namespace iw::test

int main(int argc, char** argv) {
  if ((argc == 4 || argc == 5) && !strcmp(argv[1], "--fixture")) {
#if IW_OS_WINDOWS
    iw::test::g_child_fd = iw::test::inherited_fd(argv[3]);
#else
    iw::test::g_child_fd = atoi(argv[3]);
    if (fcntl(iw::test::g_child_fd, F_SETFD, FD_CLOEXEC)) return 2;
#endif
    if (iw::test::g_child_fd < 0) return 2;
  }
  if (argc == 2 && !strcmp(argv[1], "--pool-gate-probe")) return iw::test_base::pool_gate_probe();
  if (argc == 2 && !strcmp(argv[1], "--render-thread-rect-probe")) return iw::test_gpu::render_thread_rect_probe();
#if IW_DEBUG
  if (argc == 2 && !strcmp(argv[1], "--raster-rounding-probe")) return iw::test_gpu::raster_rounding_probe();
  if (argc == 2 && !strcmp(argv[1], "--render-thread-misuse-probe")) return iw::test_gpu::render_thread_misuse_probe();
#endif
  return iw::test::run(argc, argv);
}

#if IW_OS_WINDOWS
// The Windows platform tests below run the gallery in an AppWindow: those headers come before
// windows.h (fs.cpp, platform_win32.cpp), whose macros (IN, small) break them. The editor app's
// (test_editor_app.cpp) too.
#include "../apps/gallery/gallery_app.h"
#include "../apps/editor/editor_app.h"
#include "ui/app_window.h"
#include "ui/components/titlebar.h"
#include "ui/events_internal.h"  // test_platform_win32.cpp inspects the input state
#include "ui/icons.h"
#include "ui/window.h"
#endif

// Implementation files last, so windows.h stays out of the tests.
#include "perf/memory.cpp"
#include "markdown_work.h"
#define IW_TEST_BASE_INPUT_BYTES(n) (::iw::test_markdown::bulk_bytes += (n))
#include "base/base.cpp"
#undef IW_TEST_BASE_INPUT_BYTES
// The file system layer and its tests (they reach its internals) go before the platform layer:
// fs.cpp includes windows.h, and Xlib's macros must not reach it.
#include "platform/fs.cpp"
IwTestFsPost iw_test_fs_get_post() { return iw::fs::fs_load(&iw::fs::g_fs_test_post); }
#include "test_fs.cpp"
// The files app's model and UI (apps/files), on test_fs.cpp's loop and temporary folders.
#include "test_files.cpp"
#include "test_files_thumbnail_demand.cpp"
// The editor app (apps/editor), on the same loop and temporary folders.
#include "test_editor_app.cpp"
// The sampler and flame graphs and their tests (internals); sampler.cpp includes windows.h too.
#include "perf/flame.cpp"
#include "perf/sampler.cpp"
#include "test_perf.cpp"
// The platform layer and its OS-specific tests come last: windows.h and Xlib define macros that
// collide with names above.
#if IW_OS_WINDOWS
#include "platform/platform_win32.cpp"
#include "win32_test_child.h"
#include "test_platform_win32.cpp"
#include "test_text_input_win32.cpp"
#include "ui/a11y_win32.cpp"
#include "test_a11y_win32.cpp"  // after a11y_win32.cpp: reaches its internals (uia_detail)
#elif IW_OS_LINUX
#include "platform/platform_x11.cpp"
#include "test_platform_x11.cpp"
#include "test_atspi_private_bus.cpp"
#elif IW_OS_MACOS
#include "platform/platform_cocoa.mm"
#include "test_platform_cocoa.mm"
#endif
