// platform (Windows): input method messages with fake IMM32 functions, the OLE drop target with a
// data object written here, the raw clipboard formats other apps see, known folders, the system
// theme's change messages and the DWM attributes of the window chrome, occlusion (windows far off
// screen covering each other). Included after platform_win32.cpp (same translation unit: the tests
// reach its internals).
#include "test.h"
#include "ui/app_window.h"
#include "ui/components/titlebar.h"
#include "ui/icons.h"
#include "ui/scroll_motion_internal.h"
#include "ui/window.h"
#include "win32_test_compositor.h"

#include <stdio.h>

// ui/events.cpp is in another unit of the tests executable.
namespace iw::ui::events_detail { Element* find_id(Element* el, Str id); }

namespace iw::test_platform_win32 {

using namespace iw::platform;
namespace pu = iw::platform::util;

TEST(ui_smooth_scroll_app_window_dispatch) {
  Window w;  // private request queue only: no HWND, surface, or native loop
  u64 clock = 1000000000;
  ui::AppWindow app({.now = [&clock] { return clock; }});
  app.rt.resize({100, 100}, 1);
  app.rt.mount(+[]() {
    return ui::div("", ui::div("h-[300px]"), ui::div("h-[100px] overflow-auto", ui::div("h-[300px]"))->attr("id", "off"));
  });
  app.rt.frame(nullptr);
  auto* el = ui::events_detail::find_id(app.rt.doc.root, "off");
  REQUIRE(el && ui::element_box(el).border.y0 >= 100);
  app.window = &w;
  app.rt.host_wake_slot = pu::runtime_wake_slot(&w);
  struct Context { ui::AppWindow& app; Window& w; ui::Element* el; } ctx{app, w, el};
  app.on_event_first = [p = &ctx](const Event& e) {
    if (e.key != Key::F1) return false;
    p->app.rt.request_work_frame();
    EXPECT(p->w.requests.requested);  // a nested modal pump must see the request before the hook returns
    return true;
  };
  app.on_event(&w, {.kind = EventKind::KeyDown, .key = Key::F1});
  EXPECT(w.requests.requested);
  w.requests.take_wake(clock);
  auto start = [p = &ctx](ui::Event&) { ui::scroll_detail::smooth_to(p->app.rt, p->el, {0, 200}); };
  static_assert(sizeof(start) == sizeof(void*));
  u32 listener = ui::add_document_listener(&app.rt.doc, ui::EventType::KeyDown, start, true);
  u32 arms = iw_test_runtime_wake_arms;
  app.on_event(&w, {.kind = EventKind::KeyDown, .key = Key::F2});
  EXPECT_EQ(iw_test_runtime_wake_arms - arms, 1u);
  EXPECT(!w.requests.requested);
  EXPECT_EQ(w.requests.next_at(), clock + 200000000);
  ui::remove_document_listener(&app.rt.doc, listener);
  app.rt.host_wake_slot = nullptr;
  app.window = nullptr;
}

TEST(fixture_journal_distinguishes_logons_in_one_session) {
  wchar_t first[64], second[64];
  wchar_t lock[80], copied_lock[80];
  TOKEN_STATISTICS stats{};
  stats.AuthenticationId = {7, 3};
  REQUIRE(test::fixture_drive_value(first, stats));
  REQUIRE(test::fixture_drive_mutex_name(lock, stats));
  EXPECT(!wcsncmp(lock, L"Global\\", 7) && !wcscmp(lock + 7, first));
  ++stats.TokenId.LowPart;
  REQUIRE(test::fixture_drive_value(second, stats));
  REQUIRE(test::fixture_drive_mutex_name(copied_lock, stats));
  EXPECT(!wcscmp(lock, copied_lock));
  EXPECT(!wcscmp(first, second));
  ++stats.AuthenticationId.HighPart;
  REQUIRE(test::fixture_drive_value(second, stats));
  REQUIRE(test::fixture_drive_mutex_name(copied_lock, stats));
  EXPECT(wcscmp(lock, copied_lock) != 0);
  EXPECT(wcscmp(first, second) != 0);
  stats.AuthenticationId = {8, 3};
  REQUIRE(test::fixture_drive_value(second, stats));
  EXPECT(wcscmp(first, second) != 0);
}

TEST(fixture_journal_drive_excludes_same_session_or_same_logon) {
  // Four unnamed objects model the two session namespaces and two authentication IDs.
  struct {
    test::TestHandle a, b, x, y;
    DWORD shared_logon = WAIT_FAILED, shared_session = WAIT_FAILED, independent = WAIT_FAILED, abandon = WAIT_FAILED;
  } f;
  test::TestHandle* handles[] = {&f.a, &f.b, &f.x, &f.y};
  for (auto h : handles) {
    h->h = CreateMutexW(nullptr, FALSE, nullptr);
    REQUIRE(h->h);
  }
  REQUIRE(test::wait_fixture_mutexes(f.a.h, f.x.h, 0) == WAIT_OBJECT_0);
  auto probe = [](HANDLE session, HANDLE logon) {
    DWORD r = test::wait_fixture_mutexes(session, logon, 0);
    if (r == WAIT_OBJECT_0) {
      ReleaseMutex(logon);
      ReleaseMutex(session);
    }
    return r;
  };
  Thread* other = thread_start([&f, &probe] {
    f.shared_logon = probe(f.b.h, f.x.h);
    f.shared_session = probe(f.a.h, f.y.h);
    f.independent = probe(f.b.h, f.y.h);
    f.abandon = WaitForSingleObject(f.y.h, 0);  // leave the second mutex abandoned at thread exit
  }, "fixture scope probe");
  EXPECT(other != nullptr);
  if (other) thread_join(other);
  EXPECT(ReleaseMutex(f.x.h));
  EXPECT(ReleaseMutex(f.a.h));
  EXPECT_EQ(f.shared_logon, (DWORD)WAIT_TIMEOUT);
  EXPECT_EQ(f.shared_session, (DWORD)WAIT_TIMEOUT);
  EXPECT_EQ(f.independent, (DWORD)WAIT_OBJECT_0);
  EXPECT_EQ(f.abandon, (DWORD)WAIT_OBJECT_0);
  EXPECT_EQ(probe(f.b.h, f.y.h), (DWORD)WAIT_OBJECT_0);
  EXPECT_EQ(probe(f.b.h, f.x.h), (DWORD)WAIT_OBJECT_0);
}

TEST(fixture_journal_recovers_a_hidden_drive_target) {
  const wchar_t mappings[] = L"\\??\\FixtureOther\0\\??\\FixtureOldSuffix\0\\??\\FixtureOld\0";
  int removals = 0;
  auto remove = [&](const wchar_t* match) {
    ++removals;
    EXPECT(!wcscmp(match, L"\\??\\FixtureOld"));
    return true;
  };
  EXPECT(test::remove_journal_target(mappings, L"\\??\\fixtureold", remove));
  EXPECT(test::remove_journal_target(mappings, L"\\??\\Missing", remove));
  EXPECT_EQ(removals, 1);
  EXPECT(!test::remove_journal_target(mappings, L"\\??\\FixtureOld", [](const wchar_t*) { return false; }));
}

TEST(fixture_journal_cross_session_handoff_waits_for_process_before_recovery) {
  test::FixtureMutexNames names{L"Local\\SyntheticSession", L"Global\\SyntheticLogon"};
  struct Entry { wchar_t key[64]; test::FixtureOwner owner; } entries[3]{};
  REQUIRE(test::fixture_owner_value(entries[0].key, names.session, 1));
  REQUIRE(test::fixture_owner_value(entries[1].key, names.session, 2));
  REQUIRE(test::fixture_owner_value(entries[2].key, names.logon, 1));
  test::TestHandle logon, session_b, process_exit, waiting, done;
  logon.h = CreateMutexW(nullptr, FALSE, nullptr);
  session_b.h = CreateMutexW(nullptr, FALSE, nullptr);
  process_exit.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);  // simulated process, not its owning thread
  waiting.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  done.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  REQUIRE(logon.h && session_b.h && process_exit.h && waiting.h && done.h);
  test::FixtureOwner a{42, {100, 2}}, b{43, {200, 2}};
  test::ThreadFlag recovered;
  auto enter = [&](DWORD session, test::FixtureOwner next) {
    return test::handoff_fixture(names, [&](const wchar_t* name) {
      wchar_t key[64];
      if (!test::fixture_owner_value(key, name, session)) return false;
      for (Entry& e : entries) if (!wcscmp(key, e.key)) {
        return test::replace_fixture_owner([&](test::FixtureOwner& o) {
          o = e.owner;
          return o.pid ? ERROR_SUCCESS : ERROR_FILE_NOT_FOUND;
        }, [&](test::FixtureOwner o) {
          return test::finish_fixture_handoff(o, [&](DWORD pid) { return pid == a.pid ? process_exit.h : nullptr; },
            [&](HANDLE, FILETIME& born) { born = a.born; return true; }, [&](HANDLE process) {
              SetEvent(waiting.h);
              return WaitForSingleObject(process, 30000);
            });
        }, [&] { e.owner = next; return true; });
      }
      return false;
    }, [&] { if (next.pid == b.pid) recovered = true; return true; });
  };
  bool a_ok = false, b_ok = false;
  Thread* first = thread_start([&] {
    a_ok = WaitForSingleObject(logon.h, 0) == WAIT_OBJECT_0 && enter(1, a);
  }, "synthetic predecessor");
  REQUIRE(first);
  thread_join(first);  // the logon mutex is abandoned; process_exit is deliberately still unsignaled
  REQUIRE(a_ok);
  REQUIRE_EQ(entries[0].owner.pid, a.pid);
  REQUIRE_EQ(entries[2].owner.pid, a.pid);
  auto successor = [&] {
    b_ok = test::wait_fixture_mutexes(session_b.h, logon.h, 0) == WAIT_OBJECT_0 && enter(2, b);
    SetEvent(done.h);
  };
  Thread* second = thread_start([&successor] { successor(); }, "synthetic successor");
  REQUIRE(second);
  HANDLE signals[] = {waiting.h, done.h};
  EXPECT_EQ(WaitForMultipleObjects(2, signals, FALSE, 30000), (DWORD)WAIT_OBJECT_0);
  EXPECT(!recovered);
  SetEvent(process_exit.h);
  thread_join(second);
  EXPECT(b_ok && recovered);
  EXPECT_EQ(entries[0].owner.pid, a.pid);
  EXPECT_EQ(entries[1].owner.pid, b.pid);
  EXPECT_EQ(entries[2].owner.pid, b.pid);
}

TEST(fixture_journal_retires_only_the_confirmed_owner) {
  test::FixtureOwner exited{12, {100, 2}};
  auto current = exited;
  int reads = 0, erasures = 0;
  auto read = [&](test::FixtureOwner& o) { ++reads; o = current; return ERROR_SUCCESS; };
  auto erase = [&] { ++erasures; return true; };
  EXPECT(test::retire_fixture_owner(exited, read, [&] { ++current.born.dwLowDateTime; return WAIT_OBJECT_0; }, erase));
  EXPECT_EQ(reads, 2);
  current = exited;
  EXPECT(test::retire_fixture_owner(exited, read, [&] { ++current.pid; return WAIT_TIMEOUT; }, erase));
  EXPECT_EQ(erasures, 0);
  current = exited;
  EXPECT(test::retire_fixture_owner(exited, read, [] { return WAIT_ABANDONED; }, erase));
  EXPECT_EQ(erasures, 1);
  EXPECT(!test::retire_fixture_owner(exited, read, [] { return WAIT_OBJECT_0; }, [] { return false; }));
}

TEST(fixture_journal_handoff_waits_only_for_an_identified_owner) {
  test::FixtureOwner record{42, {100, 2}};
  DWORD handle = 0, wait_result = WAIT_FAILED;
  FILETIME born = record.born;
  bool readable = false;
  int queries = 0, waits = 0;
  auto handoff = [&] {
    return test::finish_fixture_handoff(record,
      [&](DWORD pid) { EXPECT_EQ(pid, record.pid); return handle; },
      [&](DWORD h, FILETIME& out) { ++queries; EXPECT_EQ(h, handle); out = born; return readable; },
      [&](DWORD h) { ++waits; EXPECT_EQ(h, handle); return wait_result; });
  };
  EXPECT(handoff());  // open denied
  EXPECT_EQ(queries, 0);
  handle = 1;
  EXPECT(handoff());  // creation time unavailable
  EXPECT_EQ(queries, 1);
  readable = true;
  ++born.dwLowDateTime;
  EXPECT(handoff());  // same PID, different process
  EXPECT_EQ(waits, 0);
  born = record.born;
  EXPECT(!handoff());  // a wait error on the verified owner is still a failure
  wait_result = WAIT_OBJECT_0;
  EXPECT(handoff());
  EXPECT_EQ(waits, 2);
}

TEST(fixture_journal_skips_global_dos_devices_before_running_drive_case) {
  alignas(DWORD) BYTE sid[SECURITY_MAX_SID_SIZE];
  DWORD bytes = sizeof sid;
  int skips = 0, failures = 0, runs = 0;
  auto dispatch = [&](PSID account) {
    if (test::allow_drive_fixture(account, [&](const char* reason) {
          ++skips;
          EXPECT(strstr(reason, "LocalSystem") && strstr(reason, "global DOS devices"));
        }, [&](const char*) { ++failures; })) ++runs;
  };
  REQUIRE(CreateWellKnownSid(WinLocalSystemSid, nullptr, sid, &bytes));
  dispatch(sid);
  dispatch(nullptr);  // unknown account: fail closed rather than treating it as logon-local
  EXPECT_EQ(skips, 1);
  EXPECT_EQ(failures, 1);
  EXPECT_EQ(runs, 0);
  bytes = sizeof sid;
  REQUIRE(CreateWellKnownSid(WinLocalServiceSid, nullptr, sid, &bytes));
  dispatch(sid);
  EXPECT_EQ(runs, 1);
}

TEST(fixture_journal_pins_original_mutex_through_child_exit) {
  int opens = 0;
  auto open = [&](const wchar_t*) -> HANDLE {
    // An unnamed, process-private stand-in; reopening the name later would be refused.
    return ++opens == 1 ? CreateMutexW(nullptr, FALSE, nullptr) : nullptr;
  };
  int erased = 0;
  int code = test::with_fixture_mutex(L"synthetic", open, [&](HANDLE pin) {
    test::TestHandle child;
    HANDLE self = GetCurrentProcess();
    if (!DuplicateHandle(self, pin, self, &child.h, 0, FALSE, DUPLICATE_SAME_ACCESS)) return -1;
    child.close();
    test::FixtureOwner exited{12, {100, 2}};
    bool retired = test::retire_pinned_fixture_owner(pin, exited,
      [&](test::FixtureOwner& recorded) { recorded = exited; return ERROR_SUCCESS; },
      [&] { ++erased; return true; });
    return retired ? 0 : -1;
  });
  EXPECT_EQ(code, 0);
  EXPECT_EQ(opens, 1);
  EXPECT_EQ(erased, 1);
  bool launched = false;
  EXPECT_EQ(test::with_fixture_mutex(L"synthetic", open, [&](HANDLE) { launched = true; return 0; }), -1);
  EXPECT(!launched);
}

struct SyntheticQueueRun {
  bool acquired = false;
  int queued = 0;
  u64 waited_ms = 0;
  char report[256] = "";
};

// Queues in slice_ms slices for synthetic fixture mutexes that another thread holds for hold_ms
// (or until the queue gives up), with `recorded` as the journal's owner.
static SyntheticQueueRun synthetic_queue(test::FixtureOwner recorded, DWORD hold_ms, DWORD slice_ms,
                                         bool wait_for_queued = false) {
  SyntheticQueueRun run;
  DWORD self = GetCurrentProcessId();
  wchar_t session[80];
  test::FixtureMutexNames names{session, {}};
  if (swprintf(session, IW_COUNT(session), L"Local\\inkwell-test-synthetic-queue-%lu", self) <= 0 ||
      swprintf(names.logon, IW_COUNT(names.logon), L"Global\\InkwellTestSyntheticQueue-%lu", self) <= 0) return run;
  test::FixtureJournal journal(session);
  EXPECT(journal.key &&
         RegSetValueExW(journal.key, journal.value, 0, REG_BINARY, (const BYTE*)&recorded, sizeof recorded) == 0);
  struct {
    test::TestHandle held, queued, release;
    DWORD hold_ms;
    bool wait_for_queued = false;
    bool holding = false;
  } sync;
  sync.hold_ms = hold_ms;
  sync.wait_for_queued = wait_for_queued;
  sync.held.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  sync.queued.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  sync.release.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  Thread* holder = sync.held.h && sync.queued.h && sync.release.h
                       ? thread_start(
                             [&sync, &names] {
                               HANDLE mine[2];
                               sync.holding = test::acquire_fixture_mutexes(names, 0, mine, [] {}, [](const char*) {});
                               SetEvent(sync.held.h);
                               if (!sync.holding) return;
                               if (sync.wait_for_queued) {
                                 HANDLE wait_on[] = {sync.release.h, sync.queued.h};
                                 if (WaitForMultipleObjects(2, wait_on, FALSE, 30000) == WAIT_OBJECT_0 + 1)
                                   WaitForSingleObject(sync.release.h, sync.hold_ms);
                               } else {
                                 WaitForSingleObject(sync.release.h, sync.hold_ms);
                               }
                               for (HANDLE h : mine) {
                                 ReleaseMutex(h);
                                 CloseHandle(h);
                               }
                             },
                             "synthetic fixture owner")
                       : nullptr;
  EXPECT(holder && WaitForSingleObject(sync.held.h, 30000) == WAIT_OBJECT_0 && sync.holding);
  if (holder && sync.holding) {
    HANDLE mine[2] = {};
    u64 t0 = GetTickCount64();
    run.acquired = test::acquire_fixture_mutexes(
        names, slice_ms, mine,
        [&] {
          ++run.queued;
          SetEvent(sync.queued.h);
        },
        [&](const char* t) { snprintf(run.report, sizeof run.report, "%s", t); });
    run.waited_ms = GetTickCount64() - t0;
    SetEvent(sync.release.h);
    if (run.acquired)
      for (HANDLE h : mine) {
        ReleaseMutex(h);
        CloseHandle(h);
      }
  }
  if (holder) thread_join(holder);
  if (journal.key) RegDeleteValueW(journal.key, journal.value);
  return run;
}

// A fixture whose holder is stuck (killed, but stuck in the kernel) fails at its first queue slice
// and names the journal's owner. The queue used to wait forever, hanging every later drive run.
TEST(fixture_queue_fails_fast_on_a_stuck_owner) {
  // Recorded 12 minutes ago by a process of this PID: not this process, so not running.
  test::FixtureOwner owner{GetCurrentProcessId(), {}};
  GetSystemTimeAsFileTime(&owner.born);
  ULARGE_INTEGER born{{owner.born.dwLowDateTime, owner.born.dwHighDateTime}};
  born.QuadPart -= 12 * 600000000ull;
  owner.born = {born.LowPart, born.HighPart};
  SyntheticQueueRun run = synthetic_queue(owner, 30000, 300);
  EXPECT(!run.acquired);
  EXPECT_EQ(run.queued, 1);
  EXPECTF(run.waited_ms < 10000, "queue wait took %llu ms", (unsigned long long)run.waited_ms);
  char expected[96];
  snprintf(expected, sizeof expected, "owner PID %lu has held it for 12 min (not running)", owner.pid);
  EXPECTF(strstr(run.report, expected) && strstr(run.report, "inkwell-test-synthetic-queue"), "busy report: \"%s\"",
          run.report);
}

// A running owner is bounded by its own parent's watchdog, which can exceed one queue slice (a
// desktop fixture with a long INKWELL_IDLE_MS): the queue keeps waiting for it, however long.
TEST(fixture_queue_waits_out_a_running_owner) {
  test::FixtureOwner owner{GetCurrentProcessId(), {}};
  FILETIME exit, kernel, user;
  REQUIRE(GetProcessTimes(GetCurrentProcess(), &owner.born, &exit, &kernel, &user));
  SyntheticQueueRun run = synthetic_queue(owner, 1500, 100, true);
  EXPECTF(run.acquired, "busy report: \"%s\"", run.report);
  EXPECT_EQ(run.queued, 1);
  EXPECTF(run.waited_ms >= 1000, "queue wait took %llu ms", (unsigned long long)run.waited_ms);
}

// A window station, not just a desktop, owns a distinct clipboard. Set it in a fresh child
// before platform::init creates windows. The OS may return the same noninteractive station
// to concurrent callers: the child owns the clipboard fixture mutex until exit.
static bool enter_nonvisible_desktop(const wchar_t* name) {
  HWINSTA station = CreateWindowStationW(nullptr, 0, MAXIMUM_ALLOWED, nullptr);
  USEROBJECTFLAGS flags{};
  if (!station || !GetUserObjectInformationW(station, UOI_FLAGS, &flags, sizeof flags, nullptr) ||
      (flags.dwFlags & WSF_VISIBLE) || !SetProcessWindowStation(station)) return false;
  HDESK desktop = CreateDesktopW(name, nullptr, nullptr, 0, MAXIMUM_ALLOWED, nullptr);
  return desktop && SetThreadDesktop(desktop);
}

static bool enter_clipboard_station() { return enter_nonvisible_desktop(L"Default"); }

// Records the events of a window (strings copied, since events only lend them).
struct Recorder final : App {
  struct Rec {
    EventKind kind;
    String text;
    u32 caret = 0;
    Array<ImeSegment> segments;
    u8 mods = 0, formats = 0, effects = 0;
    Key key = Key::Unknown;
    V2 pos;
    MouseButton button = MouseButton::None;
    u8 clicks = 0;
    PointerInfo pointer;
    TransferData data;  // Drop: copied into arena
  };
  Array<Rec> events;
  Arena arena;
  DropEffect answer = DropNone;  // to DragEnter, DragOver and Drop
  ~Recorder() { arena_destroy(arena); }
  void on_event(Window* w, const Event& e) override {
    Rec& r = events.emplace();
    r.kind = e.kind;
    r.text.append(e.text);
    r.caret = e.caret;
    for (const ImeSegment& s : e.segments) r.segments.push(s);
    r.mods = e.mods;
    r.formats = e.formats;
    r.effects = e.effects;
    r.key = e.key;
    r.pos = e.pos;
    r.button = e.button;
    r.clicks = e.clicks;
    r.pointer = e.pointer;
    if (e.data) r.data = pu::transfer_copy(arena, *e.data);
    if (e.kind == EventKind::DragEnter || e.kind == EventKind::DragOver || e.kind == EventKind::Drop)
      window_set_drop_effect(w, answer);
  }
  void on_frame(Window*) override {}
  u32 count(EventKind k) const {
    u32 n = 0;
    for (const Rec& r : events) n += r.kind == k;
    return n;
  }
};

bool ready() { return iw::test_platform::platform_ready(); }

// A window that is never shown (nothing flashes on screen) but emits events as if it were.
Window* hidden_window(App* app) {
  Window* w = window_create({.title = "inkwell platform test", .width = 320, .height = 200}, app);
  if (w) w->shown = true;
  return w;
}

void close(Window* w) {
  window_destroy(w);
  sweep_dead_windows();
}

// ---------------------------------------------------------------------------------------------
// Input methods

DESKTOP_TEST(platform_win32_ime_context_at_first_show) {
  if (!ready()) return;
  REQUIRE(load_imm());
  struct FirstShowApp final : App {
    bool first = true;
    void on_frame(Window*) override {}
    void on_event(Window* w, const Event& e) override {
      // If Windows grants activation, check during SetForegroundWindow, not just after it returns.
      if (first && e.kind == EventKind::FocusIn) EXPECT(!w->ime_associated);
    }
  } app;
  Window* w = window_create({.title = "inkwell IME test", .width = 160, .height = 100}, &app);
  REQUIRE(w);
  Window* other = hidden_window(&app);
  REQUIRE(other);
  SetWindowPos(w->hwnd, nullptr, -10000, -10000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  auto context = [&] {
    HIMC c = g.imm.GetContext(w->hwnd);
    if (c) g.imm.ReleaseContext(w->hwnd, c);
    return c;
  };
  HIMC original = context();
  REQUIRE(original);
  int saved = g.show_cmd;
  g.show_cmd = SW_SHOWNORMAL;
  window_set_ime_enabled(other, false);
  window_set_ime_enabled(w, false);
  window_show(w);
  app.first = false;
  EXPECT(!w->ime_associated && !context());
  EXPECT(other->ime_associated);  // first activation only flushes its own disable

  window_set_ime_enabled(w, true);  // text input gains focus
  EXPECT(!context());
  auto saved_keys = g.keys_waiting;
  g.keys_waiting = [] { return true; };
  ime_before_read();
  g.keys_waiting = saved_keys;
  EXPECT(w->ime_associated && context() == original);
  window_set_ime_enabled(w, false);
  window_show(w);  // showing it again is not a reason to interrupt the idle deferral
  EXPECT(w->ime_associated && context() == original);
  ime_after_frames();
  EXPECT(!w->ime_associated && !context());
  g.show_cmd = saved;
  close(w);
  close(other);
}

static u32 ime_service_modules() {
  const wchar_t* names[] = {L"CoreMessaging.dll", L"CoreUIComponents.dll", L"wintypes.dll", L"CRYPTBASE.dll"};
  u32 bits = 0;
  for (u32 i = 0; i < IW_COUNT(names); i++)
    if (GetModuleHandleW(names[i])) bits |= 1u << i;
  return bits;
}

static void check_minimized_ime(int cmd) {
  if (!ready()) return;
  ui::AppWindow app;
  REQUIRE(app.open({.title = "inkwell minimized IME test", .width = 320, .height = 200}, {.gpu = gpu::SurfaceGpu::None}));
  Window* w = app.window;
  SetWindowPos(w->hwnd, nullptr, -10000, -10000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
  app.rt.mount(+[]() { return ui::div("", "No editor"); });
  int saved = g.show_cmd;
  g.show_cmd = cmd;
  u32 modules = ime_service_modules();
  app.show();
  g.show_cmd = saved;
  EXPECT(IsIconic(w->hwnd));
  EXPECT(!w->ime_associated);
  ShowWindow(w->hwnd, SW_RESTORE);
  SetForegroundWindow(w->hwnd);
  EXPECT(!IsIconic(w->hwnd));
  EXPECT_EQ(ime_service_modules(), modules);
}

DESKTOP_TEST(platform_win32_ime_minimized_restore) { check_minimized_ime(SW_SHOWMINIMIZED); }
DESKTOP_TEST(platform_win32_ime_minimized_noactivate_restore) { check_minimized_ime(SW_SHOWMINNOACTIVE); }

struct FakeImm {
  const wchar_t* comp = L"";
  const u8* attrs = nullptr;
  LONG cursor = -1;
  const wchar_t* result = L"";
  DWORD notified = 0;     // the last ImmNotifyIME action
  HWND cancel_reply = nullptr;  // send queued strings synchronously during cancellation
  DWORD associated = 99;  // the last ImmAssociateContextEx flags
  u32 associations = 0;   // ImmAssociateContextEx calls
  u32 fail_next = 0;      // refused calls leave the actual association unchanged
  u32 placements = 0;     // ImmSetCompositionWindow calls (one per placement)
  POINT placed = {};      // where the last one put the composition
  RECT candidate = {};    // the caret rectangle excluded by the candidate list
} fake;

HIMC WINAPI fake_get_context(HWND) { return (HIMC)(uintptr_t)0x1234; }
BOOL WINAPI fake_release_context(HWND, HIMC) { return TRUE; }
LONG WINAPI fake_get_string(HIMC, DWORD which, LPVOID buf, DWORD size) {
  const wchar_t* s = which == GCS_RESULTSTR ? fake.result : fake.comp;
  LONG n = (LONG)wcslen(s);
  if (which == GCS_CURSORPOS) return fake.cursor;
  if (which == GCS_COMPATTR) {
    if (!fake.attrs) return 0;
    if (buf && size >= (DWORD)n) memcpy(buf, fake.attrs, (usize)n);
    return n;
  }
  if (buf && size >= (DWORD)n * 2) memcpy(buf, s, (usize)n * 2);
  return n * 2;
}
BOOL WINAPI fake_set_composition_window(HIMC, LPCOMPOSITIONFORM f) {
  fake.placements++;
  fake.placed = f->ptCurrentPos;
  return TRUE;
}
BOOL WINAPI fake_set_candidate_window(HIMC, LPCANDIDATEFORM f) {
  if (f->dwStyle == CFS_EXCLUDE) fake.candidate = f->rcArea;
  return TRUE;
}
BOOL WINAPI fake_associate(HWND, HIMC, DWORD flags) {
  fake.associations++;
  if (fake.fail_next) {
    --fake.fail_next;
    return FALSE;
  }
  fake.associated = flags;
  return TRUE;
}
BOOL WINAPI fake_notify(HIMC, DWORD, DWORD action, DWORD) {
  fake.notified = action;
  if (action == CPS_CANCEL && fake.cancel_reply)
    SendMessageW(fake.cancel_reply, WM_IME_COMPOSITION, 0, GCS_COMPSTR | GCS_RESULTSTR);
  return TRUE;
}

static ui::StateHandle<bool> ime_dialog_open;
static ui::Node* ImeFields() {
  ime_dialog_open = ui::use_state(true);
  return ui::div("flex flex-col gap-8 p-4", ui::el(ui::Tag::Input, "h-8 w-40"),
                ime_dialog_open.get() ? ui::div("", ui::el(ui::Tag::Input, "h-8 w-40"))->role("dialog") : nullptr);
}

// A real editable document and HWND. Only IMM and the indication of a queued physical key
// are simulated. No dependency on an installed input language or system-wide input injection.
struct ImeFieldWindow {
  ui::AppWindow app;
  Window* w = nullptr;
  ImmApi saved = g.imm;
  int saved_show = g.show_cmd;
  decltype(g.keys_waiting) saved_keys = g.keys_waiting;
  bool open(int show = SW_SHOWNORMAL, ui::Node* (*fields)() = ImeFields) {
    if (!app.open({.title = "inkwell IME field test", .width = 320, .height = 200}, {.gpu = gpu::SurfaceGpu::None})) return false;
    w = app.window;
    SetWindowPos(w->hwnd, nullptr, -10000, -10000, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    app.rt.mount(fields);
    g.show_cmd = show;
    fake = {.comp = L"\u304B", .cursor = 1, .result = L"\u4EEE", .associated = IACE_DEFAULT};
    g.imm = {.tried = true,
             .GetContext = [](HWND h) -> HIMC { return fake.associated == IACE_DEFAULT ? fake_get_context(h) : nullptr; },
             .ReleaseContext = fake_release_context,
             .GetCompositionStringW = fake_get_string,
             .SetCompositionWindow = fake_set_composition_window,
             .SetCandidateWindow = fake_set_candidate_window,
             .AssociateContextEx = fake_associate,
             .NotifyIME = fake_notify};
    app.show();
    g.keys_waiting = [] { return true; };
    return true;
  }
  ~ImeFieldWindow() {
    app.close();
    sweep_dead_windows();
    g.keys_waiting = saved_keys;
    g.show_cmd = saved_show;
    g.imm = saved;
  }
  ui::Element* base() { return app.rt.doc.root->first->first; }
  ui::Element* dialog_field() { return base()->next->first; }
  void click(ui::Element* el) {
    Rect b = ui::element_box(el, &app.rt.doc).border;
    LPARAM p = MAKELPARAM(lroundf((b.x0 + b.x1) * 0.5f * w->scale), lroundf((b.y0 + b.y1) * 0.5f * w->scale));
    SendMessageW(w->hwnd, WM_LBUTTONDOWN, MK_LBUTTON, p);
    SendMessageW(w->hwnd, WM_LBUTTONUP, 0, p);
  }
};

DESKTOP_TEST(platform_win32_ime_first_field_composes_after_activation) {
  if (!ready()) return;
  ImeFieldWindow t;
  REQUIRE(t.open());
  ui::AppWindow& app = t.app;
  Window* w = t.w;
  EXPECT_EQ(fake.associated, 0u);
  ui::Element* field = t.base();
  u64 frames = w->counts.frames;
  app.rt.ui.focus(field);
  PostMessageW(w->hwnd, WM_KEYDOWN, VK_PROCESSKEY, 1);
  MSG key;
  REQUIRE(PeekMessageW(&key, w->hwnd, WM_KEYDOWN, WM_KEYDOWN, ime_before_read()));
  DispatchMessageW(&key);
  EXPECT_EQ(fake.associated, IACE_DEFAULT);
  SendMessageW(w->hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
  Rect caret = ui::text_field_caret_rect(&app.rt.text_input, field);
  EXPECT_EQ(fake.candidate.left, lroundf(caret.x0 * w->scale));
  EXPECT_EQ(fake.candidate.top, lroundf(caret.y0 * w->scale));
  EXPECT_EQ(fake.candidate.right, max(fake.candidate.left + 1, lroundf(caret.x1 * w->scale)));
  EXPECT_EQ(fake.candidate.bottom, lroundf(caret.y1 * w->scale));
  SendMessageW(w->hwnd, WM_IME_COMPOSITION, 0, GCS_COMPSTR | GCS_CURSORPOS);
  auto state = ui::text_field_state(&app.rt.text_input, field);
  EXPECT(state.composing && state.composition == Str("\xE3\x81\x8B"));
  SendMessageW(w->hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(field->text, "\xE4\xBB\xAE");
  EXPECT(!ui::text_field_state(&app.rt.text_input, field).composing);
  EXPECT_EQ(w->counts.frames, frames);
}

DESKTOP_TEST(platform_win32_ime_removed_dialog_discards_late_result) {
  if (!ready()) return;
  ImeFieldWindow t;
  REQUIRE(t.open());
  HWND h = t.w->hwnd;
  u64 frames = t.w->counts.frames;
  t.click(t.dialog_field());
  ime_before_read();
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  REQUIRE(ui::text_field_state(&t.app.rt.text_input, t.dialog_field()).composing);
  ime_dialog_open.set(false);
  t.app.rt.ui.render();  // unmount only, no layout/paint or IME frame hook
  REQUIRE(!t.base()->next);
  t.app.rt.ui.focus(t.base());
  ime_before_read();
  EXPECT_EQ(fake.notified, CPS_CANCEL);
  SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);  // already queued by the removed field's service
  EXPECT_EQ(t.base()->text, "");
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(t.base()->text, "\xE4\xBB\xAE");
  EXPECT_EQ(t.w->counts.frames, frames);
}

DESKTOP_TEST(platform_win32_ime_refused_restore_retries_on_read) {
  if (!ready()) return;
  ImeFieldWindow t;
  REQUIRE(t.open());
  t.click(t.base());
  u64 frames = t.w->counts.frames;
  u32 calls = fake.associations;
  fake.fail_next = 1;
  EXPECT(ime_before_read() != PM_REMOVE);  // hold the key
  EXPECT(!t.w->ime_associated && t.w->ime_dirty);
  for (int i = 0; i < 3; ++i) ime_after_frames();
  EXPECT_EQ(fake.associations, calls + 1);
  EXPECT_EQ(g.ime_switch_at, 0u);  // no timer retries while idle
  EXPECT_EQ(ime_before_read(), (UINT)PM_REMOVE);
  EXPECT(t.w->ime_associated && fake.associated == IACE_DEFAULT);
  EXPECT_EQ(fake.associations, calls + 2);
  window_set_ime_enabled(t.w, false);
  fake.fail_next = 2;
  EXPECT(ime_before_read() != PM_REMOVE);
  EXPECT_EQ(ime_before_read(), (UINT)PM_REMOVE);  // a broken service cannot spin on an unread key
  EXPECT(t.w->ime_associated && t.w->ime_dirty);
  EXPECT_EQ(t.w->counts.frames, frames);
}

DESKTOP_TEST(platform_win32_ime_tab_places_candidates_before_frame) {
  if (!ready()) return;
  ImeFieldWindow t;
  REQUIRE(t.open());
  HWND h = t.w->hwnd;
  u64 frames = t.w->counts.frames;
  t.click(t.base());
  ime_before_read();
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  RECT before = fake.candidate;
  SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);
  SendMessageW(h, WM_KEYDOWN, VK_TAB, 1);
  REQUIRE(t.app.rt.doc.focus == t.dialog_field());
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  Rect caret = ui::text_field_caret_rect(&t.app.rt.text_input, t.dialog_field());
  POINT pt{lroundf(caret.x0 * t.w->scale), lroundf(caret.y0 * t.w->scale)};
  EXPECT(fake.candidate.top > before.bottom);
  EXPECT(fake.candidate.left == pt.x && fake.candidate.top == pt.y);
  ClientToScreen(h, &pt);
  IMECHARPOSITION cp{};
  cp.dwSize = sizeof cp;
  EXPECT_EQ(SendMessageW(h, WM_IME_REQUEST, IMR_QUERYCHARPOSITION, (LPARAM)&cp), 1);
  EXPECT(cp.pt.x == pt.x && cp.pt.y == pt.y);
  EXPECT_EQ(t.w->counts.frames, frames);
}

// A custom element with use_ime and no on_composition_commit (ui/text_input.h).
static String g_seam_text;
static ui::Node* ImeSeamView() {
  ui::Ref<ui::Element*> box = ui::use_ref<ui::Element*>(nullptr);
  ui::use_ime(box, {.on_composition_change = [](const ui::Preedit&) {}});
  return ui::div("flex flex-col p-4", ui::div("h-8 w-40")->ref(box)->tab_index(0)->on_text([](ui::Event& e) {
    g_seam_text.append(e.text);
    g_seam_text.append('|');
  }));
}

// The committed text reaches on_text through the result batch, whose owner is the element.
DESKTOP_TEST(platform_win32_ime_seam_null_commit_reaches_on_text) {
  if (!ready()) return;
  ImeFieldWindow t;
  REQUIRE(t.open(SW_SHOWNORMAL, ImeSeamView));
  g.imm.GetContext = fake_get_context;  // the messages arrive whatever the association
  HWND h = t.w->hwnd;
  g_seam_text.clear();
  t.click(t.base());
  REQUIRE(t.app.rt.doc.focus == t.base());
  ime_before_read();
  EXPECT_EQ(fake.associated, IACE_DEFAULT);  // input methods on for it
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(g_seam_text.str(), "\xE4\xBB\xAE|");
}

struct ManualImeDeadline {
  u64 saved = g.ime_switch_wait_ns;
  ManualImeDeadline() { g.ime_switch_wait_ns = 1ull << 60; }
  ~ManualImeDeadline() {
    g.ime_switch_wait_ns = saved;
    g.ime_switch_at = 0;
  }
};

struct RestoreImm {
  ImmApi saved = g.imm;
  ~RestoreImm() { g.imm = saved; }
};

struct RestoreKeysWaiting {
  bool (*saved)() = g.keys_waiting;
  ~RestoreKeysWaiting() { g.keys_waiting = saved; }
};

struct CloseWindowOnExit {
  Window* w = nullptr;
  ~CloseWindowOnExit() {
    if (w) close(w);
  }
};

ISOLATED_TEST(platform_win32_ime_private_focus_transitions) {
  wchar_t desktop[64];
  swprintf_s(desktop, L"inkwell-ime-%lu", GetCurrentProcessId());
  REQUIRE(enter_nonvisible_desktop(desktop));
  REQUIRE(ready());
  const int shows[] = {SW_SHOWNOACTIVATE, SW_SHOWNA};
  for (int cmd : shows) {
    ManualImeDeadline manual;
    ImeFieldWindow t;
    REQUIRE(t.open(cmd, []() {
      ime_dialog_open = ui::use_state(true);
      return ui::div("flex flex-col", ui::el(ui::Tag::Input, "w-12 h-8")->default_value("abcdefghijklmnopqrstuvwxyz"),
                    ime_dialog_open.get() ? ui::div("", ui::el(ui::Tag::Input, "w-12 h-8")) : nullptr);
    }));
    EXPECT_EQ(fake.associated, 0u);
    HWND h = t.w->hwnd;
    u64 frames = t.w->counts.frames;
    auto& rt = t.app.rt;
    rt.ui.focus(t.base());
    ime_before_read();
    SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
    Rect box = ui::element_box(t.base(), &rt.doc).border;
    EXPECT(fake.candidate.left >= lroundf(box.x0 * t.w->scale));
    EXPECT(fake.candidate.right <= lroundf(box.x1 * t.w->scale));
    EXPECT(fake.candidate.bottom > fake.candidate.top);
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    SendMessageW(h, WM_KEYDOWN, VK_TAB, 1);
    REQUIRE(rt.doc.focus == t.dialog_field());
    SendMessageW(h, WM_CHAR, 'x', 1);
    // Tab back during another preedit: typing replaces the long destination value.
    SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    rt.input({.kind = EventKind::KeyDown, .mods = ModShift, .key = Key::Tab});
    REQUIRE(rt.doc.focus == t.base());
    SendMessageW(h, WM_CHAR, 'b', 1);
    EXPECT_EQ(t.base()->text, "b");

    rt.ui.focus(t.dialog_field());
    SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
    if (cmd == SW_SHOWNA) SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    fake.notified = 0;
    fake.cancel_reply = h;
    ime_dialog_open.set(false);
    rt.ui.render();
    EXPECT_EQ(fake.notified, CPS_CANCEL);
    rt.ui.focus(t.base());
    ime_before_read();
    SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    EXPECT(!ui::text_field_state(&rt.text_input, t.base()).composing);
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    EXPECT_EQ(t.base()->text, "b");
    SendMessageW(h, WM_KEYDOWN, VK_PROCESSKEY, 1);  // new owner, new key, no explicit START
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    EXPECT_EQ(t.base()->text, "b");
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    EXPECT(ui::text_field_state(&rt.text_input, t.base()).composing);
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    EXPECT_EQ(t.base()->text, "b\xE4\xBB\xAE");
    EXPECT_EQ(t.w->counts.frames, frames);
  }
}

ISOLATED_TEST(platform_win32_ime_private_owner_lifetime) {
  wchar_t desktop[64];
  swprintf_s(desktop, L"inkwell-ime-%lu", GetCurrentProcessId());
  REQUIRE(enter_nonvisible_desktop(desktop));
  REQUIRE(ready());
  static ui::StateHandle<bool> readonly;
  ImeFieldWindow t;
  REQUIRE(t.open(SW_SHOWNA, []() {
    ime_dialog_open = ui::use_state(true);
    readonly = ui::use_state(true);
    return ui::div("flex flex-col", ui::el(ui::Tag::Input, "h-8 w-40"),
                  ime_dialog_open.get() ? ui::div("", ui::el(ui::Tag::Input, "h-8 w-40")->read_only(readonly.get())) : nullptr);
  }));
  auto& rt = t.app.rt;
  HWND h = t.w->hwnd;
  rt.ui.focus(t.dialog_field());
  EXPECT(!t.w->ime_enabled);
  readonly.set(false);
  rt.ui.render();
  ui::text_input_frame(&rt.text_input);
  REQUIRE(t.w->ime_enabled);
  ime_before_read();
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  rt.ui.focus(t.base());
  EXPECT_EQ(t.dialog_field()->text, "\xE3\x81\x8B");
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(t.base()->text, "");

  rt.ui.focus(t.dialog_field());
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  t.app.on_event_first = [&rt](const Event& e) {
    if (e.kind == EventKind::CompositionEnd) {
      ime_dialog_open.set(false);
      rt.ui.render();  // the old field is gone before host.ime_finish returns
    }
    return false;
  };
  rt.ui.focus(t.base());
  REQUIRE(!t.base()->next);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(t.base()->text, "");
}

ISOLATED_TEST(platform_win32_ime_pending_key_and_masked_owner) {
  wchar_t desktop[64];
  swprintf_s(desktop, L"inkwell-ime-%lu", GetCurrentProcessId());
  REQUIRE(enter_nonvisible_desktop(desktop));
  REQUIRE(ready());
  static ui::StateHandle<bool> conceal;
  static u32 deliveries;
  deliveries = 0;
  ImeFieldWindow t;
  REQUIRE(t.open(SW_SHOWNA, []() {
    conceal = ui::use_state(false);
    return ui::div("flex flex-col", ui::el(ui::Tag::Input, "h-8 w-40")
                      ->attr("type", conceal.get() ? Str("password") : Str("text"))->default_value("QA")
                      ->on(ui::EventType::Text, [](ui::Event&) { ++deliveries; }),
                  ui::div("", ui::el(ui::Tag::Input, "h-8 w-40")));
  }));
  auto& rt = t.app.rt;
  HWND h = t.w->hwnd;
  rt.ui.focus(t.base());
  ime_before_read();
  fake.comp = L"X";
  fake.result = L"R";
  SendMessageW(h, WM_KEYDOWN, VK_PROCESSKEY, 1);  // the old owner, before any START or string
  rt.ui.focus(t.dialog_field());
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  EXPECT(!ui::text_field_state(&rt.text_input, t.dialog_field()).composing);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(t.dialog_field()->text, "");

  SendMessageW(h, WM_KEYDOWN, VK_PROCESSKEY, 1);
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  fake.comp = L"";
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR | GCS_RESULTSTR);
  EXPECT_EQ(t.dialog_field()->text, "");
  fake.comp = L"Y";
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR | GCS_RESULTSTR);
  EXPECT_EQ(t.dialog_field()->text, "R");
  EXPECT(ui::text_field_state(&rt.text_input, t.dialog_field()).composition == Str("Y"));
  fake.result = L"Z";
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  EXPECT_EQ(t.dialog_field()->text, "RZ");

  fake.result = L"UV";
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  t.app.on_event_first = [&t](const Event& e) {
    if (e.kind == EventKind::Text) t.app.rt.ui.focus(t.base());
    return false;
  };
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
  REQUIRE(rt.doc.focus == t.base());
  EXPECT(t.base()->text == Str("QA") && t.dialog_field()->text == Str("RZ"));
  EXPECT_EQ(deliveries, 0u);
  t.app.on_event_first = {};
  rt.ui.focus(t.base());
  u64 frames = t.w->counts.frames;
  for (int pass = 0; pass < 3; ++pass) {
    if (pass) {
      conceal.set(false);
      rt.ui.render();
      ui::text_input_frame(&rt.text_input);
      ime_before_read();
    }
    SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
    if (pass == 1) SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    conceal.set(true);
    rt.ui.render();  // no frame between changing type and the first (or next) preedit
    if (pass != 2) SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    auto* f = t.base()->text_field();  // inspect the cached display, without rebuilding it
    REQUIRE(f && f->block.paras.len == 1);
    EXPECT(!f->ime.active && f->shows == ui::FieldShows::Masked);
    Str bullets = "\xE2\x80\xA2\xE2\x80\xA2";
    EXPECT(f->display.str() == bullets && f->block.paras[0].layout->text.str() == bullets);
    EXPECT(t.base()->text == Str("QA"));
    EXPECT_EQ(t.w->counts.frames, frames);
  }
  SendMessageW(h, WM_CHAR, 'n', 1);  // ordinary typing is still accepted by the masked field
  EXPECT(t.base()->text == Str("QAn"));
  EXPECT_EQ(deliveries, 1u);
}

ISOLATED_TEST(platform_win32_ime_split_dispatch_and_nested_result) {
  wchar_t desktop[64];
  swprintf_s(desktop, L"inkwell-ime-%lu", GetCurrentProcessId());
  REQUIRE(enter_nonvisible_desktop(desktop));
  REQUIRE(ready());
  ImeFieldWindow t;
  struct Trace { ImeFieldWindow* window; String a, b; int pass = 0; } trace{&t};
  static Trace* log;
  log = &trace;
  REQUIRE(t.open(SW_SHOWNA, []() {
    return ui::div("flex flex-col", ui::el(ui::Tag::Input, "h-8 w-40")->on(ui::EventType::Text, [](ui::Event& e) {
      log->a.append(e.text);
      if (e.text != Str("U")) return;
      auto& w = *log->window;
      if (!log->pass) w.app.rt.ui.focus(w.dialog_field());
      else if (log->pass == 1 || log->pass >= 6) {
        fake.result = L"X";
        SendMessageW(w.w->hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
        if (log->pass == 6) e.prevent_default();
      } else if (log->pass == 2) window_ime_finish(w.w, false);
    })->on_input([](ui::Event&) {
      if (log->pass == 4 && log->window->base()->text == Str("UV"))
        log->window->app.rt.ui.focus(log->window->dialog_field());
    }), ui::div("", ui::el(ui::Tag::Input, "h-8 w-40")->on(ui::EventType::Text, [](ui::Event& e) { log->b.append(e.text); })));
  }));
  auto& rt = t.app.rt;
  HWND h = t.w->hwnd;
  struct Split : App {
    ui::Runtime* rt;
    void on_event(Window*, const Event& e) override {
      auto r = ui::events_handle(&rt->doc, e);
      if (log->pass == 7 && e.kind == EventKind::Text && e.codepoint == 'U') return;
      ui::text_input_event(&rt->text_input, e, r);
    }
    void on_frame(Window*) override {}
  } split;
  split.rt = &rt;
  for (; trace.pass < 8; ++trace.pass) {
    t.w->app = trace.pass == 1 ? static_cast<App*>(&t.app) : static_cast<App*>(&split);
    rt.ui.focus(t.base());
    if (trace.pass) rt.ui.set_element_text(t.base(), {});
    ime_before_read();
    if (trace.pass >= 3 && trace.pass <= 5) {
      ui::text_field(&rt.text_input, t.base())->filter_insert = [](const ui::TextEdit&, Str text, Arena&) {
        if (text == (log->pass == 4 ? Str("V") : Str("U"))) {
          fake.result = log->pass == 5 ? L"12345" : L"X";
          SendMessageW(log->window->w->hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
        }
        return text;
      };
    } else if (trace.pass >= 6) {
      ui::text_field(&rt.text_input, t.base())->filter_insert = {};
    }
    trace.a.clear();
    SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
    fake.result = L"UV";
    SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    if (!trace.pass) {
      EXPECT(trace.a.str() == Str("U") && trace.b.str().empty());
      EXPECT(t.base()->text.empty() && t.dialog_field()->text.empty());
      SendMessageW(h, WM_CHAR, 'n', 1);
      EXPECT(trace.b.str() == Str("n") && t.dialog_field()->text == Str("n"));
    } else {
      static constexpr Str delivered[] = {"U", "UXV", "U", "UXV", "UVX", "U12345V", "UXV", "UXV"};
      static constexpr Str inserted[] = {"", "UXV", "", "UXV", "UV", "U12345V", "XV", "XV"};
      EXPECT(trace.a.str() == delivered[trace.pass]);
      EXPECT(trace.b.str() == Str("n"));
      EXPECT(t.base()->text == inserted[trace.pass]);
      EXPECT(t.dialog_field()->text == Str("n"));
      if (trace.pass == 4) EXPECT(rt.doc.focus == t.dialog_field());
    }
  }
  t.w->app = &t.app;
  log = nullptr;
}

ISOLATED_TEST(platform_win32_ime_ordinary_handler_and_fifo_work) {
  wchar_t desktop[64];
  swprintf_s(desktop, L"inkwell-ime-%lu", GetCurrentProcessId());
  REQUIRE(enter_nonvisible_desktop(desktop));
  REQUIRE(ready());
  ImeFieldWindow t;
  struct Trace { HWND hwnd; String seen; u32 left, mode; wchar_t burst[65]; } trace{};
  static Trace* log;
  log = &trace;
  REQUIRE(t.open(SW_SHOWNA, []() {
    return ui::div("", ui::el(ui::Tag::Input, "h-8 w-40")->on(ui::EventType::Text, [](ui::Event& e) {
      log->seen.append(e.text);
      if (e.text == Str("U") && log->mode != 1) {
        if (log->mode == 2) fake.result = log->burst;
        SendMessageW(log->hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
        if (log->mode == 3) e.prevent_default();
      }
    })->on_input([](ui::Event&) {
      if (log->mode == 1 && log->left) {
        --log->left;
        SendMessageW(log->hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
      }
    }));
  }));
  trace.hwnd = t.w->hwnd;
  auto& rt = t.app.rt;
  rt.ui.focus(t.base());
  ime_before_read();
  for (int i = 0; i < 64; ++i) trace.burst[i] = L'X';
  for (; trace.mode < 4; ++trace.mode) {
    rt.ui.set_element_text(t.base(), {});
    trace.seen.clear();
    trace.left = 64;
    SendMessageW(trace.hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
    fake.result = trace.mode == 2 ? L"U" : L"X";
    iw_test_edit_probes = 0;
    if (trace.mode == 1 || trace.mode == 2) SendMessageW(trace.hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
    else SendMessageW(trace.hwnd, WM_CHAR, 'U', 1);
    if (trace.mode == 1) {
      EXPECT_EQ(trace.seen.len(), 65u);
      EXPECT_EQ(rt.doc.event_state->overflow.cap, 0u);  // only one successor ever waits
    } else if (trace.mode == 2) {
      EXPECT_EQ(trace.seen.len(), 65u);
      EXPECT(iw_test_edit_probes <= 8u * trace.seen.len());
    } else EXPECT(trace.seen.str() == Str("UX"));
    EXPECT(t.base()->text == (trace.mode == 3 ? Str("X") : trace.seen.str()));
  }
  log = nullptr;
}

ISOLATED_TEST(platform_win32_ime_reveal_during_ordinary_text) {
  wchar_t desktop[64];
  swprintf_s(desktop, L"inkwell-ime-%lu", GetCurrentProcessId());
  REQUIRE(enter_nonvisible_desktop(desktop));
  REQUIRE(ready());
  ImeFieldWindow t;
  static ui::StateHandle<bool> masked;
  struct Trace { ImeFieldWindow& window; String seen; int pass = 0; } trace{t};
  static Trace* log;
  log = &trace;
  REQUIRE(t.open(SW_SHOWNA, []() {
    masked = ui::use_state(true);
    return ui::div("", ui::el(ui::Tag::Input, "h-8 w-40")
        ->attr("type", masked.get() ? Str("password") : Str("text"))
        ->on(ui::EventType::Text, [](ui::Event& e) {
          log->seen.append(e.text);
          if (e.text != Str("U")) return;
          auto& w = log->window;
          auto& rt = w.app.rt;
          masked.set(false);
          rt.ui.render();
          ui::text_input_frame(&rt.text_input);
          EXPECT(w.base() == e.target && rt.doc.focus == e.target && w.w->ime_enabled);
          ime_before_read();
          SendMessageW(w.w->hwnd, WM_IME_STARTCOMPOSITION, 0, 0);
          SendMessageW(w.w->hwnd, WM_IME_COMPOSITION, 0, GCS_RESULTSTR);
          if (log->pass == 1) e.prevent_default();
          if (log->pass == 2) window_ime_finish(w.w, false);
        }));
  }));
  auto& rt = t.app.rt;
  auto* field = t.base();
  rt.ui.focus(field);
  for (; trace.pass < 3; ++trace.pass) {
    masked.set(true);
    rt.ui.render();
    rt.ui.set_element_text(field, {});
    ui::text_input_frame(&rt.text_input);
    ime_before_read();
    REQUIRE(field == t.base() && rt.doc.focus == field && !t.w->ime_enabled);
    trace.seen.clear();
    fake.result = L"X";
    SendMessageW(t.w->hwnd, WM_CHAR, 'U', 1);
    EXPECT(trace.seen.str() == Str("UX"));
    EXPECT(field->text == (trace.pass == 0 ? Str("UX") : trace.pass == 1 ? Str("X") : Str("U")));
  }
  log = nullptr;
}

TEST(platform_win32_ime_messages) {
  if (!ready()) return;
  ManualImeDeadline manual;
  RestoreImm restore_imm;
  g.imm = {.tried = true,
           .GetContext = fake_get_context,
           .ReleaseContext = fake_release_context,
           .GetCompositionStringW = fake_get_string,
           .SetCompositionWindow = fake_set_composition_window,
           .SetCandidateWindow = fake_set_candidate_window,
           .AssociateContextEx = fake_associate,
           .NotifyIME = fake_notify};
  Recorder app;
  CloseWindowOnExit window{hidden_window(&app)};
  Window* w = window.w;
  REQUIRE(w);
  HWND h = w->hwnd;

  // Start sends nothing yet: the first composition string does.
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  EXPECT_EQ(app.events.len, 0);
  static const u8 input[] = {ATTR_INPUT, ATTR_INPUT};
  fake = {.comp = L"\u304B\u306A", .attrs = input, .cursor = 2};
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS);
  REQUIRE_EQ(app.events.len, 2);
  EXPECT(app.events[0].kind == EventKind::CompositionStart);
  EXPECT(app.events[1].kind == EventKind::CompositionUpdate);
  EXPECT_EQ(app.events[1].text.str(), "\xE3\x81\x8B\xE3\x81\xAA");
  EXPECT_EQ(app.events[1].caret, 6);
  REQUIRE_EQ(app.events[1].segments.len, 1);
  EXPECT(app.events[1].segments[0].style == ImeStyle::Input);

  // Converted: the first clause is the target, the caret at its end.
  static const u8 conv[] = {ATTR_TARGET_CONVERTED, ATTR_CONVERTED};
  fake = {.comp = L"\u4EEE\u540D", .attrs = conv, .cursor = 1};
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR | GCS_COMPATTR | GCS_CURSORPOS);
  REQUIRE_EQ(app.events.len, 3);
  const Recorder::Rec& u = app.events[2];
  EXPECT(u.kind == EventKind::CompositionUpdate && u.caret == 3);
  REQUIRE_EQ(u.segments.len, 2);
  EXPECT(u.segments[0].style == ImeStyle::Target && u.segments[0].end == 3);
  EXPECT(u.segments[1].style == ImeStyle::Converted && u.segments[1].end == 6);

  // A result and a new composition in one message: End (carrying the result), the committed text,
  // Start, Update.
  fake = {.comp = L"\u3067", .cursor = 1, .result = L"\u4EEE\u540D"};
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_RESULTSTR | GCS_COMPSTR | GCS_CURSORPOS);
  REQUIRE_EQ(app.events.len, 8);
  EXPECT(app.events[3].kind == EventKind::CompositionEnd);
  EXPECT_EQ(app.events[3].text.str(), "\xE4\xBB\xAE\xE5\x90\x8D");
  EXPECT(app.events[4].kind == EventKind::Text && app.events[4].text.str() == "\xE4\xBB\xAE");
  EXPECT(app.events[5].kind == EventKind::Text && app.events[5].text.str() == "\xE5\x90\x8D");
  EXPECT(app.events[6].kind == EventKind::CompositionStart);
  EXPECT(app.events[7].kind == EventKind::CompositionUpdate && app.events[7].text.str() == "\xE3\x81\xA7");
  EXPECT(w->composing);

  // Keys the input method takes (VK_PROCESSKEY) are not the app's.
  SendMessageW(h, WM_KEYDOWN, VK_PROCESSKEY, 1);
  EXPECT_EQ(app.events.len, 8);

  // Finishing commits through the input method and ends the composition.
  window_ime_finish(w, true);
  EXPECT_EQ(fake.notified, CPS_COMPLETE);
  REQUIRE_EQ(app.events.len, 9);
  EXPECT(app.events[8].kind == EventKind::CompositionEnd);
  EXPECT(!w->composing);
  SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);  // the input method's own end: nothing more
  EXPECT_EQ(app.events.len, 9);

  // Cancel: Start, Update, the emptied string (lParam 0), End with no text.
  fake = {.comp = L"x", .cursor = 1};
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  SendMessageW(h, WM_IME_COMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);
  REQUIRE_EQ(app.events.len, 13);
  EXPECT(app.events[11].kind == EventKind::CompositionUpdate && app.events[11].text.len() == 0);
  EXPECT(app.events[12].kind == EventKind::CompositionEnd && app.events[12].text.len() == 0);

  // Turning input methods off and on reaches IMM once the app is idle (switching goes through TSF
  // to every text service: milliseconds; an animation's frames do not wait for it), once, with the
  // last state. While frames run on, it waits half a second at most.
  fake.associations = 0;
  window_set_ime_enabled(w, false);
  frame(w);
  w->requests.requested = true;  // an animation runs
  ime_after_frames();
  EXPECT_EQ(fake.associations, 0u);
  EXPECT(g.ime_switch_at != 0);
  g.ime_switch_at = time_ns();  // the wait is over
  ime_after_frames();
  EXPECT_EQ(fake.associated, 0u);
  EXPECT_EQ(fake.associations, 1u);
  EXPECT_EQ(g.ime_switch_at, 0u);
  w->requests.requested = false;
  window_set_ime_enabled(w, true);
  window_set_ime_enabled(w, false);
  frame(w);
  ime_after_frames();
  EXPECT_EQ(fake.associations, 1u);  // on and off again before the frame: nothing to tell
  window_set_ime_enabled(w, true);
  frame(w);
  EXPECT_EQ(fake.associations, 1u);
  ime_after_frames();  // no frame pending: idle
  EXPECT_EQ(fake.associated, IACE_DEFAULT);
  EXPECT_EQ(fake.associations, 2u);

  // Typed text carries its UTF-8; a surrogate pair is one code point.
  app.events.clear();
  SendMessageW(h, WM_CHAR, 'x', 1);
  SendMessageW(h, WM_CHAR, 0xD83D, 1);
  SendMessageW(h, WM_CHAR, 0xDE00, 1);
  REQUIRE_EQ(app.events.len, 2);
  EXPECT(app.events[0].text.str() == "x");
  EXPECT(app.events[1].text.str() == "\xF0\x9F\x98\x80");

  // Where the composition is, for input methods that ask.
  window_set_ime_rect(w, {10, 20, 12, 40});
  IMECHARPOSITION cp = {};
  cp.dwSize = sizeof cp;
  EXPECT_EQ(SendMessageW(h, WM_IME_REQUEST, IMR_QUERYCHARPOSITION, (LPARAM)&cp), 1);
  POINT expect = {(LONG)lroundf(10 * w->scale), (LONG)lroundf(20 * w->scale)};
  ClientToScreen(h, &expect);
  EXPECT(cp.pt.x == expect.x && cp.pt.y == expect.y);
  EXPECT_EQ(cp.cLineHeight, (UINT)(lroundf(40 * w->scale) - lroundf(20 * w->scale)));

  // The caret moving places nothing while nothing is composed (each placement is a trip through
  // TSF); a composition's start places the candidate list at the caret, and so does each move
  // during it, after the frame.
  fake = {};
  window_set_ime_rect(w, {30, 20, 32, 40});
  window_set_ime_rect(w, {40, 20, 42, 40});
  frame(w);
  EXPECT_EQ(fake.placements, 0u);
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  EXPECT_EQ(fake.placements, 1u);
  EXPECT(fake.placed.x == lroundf(40 * w->scale) && fake.placed.y == lroundf(20 * w->scale));
  fake.comp = L"x";
  fake.cursor = 1;
  SendMessageW(h, WM_IME_COMPOSITION, 0, GCS_COMPSTR);
  EXPECT(w->composing);
  window_set_ime_rect(w, {50, 20, 52, 40});
  EXPECT_EQ(fake.placements, 1u);
  frame(w);
  EXPECT_EQ(fake.placements, 2u);
  EXPECT(fake.placed.x == lroundf(50 * w->scale));
  window_set_ime_rect(w, {50, 20, 52, 40});  // the same caret
  frame(w);
  EXPECT_EQ(fake.placements, 2u);
  SendMessageW(h, WM_IME_COMPOSITION, 0, 0);
  SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);
  EXPECT(!w->composing);
  // The next composition places again at the same caret: the thread's input context is shared by
  // its windows, another one may have placed it in between.
  SendMessageW(h, WM_IME_STARTCOMPOSITION, 0, 0);
  EXPECT_EQ(fake.placements, 3u);
  SendMessageW(h, WM_IME_ENDCOMPOSITION, 0, 0);
}

// Records what IMM had when each Text event's message was read.
struct ImeAtText final : App {
  Array<DWORD> associated;
  void on_event(Window*, const Event& e) override {
    if (e.kind == EventKind::Text) associated.push(fake.associated);
  }
  void on_frame(Window*) override {}
};

// Input methods take keys as they are read: a key waiting when the message loop reads its next
// message meets the state the app asked for (a click or Tab focused a text input just before it),
// even before the frame. Without one, the change waits (here: an app's own loop, never idle, until
// the wait is over).
TEST(platform_win32_ime_state_before_keys) {
  if (!ready()) return;
  ManualImeDeadline manual;
  RestoreImm restore_imm;
  RestoreKeysWaiting restore_keys;
  g.imm = {.tried = true,
           .GetContext = fake_get_context,
           .ReleaseContext = fake_release_context,
           .GetCompositionStringW = fake_get_string,
           .SetCompositionWindow = fake_set_composition_window,
           .SetCandidateWindow = fake_set_candidate_window,
           .AssociateContextEx = fake_associate,
           .NotifyIME = fake_notify};
  fake = {};
  ImeAtText app;
  CloseWindowOnExit window{hidden_window(&app)};
  Window* w = window.w;
  REQUIRE(w);
  pump();

  g.keys_waiting = [] { return true; };
  window_set_ime_enabled(w, false);
  PostMessageW(w->hwnd, WM_CHAR, 'k', 1);
  pump();
  REQUIRE_EQ(app.associated.len, 1);
  EXPECT_EQ(app.associated[0], 0u);  // turned off before the key was read

  g.keys_waiting = [] { return false; };
  window_set_ime_enabled(w, true);
  // No key yet, the switch waits: keys stay queued (one may come between the check and the read),
  // everything else is read.
  UINT flags = ime_before_read();
  EXPECT(!(flags & (QS_KEY << 16)));
  EXPECT((flags & PM_REMOVE) && (flags & PM_QS_POSTMESSAGE) == PM_QS_POSTMESSAGE && (flags & PM_QS_SENDMESSAGE) &&
         (flags & PM_QS_PAINT) && (flags & (QS_MOUSE << 16)) && (flags & (QS_RAWINPUT << 16)));
  EXPECT_EQ(fake.associations, 1u);
  PostMessageW(w->hwnd, WM_CHAR, 'm', 1);
  pump();
  REQUIRE_EQ(app.associated.len, 2);
  EXPECT_EQ(app.associated[1], 0u);  // no key waiting: the message was read first
  EXPECT_EQ(fake.associations, 1u);  // an app's own loop is never idle: the switch waits
  EXPECT(g.ime_switch_at != 0);
  g.ime_switch_at = time_ns();  // the wait is over
  pump();
  EXPECT_EQ(fake.associated, IACE_DEFAULT);
  EXPECT_EQ(fake.associations, 2u);
  EXPECT_EQ(ime_before_read(), (UINT)PM_REMOVE);  // nothing waits: keys are read again
}

// Animates for frames_left frames (timed ones, like a 60 Hz animation; endless: until input methods
// switched), recording at each what IMM had, then quits.
struct ImeAnimating final : App {
  u32 frames_left = 0;
  bool endless = false;
  Array<u32> associations;  // fake.associations at each frame
  void on_event(Window*, const Event&) override {}
  void on_frame(Window* w) override {
    associations.push(fake.associations);
    if (endless && associations.len == 2) {
      EXPECT(g.ime_switch_at && !ime_switch_due(time_ns()));
      g.ime_switch_at = time_ns();  // the wait expires during the animation
    }
    if (endless ? fake.associations == 0 : frames_left-- > 0) window_request_frame_at(w, time_ns() + 16'000'000);
    else quit(0);
  }
};

// The run loop switches input methods once no frame is pending: an opening popover's animation
// runs its frames first. An endless one waits half a second at most.
TEST(platform_win32_ime_switch_when_idle) {
  if (!ready()) return;
  // Its frames never wait for the switch, however slow the machine: the wait outlasts them.
  ManualImeDeadline manual;
  RestoreImm restore;
  g.imm = {.tried = true,
           .GetContext = fake_get_context,
           .ReleaseContext = fake_release_context,
           .GetCompositionStringW = fake_get_string,
           .SetCompositionWindow = fake_set_composition_window,
           .SetCandidateWindow = fake_set_candidate_window,
           .AssociateContextEx = fake_associate,
           .NotifyIME = fake_notify};
  fake = {};
  ImeAnimating app;
  CloseWindowOnExit window{hidden_window(&app)};
  Window* w = window.w;
  REQUIRE(w);
  pump();

  app.frames_left = 4;
  window_set_ime_enabled(w, false);
  window_request_frame(w);
  run_loop();
  g.quit = false;
  EXPECT_EQ(app.associations.len, 5);
  for (u32 n : app.associations) EXPECT_EQ(n, 0u);  // no frame of the animation waited for it
  EXPECT_EQ(fake.associations, 1u);                  // then idle: switched before quitting
  EXPECT_EQ(fake.associated, 0u);

  // An endless animation: the second frame expires the deadline.
  app.associations.clear();
  app.endless = true;
  fake.associations = 0;
  window_set_ime_enabled(w, true);
  window_request_frame(w);
  run_loop();
  g.quit = false;
  EXPECT_EQ(fake.associations, 1u);
  EXPECT_EQ(fake.associated, IACE_DEFAULT);
  REQUIRE(app.associations.len >= 3);
  EXPECT_EQ(app.associations[0], 0u);
  EXPECT_EQ(app.associations[1], 0u);
  EXPECT_EQ(app.associations.last(), 1u);
}

// ---------------------------------------------------------------------------------------------
// Drag and drop

// A data object offering text, HTML, files, a PNG as a stream and a custom format.
struct TestData final : IDataObject {
  LONG refs = 1;
  struct Item {
    UINT cf;
    Array<u8> bytes;
    bool stream;
  };
  Array<Item> items;
  decltype(&CreateStreamOnHGlobal) make_stream = nullptr;

  void add(UINT cf, const void* p, usize n, bool stream = false) {
    Item& it = items.emplace();
    it.cf = cf;
    it.bytes.append((const u8*)p, (u32)n);
    it.stream = stream;
  }
  Item* find(const FORMATETC* f) {
    for (Item& it : items)
      if (it.cf == f->cfFormat && (f->tymed & (it.stream ? TYMED_ISTREAM : TYMED_HGLOBAL))) return &it;
    return nullptr;
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IDataObject)) {
      *out = static_cast<IDataObject*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override { return (ULONG)InterlockedDecrement(&refs); }  // on the stack
  HRESULT STDMETHODCALLTYPE GetData(FORMATETC* f, STGMEDIUM* m) override {
    Item* it = find(f);
    if (!it) return DV_E_FORMATETC;
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, it->bytes.len);
    memcpy(GlobalLock(h), it->bytes.data, it->bytes.len);
    GlobalUnlock(h);
    *m = {};
    if (it->stream) {
      IStream* s = nullptr;
      if (FAILED(make_stream(h, TRUE, &s))) return E_FAIL;
      m->tymed = TYMED_ISTREAM;
      m->pstm = s;
      LARGE_INTEGER end = {};
      s->Seek(end, STREAM_SEEK_END, nullptr);  // readers must seek back to the start
    } else {
      m->tymed = TYMED_HGLOBAL;
      m->hGlobal = h;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetDataHere(FORMATETC*, STGMEDIUM*) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE QueryGetData(FORMATETC* f) override { return find(f) ? S_OK : DV_E_FORMATETC; }
  HRESULT STDMETHODCALLTYPE GetCanonicalFormatEtc(FORMATETC*, FORMATETC* out) override {
    out->ptd = nullptr;
    return E_NOTIMPL;
  }
  // What a target told the source through SetData (DROPEFFECT values by format).
  struct Told {
    UINT cf;
    DWORD value;
  };
  Array<Told> told;
  DWORD told_value(UINT cf, DWORD none = 0xFFFFFFFF) const {
    for (const Told& t : told)
      if (t.cf == cf) return t.value;
    return none;
  }
  HRESULT STDMETHODCALLTYPE SetData(FORMATETC* f, STGMEDIUM* m, BOOL release) override {
    if (m->tymed != TYMED_HGLOBAL || GlobalSize(m->hGlobal) < sizeof(DWORD)) return E_NOTIMPL;
    DWORD v;
    memcpy(&v, GlobalLock(m->hGlobal), sizeof v);
    GlobalUnlock(m->hGlobal);
    told.push({f->cfFormat, v});
    if (release) GlobalFree(m->hGlobal);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE EnumFormatEtc(DWORD, IEnumFORMATETC**) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override { return OLE_E_ADVISENOTSUPPORTED; }
  HRESULT STDMETHODCALLTYPE DUnadvise(DWORD) override { return OLE_E_ADVISENOTSUPPORTED; }
  HRESULT STDMETHODCALLTYPE EnumDAdvise(IEnumSTATDATA**) override { return OLE_E_ADVISENOTSUPPORTED; }
};

TEST(platform_win32_drop_target) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  Str custom[] = {"application/x-inkwell-test"};
  window_set_drop_target(w, true, {custom, 1});
  REQUIRE(w->drop);  // registered right away: the window counts as shown
  DropTarget* t = w->drop;

  ArenaScope scope(scratch());
  TestData data;
  data.make_stream = (decltype(data.make_stream))(void*)GetProcAddress(GetModuleHandleW(L"ole32.dll"), "CreateStreamOnHGlobal");
  REQUIRE(data.make_stream);
  register_formats();
  const wchar_t text[] = L"dropped\r\ntext";
  data.add(CF_UNICODETEXT, text, sizeof text);
  Str html = pu::cf_html_encode(scratch(), "<i>dropped</i>");
  data.add(g.cf.html, html.ptr, html.len());
  Str files[] = {"C:\\a.txt", "C:\\b c\\d.md"};
  Slice<const u8> drop = pu::hdrop_encode(scratch(), {files, 2});
  data.add(CF_HDROP, drop.data, drop.len);
  u8 px[4] = {1, 2, 3, 4};
  Slice<const u8> png = pu::png_encode_rgba(scratch(), px, 1, 1, 4);
  data.add(g.cf.png, png.data, png.len, true);
  data.add(custom_format(custom[0]), "abc", 3);

  POINT client = {(LONG)lroundf(30 * w->scale), (LONG)lroundf(40 * w->scale)};
  POINT screen = client;
  ClientToScreen(w->hwnd, &screen);
  POINTL pt = {screen.x, screen.y};
  app.answer = DropCopy;
  DWORD effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  EXPECT_EQ(t->DragEnter(&data, MK_LBUTTON | MK_CONTROL, pt, &effect), S_OK);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_COPY);
  REQUIRE_EQ(app.events.len, 1);
  const Recorder::Rec& enter = app.events[0];
  EXPECT(enter.kind == EventKind::DragEnter);
  EXPECT_EQ(enter.formats, FormatAll);
  EXPECT_EQ(enter.effects, DropCopy | DropMove);
  EXPECT_EQ(enter.mods & ModCtrl, ModCtrl);
  EXPECT_NEAR(enter.pos.x, 30, 0.01);
  EXPECT_NEAR(enter.pos.y, 40, 0.01);

  // OLE repeats DragOver while the pointer rests: one event per change only.
  app.answer = DropMove;
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  t->DragOver(MK_LBUTTON | MK_CONTROL, pt, &effect);
  EXPECT_EQ(app.events.len, 1);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_COPY);  // the answer to the last event stands
  pt.x += 5;
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  t->DragOver(MK_LBUTTON, pt, &effect);
  EXPECT_EQ(app.events.len, 2);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_MOVE);
  // An effect the source does not allow becomes one it does.
  app.answer = DropLink;
  pt.x += 5;
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  t->DragOver(MK_LBUTTON, pt, &effect);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_COPY);

  app.answer = DropMove;
  pt.x += 5;
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  t->DragOver(MK_LBUTTON, pt, &effect);
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  EXPECT_EQ(t->Drop(&data, 0, pt, &effect), S_OK);
  // Files the app moves: an optimized move, so the source deletes nothing (the app moves them).
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_NONE);
  EXPECT_EQ(data.told_value(g.cf.performed), (DWORD)DROPEFFECT_NONE);
  EXPECT_EQ(data.told_value(g.cf.logical), (DWORD)DROPEFFECT_MOVE);
  const Recorder::Rec& dropped = app.events.last();
  EXPECT(dropped.kind == EventKind::Drop);
  EXPECT_EQ(dropped.data.text, "dropped\ntext");
  EXPECT_EQ(dropped.data.html, "<i>dropped</i>");
  REQUIRE_EQ(dropped.data.files.len, 2);
  EXPECT_EQ(dropped.data.files[1], "C:\\b c\\d.md");
  EXPECT(dropped.data.png.len == png.len && memcmp(dropped.data.png.data, png.data, png.len) == 0);
  REQUIRE_EQ(dropped.data.custom.len, 1);
  EXPECT(dropped.data.custom[0].bytes.len == 3 && memcmp(dropped.data.custom[0].bytes.data, "abc", 3) == 0);
  EXPECT(!t->data);

  // A drag that leaves.
  u32 n = app.events.len;
  effect = DROPEFFECT_COPY;
  t->DragEnter(&data, 0, pt, &effect);
  t->DragLeave();
  REQUIRE_EQ(app.events.len, n + 2);
  EXPECT(app.events.last().kind == EventKind::DragLeave);
  EXPECT_EQ(data.refs, 1);  // every reference the target took is back

  // Other data the app moves: a plain move, the source deletes its copy.
  TestData plain;
  plain.add(CF_UNICODETEXT, text, sizeof text);
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  t->DragEnter(&plain, 0, pt, &effect);
  effect = DROPEFFECT_COPY | DROPEFFECT_MOVE;
  EXPECT_EQ(t->Drop(&plain, 0, pt, &effect), S_OK);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_MOVE);
  EXPECT_EQ(plain.told_value(g.cf.performed), 0xFFFFFFFFu);  // nothing said
  EXPECT_EQ(plain.told_value(g.cf.logical), 0xFFFFFFFFu);

  window_set_drop_target(w, false);
  EXPECT(!w->drop);
  window_set_drop_target(w, true);
  EXPECT(w->drop);
  close(w);  // revokes it
}

// The data object of a drag or a clipboard write, and what the source makes of a target's report.
TEST(platform_win32_transfer_object) {
  if (!ready()) return;
  REQUIRE(ole_init());
  ArenaScope scope(scratch());
  Str files[] = {"C:\\a.txt", "C:\\b c\\d.md"};
  TransferObject* o = transfer_object({.text = "x\ny", .files = {files, 2}, .files_effect = DropMove}, true);
  IEnumFORMATETC* e = nullptr;
  REQUIRE_EQ(o->EnumFormatEtc(DATADIR_GET, &e), S_OK);
  FORMATETC f[8];
  ULONG got = 0;
  e->Next(8, f, &got);
  e->Release();
  REQUIRE_EQ(got, 3u);
  EXPECT(f[0].cfFormat == CF_UNICODETEXT && f[1].cfFormat == CF_HDROP && f[2].cfFormat == g.cf.drop_effect);
  FORMATETC q = {CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_ISTREAM};
  EXPECT_EQ(o->QueryGetData(&q), DV_E_TYMED);
  q.cfFormat = CF_BITMAP;
  q.tymed = TYMED_HGLOBAL;
  EXPECT_EQ(o->QueryGetData(&q), DV_E_FORMATETC);
  q.cfFormat = (CLIPFORMAT)g.cf.drop_effect;
  STGMEDIUM m = {};
  REQUIRE_EQ(o->GetData(&q, &m), S_OK);
  EXPECT_EQ(read_dword(m.hGlobal), 2u);  // a cut: DROPEFFECT_MOVE, as Explorer's
  g.ole.ReleaseStgMedium(&m);
  TransferData in;
  DataObjectSource src(o);
  REQUIRE(read_formats(src, scratch(), &in, FormatAll, {}));
  EXPECT_EQ(in.text, "x\ny");
  REQUIRE_EQ(in.files.len, 2);
  EXPECT_EQ(in.files[1], files[1]);
  EXPECT(in.files_effect == DropMove);
  o->Release();

  // A drag offers no Preferred DropEffect (the target's modifier keys choose); what the target
  // reports is kept and handed back.
  o = transfer_object({.files = {files, 1}}, false);
  EXPECT_EQ(o->QueryGetData(&q), DV_E_FORMATETC);
  set_effect_data(o, g.cf.performed, DROPEFFECT_NONE);
  set_effect_data(o, g.cf.logical, DROPEFFECT_MOVE);
  q.cfFormat = (CLIPFORMAT)g.cf.logical;
  REQUIRE_EQ(o->GetData(&q, &m), S_OK);
  EXPECT_EQ(read_dword(m.hGlobal), (DWORD)DROPEFFECT_MOVE);
  g.ole.ReleaseStgMedium(&m);
  const DWORD all = DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK;
  DragResult r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_NONE, *o, all);
  EXPECT(r.effect == DropMove && !r.delete_source);  // an optimized move: the target moved them
  r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_NONE, *o, DROPEFFECT_COPY);
  EXPECT(r.effect == DropNone);  // not a move the source allowed
  r = drag_result(DRAGDROP_S_CANCEL, DROPEFFECT_NONE, *o, all);
  EXPECT(r.effect == DropNone);
  set_effect_data(o, g.cf.performed, DROPEFFECT_MOVE);  // an unoptimized move: the source deletes
  r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_MOVE, *o, all);
  EXPECT(r.effect == DropMove && r.delete_source);
  set_effect_data(o, g.cf.performed, DROPEFFECT_COPY);
  r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_MOVE, *o, all);
  EXPECT(r.effect == DropCopy && !r.delete_source);
  o->Release();

  // Targets that report nothing: DoDragDrop's effect.
  o = transfer_object({.text = "t"}, false);
  r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_MOVE, *o, all);
  EXPECT(r.effect == DropMove && r.delete_source);
  r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_LINK, *o, all);
  EXPECT(r.effect == DropLink);
  r = drag_result(DRAGDROP_S_DROP, DROPEFFECT_NONE, *o, all);
  EXPECT(r.effect == DropNone);
  o->Release();

  // The drag follows its button: released drops, another button or Escape cancels.
  DropSource* s = heap_new<DropSource>();
  s->button = MK_RBUTTON;
  EXPECT_EQ(s->QueryContinueDrag(FALSE, MK_RBUTTON | MK_SHIFT), S_OK);
  EXPECT_EQ(s->QueryContinueDrag(FALSE, MK_SHIFT), DRAGDROP_S_DROP);
  EXPECT_EQ(s->QueryContinueDrag(FALSE, MK_RBUTTON | MK_LBUTTON), DRAGDROP_S_CANCEL);
  EXPECT_EQ(s->QueryContinueDrag(TRUE, MK_RBUTTON), DRAGDROP_S_CANCEL);
  s->Release();

  // No drag without a button down (it would drop wherever the pointer is at once).
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  w->buttons = 0;
  bool called = false;
  EXPECT(!drag_start(w, {.data = {.text = "t"}}, [&](const DragResult&) { called = true; }));
  run_posted();
  EXPECT(!called);
  close(w);
}

// Closes its window, or stops taking drops, from inside one kind of drag event (a file dropped on
// an empty window opens in a new one, and the empty one closes).
struct Closer final : App {
  EventKind on = EventKind::Drop;
  bool destroy = true;  // else window_set_drop_target(w, false)
  u32 events = 0;
  void on_event(Window* w, const Event& e) override {
    events++;
    if (e.kind == EventKind::DragEnter || e.kind == EventKind::DragOver || e.kind == EventKind::Drop)
      window_set_drop_effect(w, DropCopy);
    if (e.kind != on) return;
    if (destroy) window_destroy(w);
    else window_set_drop_target(w, false);
  }
  void on_frame(Window*) override {}
};

POINTL screen_point(Window* w, LONG x, LONG y) {
  POINT p = {x, y};
  ClientToScreen(w->hwnd, &p);
  return {p.x, p.y};
}

TEST(platform_win32_drop_target_revoked_by_handler) {
  if (!ready()) return;
  TestData data;
  const wchar_t text[] = L"dropped";
  data.add(CF_UNICODETEXT, text, sizeof text);
  const EventKind kinds[] = {EventKind::DragEnter, EventKind::DragOver, EventKind::Drop, EventKind::DragLeave};
  for (EventKind kind : kinds) {
    for (int destroy = 0; destroy < 2; destroy++) {
      Closer app;
      app.on = kind;
      app.destroy = destroy;
      Window* w = hidden_window(&app);
      REQUIRE(w);
      window_set_drop_target(w, true);
      REQUIRE(w->drop);
      // Revoking releases the window's reference and OLE's: the target goes when the call that
      // revoked it returns, so t is not used after that call.
      DropTarget* t = w->drop;
      POINTL pt = screen_point(w, 20, 20);
      DWORD effect = DROPEFFECT_COPY;
      EXPECT_EQ(t->DragEnter(&data, MK_LBUTTON, pt, &effect), S_OK);
      if (kind == EventKind::DragEnter) {
        EXPECT_EQ(effect, (DWORD)DROPEFFECT_NONE);
      } else {
        EXPECT_EQ(effect, (DWORD)DROPEFFECT_COPY);
        pt.x += 4;
        effect = DROPEFFECT_COPY;
        if (kind == EventKind::DragOver) {
          EXPECT_EQ(t->DragOver(MK_LBUTTON, pt, &effect), S_OK);
          EXPECT_EQ(effect, (DWORD)DROPEFFECT_NONE);
        } else if (kind == EventKind::Drop) {
          EXPECT_EQ(t->Drop(&data, 0, pt, &effect), S_OK);
          EXPECT_EQ(effect, (DWORD)DROPEFFECT_COPY);  // the app took the data, then closed
        } else {
          EXPECT_EQ(t->DragLeave(), S_OK);
        }
      }
      EXPECTF(destroy ? w->dead : !w->dead && !w->drop, "event %d, destroy %d", (int)kind, destroy);
      EXPECT_EQ(data.refs, 1);  // the data object is released
      close(w);
    }
  }

  // OLE's drag loop may keep the target past the revocation: the rest of the drag is refused
  // without events.
  Closer app;
  app.on = EventKind::DragEnter;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  window_set_drop_target(w, true);
  REQUIRE(w->drop);
  DropTarget* t = w->drop;
  t->AddRef();
  POINTL pt = screen_point(w, 20, 20);
  DWORD effect = DROPEFFECT_COPY;
  t->DragEnter(&data, MK_LBUTTON, pt, &effect);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_NONE);
  EXPECT(w->dead);
  u32 n = app.events;
  pt.x += 4;
  effect = DROPEFFECT_COPY;
  t->DragOver(MK_LBUTTON, pt, &effect);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_NONE);
  effect = DROPEFFECT_COPY;
  t->Drop(&data, 0, pt, &effect);
  EXPECT_EQ(effect, (DWORD)DROPEFFECT_NONE);
  t->DragLeave();
  EXPECT_EQ(app.events, n);
  EXPECT_EQ(data.refs, 1);
  EXPECT_EQ(t->Release(), 0u);
  close(w);
}

// ---------------------------------------------------------------------------------------------
// Clipboard formats as other apps see them

CLIPBOARD_TEST(platform_win32_clipboard_formats) {
  if (!ready()) return;
  iw::test_platform::PrivateClipboard clip;
  if (!clip.ok) return;
  ArenaScope scope(scratch());
  REQUIRE(clipboard_write({.text = "a\nb", .html = "<b>\xC3\xA9</b>"}));
  REQUIRE(open_clipboard());
  // Text with CRLF line breaks, HTML in a CF_HTML envelope with byte offsets, out of history.
  HANDLE h = GetClipboardData(CF_UNICODETEXT);
  const wchar_t* t = h ? (const wchar_t*)GlobalLock(h) : nullptr;
  EXPECT(t && wcscmp(t, L"a\r\nb") == 0);
  if (t) GlobalUnlock(h);
  Slice<const u8> b;
  ClipboardSource src;
  REQUIRE(src.get(g.cf.html, scratch(), &b));
  pu::CfHtml cf;
  REQUIRE(pu::cf_html_decode(Str((const char*)b.data, b.len), &cf));
  EXPECT_EQ(cf.fragment, "<b>\xC3\xA9</b>");
  EXPECT(IsClipboardFormatAvailable(g.cf.exclude));
  EXPECT(IsClipboardFormatAvailable(CF_TEXT));  // synthesized for old readers
  // An image another app put as a DIB only: read back as PNG.
  EmptyClipboard();
  u8 dib[40 + 4] = {40};
  dib[4] = 1;   // width
  dib[8] = 1;   // height
  dib[12] = 1;  // planes
  dib[14] = 24;
  dib[40] = 10, dib[41] = 20, dib[42] = 30;
  set_global(CF_DIB, dib, sizeof dib, 0);
  set_excluded();
  CloseClipboard();
  TransferData in;
  REQUIRE(clipboard_read(scratch(), &in, FormatPng));
  REQUIRE(in.png.len > 0);
  EXPECT(starts_with(Str((const char*)in.png.data, in.png.len), "\x89PNG"));
  EXPECT_EQ(clipboard_formats(), FormatPng);
}

// Another app holding the clipboard open (clipboard managers and remote desktop clients do, for a
// moment), from a thread of its own until stop().
struct ClipboardHolder {
  bool opened = false;  // published by tried
  test::ThreadFlag tried, release;
  Thread* thread = nullptr;
  ClipboardHolder() {
    thread = thread_start(
        [h = this] {
          u64 until = time_ns() + test::kWatchdogNs;
          do {
            if (OpenClipboard(nullptr)) h->opened = true;
            else Sleep(5);
          } while (!h->opened && time_ns() < until);
          h->tried = true;
          if (!h->opened) return;
          while (!h->release) Sleep(1);
          CloseClipboard();
        },
        "clipboard holder");
    while (!tried) Sleep(1);
  }
  ~ClipboardHolder() { stop(); }
  void stop() {
    if (!thread) return;
    release = true;
    thread_join(thread);
    thread = nullptr;
  }
};

// Another app keeps the clipboard open as a test ends: the user's contents and the test lock are
// kept (another test process would save the test's data as the user's), and the contents go back
// once the clipboard is free, here when the next test takes it.
CLIPBOARD_TEST(platform_win32_clipboard_put_back_later) {
  if (!ready()) return;
  // Only this child's noninteractive station is touched, including before acquiring the guard.
  constexpr u8 first[] = {7, 0, 0x85, 1}, second[] = {0, 0xfe, 2, 0, 3};
  CustomData seeds[] = {{"application/x-inkwell-test-a", {first, sizeof first}},
                        {"application/x-inkwell-test-b", {second, sizeof second}}};
  REQUIRE(clipboard_write({.custom = {seeds, 2}}));
  iw::test_platform::PrivateClipboard clip;
  if (!clip.ok) return;
  ClipSnapshot user;  // what the clipboard held
  for (u32 i = 0; i < g.clip_saved->formats.len; i++) {
    user.formats.push(g.clip_saved->formats[i]);
    user.data.emplace().append(g.clip_saved->data[i].data, g.clip_saved->data[i].len);
  }
  REQUIRE(clipboard_write({.text = "a test's data, not the user's"}));
  struct ShortWaits {
    ShortWaits() { g.test_clip_tries = 10; }
    ~ShortWaits() { g.test_clip_tries = 0; }
  } waits;
  {
    ClipboardHolder holder;
    REQUIRE(holder.opened);
    EXPECT(!pu::test_private_clipboard(false));
    EXPECT(g.clip_saved && g.clip_lock);
    // Another test process does not get the lock meanwhile.
    DWORD lock = 0;  // read after join
    Thread* probe = thread_start(
        [&lock] {
          HANDLE m = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE, kTestClipboardLock);
          DWORD r = m ? WaitForSingleObject(m, 0) : WAIT_FAILED;
          if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) ReleaseMutex(m);
          if (m) CloseHandle(m);
          lock = r;
        },
        "clipboard lock probe");
    thread_join(probe);
    EXPECT_EQ((DWORD)lock, (DWORD)WAIT_TIMEOUT);
  }  // the other app closes the clipboard
  REQUIRE(pu::test_private_clipboard(true));  // puts the user's contents back first
  // The clipboard held the user's contents again, not the test's: its new snapshot has exactly
  // them, besides the formats that keep put back contents out of clipboard history.
  auto marker = [](UINT f) { return f == g.cf.exclude || f == g.cf.history || f == g.cf.cloud; };
  u32 same = 0, kept = 0;
  for (UINT f : user.formats) kept += !marker(f);
  for (u32 i = 0; i < g.clip_saved->formats.len; i++) {
    UINT f = g.clip_saved->formats[i];
    if (marker(f)) continue;
    bool found = false;
    for (u32 j = 0; j < user.formats.len && !found; j++) {
      if (user.formats[j] != f) continue;
      const Array<u8>& a = user.data[j];
      const Array<u8>& b = g.clip_saved->data[i];
      found = f == CF_ENHMETAFILE || (a.len == b.len && (!a.len || memcmp(a.data, b.data, a.len) == 0));
    }
    EXPECTF(found, "clipboard format %u is not the one the clipboard held before", f);
    same += found;
  }
  EXPECT_EQ(same, kept);
  EXPECT(kept >= 2);
  for (const CustomData& seed : seeds) {
    UINT format = RegisterClipboardFormatA(seed.type.ptr);
    bool exact = false;
    for (u32 j = 0; j < g.clip_saved->formats.len; j++) {
      const auto& bytes = g.clip_saved->data[j];
      if (g.clip_saved->formats[j] == format)
        exact = bytes.len >= seed.bytes.len && memcmp(bytes.data, seed.bytes.data, seed.bytes.len) == 0;
    }
    EXPECTF(exact, "seeded format %s lost its payload", seed.type.ptr);
  }
}

TEST(platform_win32_shell) {
  if (!ready()) return;
  ArenaScope scope(scratch());
  Folder all[] = {Folder::Home, Folder::Documents, Folder::Desktop, Folder::Downloads, Folder::Config, Folder::Data, Folder::Cache,
                  Folder::Temp};
  for (Folder f : all) {
    Str p = known_folder(scratch(), f);
    EXPECTF(p.len() > 3 && p[1] == ':' && p[p.len() - 1] != '\\', "folder %d: %.*s", (int)f, (int)p.len(), p.ptr);
    DWORD attrs = GetFileAttributesW(utf8_to_wide(scratch(), p));
    EXPECTF(attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY), "folder %d missing: %.*s", (int)f,
            (int)p.len(), p.ptr);
  }
  // Only URLs with a scheme: a path could start a program.
  EXPECT(!open_url(""));
  EXPECT(!open_url("C:\\Windows\\notepad.exe"));
  EXPECT(!open_url("notepad.exe"));
}

// ---------------------------------------------------------------------------------------------
// Occlusion

void move_window(Window* w, RECT r) {
  SetWindowPos(w->hwnd, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
               SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
}

void set_ex_style(HWND h, LONG_PTR add, LONG_PTR remove) {
  SetWindowLongPtrW(h, GWL_EXSTYLE, (GetWindowLongPtrW(h, GWL_EXSTYLE) | add) & ~remove);
}

// Wait for the hook's visibility event, not a fixed number of pump iterations.
bool await_visible(Window* w, bool want) {
  for (u64 until = time_ns() + test::kWatchdogNs; window_visible(w) != want;) {
    pump();
    if (time_ns() >= until) break;
    Sleep(1);
  }
  return window_visible(w) == want;
}

// A window far off screen (a tool window: no taskbar button) and a cover owned by it (above it,
// no taskbar button either), so nothing shows to the user: covered, the tracked window does not
// show, uncovered it does, each change reported by the window event hooks; see-through covers,
// minimizing and the displays turning off; untracked, covered counts as shown.
DESKTOP_TEST(platform_win32_occlusion) {
  if (!ready()) return;
  if (!test::compositor_ready()) return test::skip("no interactive DWM client capture on this desktop");
  Recorder app, cover_app;
  Window* w = hidden_window(&app);
  Window* cover = hidden_window(&cover_app);
  REQUIRE(w && cover);
  set_ex_style(w->hwnd, WS_EX_TOOLWINDOW, 0);
  SetWindowLongPtrW(cover->hwnd, GWLP_HWNDPARENT, (LONG_PTR)w->hwnd);
  move_window(w, {-30000, -30000, -29680, -29800});
  EXPECT(window_visible(w));  // untracked: shows unless minimized
  window_track_occlusion(w, true);
  REQUIRE(window_visible(w));
  EXPECT_EQ(g.occl_tracking, 1u);
  for (HWINEVENTHOOK h : g.occl_hooks) EXPECT(h);
  RECT rc;
  GetClientRect(w->hwnd, &rc);
  MapWindowPoints(w->hwnd, nullptr, (POINT*)&rc, 2);
  RECT over = {rc.left - 20, rc.top - 20, rc.right + 20, rc.bottom + 20};
  move_window(cover, over);  // shown: EVENT_OBJECT_SHOW
  EXPECT(await_visible(w, false));
  EXPECT_EQ(app.count(EventKind::Visibility), 1);
  // Covered, nothing timed: the loop sleeps until an event, and the cover's moves are heard.
  w->requests = {};
  EXPECT_EQ(loop_timeout(time_ns()), INFINITE);
  EXPECT(g.occl_location);
  // Moved off it by code: no show, foreground or move-size event, only the location change.
  RECT half = {over.left, over.top, over.right, rc.top + (rc.bottom - rc.top) / 2};
  SetWindowPos(cover->hwnd, nullptr, half.left, half.top, half.right - half.left, half.bottom - half.top,
               SWP_NOZORDER | SWP_NOACTIVATE);
  EXPECT(await_visible(w, true));
  EXPECT(!g.occl_location);  // shown: hooked no more
  ShowWindow(cover->hwnd, SW_HIDE);
  move_window(cover, over);
  EXPECT(await_visible(w, false));
  EXPECT_EQ(app.count(EventKind::Visibility), 3);

  // See-through covers (no event reports these style changes: checked directly).
  set_ex_style(cover->hwnd, WS_EX_LAYERED, 0);
  SetLayeredWindowAttributes(cover->hwnd, 0, 128, LWA_ALPHA);
  EXPECT(window_shows(w));
  SetLayeredWindowAttributes(cover->hwnd, 0, 255, LWA_ALPHA);
  EXPECT(!window_shows(w));  // layered, opaque
  SetLayeredWindowAttributes(cover->hwnd, RGB(255, 0, 255), 0, LWA_COLORKEY);
  EXPECT(window_shows(w));
  set_ex_style(cover->hwnd, 0, WS_EX_LAYERED);
  set_ex_style(cover->hwnd, WS_EX_TRANSPARENT, 0);  // click-through
  EXPECT(window_shows(w));
  set_ex_style(cover->hwnd, WS_EX_TOOLWINDOW, WS_EX_TRANSPARENT);  // palettes, overlays
  EXPECT(window_shows(w));
  set_ex_style(cover->hwnd, 0, WS_EX_TOOLWINDOW);
  EXPECT(!window_shows(w));
  SetWindowRgn(cover->hwnd, CreateRectRgn(0, 0, 0, 0), FALSE);  // shaped to nothing
  EXPECT(window_shows(w));
  // Shaped to its top half.
  SetWindowRgn(cover->hwnd, CreateRectRgn(0, 0, over.right - over.left, (over.bottom - over.top) / 2), FALSE);
  EXPECT(window_shows(w));
  SetWindowRgn(cover->hwnd, nullptr, FALSE);
  EXPECT(!window_shows(w));
  move_window(cover, {over.left, over.top, over.right, rc.top + (rc.bottom - rc.top) / 2});  // half
  EXPECT(window_shows(w));
  move_window(cover, over);
  EXPECT(!window_shows(w));

  // Cloaked (on another virtual desktop), then hidden: shows again.
  BOOL cloak = TRUE;
  DwmSetWindowAttribute(cover->hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
  EXPECT(await_visible(w, true));
  cloak = FALSE;
  DwmSetWindowAttribute(cover->hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
  EXPECT(await_visible(w, false));
  ShowWindow(cover->hwnd, SW_HIDE);
  EXPECT(await_visible(w, true));
  EXPECT_EQ(app.count(EventKind::Visibility), 6);

  // Minimized and restored (the messages alone: nothing animates on screen).
  SendMessageW(w->hwnd, WM_SIZE, SIZE_MINIMIZED, 0);
  EXPECT(!window_visible(w));
  SendMessageW(w->hwnd, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right - rc.left, rc.bottom - rc.top));
  EXPECT(window_visible(w));
  EXPECT_EQ(app.count(EventKind::Visibility), 8);

  // The displays off (GUID_CONSOLE_DISPLAY_STATE 0), dimmed (2): shows only while on or dimmed.
  struct {
    GUID setting;
    DWORD size;
    DWORD state;
  } power = {kDisplayStateGuid, sizeof(DWORD), 0};
  SendMessageW(w->hwnd, WM_POWERBROADCAST, PBT_POWERSETTINGCHANGE, (LPARAM)&power);
  occlusion_update();
  EXPECT(!window_visible(w));
  power.state = 2;
  SendMessageW(w->hwnd, WM_POWERBROADCAST, PBT_POWERSETTINGCHANGE, (LPARAM)&power);
  occlusion_update();
  EXPECT(window_visible(w));

  // Untracked: covered counts as shown, no events come, the hooks are gone.
  move_window(cover, over);
  EXPECT(await_visible(w, false));
  if (test::verbose()) {
    // A recheck's cost at its worst: the window at the bottom of the z-order, so the walk visits
    // every top-level window.
    SetWindowPos(w->hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    u32 windows = 0, visible = 0;
    for (HWND h = GetTopWindow(nullptr); h; h = GetWindow(h, GW_HWNDNEXT)) {
      windows++;
      visible += IsWindowVisible(h) ? 1 : 0;
    }
    u64 t = time_ns();
    for (u32 i = 0; i < 100; i++) window_shows(w);
    printf("  occlusion: a recheck under %u top-level windows (%u visible): %.1f us\n", windows, visible,
           (f64)(time_ns() - t) * 1e-5);
  }
  window_track_occlusion(w, false);
  EXPECT(window_visible(w));
  EXPECT_EQ(g.occl_tracking, 0u);
  for (HWINEVENTHOOK h : g.occl_hooks) EXPECT(!h);
  EXPECT(!g.occl_location);
  EXPECT(!w->display_notify);
  u32 n = app.count(EventKind::Visibility);
  ShowWindow(cover->hwnd, SW_HIDE);
  for (u32 i = 0; i < 20; i++) {
    pump();
    Sleep(1);
  }
  EXPECT_EQ(app.count(EventKind::Visibility), n);
  close(cover);
  close(w);
}

static ui::StateHandle<bool> g_spinning;

ui::Node* Spinning() {
  g_spinning = ui::use_state(true);
  return ui::div("p-4", ui::icon(g_spinning.get() ? Str("size-6 animate-spin") : Str("size-6"), ui::icons::Loader2));
}

// AppWindow follows the occlusion while animations run: its window, never shown, does not show,
// so the spinner asks for no frames until the window shows; with nothing animating the hooks go.
TEST(platform_win32_app_window_follows_occlusion_while_animating) {
  if (!ready()) return;
  u64 clock = 1000000000;
  ui::AppWindow app(ui::RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell occlusion test", .width = 320, .height = 200}, {.gpu = gpu::SurfaceGpu::None}));
  Window* w = app.window;
  w->shown = true;  // emits events as if shown
  app.rt.mount(Spinning);
  app.on_frame(w);
  EXPECT(app.tracking && w->track_occlusion);
  EXPECT(!app.rt.visible && app.rt.anim_active());
  w->requests = {};
  clock += 20000000;
  app.on_frame(w);
  EXPECT(!w->requests.requested && !w->requests.next_at());  // no animation frame asked for
  w->visible = true;  // as the platform layer finds it uncovered
  app.on_event(w, {.kind = EventKind::Visibility});
  EXPECT(app.rt.visible);
  EXPECT(w->requests.requested || w->requests.next_at());  // the spinner's next frame
  g_spinning.set(false);
  for (u32 i = 0; i < 10 && (app.rt.pending() || app.rt.anim_active()); i++) {
    clock += 20000000;
    app.on_frame(w);
  }
  EXPECT(!app.tracking && !w->track_occlusion);
  EXPECT_EQ(g.occl_tracking, 0u);
  EXPECT(app.rt.visible);
  app.close();
  sweep_dead_windows();
}

// An effect (user code after the frame's submit) closes its own window: the runtime still flushes
// and reads the backend, and AppWindow::on_frame the surface. The close waits for the frame to end
// (under the sanitizers the early destroy was a use after free).
static ui::AppWindow* g_closing_app;
static ui::Node* ClosesItself() {
  ui::use_effect([] { g_closing_app->close(); });
  return ui::txt("p-4", "bye");
}

TEST(platform_win32_app_window_close_from_an_effect_waits_for_the_frame) {
  if (!ready()) return;
  ui::AppWindow app;
  REQUIRE(app.open({.title = "inkwell close test", .width = 160, .height = 120}, {.gpu = gpu::SurfaceGpu::None}));
  g_closing_app = &app;
  app.rt.mount(ClosesItself);
  app.on_frame(app.window);
  EXPECT(!app.window && !app.surface);  // closed once the frame ended
  app.close();                          // again: nothing (the destructor asserts no frame runs)
  g_closing_app = nullptr;
  sweep_dead_windows();
}

static u32 g_loop_ms;
static DWORD WINAPI quit_later(void*) {
  Sleep(g_loop_ms);
  post([] { quit(0); });
  return 0;
}

// Runs the real message loop for ms: how often its waits ended (less the quit's), of them on a
// timeout, the occlusion hooks' events (other windows changing: they wake the loop) and w's frames.
struct LoopRun {
  u64 wakes, timeouts, events, frames;
};
LoopRun run_loop_for(Window* w, u32 ms) {
  g_loop_ms = ms;
  u64 wakes = g.loop_wakes, timeouts = g.loop_timeouts, events = g.occl_events, frames = w->counts.frames;
  HANDLE t = CreateThread(nullptr, 0, quit_later, nullptr, 0, nullptr);
  run_loop();
  WaitForSingleObject(t, INFINITE);
  CloseHandle(t);
  g.quit = false;
  g.exit_code = 0;
  return {g.loop_wakes - wakes - 1, g.loop_timeouts - timeouts, g.occl_events - events, w->counts.frames - frames};
}

// A covered window with a spinner sleeps in the real message loop: no frames and no timed wake
// (occlusion follows events, never a timer). The cover moved off it by code is heard, and the
// spinner's frames run again. INKWELL_IDLE_MS sets how long the covered loop runs (1100 ms:
// longer than the once a second recheck this replaced).
DESKTOP_TEST(platform_win32_covered_spinner_idles_in_the_message_loop) {
  if (!ready()) return;
  if (!test::compositor_ready()) return test::skip("no interactive DWM client capture on this desktop");
  ui::AppWindow app;
  REQUIRE(app.open({.title = "inkwell idle test", .width = 320, .height = 200}, {.gpu = gpu::SurfaceGpu::None}));
  Recorder cover_app;
  Window* w = app.window;
  Window* cover = hidden_window(&cover_app);
  REQUIRE(cover);
  set_ex_style(w->hwnd, WS_EX_TOOLWINDOW, 0);
  SetWindowLongPtrW(cover->hwnd, GWLP_HWNDPARENT, (LONG_PTR)w->hwnd);
  move_window(w, {-30000, -30000, -29680, -29800});
  w->shown = true;
  app.rt.mount(Spinning);
  app.on_frame(w);
  EXPECT(app.tracking);
  REQUIRE(window_visible(w));
  RECT rc;
  GetClientRect(w->hwnd, &rc);
  MapWindowPoints(w->hwnd, nullptr, (POINT*)&rc, 2);
  RECT over = {rc.left - 20, rc.top - 20, rc.right + 20, rc.bottom + 20};
  move_window(cover, over);
  EXPECT(await_visible(w, false));
  EXPECT(!app.rt.visible);
  // The frame the visibility event asked for, the input method switch the new window scheduled.
  for (u64 until = time_ns() + test::kWatchdogNs; w->requests.due(time_ns()) || g.ime_switch_at;) {
    pump();
    if (u64 now = time_ns(); w->requests.due(now)) frame(w, now);
    if (time_ns() >= until) break;
    Sleep(1);
  }
  EXPECT_EQ(loop_timeout(time_ns()), INFINITE);
  u32 ms = test::spinner_observation_ms();
  LoopRun covered = run_loop_for(w, ms);
  EXPECT_EQ(covered.frames, 0u);
  EXPECT_EQ(covered.timeouts, 0u);  // nothing timed: what wakes it is other windows' events
  if (test::verbose() || ms != 1100)
    printf("  covered spinner, %u ms: %llu loop wakes (%llu timeouts, %llu window events), %llu frames\n", ms,
           (unsigned long long)covered.wakes, (unsigned long long)covered.timeouts, (unsigned long long)covered.events,
           (unsigned long long)covered.frames);
  SetWindowPos(cover->hwnd, nullptr, over.left, rc.bottom + 40, 0, 0, SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOSIZE);
  EXPECT(await_visible(w, true));
  EXPECT(app.rt.visible);
  // Quit on the first resumed frame, not after a race between a sleeping thread and the UI.
  struct UntilFrame final : App {
    App* target;
    explicit UntilFrame(App* a) : target(a) {}
    void on_event(Window* w, const Event& e) override { target->on_event(w, e); }
    void on_frame(Window* w) override { target->on_frame(w); quit(0); }
  } until_frame(&app);
  u64 frames = w->counts.frames;
  w->app = &until_frame;
  EXPECT(w->requests.requested || w->requests.next_at());
  if (w->requests.requested || w->requests.next_at()) run_loop();
  w->app = &app;
  g.quit = false;
  EXPECT(w->counts.frames > frames);
  g_spinning.set(false);
  close(cover);
  app.close();
  sweep_dead_windows();
}
// ---------------------------------------------------------------------------------------------
// System theme and window chrome

SystemTheme g_fake_theme;
u32 g_fake_reads;
SystemTheme fake_read_theme() {
  g_fake_reads++;
  return g_fake_theme;
}

// Installs fake_read_theme with nothing read yet; puts the real reader and its state back.
struct FakeThemeScope {
  SystemTheme (*read)() = g.read_theme;
  SystemTheme theme = g.theme;
  bool read_flag = g.theme_read, current = g.theme_current;
  FakeThemeScope() {
    g.read_theme = fake_read_theme;
    g.theme_read = false;
    g.theme_current = false;
    g_fake_theme = {.accent = rgb(0x0078D7)};
    g_fake_reads = 0;
  }
  ~FakeThemeScope() {
    g.read_theme = read;
    g.theme = theme;
    g.theme_read = read_flag;
    g.theme_current = current;
  }
};

// Every top-level window gets the change broadcasts (settings, system colors, the DWM
// colorization): the first that sees a change tells every window, once.
TEST(platform_win32_system_theme_messages) {
  if (!ready()) return;
  SystemTheme real = read_system_theme();
  EXPECT_EQ(real.accent.a, 255);  // the DWM accent, or the colorization color
  FakeThemeScope fake_theme;
  Recorder a, b;
  Window* wa = hidden_window(&a);
  Window* wb = hidden_window(&b);
  REQUIRE(wa && wb);
  EXPECT(system_theme() == g_fake_theme);
  SendMessageW(wa->hwnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");
  EXPECT_EQ(a.count(EventKind::SystemTheme), 0);  // nothing changed
  g_fake_theme.dark = true;
  SendMessageW(wa->hwnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");
  SendMessageW(wb->hwnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");  // the broadcast reaches both
  EXPECT_EQ(a.count(EventKind::SystemTheme), 1);
  EXPECT_EQ(b.count(EventKind::SystemTheme), 1);
  EXPECT(system_theme().dark);
  g_fake_theme.accent = rgb(0xE81123);
  SendMessageW(wb->hwnd, WM_DWMCOLORIZATIONCOLORCHANGED, 0, 0);
  g_fake_theme.reduced_motion = true;
  SendMessageW(wa->hwnd, WM_SETTINGCHANGE, SPI_SETCLIENTAREAANIMATION, 0);
  g_fake_theme.high_contrast = true;
  SendMessageW(wa->hwnd, WM_SYSCOLORCHANGE, 0, 0);
  EXPECT_EQ(a.count(EventKind::SystemTheme), 4);
  EXPECT_EQ(b.count(EventKind::SystemTheme), 4);
  EXPECT(system_theme() == g_fake_theme);
  close(wa);
  close(wb);
}

// The OS tells windows only: a switch made before the first window exists goes unheard, so the
// first call once one does reads the theme again (then its change messages keep it current).
TEST(platform_win32_system_theme_before_the_first_window) {
  if (!ready()) return;
  REQUIRE(!theme_watched());  // no window left open by another test
  FakeThemeScope fake_theme;
  EXPECT(!system_theme().dark);  // e.g. to pick WindowDesc::background
  EXPECT(!system_theme().dark);
  EXPECT_EQ(g_fake_reads, 2);  // no window: every call reads
  g_fake_theme.dark = true;
  Recorder a;
  Window* wa = hidden_window(&a);
  REQUIRE(wa);
  EXPECT(system_theme().dark);
  EXPECT(system_theme().dark);
  EXPECT_EQ(g_fake_reads, 3);
  g_fake_theme.dark = false;
  SendMessageW(wa->hwnd, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet");
  EXPECT_EQ(a.count(EventKind::SystemTheme), 1);
  EXPECT(!system_theme().dark);
  EXPECT_EQ(g_fake_reads, 4);
  close(wa);
}

// After the last window closed nothing hears of a switch: the next window's first call reads the
// theme again, also while the closed window waits for its sweep.
TEST(platform_win32_system_theme_after_the_last_window_closed) {
  if (!ready()) return;
  REQUIRE(!theme_watched());
  FakeThemeScope fake_theme;
  Recorder a, b, c;
  Window* wa = hidden_window(&a);
  REQUIRE(wa);
  EXPECT(!system_theme().dark);
  close(wa);
  g_fake_theme.dark = true;
  Window* wb = hidden_window(&b);
  REQUIRE(wb);
  EXPECT(system_theme().dark);
  window_destroy(wb);  // dead, not swept yet
  g_fake_theme.dark = false;
  Window* wc = hidden_window(&c);
  REQUIRE(wc);
  EXPECT(!system_theme().dark);
  u32 reads = g_fake_reads;
  EXPECT(!system_theme().dark);
  EXPECT_EQ(g_fake_reads, reads);  // cached again
  close(wc);  // sweeps wb too
}

// A window starts with DWM's defaults (a zero WindowChrome): only what differs from what DWM has
// goes out, one attribute per change.
TEST(platform_win32_window_chrome) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  u32 n = g.dwm_sets;
  window_set_chrome(w, {});
  EXPECT_EQ(g.dwm_sets - n, 0);
  WindowChrome dark = {.dark = true, .caption = rgb(0x0A0A0A), .text = rgb(0xFAFAFA), .border = rgb(0x232323)};
  window_set_chrome(w, dark);
  EXPECT_EQ(g.dwm_sets - n, 4);
  BOOL on = FALSE;
  if (SUCCEEDED(DwmGetWindowAttribute(w->hwnd, kDwmUseDarkMode, &on, sizeof on))) EXPECT(on);
  window_set_chrome(w, dark);
  EXPECT_EQ(g.dwm_sets - n, 4);
  dark.caption = rgb(0x111111);
  window_set_chrome(w, dark);
  EXPECT_EQ(g.dwm_sets - n, 5);
  window_set_chrome(w, {.caption = rgb(0xFFFFFF)});  // light: dark mode off, text and border the system's
  EXPECT_EQ(g.dwm_sets - n, 9);
  if (SUCCEEDED(DwmGetWindowAttribute(w->hwnd, kDwmUseDarkMode, &on, sizeof on))) EXPECT(!on);
  close(w);
}

// The caption messages a window gets (WM_NCACTIVATE), through a subclass of its window procedure.
WNDPROC g_chrome_proc;
Array<WPARAM> g_ncactivates;
LRESULT CALLBACK count_ncactivate(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
  if (msg == WM_NCACTIVATE) g_ncactivates.push(wp);
  return CallWindowProcW(g_chrome_proc, hwnd, msg, wp, lp);
}

// Windows 10 repaints the caption of a window on screen after a dark or light switch with an
// activation round trip that ends as the window is (here inactive), and the app hears nothing of
// it; Windows 11 (and other changes, or a window not on screen yet) get none.
TEST(platform_win32_window_chrome_windows10_repaint) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  DWORD build = g.os_build;
  g_ncactivates.clear();
  g_chrome_proc = (WNDPROC)SetWindowLongPtrW(w->hwnd, GWLP_WNDPROC, (LONG_PTR)count_ncactivate);
  g.os_build = 19045;  // Windows 10 22H2
  window_set_chrome(w, {.dark = true});  // before the window appeared: DWM draws it so at once
  EXPECT_EQ(g_ncactivates.len, 0);
  w->appeared = true;
  window_set_chrome(w, {.dark = false});
  EXPECT_EQ(g_ncactivates.len, 2);
  if (g_ncactivates.len == 2) {
    EXPECT_EQ(g_ncactivates[0], (WPARAM)TRUE);
    EXPECT_EQ(g_ncactivates[1], (WPARAM)FALSE);
  }
  window_set_chrome(w, {.caption = rgb(0xFFFFFF)});  // not a dark or light switch
  EXPECT_EQ(g_ncactivates.len, 2);
  g.os_build = 26200;  // Windows 11
  window_set_chrome(w, {.dark = true});
  EXPECT_EQ(g_ncactivates.len, 2);
  EXPECT_EQ(app.events.len, 0);
  g.os_build = build;
  SetWindowLongPtrW(w->hwnd, GWLP_WNDPROC, (LONG_PTR)g_chrome_proc);
  close(w);
}

// ---------------------------------------------------------------------------------------------
// A title bar drawn by the app

// A window with the app's title bar, never shown, emitting events as if it were.
Window* hidden_custom_window(App* app) {
  Window* w = window_create({.title = "inkwell title bar test", .width = 640, .height = 400, .title_bar = TitleBar::Custom}, app);
  if (w) w->shown = true;
  return w;
}

// A client point (logical px) as the screen point non-client messages carry.
LPARAM screen_lp(Window* w, V2 p) {
  POINT pt = {(LONG)lroundf(p.x * w->scale), (LONG)lroundf(p.y * w->scale)};
  ClientToScreen(w->hwnd, &pt);
  return MAKELPARAM(pt.x, pt.y);
}

LRESULT hit_at(Window* w, V2 p) { return SendMessageW(w->hwnd, WM_NCHITTEST, 0, screen_lp(w, p)); }

// A client point (logical px) as the client point mouse messages carry.
LPARAM client_lp(Window* w, V2 p) { return MAKELPARAM((WORD)lroundf(p.x * w->scale), (WORD)lroundf(p.y * w->scale)); }

// The bar of the tests: 40 px, a tab, the three window buttons.
void set_bar_regions(Window* w) {
  const f32 W = 640;
  static HitRegion r[5];
  r[0] = {{0, 0, W, 40}, HitArea::Caption};
  r[1] = {{8, 4, 120, 40}, HitArea::Client};
  r[2] = {{W - 138, 0, W - 92, 40}, HitArea::Minimize};
  r[3] = {{W - 92, 0, W - 46, 40}, HitArea::Maximize};
  r[4] = {{W - 46, 0, W, 40}, HitArea::Close};
  window_set_hit_regions(w, {r, 5});
}

// The client area covers the title bar (the window's top), the frame keeps the sides and the bottom,
// and WM_NCHITTEST answers from the regions: the top band resizes, the bar moves the window, the
// buttons are the system's caption buttons.
TEST(platform_win32_custom_title_bar_client_area_and_hit_test) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  RECT wr;
  GetWindowRect(h, &wr);
  POINT origin = {0, 0};
  ClientToScreen(h, &origin);
  EXPECT_EQ(origin.y, wr.top);
  EXPECT(origin.x > wr.left);
  EXPECT_EQ(w->size_px.x, lroundf(640 * w->scale));
  EXPECT_EQ(w->size_px.y, lroundf(400 * w->scale));
  RECT cr;
  GetClientRect(h, &cr);
  EXPECT(wr.bottom - wr.top > cr.bottom);  // the bottom frame
  EXPECT(window_frame(w).title_bar == TitleBar::Custom);
  set_bar_regions(w);
  f32 band = (f32)frame_border(GetDpiForWindow(h)) / w->scale;
  EXPECT_EQ(hit_at(w, {300, 1}), (LRESULT)HTTOP);
  EXPECT_EQ(hit_at(w, {1, 1}), (LRESULT)HTTOPLEFT);
  EXPECT_EQ(hit_at(w, {639, 0}), (LRESULT)HTTOPRIGHT);
  EXPECT_EQ(hit_at(w, {639, 2}), (LRESULT)HTCLOSE);  // the buttons' strip is thinner (next test)
  EXPECT_EQ(hit_at(w, {300, band + 1}), (LRESULT)HTCAPTION);
  EXPECT_EQ(hit_at(w, {300, 30}), (LRESULT)HTCAPTION);
  EXPECT_EQ(hit_at(w, {60, 30}), (LRESULT)HTCLIENT);
  EXPECT_EQ(hit_at(w, {640 - 115, 30}), (LRESULT)HTMINBUTTON);
  EXPECT_EQ(hit_at(w, {640 - 69, 30}), (LRESULT)HTMAXBUTTON);
  EXPECT_EQ(hit_at(w, {640 - 23, 30}), (LRESULT)HTCLOSE);
  EXPECT_EQ(hit_at(w, {300, 200}), (LRESULT)HTCLIENT);
  // The frame outside the client area is the system's.
  EXPECT_EQ(SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(origin.x - 2, origin.y + 200)), (LRESULT)HTLEFT);
  EXPECT_EQ(SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(origin.x + 200, wr.bottom - 2)), (LRESULT)HTBOTTOM);
  // The system's title bar, live: the client area shrinks by the caption, and WM_NCHITTEST is the
  // system's again (the regions are kept for the way back).
  i32 tall = w->size_px.y;
  window_set_title_bar(w, TitleBar::System);
  run_posted();
  EXPECT(window_frame(w).title_bar == TitleBar::System);
  EXPECT(w->size_px.y < tall);
  origin = {0, 0};
  ClientToScreen(h, &origin);
  EXPECT(origin.y > wr.top);
  EXPECT_EQ(SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(origin.x + 300, origin.y + 10)), (LRESULT)HTCLIENT);
  EXPECT_EQ(SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(origin.x + 300, origin.y - 10)), (LRESULT)HTCAPTION);
  window_set_title_bar(w, TitleBar::Custom);
  run_posted();
  EXPECT_EQ(w->size_px.y, tall);
  EXPECT_EQ(hit_at(w, {640 - 23, 30}), (LRESULT)HTCLOSE);
  close(w);
}

// Above the window buttons only a strip as thin as above the system's own resizes, so their top
// edge hovers, opens Snap Layouts (HTMAXBUTTON) and clicks. The system's: a captioned window,
// shown without activation, WM_GETTITLEBARINFOEX.
DESKTOP_TEST(platform_win32_custom_title_bar_buttons_top_edge_like_native) {
  if (!ready()) return;
  if (!test::compositor_ready()) return test::skip("no DWM client capture on this desktop");
  Recorder app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  set_bar_regions(w);
  UINT dpi = GetDpiForWindow(h);
  i32 band = frame_border(dpi);
  WNDCLASSEXW wc = {sizeof wc};
  wc.lpfnWndProc = DefWindowProcW;
  wc.hInstance = GetModuleHandleW(nullptr);
  wc.lpszClassName = L"IwNativeCaptionTest";
  RegisterClassExW(&wc);
  RECT wr;
  GetWindowRect(h, &wr);
  HWND n = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, wr.left, wr.top, 900, 300, nullptr, nullptr,
                           wc.hInstance, nullptr);
  if (!n) {
    EXPECT(n);
    close(w);
    return;
  }
  ShowWindow(n, SW_SHOWNOACTIVATE);
  EXPECT(SUCCEEDED(DwmFlush()));
  TITLEBARINFOEX ti = {sizeof ti};
  SendMessageW(n, WM_GETTITLEBARINFOEX, 0, (LPARAM)&ti);
  RECT buttons{};
  bool native_buttons = SUCCEEDED(DwmGetWindowAttribute(n, DWMWA_CAPTION_BUTTON_BOUNDS, &buttons, sizeof buttons)) &&
                        !IsRectEmpty(&buttons);
  RECT nr;
  GetWindowRect(n, &nr);
  EXPECT_EQ(GetDpiForWindow(n), dpi);
  DestroyWindow(n);
  i32 strip = ti.rgrect[5].top - nr.top;  // the rows above the system's Close that resize
  if (!native_buttons) {
    close(w);
    return test::skip("native layout does not expose DWM caption buttons");
  }
  EXPECT(!IsRectEmpty(&ti.rgrect[5]) && !IsRectEmpty(&ti.rgrect[3]));
  EXPECT_EQ(ti.rgrect[3].top - nr.top, strip);
  EXPECTF(strip >= 1 && strip < band, "strip %d, band %d", strip, band);
  auto hit_px = [h](i32 x, i32 y) {
    POINT pt = {x, y};
    ClientToScreen(h, &pt);
    return SendMessageW(h, WM_NCHITTEST, 0, MAKELPARAM(pt.x, pt.y));
  };
  i32 close_x = (i32)((640 - 23) * w->scale), max_x = (i32)((640 - 69) * w->scale), right = w->size_px.x - 1;
  for (i32 y = 0; y < band + 2; y++) {
    EXPECTF(hit_px(close_x, y) == (y < strip ? HTTOP : HTCLOSE), "close, y %d px", y);
    EXPECTF(hit_px(max_x, y) == (y < strip ? HTTOP : HTMAXBUTTON), "maximize, y %d px", y);
    EXPECTF(hit_px(right, y) == (y < strip ? HTTOPRIGHT : HTCLOSE), "corner, y %d px", y);
    EXPECTF(hit_px(300, y) == (y < band ? HTTOP : HTCAPTION), "caption, y %d px", y);
  }
  EXPECT_EQ(hit_px(close_x, 2), 2 < strip ? (LRESULT)HTTOP : (LRESULT)HTCLOSE);
  close(w);
}

// The title bar switches after the event handler that asked returned: SWP_FRAMECHANGED sends
// WM_SIZE at once, and its Resize event and frame would run inside the handler (the gallery's
// switch removing its own elements mid dispatch).
struct TitleBarSwitcher final : App {
  bool inside = false;
  u32 events_inside = 0, frames_inside = 0, resizes = 0;
  void on_event(Window* w, const Event& e) override {
    if (inside) events_inside++;
    if (e.kind == EventKind::Resize) resizes++;
    if (e.kind != EventKind::KeyDown) return;
    inside = true;
    window_set_title_bar(w, TitleBar::System);
    inside = false;
  }
  void on_frame(Window*) override {
    if (inside) frames_inside++;
  }
};

TEST(platform_win32_title_bar_switch_waits_for_the_handler) {
  if (!ready()) return;
  TitleBarSwitcher app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  i32 tall = w->size_px.y;
  SendMessageW(w->hwnd, WM_KEYDOWN, 'A', 0);
  EXPECT_EQ(app.events_inside, 0);
  EXPECT_EQ(app.frames_inside, 0);
  EXPECT(window_frame(w).title_bar == TitleBar::Custom);
  u32 resizes = app.resizes;
  run_posted();
  EXPECT(window_frame(w).title_bar == TitleBar::System);
  EXPECT(w->size_px.y < tall);
  EXPECT(app.resizes > resizes);
  close(w);
}

// Maximized, the window hangs off the monitor by its frame on every side: the client area is the
// monitor's work area (an auto-hide taskbar's edge keeps 2 px).
TEST(platform_win32_custom_title_bar_maximized_client_area) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  i32 b = frame_border(GetDpiForWindow(h));
  RECT r = {100, 100, 900, 700};
  RECT c = r;
  SendMessageW(h, WM_NCCALCSIZE, FALSE, (LPARAM)&c);
  EXPECT_EQ(c.top, r.top);
  EXPECT(c.left > r.left && c.right < r.right && c.bottom < r.bottom);
  LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
  SetWindowLongPtrW(h, GWL_STYLE, style | WS_MAXIMIZE);  // what IsZoomed reads
  MONITORINFO mi = {};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST), &mi);
  const RECT& m = mi.rcWork;
  c = {m.left - b, m.top - b, m.right + b, m.bottom + b};
  SendMessageW(h, WM_NCCALCSIZE, FALSE, (LPARAM)&c);
  EXPECTF(c.left - m.left >= 0 && c.left - m.left <= 2 && c.top - m.top >= 0 && c.top - m.top <= 2 &&
              m.right - c.right >= 0 && m.right - c.right <= 2 && m.bottom - c.bottom >= 0 && m.bottom - c.bottom <= 2,
          "client %ld %ld %ld %ld, work area %ld %ld %ld %ld", c.left, c.top, c.right, c.bottom, m.left, m.top, m.right,
          m.bottom);
  // No resize band along the top while maximized: the buttons reach the screen's edge.
  w->maximized = true;
  set_bar_regions(w);
  EXPECT_EQ(hit_at(w, {640 - 23, 0}), (LRESULT)HTCLOSE);
  EXPECT_EQ(hit_at(w, {300, 0}), (LRESULT)HTCAPTION);
  w->maximized = false;
  SetWindowLongPtrW(h, GWL_STYLE, style);
  // The size Windows proposes for another DPI counts a caption: the client area scales as a whole.
  UINT dpi = GetDpiForWindow(h) * 2;
  SIZE s = {};
  EXPECT(SendMessageW(h, WM_GETDPISCALEDSIZE, dpi, (LPARAM)&s));
  RECT e = {0, 0, w->size_px.x * 2, w->size_px.y * 2};
  adjust_rect(w, &e, dpi);
  EXPECT_EQ(s.cx, e.right - e.left);
  EXPECT_EQ(s.cy, e.bottom - e.top);
  close(w);
}

// The window buttons answer HTMINBUTTON, HTMAXBUTTON and HTCLOSE, so the pointer over them comes in
// non-client messages: the app hears them as its own mouse events, the press is not DefWindowProc's
// (no system button drawn, no tracking loop), and the release comes through the capture.
TEST(platform_win32_custom_title_bar_window_buttons_are_mouse_events) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  set_bar_regions(w);
  V2 max = {640 - 69, 20};
  auto close_to = [w](V2 a, V2 b) { return fabsf(a.x - b.x) <= 1 / w->scale && fabsf(a.y - b.y) <= 1 / w->scale; };
  SendMessageW(h, WM_NCMOUSEMOVE, HTMAXBUTTON, screen_lp(w, max));
  REQUIRE(app.events.len >= 1);
  EXPECT(app.events.last().kind == EventKind::MouseMove);
  EXPECT(close_to(app.events.last().pos, max));
  // Onto the caption: the pointer left the app's content.
  SendMessageW(h, WM_NCMOUSEMOVE, HTCAPTION, screen_lp(w, {300, 20}));
  EXPECT(app.events.last().kind == EventKind::MouseLeave);
  u32 n = app.events.len;
  SendMessageW(h, WM_NCMOUSEMOVE, HTCAPTION, screen_lp(w, {310, 20}));
  EXPECT_EQ(app.events.len, n);
  // Back on the button, a press: the app's, with the capture.
  SendMessageW(h, WM_NCMOUSEMOVE, HTMAXBUTTON, screen_lp(w, max));
  EXPECT(app.events.last().kind == EventKind::MouseMove);
  EXPECT_EQ(SendMessageW(h, WM_NCLBUTTONDOWN, HTMAXBUTTON, screen_lp(w, max)), 0);
  EXPECT(app.events.last().kind == EventKind::MouseDown);
  EXPECT(close_to(app.events.last().pos, max));
  EXPECT(GetCapture() == h);
  // A leave meanwhile (the capture moves the pointer's messages to the client) changes nothing.
  n = app.events.len;
  SendMessageW(h, WM_NCMOUSELEAVE, 0, 0);
  SendMessageW(h, WM_MOUSELEAVE, 0, 0);
  EXPECT_EQ(app.events.len, n);
  // The release, as the capture sends it: up, then the pointer settles where it is (off this
  // window, which is not on screen: it leaves).
  SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, max));
  REQUIRE(app.events.len >= n + 2);
  EXPECT(app.events[n].kind == EventKind::MouseUp);
  EXPECT(app.events[n + 1].kind == EventKind::MouseLeave);
  EXPECT(GetCapture() != h);
  EXPECT(!w->nc_pressed && !w->nc_hover);
  // From the client area onto a button: the button's move comes before the client area's leave,
  // which then means nothing; and back.
  SendMessageW(h, WM_MOUSEMOVE, 0, client_lp(w, {300, 200}));
  SendMessageW(h, WM_NCMOUSEMOVE, HTCLOSE, screen_lp(w, {630, 20}));
  n = app.events.len;
  SendMessageW(h, WM_MOUSELEAVE, 0, 0);
  EXPECT_EQ(app.events.len, n);
  SendMessageW(h, WM_MOUSEMOVE, 0, client_lp(w, {300, 200}));
  EXPECT(app.events.last().kind == EventKind::MouseMove);
  n = app.events.len;
  SendMessageW(h, WM_NCMOUSELEAVE, 0, 0);
  EXPECT_EQ(app.events.len, n);
  // With the system's title bar, non-client messages are not the app's.
  window_set_title_bar(w, TitleBar::System);
  run_posted();
  n = app.events.len;
  SendMessageW(h, WM_NCMOUSEMOVE, HTMAXBUTTON, screen_lp(w, {300, -10}));
  for (u32 i = n; i < app.events.len; i++) EXPECT(app.events[i].kind != EventKind::MouseMove);
  close(w);
}

// Another window takes the mouse capture during a press (WM_CAPTURECHANGED with buttons held): the
// app hears MouseCancel, not a release (a drag must not commit, nothing clicks), and the release
// that may follow is nobody's.
TEST(platform_win32_capture_loss_cancels_the_press) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(w, {40, 30}));
  REQUIRE(app.events.len >= 1);
  EXPECT(app.events.last().kind == EventKind::MouseDown);
  u32 n = app.events.len;
  SendMessageW(h, WM_CAPTURECHANGED, 0, 0);
  EXPECT_EQ(app.events.len, n + 1);
  EXPECT(app.events.last().kind == EventKind::MouseCancel);
  EXPECT_EQ(app.count(EventKind::MouseUp), 0);
  EXPECT_EQ(w->buttons, 0);
  SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, {40, 30}));
  EXPECT_EQ(app.count(EventKind::MouseUp), 0);
  // A normal press and release: no cancel (releasing the capture sends WM_CAPTURECHANGED too).
  SendMessageW(h, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(w, {40, 30}));
  SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, {40, 30}));
  EXPECT_EQ(app.count(EventKind::MouseUp), 1);
  EXPECT_EQ(app.count(EventKind::MouseCancel), 1);
  close(w);
}

// ---------------------------------------------------------------------------------------------
// Touch and pen (WM_POINTER*), with the pointer queries faked: no touch screen needed.

struct FakePointer {
  POINTER_INPUT_TYPE type = PT_TOUCH;
  POINTER_FLAGS flags = 0;
  POINT screen = {};
  bool fail = false;  // the queries fail (the system has retired the pointer already)
} fake_pointer;

BOOL WINAPI fake_pointer_type(UINT32, POINTER_INPUT_TYPE* type) {
  if (fake_pointer.fail) return FALSE;
  *type = fake_pointer.type;
  return TRUE;
}
POINTER_INFO fake_pointer_info(UINT32 id) {
  POINTER_INFO pi = {};
  pi.pointerType = fake_pointer.type;
  pi.pointerId = id;
  pi.pointerFlags = fake_pointer.flags;
  pi.ptPixelLocation = fake_pointer.screen;
  return pi;
}
BOOL WINAPI fake_touch_info(UINT32 id, POINTER_TOUCH_INFO* touch) {
  if (fake_pointer.fail) return FALSE;
  *touch = {};
  touch->pointerInfo = fake_pointer_info(id);
  return TRUE;
}
BOOL WINAPI fake_pen_info(UINT32 id, POINTER_PEN_INFO* pen) {
  if (fake_pointer.fail) return FALSE;
  *pen = {};
  pen->pointerInfo = fake_pointer_info(id);
  pen->penMask = PEN_MASK_PRESSURE;
  pen->pressure = 512;
  return TRUE;
}

constexpr POINTER_FLAGS kContact = POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT;

struct FakePointerWindow {
  Recorder app;
  Window* w = nullptr;
  PointerApi saved = g.pointer_api;
  FakePointerWindow() {
    fake_pointer = {};
    g.pointer_api = {fake_pointer_type, fake_touch_info, fake_pen_info};
    if (ready()) w = hidden_window(&app);
  }
  ~FakePointerWindow() {
    if (w) close(w);
    g.pointer_api = saved;
  }
  // flags: what the query reports; message: the flags the message's wParam carries.
  void send(UINT msg, u32 id, V2 pos, POINTER_FLAGS flags, u16 message = 0) {
    POINT pt = {lroundf(pos.x * w->scale), lroundf(pos.y * w->scale)};
    ClientToScreen(w->hwnd, &pt);
    fake_pointer.screen = pt;
    fake_pointer.flags = flags;
    // Straight to the window procedure: once a GL driver is loaded, the system can drop synthetic
    // pointer messages of ids it does not know before they reach it.
    wndproc(w->hwnd, msg, MAKEWPARAM(id, message), 0);
  }
  u32 count(EventKind k) const { return app.count(k); }
};

// A contact the system cancels (palm rejection, a gesture taken over) ends with MouseCancel, whether
// the query or only the message reports it; it moves nothing, and its id can press again.
TEST(platform_win32_pointer_cancel_ends_the_contact) {
  FakePointerWindow f;
  if (!f.w) return;
  f.send(WM_POINTERDOWN, 5, {40, 30}, kContact | POINTER_FLAG_DOWN);
  f.send(WM_POINTERUPDATE, 5, {50, 30}, POINTER_FLAG_UPDATE | POINTER_FLAG_CANCELED);
  EXPECT_EQ(f.count(EventKind::MouseCancel), 1);
  EXPECT_EQ(f.count(EventKind::MouseMove), 0);
  f.send(WM_POINTERDOWN, 6, {40, 30}, kContact | POINTER_FLAG_DOWN);
  f.send(WM_POINTERUPDATE, 6, {50, 30}, kContact | POINTER_FLAG_UPDATE, POINTER_MESSAGE_FLAG_CANCELED);
  EXPECT_EQ(f.count(EventKind::MouseCancel), 2);
  EXPECT_EQ(f.count(EventKind::MouseMove), 0);
  f.send(WM_POINTERUP, 6, {50, 30}, POINTER_FLAG_UP);  // nobody's any more
  f.send(WM_POINTERDOWN, 5, {40, 30}, kContact | POINTER_FLAG_DOWN);
  EXPECT_EQ(f.count(EventKind::MouseDown), 3);
  EXPECT_EQ(f.count(EventKind::MouseUp), 0);
}

// A release whose details the system no longer has still ends the contact (once, where it was last
// seen), so no drag stays live and the next press with the same id is heard.
TEST(platform_win32_pointer_up_without_details) {
  FakePointerWindow f;
  if (!f.w) return;
  f.send(WM_POINTERDOWN, 5, {40, 30}, kContact | POINTER_FLAG_DOWN);
  f.send(WM_POINTERUPDATE, 5, {60, 50}, kContact | POINTER_FLAG_UPDATE);
  fake_pointer.fail = true;
  f.send(WM_POINTERUPDATE, 5, {70, 50}, kContact | POINTER_FLAG_UPDATE);
  f.send(WM_POINTERUP, 5, {70, 50}, POINTER_FLAG_UP);
  f.send(WM_POINTERUP, 5, {70, 50}, POINTER_FLAG_UP);
  f.send(WM_POINTERUP, 9, {70, 50}, POINTER_FLAG_UP);  // never pressed here
  EXPECT_EQ(f.count(EventKind::MouseMove), 1);
  REQUIRE(f.count(EventKind::MouseUp) == 1);
  const Recorder::Rec* up = nullptr;
  for (const Recorder::Rec& r : f.app.events)
    if (r.kind == EventKind::MouseUp) up = &r;
  EXPECT_EQ(up->pointer.id, 5u);
  EXPECT(up->pos.x == 60 && up->pos.y == 50);
  EXPECT(up->button == MouseButton::Left);
  fake_pointer.fail = false;
  f.send(WM_POINTERDOWN, 5, {40, 30}, kContact | POINTER_FLAG_DOWN);
  EXPECT_EQ(f.count(EventKind::MouseDown), 2);
}

// Another window taking a contact cancels it where the contact was (not where the mouse is) and ends
// its hover: no WM_POINTERLEAVE has to follow. A touch's release ends its hover too.
TEST(platform_win32_pointer_capture_loss_ends_the_contact) {
  FakePointerWindow f;
  if (!f.w) return;
  f.send(WM_POINTERDOWN, 5, {40, 30}, kContact | POINTER_FLAG_DOWN);
  f.send(WM_POINTERUPDATE, 5, {60, 50}, kContact | POINTER_FLAG_UPDATE);
  u32 n = f.app.events.len;
  f.send(WM_POINTERCAPTURECHANGED, 5, {0, 0}, 0);
  REQUIRE(f.app.events.len == n + 2);
  const Recorder::Rec& cancel = f.app.events[n];
  EXPECT(cancel.kind == EventKind::MouseCancel);
  EXPECT(cancel.pos.x == 60 && cancel.pos.y == 50);
  EXPECT_EQ(cancel.pointer.id, 5u);
  EXPECT(cancel.pointer.type == PointerType::Touch);
  const Recorder::Rec& leave = f.app.events[n + 1];
  EXPECT(leave.kind == EventKind::MouseLeave);
  EXPECT_EQ(leave.pointer.id, 5u);
  EXPECT(leave.pos.x == 60 && leave.pos.y == 50);

  f.send(WM_POINTERDOWN, 6, {40, 30}, kContact | POINTER_FLAG_DOWN);
  f.send(WM_POINTERUP, 6, {40, 30}, POINTER_FLAG_UP);
  EXPECT(f.app.events.last().kind == EventKind::MouseLeave);
  EXPECT_EQ(f.app.events.last().pointer.id, 6u);
  f.send(WM_POINTERLEAVE, 6, {40, 30}, 0);
  EXPECT_EQ(f.count(EventKind::MouseLeave), 2);
}

// Taps count their own clicks: a mouse click right after a tap is a single click, and two taps are
// a double tap.
TEST(platform_win32_touch_and_mouse_count_clicks_apart) {
  FakePointerWindow f;
  if (!f.w) return;
  auto last_down = [&] {
    u8 clicks = 0;
    for (const Recorder::Rec& r : f.app.events)
      if (r.kind == EventKind::MouseDown) clicks = r.clicks;
    return clicks;
  };
  f.send(WM_POINTERDOWN, 5, {40, 30}, kContact | POINTER_FLAG_DOWN);
  f.send(WM_POINTERUP, 5, {40, 30}, POINTER_FLAG_UP);
  SendMessageW(f.w->hwnd, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(f.w, {40, 30}));
  EXPECT_EQ(last_down(), 1);
  SendMessageW(f.w->hwnd, WM_LBUTTONUP, 0, client_lp(f.w, {40, 30}));
  f.send(WM_POINTERDOWN, 6, {40, 30}, kContact | POINTER_FLAG_DOWN);
  EXPECT_EQ(last_down(), 2);
  f.send(WM_POINTERUP, 6, {40, 30}, POINTER_FLAG_UP);
  SendMessageW(f.w->hwnd, WM_LBUTTONDOWN, MK_LBUTTON, client_lp(f.w, {40, 30}));
  EXPECT_EQ(last_down(), 2);
  SendMessageW(f.w->hwnd, WM_LBUTTONUP, 0, client_lp(f.w, {40, 30}));
}

// The state an app's title bar follows: WindowState events when it changes, never otherwise.
SystemTheme accent_theme() { return {.accent = rgb(0x0078D4)}; }

TEST(platform_win32_custom_title_bar_window_state) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  WindowFrame f = window_frame(w);
  EXPECT(!f.active && !f.maximized && !f.minimized && !f.fullscreen);
  EXPECT(f.system_buttons.empty());
  SendMessageW(h, WM_NCACTIVATE, TRUE, 0);
  EXPECT_EQ(app.count(EventKind::WindowState), 1);
  EXPECT(window_frame(w).active);
  SendMessageW(h, WM_NCACTIVATE, TRUE, 0);
  EXPECT_EQ(app.count(EventKind::WindowState), 1);
  LPARAM size = MAKELPARAM(w->size_px.x, w->size_px.y);
  SendMessageW(h, WM_SIZE, SIZE_MAXIMIZED, size);
  EXPECT_EQ(app.count(EventKind::WindowState), 2);
  EXPECT(window_frame(w).maximized);
  SendMessageW(h, WM_SIZE, SIZE_MINIMIZED, 0);  // minimized from maximized: restores to maximized
  EXPECT(window_frame(w).minimized && window_frame(w).maximized);
  SendMessageW(h, WM_SIZE, SIZE_RESTORED, size);
  EXPECT(!window_frame(w).minimized && !window_frame(w).maximized);
  EXPECT_EQ(app.count(EventKind::WindowState), 4);
  // Windows 10 lost the frame's top border with the caption: one device pixel, in the accent when
  // the user shows it on borders and the window is active. Windows 11 draws its own border.
  DWORD build = g.os_build;
  SystemTheme (*read)() = g.read_theme;
  g.read_theme = accent_theme;
  g.theme_current = false;
  g.os_build = 19045;
  g.accent_borders = 2;
  update_frame(w);
  f = window_frame(w);
  EXPECT_EQ(f.top_border, 1 / w->scale);
  EXPECT_EQ(f.top_border_color, rgb(0x0078D4));
  g.accent_borders = 1;
  update_frame(w);
  EXPECT_EQ(window_frame(w).top_border_color.a, 0);
  SendMessageW(h, WM_SIZE, SIZE_MAXIMIZED, size);
  EXPECT_EQ(window_frame(w).top_border, 0);
  SendMessageW(h, WM_SIZE, SIZE_RESTORED, size);
  g.os_build = 26200;
  update_frame(w);
  EXPECT_EQ(window_frame(w).top_border, 0);
  EXPECT(window_frame(w).caption_buttons == CaptionButtons::Windows11);
  g.os_build = 19045;
  update_frame(w);
  EXPECT(window_frame(w).caption_buttons == CaptionButtons::Windows10);
  g.os_build = build;
  g.read_theme = read;
  g.theme_current = false;
  g.accent_borders = 0;
  // The window buttons' functions post the system's commands: nothing happens under the caller.
  MSG m;
  while (PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE)) {}
  window_minimize(w);
  EXPECT(PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE) && m.wParam == SC_MINIMIZE);
  window_maximize(w);
  EXPECT(PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE) && m.wParam == SC_MAXIMIZE);
  window_request_close(w);
  EXPECT(PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE) && m.wParam == SC_CLOSE);
  window_restore(w);  // neither maximized nor minimized: nothing to restore
  EXPECT(!PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE));
  close(w);
}

// A right click on the caption (or the icon) opens the system menu at the pointer, as the system's
// title bar does; the chosen command is posted. High contrast: the system's caption colors.
struct TrackedMenu {
  u32 calls = 0;
  POINT pt = {};
  HWND owner = nullptr;
  bool restore_on = true, move_on = false;
  UINT pick = 0;
};
TrackedMenu g_tracked;
BOOL fake_track_menu(HMENU m, UINT, int x, int y, int, HWND owner, const RECT*) {
  g_tracked.calls++;
  g_tracked.pt = {x, y};
  g_tracked.owner = owner;
  g_tracked.restore_on = !(GetMenuState(m, SC_RESTORE, MF_BYCOMMAND) & MF_GRAYED);
  g_tracked.move_on = !(GetMenuState(m, SC_MOVE, MF_BYCOMMAND) & MF_GRAYED);
  return (BOOL)g_tracked.pick;
}
SystemTheme contrast_theme() { return {.high_contrast = true, .accent = rgb(0x0078D4)}; }

TEST(platform_win32_custom_title_bar_system_menu_and_contrast) {
  if (!ready()) return;
  Recorder app;
  Window* w = hidden_custom_window(&app);
  REQUIRE(w);
  HWND h = w->hwnd;
  set_bar_regions(w);
  g_tracked = {};
  g_tracked.pick = SC_MAXIMIZE;
  g.track_menu = fake_track_menu;
  MSG m;
  while (PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE)) {}
  LPARAM at = screen_lp(w, {300, 20});
  EXPECT_EQ(SendMessageW(h, WM_NCRBUTTONUP, HTCAPTION, at), 0);
  EXPECT_EQ(g_tracked.calls, 1);
  EXPECT(g_tracked.pt.x == GET_X_LPARAM(at) && g_tracked.pt.y == GET_Y_LPARAM(at));
  EXPECT(g_tracked.owner == h);
  EXPECT(!g_tracked.restore_on && g_tracked.move_on);  // neither maximized nor minimized
  EXPECT(PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE) && m.wParam == SC_MAXIMIZE);
  g_tracked.pick = 0;  // dismissed: nothing posted
  SendMessageW(h, WM_NCRBUTTONUP, HTSYSMENU, at);
  EXPECT_EQ(g_tracked.calls, 2);
  EXPECT(!PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE));
  // Not over the caption: no menu (the window buttons are the app's mouse events).
  SendMessageW(h, WM_NCRBUTTONUP, HTCLOSE, at);
  EXPECT_EQ(g_tracked.calls, 2);
  g.track_menu = nullptr;

  // High contrast: the caption's colors, the inactive ones while inactive.
  EXPECT_EQ(window_frame(w).contrast_caption.a, 0);
  SystemTheme (*read)() = g.read_theme;
  g.read_theme = contrast_theme;
  g.theme_current = false;
  SendMessageW(h, WM_NCACTIVATE, TRUE, 0);
  update_frame(w);
  WindowFrame f = window_frame(w);
  auto sys = [](int i) {
    DWORD c = GetSysColor(i);
    return Color{GetRValue(c), GetGValue(c), GetBValue(c), 255};
  };
  EXPECT_EQ(f.contrast_caption, sys(COLOR_ACTIVECAPTION));
  EXPECT_EQ(f.contrast_caption_text, sys(COLOR_CAPTIONTEXT));
  EXPECT_EQ(f.contrast_highlight, sys(COLOR_HIGHLIGHT));
  EXPECT_EQ(f.contrast_highlight_text, sys(COLOR_HIGHLIGHTTEXT));
  SendMessageW(h, WM_NCACTIVATE, FALSE, 0);
  f = window_frame(w);
  EXPECT_EQ(f.contrast_caption, sys(COLOR_INACTIVECAPTION));
  EXPECT_EQ(f.contrast_caption_text, sys(COLOR_INACTIVECAPTIONTEXT));
  g.read_theme = read;
  g.theme_current = false;
  update_frame(w);
  EXPECT_EQ(window_frame(w).contrast_caption.a, 0);
  close(w);
}

// The whole chain in a window: a TitleBar in an AppWindow publishes its regions after a frame,
// WM_NCHITTEST answers from them at the elements' places, and the close button hovers, presses and
// closes through its non-client messages.
ui::Node* AppBar() {
  return ui::div("flex h-screen flex-col",
                ui::components::TitleBar({.title = "Files"},
                                         ui::div("flex h-8 w-32 items-center px-3 text-sm", "Downloads")
                                             ->test_id("tab")
                                             ->on_click([] {})),
                ui::div("flex-1"));
}

ui::Element* find_area(ui::Element* el, Str area) {
  if (const ui::Attr* a = ui::find_attr(el, "data-window-area"); a && a->value == area) return el;
  for (ui::Element* c = el->first; c; c = c->next)
    if (ui::Element* f = find_area(c, area)) return f;
  return nullptr;
}

#if 0  // #108: enable after rebasing onto #209's outermost-unwind reclamation.
CLIPBOARD_TEST(ui_paint_borrow_survives_window_close) {
  REQUIRE(ready());
  ui::AppWindow app;
  REQUIRE(app.open({.title = "Paint borrow", .width = 64, .height = 64}, {.gpu = gpu::SurfaceGpu::None}));
  app.rt.mount(+[]() { return ui::div("size-8 bg-black"); });
  bool completed = false;
  app.rt.on_paint = [&](gpu::DrawList* dl) {
    u32 before = dl->quads.len;
    app.close();
    REQUIRE(app.surface && app.window);
    dl->rect({0, 0, 8, 8}, rgb(0x719AC2));
    EXPECT_EQ(dl->quads.len, before + 1);
    completed = true;
  };
  app.on_frame(app.window);
  EXPECT(completed);
  EXPECT(!app.surface && !app.window);
}
#endif

// The clipboard fixture runs this child on a noninteractive window station. No desktop capture,
// foreground request or user input: only this thread's synthetic app window changes activation.
CLIPBOARD_TEST(ui_titlebar_app_window_reads_activation_before_first_frame) {
  REQUIRE(ready());
  u64 clock = 1000000000;
  ui::AppWindow app(ui::RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "Sample", .width = 320, .height = 160, .title_bar = TitleBar::Custom},
                   {.gpu = gpu::SurfaceGpu::None}));
  Window* w = app.window;
  REQUIRE(!ui::window_frame(&app.rt.doc).active);
  app.rt.mount(AppBar);
  // The host ignores events until show. Make the last caption notification disagree with
  // the actual thread-active window, so replaying the cached notification is not sufficient.
  SetActiveWindow(w->hwnd);
  REQUIRE(GetActiveWindow() == w->hwnd);
  SendMessageW(w->hwnd, WM_NCACTIVATE, FALSE, 0);
  REQUIRE(!w->frame.active);
  bool first_active = false;
  app.rt.on_frame_start = [&] {
    if (app.rt.doc.frame == 1) first_active = ui::window_frame(&app.rt.doc).active;
  };
  g.show_cmd = SW_SHOWNOACTIVATE;
  app.show();
  REQUIRE(app.rt.stats.frame > 0);
  EXPECT(first_active);
  u64 frames = w->counts.frames;
  for (int i = 0; i < 10; ++i) {
    clock += 16000000;
    if (w->requests.due(clock)) frame(w);
  }
  EXPECT_EQ(w->counts.frames, frames);
}

TEST(platform_win32_custom_title_bar_app_window_regions) {
  if (!ready()) return;
  ui::AppWindow app;
  REQUIRE(app.open({.title = "inkwell title bar test", .width = 800, .height = 500, .title_bar = TitleBar::Custom},
                   {.gpu = gpu::SurfaceGpu::None}));
  Window* w = app.window;
  HWND h = w->hwnd;
  w->shown = true;
  app.rt.mount(AppBar);
  auto frames = [&app] {
    for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  };
  frames();
  REQUIRE(w->regions.len >= 5);
  EXPECT(ui::window_frame(&app.rt.doc).title_bar == TitleBar::Custom);
  EXPECT_EQ(hit_at(w, {800 - 23, 20}), (LRESULT)HTCLOSE);
  EXPECT_EQ(hit_at(w, {800 - 69, 20}), (LRESULT)HTMAXBUTTON);
  EXPECT_EQ(hit_at(w, {800 - 115, 20}), (LRESULT)HTMINBUTTON);
  EXPECT_EQ(hit_at(w, {60, 20}), (LRESULT)HTCLIENT);
  EXPECT_EQ(hit_at(w, {400, 20}), (LRESULT)HTCAPTION);
  EXPECT_EQ(hit_at(w, {400, 200}), (LRESULT)HTCLIENT);
  ui::Element* close_button = find_area(app.rt.doc.root, "close");
  REQUIRE(close_button);
  V2 c = {800 - 23, 20};
  SendMessageW(h, WM_NCMOUSEMOVE, HTCLOSE, screen_lp(w, c));
  frames();
  EXPECT(close_button->state & ui::StateHover);
  SendMessageW(h, WM_NCLBUTTONDOWN, HTCLOSE, screen_lp(w, c));
  frames();
  EXPECT(close_button->state & ui::StateActive);
  MSG m;
  while (PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE)) {}
  SendMessageW(h, WM_LBUTTONUP, 0, client_lp(w, c));
  frames();
  EXPECT(PeekMessageW(&m, h, WM_SYSCOMMAND, WM_SYSCOMMAND, PM_REMOVE) && m.wParam == SC_CLOSE);
  EXPECT(!(close_button->state & ui::StateHover));  // the pointer settled off this window (never on screen)
  // A state change reaches the bar: maximized shows the restore button.
  SendMessageW(h, WM_SIZE, SIZE_MAXIMIZED, MAKELPARAM(w->size_px.x, w->size_px.y));
  frames();
  ui::Element* max = find_area(app.rt.doc.root, "maximize");
  REQUIRE(max);
  const ui::Attr* label = ui::find_attr(max, "aria-label");
  EXPECT(label && label->value == Str("Restore"));
  app.close();
  sweep_dead_windows();
}

// ---------------------------------------------------------------------------------------------
// Regression tests for pump() sweep, 0-byte clipboard/drag HGLOBALs, shared TransferObject
// mediums, and empty file dialog filter names

TEST(platform_win32_pump_sweeps_dead_windows) {
  if (!ready()) return;
  sweep_dead_windows();
  REQUIRE_EQ(g.occl_tracking, 0u);
  auto in_list = [](Window* target) {
    for (Window* w = g.windows; w; w = w->next)
      if (w == target) return true;
    return false;
  };

  // window_destroy() marks the window dead; pump() must sweep it (freeing Window, regions,
  // drop_custom) rather than leaking it until run_loop().
  {
    Recorder app;
    Window* w = hidden_window(&app);
    REQUIRE(w);
    HitRegion r = {{0, 0, 100, 30}, HitArea::Caption};
    window_set_hit_regions(w, {&r, 1});
    Str custom[] = {"application/x-inkwell-pump-test"};
    window_set_drop_target(w, true, {custom, 1});
    window_destroy(w);
    EXPECT(in_list(w));
    EXPECT(pump());
    EXPECT(!in_list(w));
  }

  // An externally destroyed HWND (WM_NCDESTROY without window_destroy) keeps occlusion tracking,
  // HPOWERNOTIFY, and WinEvent hooks live until swept; pump() must release them.
  {
    Recorder app;
    Window* w = hidden_window(&app);
    REQUIRE(w);
    window_track_occlusion(w, true);
    REQUIRE_EQ(g.occl_tracking, 1u);
    REQUIRE(w->display_notify != nullptr);
    REQUIRE(g.occl_hooks[0] != nullptr);
    DestroyWindow(w->hwnd);
    EXPECT(w->dead && in_list(w));
    EXPECT(pump());
    EXPECT(!in_list(w));
    EXPECT_EQ(g.occl_tracking, 0u);
    for (HWINEVENTHOOK h : g.occl_hooks) EXPECT(!h);
    EXPECT(!g.occl_location);
  }

  // A reentrant pump() inside an event handler that destroyed its window must not free Window*
  // while wndproc still holds it; the next top-level pump() sweeps it.
  {
    struct CloseAndPump final : App {
      bool saw_close = false;
      bool still_listed = false;
      void on_event(Window* w, const Event& e) override {
        if (e.kind != EventKind::Close) return;
        saw_close = true;
        window_destroy(w);
        pump();
        for (Window* it = g.windows; it; it = it->next)
          if (it == w) still_listed = true;
      }
      void on_frame(Window*) override {}
    } app;
    Window* w = hidden_window(&app);
    REQUIRE(w);
    SendMessageW(w->hwnd, WM_CLOSE, 0, 0);
    EXPECT(app.saw_close);
    EXPECT(app.still_listed);
    EXPECT(pump());
    EXPECT(!in_list(w));
  }

  // A reentrant pump() inside an event emitted outside wndproc (e.g. window_set_ime_enabled ->
  // window_ime_finish -> ime_end -> emit from a posted task in run_posted) must not free Window*
  // while the caller still holds it; the enclosing top-level pump() sweeps it afterward.
  {
    ImmApi saved_imm = g.imm;
    g.imm = {.tried = true,
             .GetContext = fake_get_context,
             .ReleaseContext = fake_release_context,
             .GetCompositionStringW = fake_get_string,
             .SetCompositionWindow = fake_set_composition_window,
             .SetCandidateWindow = fake_set_candidate_window,
             .AssociateContextEx = fake_associate,
             .NotifyIME = fake_notify};
    fake = {};
    struct ImeEndAndPump final : App {
      bool saw_end = false;
      bool still_listed = false;
      void on_event(Window* w, const Event& e) override {
        if (e.kind != EventKind::CompositionEnd) return;
        saw_end = true;
        window_destroy(w);
        pump();
        for (Window* it = g.windows; it; it = it->next)
          if (it == w) still_listed = true;
      }
      void on_frame(Window*) override {}
    } app;
    Window* w = hidden_window(&app);
    REQUIRE(w);
    w->ime_enabled = true;
    w->ime_session = NativeImeSession::Active;
    w->composing = true;
    post([w] { window_set_ime_enabled(w, false); });
    EXPECT(pump());
    EXPECT(app.saw_end);
    EXPECT(app.still_listed);
    EXPECT(!in_list(w));
    g.imm = saved_imm;
  }

  sweep_dead_windows();
}

// A restart for updates: Windows asks (WM_QUERYENDSESSION), then ends the session (WM_ENDSESSION
// with TRUE) and may end the process once the window procedure returns, with no WM_CLOSE. The app
// hears EndSession inside that call: what its handler saves is written by the time SendMessageW
// returns. Asking never vetoes, and a session that goes on (another app vetoed: FALSE) sends nothing.
TEST(platform_end_session_saves) {
  if (!ready()) return;
  struct SavesOnEnd final : App {
    u32 saves = 0, closes = 0;
    void on_event(Window*, const Event& e) override {
      if (e.kind == EventKind::EndSession) saves++;
      if (e.kind == EventKind::Close) closes++;
    }
    void on_frame(Window*) override {}
  } app;
  Window* w = hidden_window(&app);
  REQUIRE(w);
  EXPECT_EQ(SendMessageW(w->hwnd, WM_QUERYENDSESSION, 0, ENDSESSION_LOGOFF), (LRESULT)TRUE);
  SendMessageW(w->hwnd, WM_ENDSESSION, FALSE, ENDSESSION_LOGOFF);
  EXPECT_EQ(app.saves, 0u);
  SendMessageW(w->hwnd, WM_ENDSESSION, TRUE, 0);
  EXPECT_EQ(app.saves, 1u);
  EXPECT_EQ(app.closes, 0u);
  close(w);
}

CLIPBOARD_TEST(platform_win32_clipboard_zero_byte_custom_data) {
  if (!ready()) return;
  iw::test_platform::PrivateClipboard clip;
  if (!clip.ok) return;
  ArenaScope scope(scratch());

  // 0-byte CustomData must not pass nullptr to memset or leave a mismatched GlobalUnlock error.
  CustomData empty[] = {{"application/x-inkwell-empty", {nullptr, 0}}};
  EXPECT(!clipboard_write({.custom = {empty, 1}}));

  REQUIRE(open_clipboard());
  EmptyClipboard();
  UINT cf_zero = custom_format("application/x-inkwell-zero-direct");
  REQUIRE(cf_zero);
  SetLastError(0);
  EXPECT(!set_global(cf_zero, nullptr, 0, 0));
  EXPECT_EQ(GetLastError(), (DWORD)0);

  // Non-empty data with trailing zero bytes and zero-only payloads must still succeed cleanly.
  UINT cf_pad = custom_format("application/x-inkwell-padded");
  REQUIRE(cf_pad);
  EXPECT(set_global(cf_pad, "abc", 3, 2));
  HANDLE hp = GetClipboardData(cf_pad);
  REQUIRE(hp);
  EXPECT_EQ(GlobalSize((HGLOBAL)hp), (SIZE_T)5);
  const u8* pp = (const u8*)GlobalLock((HGLOBAL)hp);
  REQUIRE(pp);
  EXPECT(memcmp(pp, "abc\0\0", 5) == 0);
  GlobalUnlock((HGLOBAL)hp);

  UINT cf_zeros = custom_format("application/x-inkwell-zeros");
  REQUIRE(cf_zeros);
  EXPECT(set_global(cf_zeros, nullptr, 0, 4));
  HANDLE hz = GetClipboardData(cf_zeros);
  REQUIRE(hz);
  EXPECT_EQ(GlobalSize((HGLOBAL)hz), (SIZE_T)4);
  const u8* pz = (const u8*)GlobalLock((HGLOBAL)hz);
  REQUIRE(pz);
  EXPECT(pz[0] == 0 && pz[1] == 0 && pz[2] == 0 && pz[3] == 0);
  GlobalUnlock((HGLOBAL)hz);
  CloseClipboard();

  REQUIRE(clipboard_write({.text = "after-empty"}));
  TransferData in;
  REQUIRE(clipboard_read(scratch(), &in, FormatText));
  EXPECT_EQ(in.text, "after-empty");
}

struct TestReleaseUnk final : IUnknown {
  LONG refs = 1;
  u32* released = nullptr;
  explicit TestReleaseUnk(u32* counter) : released(counter) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (riid == __uuidof(IUnknown)) {
      *out = static_cast<IUnknown*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) {
      if (released) (*released)++;
      heap_delete(this);
    }
    return (ULONG)n;
  }
};

TEST(platform_win32_drag_transfer_object_shared_medium_replace) {
  if (!ready()) return;
  REQUIRE(ole_init());

  // TYMED_GDI: replacing a stored bitmap while a prior GetData consumer holds it must keep the
  // old bitmap alive until that consumer calls ReleaseStgMedium, then free it without leaking.
  {
    TransferObject* o = transfer_object({}, false);
    REQUIRE(o);
    HBITMAP bmp1 = CreateBitmap(2, 2, 1, 32, nullptr);
    HBITMAP bmp2 = CreateBitmap(3, 3, 1, 32, nullptr);
    REQUIRE(bmp1 && bmp2);
    FORMATETC fe = {CF_BITMAP, nullptr, DVASPECT_CONTENT, -1, TYMED_GDI};
    STGMEDIUM s1 = {};
    s1.tymed = TYMED_GDI;
    s1.hBitmap = bmp1;
    REQUIRE_EQ(o->SetData(&fe, &s1, TRUE), S_OK);

    STGMEDIUM got1 = {};
    REQUIRE_EQ(o->GetData(&fe, &got1), S_OK);
    EXPECT_EQ(got1.hBitmap, bmp1);

    STGMEDIUM s2 = {};
    s2.tymed = TYMED_GDI;
    s2.hBitmap = bmp2;
    REQUIRE_EQ(o->SetData(&fe, &s2, TRUE), S_OK);

    BITMAP bm = {};
    EXPECT(GetObjectW(got1.hBitmap, sizeof bm, &bm) > 0 && bm.bmWidth == 2);

    STGMEDIUM got2 = {};
    REQUIRE_EQ(o->GetData(&fe, &got2), S_OK);
    bm = {};
    EXPECT(GetObjectW(got2.hBitmap, sizeof bm, &bm) > 0 && bm.bmWidth == 3);

    g.ole.ReleaseStgMedium(&got1);
    bm = {};
    EXPECT_EQ(GetObjectW(bmp1, sizeof bm, &bm), 0);

    o->Release();
    bm = {};
    EXPECT(GetObjectW(got2.hBitmap, sizeof bm, &bm) > 0 && bm.bmWidth == 3);

    g.ole.ReleaseStgMedium(&got2);
    bm = {};
    EXPECT_EQ(GetObjectW(bmp2, sizeof bm, &bm), 0);
  }

  // TYMED_ISTREAM with pUnkForRelease: replacing must not release the old stream or owner while
  // a prior GetData consumer is live, and both must release cleanly once all holders release.
  {
    auto make_stream =
        (decltype(&CreateStreamOnHGlobal))(void*)GetProcAddress(GetModuleHandleW(L"ole32.dll"), "CreateStreamOnHGlobal");
    REQUIRE(make_stream);
    TransferObject* o = transfer_object({}, false);
    REQUIRE(o);
    IStream* stm1 = nullptr;
    IStream* stm2 = nullptr;
    REQUIRE(SUCCEEDED(make_stream(nullptr, TRUE, &stm1)) && stm1);
    REQUIRE(SUCCEEDED(make_stream(nullptr, TRUE, &stm2)) && stm2);
    u32 rel1 = 0, rel2 = 0;
    UINT cf = custom_format("application/x-inkwell-shared-stream");
    FORMATETC fe = {(CLIPFORMAT)cf, nullptr, DVASPECT_CONTENT, -1, TYMED_ISTREAM};
    STGMEDIUM s1 = {};
    s1.tymed = TYMED_ISTREAM;
    s1.pstm = stm1;
    s1.pUnkForRelease = heap_new<TestReleaseUnk>(&rel1);
    REQUIRE_EQ(o->SetData(&fe, &s1, TRUE), S_OK);

    STGMEDIUM got1 = {};
    REQUIRE_EQ(o->GetData(&fe, &got1), S_OK);

    STGMEDIUM s2 = {};
    s2.tymed = TYMED_ISTREAM;
    s2.pstm = stm2;
    s2.pUnkForRelease = heap_new<TestReleaseUnk>(&rel2);
    REQUIRE_EQ(o->SetData(&fe, &s2, TRUE), S_OK);

    EXPECT_EQ(rel1, 0u);
    STATSTG st = {};
    EXPECT_EQ(got1.pstm->Stat(&st, STATFLAG_NONAME), S_OK);

    g.ole.ReleaseStgMedium(&got1);
    EXPECT_EQ(rel1, 1u);
    EXPECT_EQ(rel2, 0u);

    o->Release();
    EXPECT_EQ(rel2, 1u);
  }

  // TYMED_FILE: ReleaseStgMedium always calls CoTaskMemFree(lpszFileName) even when
  // pUnkForRelease is set. Each GetData copy must receive its own CoTaskMemAlloc string so
  // releasing one copy does not invalidate other consumers or double-free on SharedMedium destroy.
  {
    auto alloc = g.ole.CoTaskMemAlloc;
    REQUIRE(alloc);
    auto make_path = [&](const wchar_t* s) -> wchar_t* {
      usize bytes = (wcslen(s) + 1) * sizeof(wchar_t);
      auto* p = (wchar_t*)alloc(bytes);
      if (p) memcpy(p, s, bytes);
      return p;
    };
    TransferObject* o = transfer_object({}, false);
    REQUIRE(o);
    wchar_t* path1 = make_path(L"iw-shared-file-1.dat");
    wchar_t* path2 = make_path(L"iw-shared-file-2.dat");
    REQUIRE(path1 && path2);
    u32 rel1 = 0, rel2 = 0;
    UINT cf = custom_format("application/x-inkwell-shared-file");
    FORMATETC fe = {(CLIPFORMAT)cf, nullptr, DVASPECT_CONTENT, -1, TYMED_FILE};

    STGMEDIUM s1 = {};
    s1.tymed = TYMED_FILE;
    s1.lpszFileName = path1;
    s1.pUnkForRelease = heap_new<TestReleaseUnk>(&rel1);
    REQUIRE_EQ(o->SetData(&fe, &s1, TRUE), S_OK);

    // OOM on CoTaskMemAlloc must return E_OUTOFMEMORY before AddRef-ing SharedMedium.
    STGMEDIUM oom = {};
    g.ole.CoTaskMemAlloc = [](SIZE_T) -> void* { return nullptr; };
    EXPECT_EQ(o->GetData(&fe, &oom), E_OUTOFMEMORY);
    g.ole.CoTaskMemAlloc = alloc;
    EXPECT_EQ(oom.tymed, (DWORD)TYMED_NULL);
    EXPECT(!oom.lpszFileName && !oom.pUnkForRelease);

    STGMEDIUM got1a = {};
    STGMEDIUM got1b = {};
    REQUIRE_EQ(o->GetData(&fe, &got1a), S_OK);
    REQUIRE_EQ(o->GetData(&fe, &got1b), S_OK);
    REQUIRE(got1a.tymed == TYMED_FILE && got1a.lpszFileName);
    REQUIRE(got1b.tymed == TYMED_FILE && got1b.lpszFileName);
    EXPECT(got1a.lpszFileName != path1);
    EXPECT(got1b.lpszFileName != path1 && got1b.lpszFileName != got1a.lpszFileName);
    EXPECT_EQ(wcscmp(got1a.lpszFileName, L"iw-shared-file-1.dat"), 0);
    EXPECT_EQ(wcscmp(got1b.lpszFileName, L"iw-shared-file-1.dat"), 0);

    STGMEDIUM s2 = {};
    s2.tymed = TYMED_FILE;
    s2.lpszFileName = path2;
    s2.pUnkForRelease = heap_new<TestReleaseUnk>(&rel2);
    REQUIRE_EQ(o->SetData(&fe, &s2, TRUE), S_OK);
    EXPECT_EQ(rel1, 0u);

    g.ole.ReleaseStgMedium(&got1a);
    EXPECT_EQ(rel1, 0u);
    EXPECT_EQ(wcscmp(got1b.lpszFileName, L"iw-shared-file-1.dat"), 0);

    g.ole.ReleaseStgMedium(&got1b);
    EXPECT_EQ(rel1, 1u);
    EXPECT_EQ(rel2, 0u);

    STGMEDIUM got2 = {};
    REQUIRE_EQ(o->GetData(&fe, &got2), S_OK);
    REQUIRE(got2.tymed == TYMED_FILE && got2.lpszFileName);
    EXPECT(got2.lpszFileName != path2);
    EXPECT_EQ(wcscmp(got2.lpszFileName, L"iw-shared-file-2.dat"), 0);

    o->Release();
    EXPECT_EQ(rel2, 0u);
    EXPECT_EQ(wcscmp(got2.lpszFileName, L"iw-shared-file-2.dat"), 0);

    g.ole.ReleaseStgMedium(&got2);
    EXPECT_EQ(rel2, 1u);
  }
}

TEST(platform_win32_drag_transfer_object_reentrant_release) {
  if (!ready()) return;
  REQUIRE(ole_init());

  struct ReentrantState {
    TransferObject* owner = nullptr;
    CLIPFORMAT cf = 0;
    HBITMAP old_bmp = nullptr;
    HBITMAP new_bmp = nullptr;
    u32 release_calls = 0;
    bool got_new_bmp = false;
    HRESULT set_hr = E_FAIL;
  };
  struct ReentrantReleaseUnk final : IUnknown {
    LONG refs = 1;
    ReentrantState* st = nullptr;
    explicit ReentrantReleaseUnk(ReentrantState* s) : st(s) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
      if (!out) return E_POINTER;
      if (riid == __uuidof(IUnknown)) {
        *out = static_cast<IUnknown*>(this);
        AddRef();
        return S_OK;
      }
      *out = nullptr;
      return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override {
      LONG n = InterlockedDecrement(&refs);
      if (n == 0) {
        ReentrantState* s = st;
        if (s->release_calls++ == 0) {
          FORMATETC fe = {s->cf, nullptr, DVASPECT_CONTENT, -1, TYMED_GDI};
          STGMEDIUM got = {};
          if (s->owner->GetData(&fe, &got) == S_OK) {
            s->got_new_bmp = got.tymed == TYMED_GDI && got.hBitmap == s->new_bmp;
            g.ole.ReleaseStgMedium(&got);
          }
          s->set_hr = S_OK;
          for (u32 i = 0; i < 32; i++) {
            FORMATETC extra = {(CLIPFORMAT)(CF_PRIVATEFIRST + i), nullptr, DVASPECT_CONTENT, -1, TYMED_NULL};
            STGMEDIUM empty = {};
            empty.tymed = TYMED_NULL;
            HRESULT hr = s->owner->SetData(&extra, &empty, TRUE);
            if (FAILED(hr)) {
              s->set_hr = hr;
              break;
            }
          }
          DeleteObject(s->old_bmp);
        }
        heap_delete(this);
      }
      return (ULONG)n;
    }
  };

  TransferObject* o = transfer_object({}, false);
  REQUIRE(o);
  HBITMAP bmp1 = CreateBitmap(2, 2, 1, 32, nullptr);
  HBITMAP bmp2 = CreateBitmap(3, 3, 1, 32, nullptr);
  REQUIRE(bmp1 && bmp2);
  UINT cf = custom_format("application/x-inkwell-reentrant-replace");
  REQUIRE(cf);
  FORMATETC fe = {(CLIPFORMAT)cf, nullptr, DVASPECT_CONTENT, -1, TYMED_GDI};

  ReentrantState st = {.owner = o, .cf = (CLIPFORMAT)cf, .old_bmp = bmp1, .new_bmp = bmp2};
  STGMEDIUM s1 = {};
  s1.tymed = TYMED_GDI;
  s1.hBitmap = bmp1;
  s1.pUnkForRelease = heap_new<ReentrantReleaseUnk>(&st);
  REQUIRE_EQ(o->SetData(&fe, &s1, TRUE), S_OK);

  STGMEDIUM s2 = {};
  s2.tymed = TYMED_GDI;
  s2.hBitmap = bmp2;
  REQUIRE_EQ(o->SetData(&fe, &s2, TRUE), S_OK);
  EXPECT_EQ(st.release_calls, 1u);
  EXPECT(st.got_new_bmp);
  EXPECT_EQ(st.set_hr, S_OK);

  STGMEDIUM got = {};
  REQUIRE_EQ(o->GetData(&fe, &got), S_OK);
  BITMAP bm = {};
  EXPECT(got.hBitmap == bmp2 && GetObjectW(got.hBitmap, sizeof bm, &bm) > 0 && bm.bmWidth == 3);
  g.ole.ReleaseStgMedium(&got);

  o->Release();
  bm = {};
  EXPECT_EQ(GetObjectW(bmp1, sizeof bm, &bm), 0);
  EXPECT_EQ(GetObjectW(bmp2, sizeof bm, &bm), 0);
}

TEST(platform_win32_drag_global_helpers) {
  if (!ready()) return;
  REQUIRE(ole_init());

  // TransferObject::GetData on a 0-byte CustomData must not call GlobalUnlock on an unlocked
  // handle (ERROR_NOT_LOCKED) and must zero-initialize its 1-byte fallback.
  {
    CustomData empty[] = {{"application/x-inkwell-drag-empty", {nullptr, 0}}};
    TransferObject* o = transfer_object({.custom = {empty, 1}}, false);
    REQUIRE(o);
    FORMATETC fe = {(CLIPFORMAT)custom_format(empty[0].type), nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM m = {};
    SetLastError(0);
    REQUIRE_EQ(o->GetData(&fe, &m), S_OK);
    EXPECT_EQ(GetLastError(), (DWORD)0);
    REQUIRE(m.tymed == TYMED_HGLOBAL && m.hGlobal);
    const u8* p = (const u8*)GlobalLock(m.hGlobal);
    REQUIRE(p);
    EXPECT_EQ(*p, (u8)0);
    GlobalUnlock(m.hGlobal);
    g.ole.ReleaseStgMedium(&m);
    o->Release();
  }

  // duplicate_global: null returns null, 0-byte HGLOBAL produces a lockable zeroed handle without
  // ERROR_NOT_LOCKED/ERROR_DISCARDED, and non-empty HGLOBAL copies bytes cleanly.
  {
    EXPECT(!duplicate_global(nullptr));
    HGLOBAL h0 = GlobalAlloc(GMEM_MOVEABLE, 0);
    REQUIRE(h0);
    SetLastError(0);
    HGLOBAL c0 = duplicate_global(h0);
    EXPECT(c0 != nullptr);
    EXPECT_EQ(GetLastError(), (DWORD)0);
    if (c0) {
      EXPECT(GlobalSize(c0) >= 1);
      const u8* p0 = (const u8*)GlobalLock(c0);
      REQUIRE(p0);
      EXPECT_EQ(*p0, (u8)0);
      GlobalUnlock(c0);
      GlobalFree(c0);
    }
    GlobalFree(h0);

    HGLOBAL h5 = GlobalAlloc(GMEM_MOVEABLE, 5);
    REQUIRE(h5);
    void* dst = GlobalLock(h5);
    REQUIRE(dst);
    memcpy(dst, "hello", 5);
    GlobalUnlock(h5);
    SetLastError(0);
    HGLOBAL c5 = duplicate_global(h5);
    REQUIRE(c5);
    EXPECT_EQ(GetLastError(), (DWORD)0);
    EXPECT_EQ(GlobalSize(c5), (SIZE_T)5);
    const u8* p5 = (const u8*)GlobalLock(c5);
    REQUIRE(p5);
    EXPECT(memcmp(p5, "hello", 5) == 0);
    GlobalUnlock(c5);
    GlobalFree(c5);
    GlobalFree(h5);
  }

  // set_effect_data writes a DWORD into an HGLOBAL and hands ownership to IDataObject::SetData.
  {
    TransferObject* o = transfer_object({}, false);
    REQUIRE(o);
    SetLastError(0);
    set_effect_data(o, g.cf.performed, DROPEFFECT_COPY);
    EXPECT_EQ(GetLastError(), (DWORD)0);
    EXPECT(o->has_performed && o->performed == DROPEFFECT_COPY);
    o->Release();
  }
}

struct DialogSpyState {
  decltype(&CoCreateInstance) orig_create = nullptr;
  u32 set_types_calls = 0;
  UINT spec_count = 0;
  bool all_names_nonnull = true;
  bool all_specs_nonnull = true;
  HRESULT set_types_hr = E_FAIL;
};

static DialogSpyState g_dialog_spy;

struct SpyFileDialog final : IFileDialog {
  LONG refs = 1;
  IFileDialog* inner = nullptr;
  explicit SpyFileDialog(IFileDialog* d) : inner(d) {}
  ~SpyFileDialog() {
    if (inner) inner->Release();
  }
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IModalWindow) || riid == __uuidof(IFileDialog)) {
      *out = static_cast<IFileDialog*>(this);
      AddRef();
      return S_OK;
    }
    *out = nullptr;
    return E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG n = InterlockedDecrement(&refs);
    if (n == 0) heap_delete(this);
    return (ULONG)n;
  }
  HRESULT STDMETHODCALLTYPE Show(HWND) override { return HRESULT_FROM_WIN32(ERROR_CANCELLED); }
  HRESULT STDMETHODCALLTYPE SetFileTypes(UINT c, const COMDLG_FILTERSPEC* specs) override {
    g_dialog_spy.set_types_calls++;
    g_dialog_spy.spec_count = c;
    for (UINT i = 0; i < c; i++) {
      if (!specs || !specs[i].pszName) g_dialog_spy.all_names_nonnull = false;
      if (!specs || !specs[i].pszSpec) g_dialog_spy.all_specs_nonnull = false;
    }
    g_dialog_spy.set_types_hr = inner->SetFileTypes(c, specs);
    return g_dialog_spy.set_types_hr;
  }
  HRESULT STDMETHODCALLTYPE SetFileTypeIndex(UINT i) override { return inner->SetFileTypeIndex(i); }
  HRESULT STDMETHODCALLTYPE GetFileTypeIndex(UINT* i) override { return inner->GetFileTypeIndex(i); }
  HRESULT STDMETHODCALLTYPE Advise(IFileDialogEvents* e, DWORD* c) override { return inner->Advise(e, c); }
  HRESULT STDMETHODCALLTYPE Unadvise(DWORD c) override { return inner->Unadvise(c); }
  HRESULT STDMETHODCALLTYPE SetOptions(FILEOPENDIALOGOPTIONS o) override { return inner->SetOptions(o); }
  HRESULT STDMETHODCALLTYPE GetOptions(FILEOPENDIALOGOPTIONS* o) override { return inner->GetOptions(o); }
  HRESULT STDMETHODCALLTYPE SetDefaultFolder(IShellItem* i) override { return inner->SetDefaultFolder(i); }
  HRESULT STDMETHODCALLTYPE SetFolder(IShellItem* i) override { return inner->SetFolder(i); }
  HRESULT STDMETHODCALLTYPE GetFolder(IShellItem** i) override { return inner->GetFolder(i); }
  HRESULT STDMETHODCALLTYPE GetCurrentSelection(IShellItem** i) override { return inner->GetCurrentSelection(i); }
  HRESULT STDMETHODCALLTYPE SetFileName(LPCWSTR n) override { return inner->SetFileName(n); }
  HRESULT STDMETHODCALLTYPE GetFileName(LPWSTR* n) override { return inner->GetFileName(n); }
  HRESULT STDMETHODCALLTYPE SetTitle(LPCWSTR t) override { return inner->SetTitle(t); }
  HRESULT STDMETHODCALLTYPE SetOkButtonLabel(LPCWSTR t) override { return inner->SetOkButtonLabel(t); }
  HRESULT STDMETHODCALLTYPE SetFileNameLabel(LPCWSTR l) override { return inner->SetFileNameLabel(l); }
  HRESULT STDMETHODCALLTYPE GetResult(IShellItem** i) override { return inner->GetResult(i); }
  HRESULT STDMETHODCALLTYPE AddPlace(IShellItem* i, FDAP p) override { return inner->AddPlace(i, p); }
  HRESULT STDMETHODCALLTYPE SetDefaultExtension(LPCWSTR e) override { return inner->SetDefaultExtension(e); }
  HRESULT STDMETHODCALLTYPE Close(HRESULT hr) override { return inner->Close(hr); }
  HRESULT STDMETHODCALLTYPE SetClientGuid(REFGUID id) override { return inner->SetClientGuid(id); }
  HRESULT STDMETHODCALLTYPE ClearClientData() override { return inner->ClearClientData(); }
  HRESULT STDMETHODCALLTYPE SetFilter(IShellItemFilter* f) override { return inner->SetFilter(f); }
};

static HRESULT WINAPI spy_co_create_instance(REFCLSID rclsid, LPUNKNOWN outer, DWORD clsctx, REFIID riid, LPVOID* ppv) {
  if (riid == __uuidof(IFileDialog)) {
    IFileDialog* real_dlg = nullptr;
    HRESULT hr = g_dialog_spy.orig_create(rclsid, outer, clsctx, riid, (void**)&real_dlg);
    if (FAILED(hr) || !real_dlg) return hr;
    *ppv = static_cast<IFileDialog*>(heap_new<SpyFileDialog>(real_dlg));
    return S_OK;
  }
  return g_dialog_spy.orig_create(rclsid, outer, clsctx, riid, ppv);
}

TEST(platform_win32_file_dialog_empty_filter_name) {
  if (!ready()) return;
  REQUIRE(load_ole() && load_shell());
  g_dialog_spy = {};
  g_dialog_spy.orig_create = g.ole.CoCreateInstance;
  struct RestoreCreate {
    ~RestoreCreate() { g.ole.CoCreateInstance = g_dialog_spy.orig_create; }
  } restore;
  g.ole.CoCreateInstance = spy_co_create_instance;

  bool done = false;
  String err;
  FileFilter filters[] = {{"", "*.txt;*.md"}, {"All", "*"}};
  file_dialog({.kind = FileDialogKind::Open, .filters = {filters, 2}}, [&](const FileDialogResult& r) {
    err.append(r.error);
    done = true;
  });
  u64 until = time_ns() + test::kWatchdogNs;
  while (!done && time_ns() < until) {
    pump();
    Sleep(1);
  }
  REQUIRE(done);
  EXPECT_EQ(err.len(), 0u);
  EXPECT_EQ(g_dialog_spy.set_types_calls, 1u);
  EXPECT_EQ(g_dialog_spy.spec_count, 2u);
  EXPECT(g_dialog_spy.all_names_nonnull);
  EXPECT(g_dialog_spy.all_specs_nonnull);
  EXPECT_EQ(g_dialog_spy.set_types_hr, S_OK);
}

}  // namespace iw::test_platform_win32
