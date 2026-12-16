#pragma once
#include "win32_test_drive.h"

namespace iw::test {
namespace {

struct TestHandle {
  HANDLE h = nullptr;
  void close() {
    if (h) CloseHandle(h);
    h = nullptr;
  }
  ~TestHandle() { close(); }
};

// A killed process stuck in the kernel never exits. Waiting for it (to take its mutex, to finish
// its handoff, to reap it) would hang every later drive run, so those waits are bounded. The queue
// waits in slices, and keeps waiting only while a running owner holds the fixture.
constexpr DWORD kFixtureQueueMs = (DWORD)(kWatchdogNs / 1000000);
constexpr DWORD kFixtureHandoffMs = 30000;
constexpr DWORD kFixtureReapMs = 30000;

static u32 spinner_observation_ms() {
  const char* value = getenv("INKWELL_IDLE_MS");
  unsigned long ms = value && *value >= '0' && *value <= '9' ? strtoul(value, nullptr, 10) : 0;
  return ms ? min((u32)ms, UINT32_MAX - 30001u) : 1100;
}

static int inherited_fd(const char* argument) {
  HANDLE h = (HANDLE)(uintptr_t)strtoull(argument, nullptr, 10);
  if (!h || GetFileType(h) != FILE_TYPE_PIPE || !SetHandleInformation(h, HANDLE_FLAG_INHERIT, 0)) return -1;
  return _open_osfhandle((intptr_t)h, _O_BINARY | _O_WRONLY | _O_NOINHERIT);
}

static const wchar_t* fixture_mutex_name(const Case& c) {
  return c.mode == Case::Clipboard ? L"Local\\inkwell-test-clipboard-fixture" :
         c.mode == Case::Desktop ? L"Local\\inkwell-test-occlusion" :
         c.mode == Case::Drive ? L"Local\\inkwell-test-drive-letters" : nullptr;
}

struct FixtureOwner { DWORD pid; FILETIME born; };

struct FixtureMutexNames {
  const wchar_t* session = nullptr;
  wchar_t logon[80]{};
  bool init(const Case* c) {
    session = c ? fixture_mutex_name(*c) : nullptr;
    TOKEN_STATISTICS stats;
    return !c || c->mode != Case::Drive || (fixture_token_stats(stats) && fixture_drive_mutex_name(logon, stats));
  }
};

static LONG read_fixture_owner(FixtureJournal& j, FixtureOwner& owner) {
  DWORD bytes = sizeof owner, type;
  LONG r = RegQueryValueExW(j.key, j.value, nullptr, &type, (BYTE*)&owner, &bytes);
  return r == ERROR_SUCCESS && (type != REG_BINARY || bytes != sizeof owner) ? ERROR_INVALID_DATA : r;
}

enum class FixtureOwnerState { Gone, Running, Exiting };

// Exiting: killed or returned, but the process object is not signaled (a thread stuck in the kernel).
static FixtureOwnerState fixture_owner_state(const FixtureOwner& owner) {
  TestHandle process;
  process.h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, owner.pid);
  FILETIME born, exit, kernel, user;
  DWORD code;
  if (!process.h || !GetProcessTimes(process.h, &born, &exit, &kernel, &user) || CompareFileTime(&born, &owner.born) ||
      WaitForSingleObject(process.h, 0) == WAIT_OBJECT_0) return FixtureOwnerState::Gone;
  return GetExitCodeProcess(process.h, &code) && code != STILL_ACTIVE ? FixtureOwnerState::Exiting : FixtureOwnerState::Running;
}

// "Local\inkwell-test-drive-letters busy: owner PID 31620 has held it for 12 min (stuck exiting);
// waited 120 s (stuck process? reboot)"
static void fixture_busy_text(char (&out)[256], const wchar_t* lock, const char* who, const FixtureOwner* owner,
                              FixtureOwnerState state, const FILETIME& now, DWORD waited_ms) {
  if (!owner) {
    snprintf(out, sizeof out, "%ls busy: no recorded owner; waited %lu s", lock, waited_ms / 1000);
    return;
  }
  ULARGE_INTEGER from{{owner->born.dwLowDateTime, owner->born.dwHighDateTime}}, to{{now.dwLowDateTime, now.dwHighDateTime}};
  unsigned long long minutes = to.QuadPart > from.QuadPart ? (to.QuadPart - from.QuadPart) / 600000000ull : 0;
  const char* what = state == FixtureOwnerState::Running ? "running" :
                     state == FixtureOwnerState::Exiting ? "stuck exiting" : "not running";
  snprintf(out, sizeof out, "%ls busy: %s PID %lu has held it for %llu min (%s); waited %lu s (stuck process? reboot)",
           lock, who, owner->pid, minutes, what, waited_ms / 1000);
}

template <typename Report>
static void report_fixture_busy(const wchar_t* lock, const char* who, const FixtureOwner* owner, FixtureOwnerState state,
                                DWORD waited_ms, Report report) {
  FILETIME now;
  GetSystemTimeAsFileTime(&now);
  char text[256];
  fixture_busy_text(text, lock, who, owner, state, now, waited_ms);
  report(text);
}

// An unlocked snapshot can rule out cleanup, but never authorize deletion. Re-read under
// the same resource mutex that every worktree holds when publishing its owner.
template <typename Read, typename Lock, typename Erase>
static bool retire_fixture_owner(const FixtureOwner& exited, Read read, Lock lock, Erase erase) {
  bool locked = false;
  for (;;) {
    FixtureOwner owner{};
    LONG r = read(owner);
    if (r == ERROR_FILE_NOT_FOUND) return true;
    if (r != ERROR_SUCCESS) return false;
    if (owner.pid != exited.pid || CompareFileTime(&owner.born, &exited.born)) return true;
    if (locked) return erase();
    DWORD wait = lock();
    locked = wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED;
    if (!locked && wait != WAIT_TIMEOUT) return false;
  }
}

// The child already holds the resource mutex. A saved PID alone does not establish
// identity: it can now refer to an unrelated process whose creation time is inaccessible.
template <typename Open, typename Query, typename Wait>
static bool finish_fixture_handoff(const FixtureOwner& owner, Open open, Query query, Wait wait) {
  auto process = open(owner.pid);
  FILETIME born;
  if (!process || !query(process, born) || CompareFileTime(&born, &owner.born)) return true;
  // An abandoned thread mutex is signaled before its terminating process object.
  return wait(process) == WAIT_OBJECT_0;
}

template <typename Read, typename Erase>
static bool retire_pinned_fixture_owner(HANDLE pin, const FixtureOwner& child, Read read, Erase erase) {
  struct Unlock { HANDLE h = nullptr; ~Unlock() { if (h) ReleaseMutex(h); } } held;
  u64 deadline = GetTickCount64() + kWatchdogNs / 1000000;
  return retire_fixture_owner(child, read, [&] {
    if (GetTickCount64() >= deadline) return (DWORD)WAIT_FAILED;
    DWORD r = WaitForSingleObject(pin, 50);  // recheck after a queued child publishes, not after its test
    if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) held.h = pin;
    return r;
  }, erase);
}

template <typename Read, typename Await, typename Publish>
static bool replace_fixture_owner(Read read, Await await, Publish publish) {
  FixtureOwner previous{};
  LONG r = read(previous);
  return (r == ERROR_FILE_NOT_FOUND || (r == ERROR_SUCCESS && await(previous))) && publish();
}

static bool update_fixture_owner(const wchar_t* mutex_name, HANDLE pinned_mutex = nullptr, HANDLE exited = nullptr) {
  FixtureJournal j(mutex_name);
  if (!j.key) return false;
  FILETIME exit, kernel, user;
  if (exited) {
    FixtureOwner child{GetProcessId(exited), {}};
    if (!child.pid || !GetProcessTimes(exited, &child.born, &exit, &kernel, &user)) return false;
    return retire_pinned_fixture_owner(pinned_mutex, child,
      [&](FixtureOwner& owner) { return read_fixture_owner(j, owner); },
      [&] { return RegDeleteValueW(j.key, j.value) == ERROR_SUCCESS; });
  }
  return replace_fixture_owner([&](FixtureOwner& owner) { return read_fixture_owner(j, owner); }, [&](FixtureOwner owner) {
    TestHandle old;
    return finish_fixture_handoff(owner, [&](DWORD pid) {
          return old.h = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        }, [&](HANDLE h, FILETIME& born) { return GetProcessTimes(h, &born, &exit, &kernel, &user); },
        [&](HANDLE h) {
          DWORD r = WaitForSingleObject(h, kFixtureHandoffMs);
          if (r == WAIT_TIMEOUT)
            report_fixture_busy(mutex_name, "previous owner", &owner, fixture_owner_state(owner), kFixtureHandoffMs,
                                [](const char* text) { fail(__FILE__, __LINE__, "%s", text); });
          return r;
        });
  }, [&] {
    FixtureOwner owner{GetCurrentProcessId(), {}};
    return GetProcessTimes(GetCurrentProcess(), &owner.born, &exit, &kernel, &user) &&
           RegSetValueExW(j.key, j.value, 0, REG_BINARY, (BYTE*)&owner, sizeof owner) == ERROR_SUCCESS;
  });
}

// A copied token can use its drive journal from another session. Wait for both scopes
// atomically so a queued drive child neither holds a partial lock nor reports two waits.
static DWORD wait_fixture_mutexes(HANDLE session, HANDLE logon, DWORD timeout) {
  HANDLE handles[] = {session, logon};
  DWORD count = logon ? 2 : 1;
  DWORD r = WaitForMultipleObjects(count, handles, TRUE, timeout);
  if (r < count || r - WAIT_ABANDONED_0 < count) return WAIT_OBJECT_0;
  return r;
}

template <typename Update, typename Recover>
static bool handoff_fixture(const FixtureMutexNames& names, Update update, Recover recover) {
  if (names.session && !update(names.session)) return false;
  // Abandonment only proves that the owning thread exited. A different session can
  // see the same drive journal, so wait on its previous process before recovering.
  return !names.logon[0] || (update(names.logon) && recover());
}

// The recorded owner that explains a busy queue: a running one (bounded by its own parent's
// watchdog), else a stuck one, else any.
static bool fixture_queue_owner(const FixtureMutexNames& names, FixtureOwner& owner, FixtureOwnerState& state) {
  bool known = false;
  const wchar_t* scopes[] = {names.session, names.logon};
  for (const wchar_t* name : scopes) {
    if (!name || !*name) continue;
    FixtureJournal j(name);
    FixtureOwner recorded;
    if (!j.key || read_fixture_owner(j, recorded) != ERROR_SUCCESS) continue;
    FixtureOwnerState s = fixture_owner_state(recorded);
    if (!known || s == FixtureOwnerState::Running ||
        (s == FixtureOwnerState::Exiting && state == FixtureOwnerState::Gone)) {
      owner = recorded;
      state = s;
      known = true;
    }
  }
  return known;
}

// Both scopes, waiting in slices for as long as a recorded owner is running. A holder that is
// stuck exiting, or that no running owner accounts for, fails the wait with a report naming it.
// On success the calling thread owns held[0] and held[1] (null without a logon scope).
template <typename Queued, typename Report>
static bool acquire_fixture_mutexes(const FixtureMutexNames& names, DWORD slice_ms, HANDLE (&held)[2], Queued queued,
                                    Report report) {
  TestHandle session, logon;
  session.h = CreateMutexExW(nullptr, names.session, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
  if (!session.h) return false;
  if (names.logon[0]) {
    logon.h = CreateMutexExW(nullptr, names.logon, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
    if (!logon.h) return false;
  }
  DWORD r = wait_fixture_mutexes(session.h, logon.h, 0);
  if (r == WAIT_TIMEOUT) {
    queued();
    u64 from = GetTickCount64();
    while ((r = wait_fixture_mutexes(session.h, logon.h, slice_ms)) == WAIT_TIMEOUT) {
      FixtureOwner owner{};
      FixtureOwnerState state = FixtureOwnerState::Gone;
      bool known = fixture_queue_owner(names, owner, state);
      if (known && state == FixtureOwnerState::Running) continue;
      report_fixture_busy(names.session, "owner", known ? &owner : nullptr, state, (DWORD)(GetTickCount64() - from),
                          report);
      break;
    }
  }
  if (r != WAIT_OBJECT_0) return false;
  held[0] = session.h;
  held[1] = logon.h;
  session.h = logon.h = nullptr;
  return true;
}

static bool enter_fixture(const Case& c) {
  FixtureMutexNames names;
  if (!names.init(&c)) return false;
  if (names.session) {
    HANDLE held[2];
    if (!acquire_fixture_mutexes(names, kFixtureQueueMs, held, [] { send_record("Q", 1); },
                                 [&](const char* text) { fail(c.file, c.line, "%s", text); }))
      return false;
    // The child owns these until exit, including recovery, test body and teardown.
    send_record("L", 1);  // handoff, recovery and setup are all timed
    if (!handoff_fixture(names, [](const wchar_t* key) { return update_fixture_owner(key); }, recover_drive))
      return false;
  }
  if (c.mode == Case::Clipboard) return test_platform_win32::enter_clipboard_station();
  return true;
}

template <typename Skip, typename Fail>
static bool allow_drive_fixture(PSID account, Skip skipped, Fail failed) {
  if (!account || !IsValidSid(account)) {
    failed("cannot determine drive fixture account");
    return false;
  }
  if (IsWellKnownSid(account, WinLocalSystemSid)) {
    skipped("LocalSystem uses global DOS devices; drive fixtures require a logon-local namespace");
    return false;
  }
  return true;
}

static void run_windows_case(const Case& c) {
  if (c.mode == Case::Drive) {
    TestHandle token;
    struct { TOKEN_USER user; BYTE sid[SECURITY_MAX_SID_SIZE]; } info{};
    DWORD bytes;
    bool ok = OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.h) &&
              GetTokenInformation(token.h, TokenUser, &info, sizeof info, &bytes);
    if (!allow_drive_fixture(ok ? info.user.User.Sid : nullptr, skip,
        [&](const char* reason) { fail(c.file, c.line, "%s", reason); })) return;
  }
  if (c.mode != Case::Normal && g_child_fd < 0) run_child(c);
  else if (g_child_fd >= 0 && !enter_fixture(c)) fail(c.file, c.line, "could not initialize child fixture");
  else c.fn();
}

static int launch_pinned_child(const char* flag, const Case* c, String& records, const FixtureMutexNames& names,
                               HANDLE session_pin, HANDLE logon_pin) {
  ArenaScope scope(scratch());
  TestHandle job, read, write, out, err, process;
  const bool named = session_pin != nullptr;
  struct { TestHandle waiting, acquired; u64 from = 0, to = 0; bool reader_stop = false, reader_done = false; } queue;
  if (named) {
    queue.waiting.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    queue.acquired.h = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!queue.waiting.h || !queue.acquired.h) return -1;
  }
  job.h = CreateJobObjectW(nullptr, nullptr);
  JOBOBJECT_EXTENDED_LIMIT_INFORMATION policy{};
  policy.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
  if (!job.h || !SetInformationJobObject(job.h, JobObjectExtendedLimitInformation, &policy, sizeof policy)) return -1;
  SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
  if (!CreatePipe(&read.h, &write.h, &inherit, 0) || !SetHandleInformation(read.h, HANDLE_FLAG_INHERIT, 0)) return -1;
  HANDLE self = GetCurrentProcess();
  HANDLE inherited[3] = {write.h};
  u32 count = 1;
  auto redirect = [&](DWORD stream, TestHandle& copy) {
    HANDLE h = GetStdHandle(stream);
    if (h && h != INVALID_HANDLE_VALUE) {
      if (!DuplicateHandle(self, h, self, &copy.h, 0, TRUE, DUPLICATE_SAME_ACCESS)) return false;
      inherited[count++] = copy.h;
    }
    return true;
  };
  if (!redirect(STD_OUTPUT_HANDLE, out) || !redirect(STD_ERROR_HANDLE, err)) return -1;
  STARTUPINFOEXW si{};
  si.StartupInfo.cb = sizeof si;
  si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
  si.StartupInfo.hStdOutput = out.h;
  si.StartupInfo.hStdError = err.h;
  SIZE_T bytes = 0;
  InitializeProcThreadAttributeList(nullptr, 2, 0, &bytes);
  si.lpAttributeList = (LPPROC_THREAD_ATTRIBUTE_LIST)arena_alloc(scratch(), bytes, 16);
  if (!InitializeProcThreadAttributeList(si.lpAttributeList, 2, 0, &bytes)) return -1;
  // Atomic assignment at creation: even death between CreateProcess and its return cannot
  // orphan a child. Only these three pipe/stdio handles (never the job) cross into the child.
  bool ok = UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_JOB_LIST, &job.h, sizeof job.h,
                                      nullptr, nullptr) &&
            UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherited,
                                      count * sizeof(HANDLE), nullptr, nullptr);
  wchar_t exe[32768];
  DWORD len = GetModuleFileNameW(nullptr, exe, IW_COUNT(exe));
  String args;
  args.appendf("tests %s", flag);
  if (c) args.appendf(" %s %llu%s", c->name, (unsigned long long)(uintptr_t)write.h, g_verbose ? " -v" : "");
  PROCESS_INFORMATION pi{};
  DWORD ms = !c ? 30000 : c->mode == Case::Desktop ? 30000 + spinner_observation_ms() : (DWORD)(kWatchdogNs / 1000000);
  u64 deadline = GetTickCount64() + ms;
  ok = ok && len && len < IW_COUNT(exe) &&
       CreateProcessW(exe, utf8_to_wide(scratch(), args.str()), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT,
                      nullptr, nullptr, &si.StartupInfo, &pi);
  DeleteProcThreadAttributeList(si.lpAttributeList);
  if (!ok) return -1;
  CloseHandle(pi.hThread);
  process.h = pi.hProcess;
  write.close();
  Thread* reader = thread_start([&] {
    [&] {
      char buf[4096];
      DWORD got;
      if (named && ReadFile(read.h, buf, 1, &got, nullptr) && got) {
        if (*buf == 'Q') {
          queue.from = GetTickCount64();
          SetEvent(queue.waiting.h);
          if (!ReadFile(read.h, buf, 1, &got, nullptr) || !got) return;
          queue.to = GetTickCount64();
          SetEvent(queue.acquired.h);
        }
        if (*buf != 'L') records.append(*buf);  // keep diagnostics from setup failures
      }
      while (!__atomic_load_n(&queue.reader_stop, __ATOMIC_ACQUIRE) && ReadFile(read.h, buf, sizeof buf, &got, nullptr) && got)
        records.append(Str(buf, got));
    }();
    __atomic_store_n(&queue.reader_done, true, __ATOMIC_RELEASE);
  }, "test diagnostics");
  auto remaining = [&] { u64 now = GetTickCount64(); return now < deadline ? (DWORD)(deadline - now) : 0u; };
  HANDLE signals[] = {process.h, queue.waiting.h};
  DWORD waited = WaitForMultipleObjects(named ? 2 : 1, signals, FALSE, remaining());
  bool queue_expired = false;
  if (waited == WAIT_OBJECT_0 + 1) {
    signals[1] = queue.acquired.h;
    // The child reports a holder that no running owner accounts for at its next queue slice. This
    // only bounds a child that cannot: no running owner for two of these longer slices in a row.
    bool unaccounted = false;
    while ((waited = WaitForMultipleObjects(2, signals, FALSE, kFixtureQueueMs + kFixtureReapMs)) == WAIT_TIMEOUT) {
      FixtureOwner owner{};
      FixtureOwnerState state = FixtureOwnerState::Gone;
      bool running = fixture_queue_owner(names, owner, state) && state == FixtureOwnerState::Running;
      if (!running && unaccounted) break;
      unaccounted = !running;
    }
    queue_expired = waited == WAIT_TIMEOUT;
    if (waited == WAIT_OBJECT_0 + 1) {
      deadline += queue.to - queue.from;
      waited = WaitForSingleObject(process.h, remaining());
    }
  }
  job.close();  // kill any remaining descendants before draining the pipe
  // A killed process stuck in the kernel never signals and keeps its pipe end open: stop the
  // reader instead of waiting for either.
  bool stopped = WaitForSingleObject(process.h, kFixtureReapMs) == WAIT_OBJECT_0;
  if (!stopped) {
    __atomic_store_n(&queue.reader_stop, true, __ATOMIC_RELEASE);
    while (!__atomic_load_n(&queue.reader_done, __ATOMIC_ACQUIRE)) {
      CancelIoEx(read.h, nullptr);
      Sleep(10);
    }
  }
  thread_join(reader);
  if (!stopped) {
    if (c) fail(c->file, c->line, "fixture PID %lu did not exit within %lu s of being killed (stuck in the kernel?); "
                "fixtures sharing its lock report it as busy until it exits (reboot)", pi.dwProcessId, kFixtureReapMs / 1000);
    return kChildStuck;
  }
  bool session_ok = !session_pin || update_fixture_owner(names.session, session_pin, process.h);
  bool logon_ok = !logon_pin || update_fixture_owner(names.logon, logon_pin, process.h);
  if (!session_ok || !logon_ok) return -1;
  DWORD code;
  if (waited == WAIT_TIMEOUT) return queue_expired ? kChildQueueTimeout : kChildTimeout;
  return waited == WAIT_OBJECT_0 && GetExitCodeProcess(process.h, &code) ? (int)code : -1;
}

// Keep the mutex object alive even if the exiting child closed its last other handle.
// Retirement must not reopen a different object of the same name (possibly with a different ACL).
template <typename Open, typename Run>
static int with_fixture_mutex(const wchar_t* name, Open open, Run run) {
  TestHandle pin;
  if (name && !(pin.h = open(name))) return -1;
  return run(pin.h);
}

static int launch_child(const char* flag, const Case* c, String& records) {
  FixtureMutexNames names;
  if (!names.init(c)) return -1;
  auto open = [](const wchar_t* name) {
    return CreateMutexExW(nullptr, name, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
  };
  return with_fixture_mutex(names.session, open, [&](HANDLE session) {
    return with_fixture_mutex(names.logon[0] ? names.logon : nullptr, open,
      [&](HANDLE logon) { return launch_pinned_child(flag, c, records, names, session, logon); });
  });
}

}
}
