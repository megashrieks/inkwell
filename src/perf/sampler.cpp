// Sampling profiler (perf/sampler.h).
#include "perf/sampler.h"
#include "perf/sort.h"

#include <stdio.h>
#include <stdlib.h>

#if IW_OS_WINDOWS
#include <windows.h>
#include <dbghelp.h>
#elif IW_OS_LINUX
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
#endif

namespace iw::perf {

namespace sampler_impl {

constexpr u32 kDepthCap = 512;
constexpr usize kBufferBytes = (usize)256 << 20;

// The samples of the current (or last) run: [time_ns, frame count, frames leaf first] as u64s, in
// memory reserved and committed at start (the Linux signal handler appends without allocating).
struct Run {
  SamplerOptions opt;
  u64* buf = nullptr;
  usize cap = 0;  // u64s
  usize len = 0;  // u64s used
  u64 count = 0, failed = 0, truncated = 0, dropped = 0;
  u64 t_start = 0, t_end = 0;
  u64 paused_ns = 0, paused_max_ns = 0;
  bool running = false;
  bool skip = false;  // sampler_pause
};
Run g_run;

void append_sample(u64 t, const u64* frames, u32 n, bool truncated) {
  if (!n) {
    __atomic_fetch_add(&g_run.failed, 1, __ATOMIC_RELAXED);
    return;
  }
  if (g_run.len + 2 + n > g_run.cap) {
    __atomic_fetch_add(&g_run.dropped, 1, __ATOMIC_RELAXED);
    return;
  }
  u64* p = g_run.buf + g_run.len;
  p[0] = t;
  p[1] = n;
  memcpy(p + 2, frames, (usize)n * sizeof(u64));
  g_run.len += 2 + n;
  __atomic_fetch_add(&g_run.count, 1, __ATOMIC_RELAXED);
  if (truncated) __atomic_fetch_add(&g_run.truncated, 1, __ATOMIC_RELAXED);
}

template<typename F> void each_sample(F&& f) {
  for (usize i = 0; i < g_run.len;) {
    u32 n = (u32)g_run.buf[i + 1];
    f(g_run.buf + i + 2, n);
    i += 2 + n;
  }
}

// Symbols of the sampled addresses (return addresses minus one: the call instruction).
struct SymTable {
  Arena mem;  // name and line strings
  Array<Str> names;
  HashMap<Str, u32> ids;
  HashMap<u64, u32> index;  // address -> entry
  Array<u64> addrs;
  Array<u32> first, count;  // each entry's frames in `frames`, outer to inner
  Array<u32> frames;        // name ids
  Array<u32> lines;         // each entry's innermost source line ("src/ui/paint.cpp:120") as a name id, or kNoLine
  bool ready = false;
};
SymTable g_syms;

Str keep(Str s) {
  char* p = arena_array<char>(g_syms.mem, s.len() + 1);
  memcpy(p, s.ptr, s.len());
  p[s.len()] = 0;
  return Str(p, s.len());
}

u32 name_id(Str s) {
  if (const u32* id = g_syms.ids.find(s)) return *id;
  Str k = keep(s);
  u32 id = g_syms.names.len;
  g_syms.names.push(k);
  g_syms.ids.set(k, id);
  return id;
}

// Source paths from the repository root when they are inside it ("src/ui/paint.cpp").
Str short_path(Str file) {
  static const char* const kRoots[] = {"src", "bench", "tests", "apps", "tools", "fuzz"};
  for (isize i = (isize)file.len() - 1; i > 0; i--) {
    char c = file.ptr[i - 1];
    if (c != '/' && c != '\\') continue;
    Str rest = sub(file, (usize)i);
    for (const char* r : kRoots) {
      Str root = cstr(r);
      if (rest.len() > root.len() && starts_with(rest, root) && (rest.ptr[root.len()] == '/' || rest.ptr[root.len()] == '\\'))
        return rest;
    }
  }
  isize slash = -1;
  for (usize i = 0; i < file.len(); i++)
    if (file.ptr[i] == '/' || file.ptr[i] == '\\') slash = (isize)i;
  return sub(file, (usize)(slash + 1));
}

constexpr u32 kNoLine = 0xFFFFFFFF;

u32 line_text(Str file, u32 line) {
  ArenaScope scope(scratch());
  Str f = short_path(file);
  usize cap = f.len() + 16;
  char* p = arena_array<char>(scratch(), cap);
  int n = snprintf(p, cap, "%.*s:%u", (int)f.len(), f.ptr, line);
  usize out_len = n > 0 ? min<usize>((usize)n, cap - 1) : 0;
  for (usize i = 0; i < out_len; i++)
    if (p[i] == '\\') p[i] = '/';
  return name_id(Str(p, out_len));
}

// An address as a name ("0x7ff6a1b2c3d4"): interned here, while its text is in scope.
u32 hex_id(u64 addr) {
  char b[32];
  int n = snprintf(b, sizeof b, "0x%llx", (unsigned long long)addr);
  usize out_len = n > 0 ? min<usize>((usize)n, sizeof b - 1) : 0;
  return name_id(Str(b, out_len));
}

// Fills g_syms' frames and lines for every entry of g_syms.addrs (platform part). False with *err
// set when no symbols are available; entries without symbols then get their address as the name.
bool symbolize(String* err);

}  // namespace sampler_impl


// ---------------------------------------------------------------------------------------------
// Windows: suspend, unwind with the modules' unwind tables, resume.

#if IW_OS_WINDOWS

#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

namespace sampler_impl {

struct UnwindModule {
  u64 base, end;
  const RUNTIME_FUNCTION* fns;
  u32 count;
};

struct WinSampler {
  HANDLE target = nullptr;  // the sampled thread
  HANDLE stop = nullptr;    // signaled by sampler_stop
  Thread* thread = nullptr;
  u64 lo = 0, hi = 0;       // its stack
  Array<UnwindModule> modules;  // sorted by base, read and refreshed only by the sampler thread
  bool refresh = false;
  ULONG cpu_sets[64];  // the sampled thread's selected CPU sets, given to the sampler thread too
  ULONG cpu_set_count = 0;
};
WinSampler g_win;

void load_modules() {
  using EnumFn = BOOL(WINAPI*)(HANDLE, HMODULE*, DWORD, LPDWORD);
  static EnumFn enum_modules = (EnumFn)(void*)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "K32EnumProcessModules");
  g_win.modules.clear();
  if (!enum_modules) return;
  HMODULE mods[1024];
  DWORD needed = 0;
  if (!enum_modules(GetCurrentProcess(), mods, sizeof mods, &needed)) return;
  u32 n = min<u32>(needed / sizeof(HMODULE), IW_COUNT(mods));
  for (u32 i = 0; i < n; i++) {
    u64 base = (u64)(uintptr_t)mods[i];
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) continue;
    const IMAGE_NT_HEADERS64* nt = (const IMAGE_NT_HEADERS64*)(base + (u64)dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) continue;
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    UnwindModule m;
    m.base = base;
    m.end = base + nt->OptionalHeader.SizeOfImage;
    m.fns = dir.VirtualAddress ? (const RUNTIME_FUNCTION*)(base + dir.VirtualAddress) : nullptr;
    m.count = dir.VirtualAddress ? dir.Size / (u32)sizeof(RUNTIME_FUNCTION) : 0;
    g_win.modules.push(m);
  }
  sort(g_win.modules.data, g_win.modules.len, [](const UnwindModule& a, const UnwindModule& b) { return a.base < b.base; });
}

const UnwindModule* find_module(u64 pc) {
  u32 lo = 0, hi = g_win.modules.len;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    const UnwindModule& m = g_win.modules[mid];
    if (pc < m.base) hi = mid;
    else if (pc >= m.end) lo = mid + 1;
    else return &m;
  }
  return nullptr;
}

const RUNTIME_FUNCTION* find_function(const UnwindModule& m, u32 rva) {
  u32 lo = 0, hi = m.count;
  while (lo < hi) {
    u32 mid = (lo + hi) / 2;
    const RUNTIME_FUNCTION& f = m.fns[mid];
    if (rva < f.BeginAddress) hi = mid;
    else if (rva >= f.EndAddress) lo = mid + 1;
    else {
      const RUNTIME_FUNCTION* r = &f;
      if (r->UnwindData & 1) r = (const RUNTIME_FUNCTION*)(m.base + (r->UnwindData & ~1u));  // shared entry
      return r;
    }
  }
  return nullptr;
}

// Walks the suspended thread's stack from ctx. Reads only its stack and the unwind tables.
u32 unwind(CONTEXT* ctx, u64* out, u32 max_depth, bool* truncated) {
  u32 n = 0;
  for (;;) {
    u64 pc = ctx->Rip;
    if (!pc) break;
    if (n == max_depth) {
      *truncated = true;
      break;
    }
    out[n++] = pc;
    const UnwindModule* m = find_module(n == 1 ? pc : pc - 1);
    if (!m) {
      g_win.refresh = true;  // a module loaded since start (or code outside any module): look again later
      break;
    }
    u64 sp = ctx->Rsp;
    if (sp < g_win.lo || sp >= g_win.hi) break;
    const RUNTIME_FUNCTION* fn = m->fns ? find_function(*m, (u32)((n == 1 ? pc : pc - 1) - m->base)) : nullptr;
    if (!fn) {  // a leaf function without unwind data: the return address is on top of the stack
      if (sp + 8 > g_win.hi) break;
      ctx->Rip = *(const u64*)sp;
      ctx->Rsp = sp + 8;
    } else {
      void* handler_data = nullptr;
      DWORD64 establisher = 0;
      RtlVirtualUnwind(UNW_FLAG_NHANDLER, m->base, pc, (PRUNTIME_FUNCTION)fn, ctx, &handler_data, &establisher, nullptr);
    }
    if (ctx->Rsp <= sp || ctx->Rsp > g_win.hi) break;  // the stack only unwinds upward
  }
  return n;
}

void sample_once() {
  if (__atomic_load_n(&g_run.skip, __ATOMIC_ACQUIRE)) return;
  u64 frames[kDepthCap];
  u32 n = 0;
  bool truncated = false;
  CONTEXT ctx;
  u64 t0 = time_ns();
  if (SuspendThread(g_win.target) == (DWORD)-1) {
    __atomic_fetch_add(&g_run.failed, 1, __ATOMIC_RELAXED);
    return;
  }
  ctx.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
  if (GetThreadContext(g_win.target, &ctx)) n = unwind(&ctx, frames, min(g_run.opt.max_depth, kDepthCap), &truncated);
  ResumeThread(g_win.target);
  u64 t1 = time_ns();
  u64 paused = t1 - t0;
  __atomic_fetch_add(&g_run.paused_ns, paused, __ATOMIC_RELAXED);
  u64 prev_max = __atomic_load_n(&g_run.paused_max_ns, __ATOMIC_RELAXED);
  if (paused > prev_max) __atomic_store_n(&g_run.paused_max_ns, paused, __ATOMIC_RELAXED);
  append_sample(t0, frames, n, truncated);
}

void sampler_loop() {
  // On the sampled thread's cores, above its priority: an interruption then preempts it on its own
  // core instead of waking another one (cheaper, and no slower core reads its stack).
  if (g_win.cpu_set_count) SetThreadSelectedCpuSets(GetCurrentThread(), g_win.cpu_sets, g_win.cpu_set_count);
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
  HANDLE timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
  if (!timer) timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);  // before Windows 10 1803
  if (!timer) return;
  HANDLE wait[2] = {g_win.stop, timer};
  // Samples are due on a fixed schedule: a late one shortens the next wait, so the average rate holds.
  u64 period = 1000000000ull / max(g_run.opt.hz, 1u);
  u64 next = time_ns() + period;
  for (;;) {
    u64 now = time_ns();
    i64 wait_ns = max<i64>((i64)(next - now), 50000);
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)(wait_ns / 100);  // relative, 100 ns units
    SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE);
    if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
    sample_once();
    next += period;
    if ((i64)(time_ns() - next) > (i64)(8 * period)) next = time_ns() + period;  // far behind: start over
    if (g_win.refresh) {  // the thread runs meanwhile: the loader lock is safe to take here
      g_win.refresh = false;
      load_modules();
    }
  }
  CloseHandle(timer);
}

bool platform_start(String* err) {
  HANDLE self = nullptr;
  if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &self,
                       THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) {
    if (err) err->appendf("DuplicateHandle failed: %lu", GetLastError());
    return false;
  }
  ULONG_PTR lo = 0, hi = 0;
  GetCurrentThreadStackLimits(&lo, &hi);
  g_win.target = self;
  g_win.lo = lo;
  g_win.hi = hi;
  g_win.cpu_set_count = 0;
  if (!GetThreadSelectedCpuSets(GetCurrentThread(), g_win.cpu_sets, IW_COUNT(g_win.cpu_sets), &g_win.cpu_set_count))
    g_win.cpu_set_count = 0;
  g_win.stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  if (!g_win.stop) {
    if (err) err->appendf("CreateEventW failed: %lu", GetLastError());
    CloseHandle(g_win.target);
    g_win.target = nullptr;
    return false;
  }
  load_modules();
  g_win.thread = thread_try_start([] { sampler_loop(); }, "sampler");
  if (!g_win.thread) {
    if (err) err->append("sampler thread start failed");
    CloseHandle(g_win.stop);
    CloseHandle(g_win.target);
    g_win.stop = g_win.target = nullptr;
    return false;
  }
  return true;
}

void platform_stop() {
  SetEvent(g_win.stop);
  thread_join(g_win.thread);
  g_win.thread = nullptr;
  CloseHandle(g_win.stop);
  CloseHandle(g_win.target);
  g_win.stop = g_win.target = nullptr;
}

// DbgHelp, loaded when folding (system32's dbghelp.dll reads the PDBs lld writes, inline sites too).
struct DbgHelp {
  decltype(&SymInitialize) initialize;
  decltype(&SymCleanup) cleanup;
  decltype(&SymSetOptions) set_options;
  decltype(&SymFromAddr) from_addr;
  decltype(&SymAddrIncludeInlineTrace) inline_count;
  decltype(&SymQueryInlineTrace) query_inline;
  decltype(&SymFromInlineContext) from_inline;
  decltype(&SymGetLineFromAddr64) line_from_addr;
  decltype(&SymGetLineFromInlineContext) line_from_inline;
};

bool load_dbghelp(DbgHelp* d) {
  HMODULE m = LoadLibraryW(L"dbghelp.dll");
  if (!m) return false;
#define IW_SAMPLER_PROC(field, name) d->field = (decltype(d->field))(void*)GetProcAddress(m, name)
  IW_SAMPLER_PROC(initialize, "SymInitialize");
  IW_SAMPLER_PROC(cleanup, "SymCleanup");
  IW_SAMPLER_PROC(set_options, "SymSetOptions");
  IW_SAMPLER_PROC(from_addr, "SymFromAddr");
  IW_SAMPLER_PROC(inline_count, "SymAddrIncludeInlineTrace");
  IW_SAMPLER_PROC(query_inline, "SymQueryInlineTrace");
  IW_SAMPLER_PROC(from_inline, "SymFromInlineContext");
  IW_SAMPLER_PROC(line_from_addr, "SymGetLineFromAddr64");
  IW_SAMPLER_PROC(line_from_inline, "SymGetLineFromInlineContext");
#undef IW_SAMPLER_PROC
  return d->initialize && d->cleanup && d->set_options && d->from_addr && d->line_from_addr;
}

// The file name of the module containing addr ("ntdll.dll"), for addresses without symbols.
Str module_name(u64 addr, char* buf, usize cap) {
  HMODULE m = nullptr;
  if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                          (LPCWSTR)(uintptr_t)addr, &m))
    return {};
  DWORD n = GetModuleFileNameA(m, buf, (DWORD)cap);
  if (!n) return {};
  Str s(buf, n);
  for (usize i = s.len(); i-- > 0;)
    if (s.ptr[i] == '\\' || s.ptr[i] == '/') return sub(s, i + 1);
  return s;
}

bool symbolize(String* err) {
  SymTable& t = g_syms;
  DbgHelp d = {};
  HANDLE proc = GetCurrentProcess();
  bool ok = load_dbghelp(&d);
  if (ok) {
    d.set_options(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS |
                  SYMOPT_NO_PROMPTS);
    char dir[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, dir, MAX_PATH);
    for (DWORD i = n; i-- > 0;)
      if (dir[i] == '\\') {
        dir[i] = 0;
        break;
      }
    ok = d.initialize(proc, dir, TRUE);
  }
  if (!ok && err) err->append("cannot load symbols (dbghelp.dll)");
  alignas(8) u8 symbuf[sizeof(SYMBOL_INFO) + 1024];
  SYMBOL_INFO* sym = (SYMBOL_INFO*)symbuf;
  auto reset = [&] {
    memset(symbuf, 0, sizeof(SYMBOL_INFO));
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 1024;
  };
  for (u32 i = 0; i < t.addrs.len; i++) {
    u64 addr = t.addrs[i];
    u32 inner[64];  // names, innermost first
    u32 ni = 0;
    u32 line = kNoLine;
    if (ok) {
      DWORD inl = d.inline_count ? d.inline_count(proc, addr) : 0;
      DWORD ctx = 0, frame = 0;
      if (inl && d.query_inline && d.from_inline && d.query_inline(proc, addr, 0, addr, addr, &ctx, &frame)) {
        for (DWORD k = 0; k < inl && ni < IW_COUNT(inner) - 1; k++) {
          reset();
          DWORD64 disp = 0;
          if (d.from_inline(proc, addr, ctx + k, &disp, sym)) inner[ni++] = name_id(Str(sym->Name, sym->NameLen));
          if (k == 0 && d.line_from_inline) {
            IMAGEHLP_LINE64 li = {};
            li.SizeOfStruct = sizeof li;
            DWORD d32 = 0;
            if (d.line_from_inline(proc, addr, ctx + k, 0, &d32, &li) && li.FileName)
              line = line_text(cstr(li.FileName), li.LineNumber);
          }
        }
      }
      reset();
      DWORD64 disp = 0;
      // Without a PDB (system DLLs, drivers) DbgHelp names an address after the nearest export,
      // which far from it is some other, unexported function: those count as the module.
      if (d.from_addr(proc, addr, &disp, sym) && !((sym->Flags & SYMFLAG_EXPORT) && disp > 0x400)) {
        inner[ni++] = name_id(Str(sym->Name, sym->NameLen));
        if (line == kNoLine) {
          IMAGEHLP_LINE64 li = {};
          li.SizeOfStruct = sizeof li;
          DWORD d32 = 0;
          if (d.line_from_addr(proc, addr, &d32, &li) && li.FileName) line = line_text(cstr(li.FileName), li.LineNumber);
        }
      }
    }
    if (!ni) {
      char buf[MAX_PATH];
      Str mod = module_name(addr, buf, sizeof buf);
      if (mod.len()) {
        char b[MAX_PATH + 2];
        int k = snprintf(b, sizeof b, "[%.*s]", (int)mod.len(), mod.ptr);
        usize out_len = k > 0 ? min<usize>((usize)k, sizeof b - 1) : 0;
        inner[ni++] = name_id(Str(b, out_len));
      } else {
        inner[ni++] = hex_id(addr);
      }
    }
    t.first.push(t.frames.len);
    t.count.push(ni);
    for (u32 k = ni; k-- > 0;) t.frames.push(inner[k]);  // outer to inner
    t.lines.push(line);
  }
  if (ok) d.cleanup(proc);
  return ok;
}

}  // namespace sampler_impl

// ---------------------------------------------------------------------------------------------
// Linux: a timer signal on the sampled thread walks its frame pointers.

#elif IW_OS_LINUX

namespace sampler_impl {

struct LinuxSampler {
  timer_t timer = {};
  bool timer_made = false;
  bool handler_installed = false;
  u64 lo = 0, hi = 0;  // the sampled thread's stack
};
LinuxSampler g_lx;

bool frame_ptr_in_stack(u64 fp, u64 lo, u64 hi) { return fp >= lo && fp < hi && hi - fp >= 16 && (fp & 7) == 0; }

void on_sigprof(int, siginfo_t*, void* ucv) {
  if (!__atomic_load_n(&g_run.running, __ATOMIC_ACQUIRE) || __atomic_load_n(&g_run.skip, __ATOMIC_ACQUIRE)) return;
  int saved_errno = errno;
  ucontext_t* uc = (ucontext_t*)ucv;
  u64 pc = 0, fp = 0;
#if defined(__x86_64__)
  pc = (u64)uc->uc_mcontext.gregs[REG_RIP];
  fp = (u64)uc->uc_mcontext.gregs[REG_RBP];
#elif defined(__aarch64__)
  pc = (u64)uc->uc_mcontext.pc;
  fp = (u64)uc->uc_mcontext.regs[29];
#endif
  u64 frames[kDepthCap];
  u32 n = 0, max_depth = min(g_run.opt.max_depth, kDepthCap);
  bool truncated = false;
  if (pc) {
    if (max_depth == 0) {
      truncated = true;
    } else {
      frames[n++] = pc;
      while (frame_ptr_in_stack(fp, g_lx.lo, g_lx.hi)) {
        const u64* f = (const u64*)fp;
        u64 next = f[0], ret = f[1];
        if (!ret) break;
        if (n >= max_depth) {
          truncated = true;
          break;
        }
        frames[n++] = ret;
        if (next <= fp) break;
        fp = next;
      }
    }
  }
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  append_sample((u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec, frames, n, truncated);
  errno = saved_errno;
}

bool platform_start(String* err) {
  pthread_attr_t attr;
  if (pthread_getattr_np(pthread_self(), &attr) == 0) {
    void* addr = nullptr;
    size_t size = 0;
    pthread_attr_getstack(&attr, &addr, &size);
    g_lx.lo = (u64)(uintptr_t)addr;
    g_lx.hi = g_lx.lo + size;
    pthread_attr_destroy(&attr);
  }
  if (!g_lx.handler_installed) {
    // Installed for good: a signal still in flight after the timer is deleted must not kill the
    // process (SIGPROF's default action), and the handler does nothing outside a run.
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_sigprof;
    sa.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&sa.sa_mask);
    if (sigaction(SIGPROF, &sa, nullptr) != 0) {
      if (err) err->append("sigaction(SIGPROF) failed");
      return false;
    }
    g_lx.handler_installed = true;
  }
  struct sigevent sev;
  memset(&sev, 0, sizeof sev);
  sev.sigev_notify = SIGEV_THREAD_ID;
  sev.sigev_signo = SIGPROF;
  sev._sigev_un._tid = (pid_t)syscall(SYS_gettid);
  if (timer_create(CLOCK_MONOTONIC, &sev, &g_lx.timer) != 0) {
    if (err) err->append("timer_create failed");
    return false;
  }
  g_lx.timer_made = true;
  u64 period = 1000000000ull / max(g_run.opt.hz, 1u);
  struct itimerspec its;
  its.it_interval.tv_sec = (time_t)(period / 1000000000ull);
  its.it_interval.tv_nsec = (long)(period % 1000000000ull);
  its.it_value = its.it_interval;
  __atomic_store_n(&g_run.running, true, __ATOMIC_RELEASE);  // before the first signal
  if (timer_settime(g_lx.timer, 0, &its, nullptr) != 0) {
    __atomic_store_n(&g_run.running, false, __ATOMIC_RELEASE);
    timer_delete(g_lx.timer);
    g_lx.timer_made = false;
    if (err) err->append("timer_settime failed");
    return false;
  }
  return true;
}

void platform_stop() {
  if (g_lx.timer_made) timer_delete(g_lx.timer);
  g_lx.timer_made = false;
}

// Reads a file whose size the file system does not know (/proc, /sys): file_read maps files, which
// reads nothing from these.
bool read_stream(const char* path, Array<u8>* out) {
  out->clear();
  FILE* f = fopen(path, "rb");
  if (!f) return false;
  u8 buf[4096];
  for (usize n; (n = fread(buf, 1, sizeof buf, f)) > 0;) out->append(buf, (u32)n);
  fclose(f);
  return true;
}

// A mapping of an executable file into memory (/proc/self/maps).
struct ExecMap {
  u64 start, end, offset;
  Str path;
};

// ELF symbols of one file (the fallback without llvm-symbolizer).
struct ElfSym {
  u64 addr, size;
  Str name;
};
struct ElfFile {
  Str path;
  Array<u8> data;
  Array<ElfSym> syms;  // functions, sorted by addr
  bool loaded = false, ok = false;
};

bool elf_range_ok(u64 off, u64 size, u64 total) { return off <= total && size <= total - off; }

// The ELF virtual address that file offset off is loaded at (from the program headers).
bool elf_vaddr(const Array<u8>& d, u64 off, u64* out) {
  if (d.len < sizeof(Elf64_Ehdr)) return false;
  Elf64_Ehdr eh;
  memcpy(&eh, d.data, sizeof eh);
  if (memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 || eh.e_ident[EI_CLASS] != ELFCLASS64) return false;
  if (eh.e_phentsize < sizeof(Elf64_Phdr)) return false;
  for (u32 i = 0; i < eh.e_phnum; i++) {
    u64 step = (u64)i * eh.e_phentsize;
    if (!elf_range_ok(eh.e_phoff, step, d.len)) return false;
    u64 at = eh.e_phoff + step;
    if (!elf_range_ok(at, sizeof(Elf64_Phdr), d.len)) return false;
    Elf64_Phdr ph;
    memcpy(&ph, d.data + at, sizeof ph);
    if (ph.p_type == PT_LOAD && off >= ph.p_offset && off - ph.p_offset < max<u64>(ph.p_filesz, 1)) {
      *out = ph.p_vaddr + (off - ph.p_offset);
      return true;
    }
  }
  return false;
}

void elf_load(ElfFile& f) {
  f.loaded = true;
  if (!file_read(f.path, &f.data) || f.data.len < sizeof(Elf64_Ehdr)) return;
  Elf64_Ehdr eh;
  memcpy(&eh, f.data.data, sizeof eh);
  if (memcmp(eh.e_ident, ELFMAG, SELFMAG) != 0 || eh.e_ident[EI_CLASS] != ELFCLASS64) return;
  f.ok = true;
  if (eh.e_shentsize < sizeof(Elf64_Shdr) || !eh.e_shnum) return;
  u64 sh_bytes = (u64)eh.e_shnum * eh.e_shentsize;
  if (!elf_range_ok(eh.e_shoff, sh_bytes, f.data.len)) return;
  auto read_shdr = [&](u32 idx) {
    Elf64_Shdr sh;
    memcpy(&sh, f.data.data + eh.e_shoff + (u64)idx * eh.e_shentsize, sizeof sh);
    return sh;
  };
  for (u32 pass = 0; pass < 2 && f.syms.empty(); pass++) {  // .symtab, else .dynsym
    u32 want = pass == 0 ? SHT_SYMTAB : SHT_DYNSYM;
    for (u32 i = 0; i < eh.e_shnum; i++) {
      Elf64_Shdr sh = read_shdr(i);
      if (sh.sh_type != want || sh.sh_link >= eh.e_shnum) continue;
      Elf64_Shdr strs = read_shdr(sh.sh_link);
      if (!elf_range_ok(sh.sh_offset, sh.sh_size, f.data.len) || !elf_range_ok(strs.sh_offset, strs.sh_size, f.data.len))
        continue;
      u64 n = sh.sh_size / sizeof(Elf64_Sym);
      for (u64 k = 0; k < n; k++) {
        Elf64_Sym sym;
        memcpy(&sym, f.data.data + sh.sh_offset + k * sizeof(Elf64_Sym), sizeof sym);
        if (ELF64_ST_TYPE(sym.st_info) != STT_FUNC || !sym.st_value || sym.st_name >= strs.sh_size) continue;
        const char* name = (const char*)f.data.data + strs.sh_offset + sym.st_name;
        usize max_len = (usize)(strs.sh_size - sym.st_name);
        const void* nul = memchr(name, 0, max_len);
        usize len = nul ? (usize)((const char*)nul - name) : max_len;
        if (!len) continue;
        f.syms.push({sym.st_value, sym.st_size, Str(name, len)});
      }
    }
  }
  sort(f.syms.data, f.syms.len, [](const ElfSym& a, const ElfSym& b) { return a.addr < b.addr; });
}

// A readable name from an Itanium mangled one: the nested name without parameters
// (_ZN2iw2ui6layoutEPNS0_8DocumentE -> iw::ui::layout). Substitutions and unusual forms keep the
// mangled name.
Str demangle_simple(Str m, char* buf, usize cap) {
  if (!starts_with(m, "_Z")) return m;
  usize i = 2, o = 0;
  bool nested = i < m.len() && m.ptr[i] == 'N';
  if (nested) i++;
  while (nested && i < m.len() && (m.ptr[i] == 'r' || m.ptr[i] == 'V' || m.ptr[i] == 'K' || m.ptr[i] == 'R' || m.ptr[i] == 'O')) i++;
  Str last;
  for (u32 parts = 0; i < m.len(); parts++) {
    char c = m.ptr[i];
    if (c >= '0' && c <= '9') {
      usize len = 0;
      while (i < m.len() && m.ptr[i] >= '0' && m.ptr[i] <= '9') {
        if (len > m.len()) return m;
        len = len * 10 + (usize)(m.ptr[i++] - '0');
      }
      if (len > m.len() - i || o + len + 2 >= cap) return m;
      if (parts) buf[o++] = ':', buf[o++] = ':';
      memcpy(buf + o, m.ptr + i, len);
      last = Str(m.ptr + i, len);
      o += len;
      i += len;
    } else if (c == 'C' || c == 'D') {  // constructor, destructor
      if (!last.len() || o + last.len() + 4 >= cap) return m;
      buf[o++] = ':', buf[o++] = ':';
      if (c == 'D') buf[o++] = '~';
      memcpy(buf + o, last.ptr, last.len());
      o += last.len();
      i += 2;
    } else if (c == 'I') {  // template arguments: skipped
      u32 depth = 0;
      for (; i < m.len(); i++) {
        if (m.ptr[i] == 'I') depth++;
        else if (m.ptr[i] == 'E' && --depth == 0) break;
      }
      i++;
      parts--;
    } else if (c == 'U' && i + 1 < m.len() && m.ptr[i + 1] == 'l') {  // a lambda
      if (o + 10 >= cap) return m;
      memcpy(buf + o, "::<lambda>", 10);
      o += 10;
      while (i < m.len() && m.ptr[i] != '_') i++;
      i++;
    } else {
      break;
    }
    if (!nested) break;
    if (i < m.len() && m.ptr[i] == 'E') break;
  }
  return o ? Str(buf, o) : m;
}

// A demangled name without its parameter list and qualifiers ("iw::ui::layout(iw::ui::Document*, ...)
// const" -> "iw::ui::layout"), as DbgHelp names functions on Windows: profiles compare across both.
Str strip_params(Str s) {
  if (ends_with(s, " const")) s = {s.ptr, s.len() - 6};
  if (s.len() && s.ptr[s.len() - 1] == ')') {
    i32 depth = 0;
    for (usize i = s.len(); i-- > 0;) {
      if (s.ptr[i] == ')') depth++;
      else if (s.ptr[i] == '(' && --depth == 0) {
        if (i) s = sub(s, 0, i);
        break;
      }
    }
  }
  // Function templates come with their return type ("float iw::max<float>"): dropped.
  i32 depth = 0;
  isize cut = -1;
  for (usize i = 0; i < s.len(); i++) {
    char c = s.ptr[i];
    if (c == '<' || c == '(' || c == '[') depth++;
    else if ((c == '>' || c == ')' || c == ']') && depth > 0) depth--;
    else if (c == ' ' && depth == 0) cut = (isize)i;
  }
  if (cut > 0 && !ends_with(sub(s, 0, (usize)cut), "operator")) s = sub(s, (usize)cut + 1);
  return s;
}

// The first llvm-symbolizer on PATH (versioned names too), or empty.
String find_symbolizer() {
  String found;
  const char* path = getenv("PATH");
  if (!path) return found;
  static const char* const kNames[] = {"llvm-symbolizer", "llvm-symbolizer-22", "llvm-symbolizer-21", "llvm-symbolizer-20",
                                       "llvm-symbolizer-19", "llvm-symbolizer-18", "llvm-symbolizer-17"};
  for (const char* name : kNames) {
    for (const char* p = path; *p;) {
      const char* e = strchr(p, ':');
      usize n = e ? (usize)(e - p) : strlen(p);
      char full[1024];
      int k = snprintf(full, sizeof full, "%.*s/%s", (int)n, p, name);
      struct stat st;
      if (n && k > 0 && (usize)k < sizeof full && stat(full, &st) == 0 && (st.st_mode & S_IXUSR)) {
        found.append(Str(full, (usize)k));
        return found;
      }
      p += n;
      if (*p == ':') p++;
    }
  }
  return found;
}

// Runs tool directly without a shell: avoids command injection and quoting issues on object paths.
bool run_symbolizer_batch(const char* tool, Str obj_path, Slice<const u64> addrs, String* out) {
  out->clear();
  if (!tool || !tool[0] || addrs.empty()) return false;
  String obj_arg;
  obj_arg.append("--obj=");
  obj_arg.append(obj_path);
  Array<char> addr_buf;
  addr_buf.resize(addrs.len * 20);
  Array<const char*> argv;
  argv.reserve(addrs.len + 5);
  argv.push(tool);
  argv.push("--inlining");
  argv.push("--demangle");
  argv.push(obj_arg.c_str());
  for (u32 i = 0; i < addrs.len; i++) {
    char* slot = addr_buf.data + (usize)i * 20;
    snprintf(slot, 20, "0x%llx", (unsigned long long)addrs[i]);
    argv.push(slot);
  }
  argv.push(nullptr);

  int fds[2] = {-1, -1};
  if (pipe2(fds, O_CLOEXEC) != 0) return false;
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    return false;
  }
  if (pid == 0) {
    close(fds[0]);
    if (fds[1] == STDOUT_FILENO) {
      int flags = fcntl(fds[1], F_GETFD);
      if (flags >= 0) fcntl(fds[1], F_SETFD, flags & ~FD_CLOEXEC);
    } else {
      while (dup2(fds[1], STDOUT_FILENO) < 0 && errno == EINTR) {
      }
      close(fds[1]);
    }
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      while (dup2(devnull, STDIN_FILENO) < 0 && errno == EINTR) {
      }
      while (dup2(devnull, STDERR_FILENO) < 0 && errno == EINTR) {
      }
      if (devnull != STDIN_FILENO && devnull != STDERR_FILENO) close(devnull);
    }
    execv(tool, (char* const*)argv.data);
    _exit(127);
  }
  close(fds[1]);
  char chunk[4096];
  bool read_ok = true;
  for (;;) {
    ssize_t r = read(fds[0], chunk, sizeof chunk);
    if (r > 0) {
      out->append(Str(chunk, (usize)r));
    } else if (r == 0) {
      break;
    } else if (errno != EINTR) {
      read_ok = false;
      break;
    }
  }
  close(fds[0]);
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) return false;
  }
  return read_ok && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

bool symbolize(String* err) {
  SymTable& t = g_syms;
  // Executable mappings.
  Array<ExecMap> maps;
  Array<u8> text;
  if (read_stream("/proc/self/maps", &text)) {
    Str all((const char*)text.data, text.len);
    for (usize at = 0; at < all.len();) {
      isize nl = find(all, '\n', at);
      Str line = sub(all, at, nl < 0 ? all.len() - at : (usize)nl - at);
      at = nl < 0 ? all.len() : (usize)nl + 1;
      unsigned long long s = 0, e = 0, off = 0;
      char perms[8] = {};
      int path_at = 0;
      char z[512];
      usize zn = min(line.len(), sizeof z - 1);
      memcpy(z, line.ptr, zn);
      z[zn] = 0;
      if (sscanf(z, "%llx-%llx %7s %llx %*s %*s %n", &s, &e, perms, &off, &path_at) < 4 || !strchr(perms, 'x')) continue;
      if (path_at <= 0 || (z[path_at] != '/' && z[path_at] != '[')) continue;  // files, [vdso]
      maps.push({s, e, off, keep(cstr(z + path_at))});
    }
  }
  auto map_of = [&](u64 a) -> const ExecMap* {
    for (const ExecMap& m : maps)
      if (a >= m.start && a < m.end) return &m;
    return nullptr;
  };
  Array<ElfFile*> files;
  auto file_of = [&](Str path) -> ElfFile* {
    for (ElfFile* f : files)
      if (f->path == path) return f;
    ElfFile* f = heap_new<ElfFile>();
    f->path = path;
    elf_load(*f);
    files.push(f);
    return f;
  };
  // Object addresses (what the symbol tables and llvm-symbolizer use) per entry.
  Array<u64> obj;
  Array<ElfFile*> objfile;
  for (u64 a : t.addrs) {
    const ExecMap* m = map_of(a);
    ElfFile* f = m ? file_of(m->path) : nullptr;
    u64 v = 0;
    if (f && f->ok && elf_vaddr(f->data, m->offset, &v)) v += a - m->start;
    else f = nullptr;
    obj.push(v);
    objfile.push(f);
  }
  // Names per entry, innermost first, from llvm-symbolizer when there is one.
  Array<u32> inner_first, inner_count, inner;
  inner_first.resize(t.addrs.len);
  inner_count.resize(t.addrs.len);
  Array<u32> lines;
  lines.resize(t.addrs.len);
  for (u32& l : lines) l = kNoLine;
  String tool = find_symbolizer();
  bool symbolized = false;
  if (tool.len()) {
    symbolized = true;
    String output;
    Array<u32> batch;
    Array<u64> batch_addrs;
    for (ElfFile* f : files) {
      // Batches of addresses on the command line (no temporary files, no shell).
      for (u32 i = 0; i < t.addrs.len;) {
        batch.clear();
        batch_addrs.clear();
        for (; i < t.addrs.len && batch.len < 1000; i++)
          if (objfile[i] == f) {
            batch.push(i);
            batch_addrs.push(obj[i]);
          }
        if (batch.empty()) continue;
        if (!run_symbolizer_batch(tool.c_str(), f->path, Slice<const u64>(batch_addrs.data, batch_addrs.len), &output)) {
          symbolized = false;
          break;
        }
        // Per address: (function line, location line) pairs, innermost first, then a blank line.
        Str all = output.str();
        u32 k = 0;
        bool fn_next = true;
        for (usize at = 0; at < all.len() && k < batch.len;) {
          isize nl = find(all, '\n', at);
          Str row = sub(all, at, nl < 0 ? all.len() - at : (usize)nl - at);
          at = nl < 0 ? all.len() : (usize)nl + 1;
          while (row.len() && row.ptr[row.len() - 1] == '\r') row = {row.ptr, row.len() - 1};
          if (!row.len()) {
            k++;
            fn_next = true;
            continue;
          }
          u32 e = batch[k];
          if (fn_next) {
            Str fn = row == "??" ? Str{} : row;
            if (fn.len()) {
              if (!inner_count[e]) inner_first[e] = inner.len;
              inner.push(name_id(strip_params(fn)));
              inner_count[e]++;
            }
          } else if (lines[e] == kNoLine && inner_count[e] == 1) {
            // file:line:column
            isize c2 = -1, c1 = -1;
            for (usize q = 0; q < row.len(); q++)
              if (row.ptr[q] == ':') c1 = c2, c2 = (isize)q;
            if (c1 > 0 && row.ptr[0] != '?') {
              Str num = sub(row, (usize)c1 + 1, (usize)(c2 - c1 - 1));
              char nb[32];
              usize nn = min(num.len(), sizeof nb - 1);
              memcpy(nb, num.ptr, nn);
              nb[nn] = 0;
              lines[e] = line_text(sub(row, 0, (usize)c1), (u32)strtoul(nb, nullptr, 10));
            }
          }
          fn_next = !fn_next;
        }
      }
    }
  }
  bool any = false;
  for (u32 i = 0; i < t.addrs.len; i++) {
    t.first.push(t.frames.len);
    t.lines.push(lines[i]);
    if (inner_count[i]) {
      any = true;
      for (u32 k = inner_count[i]; k-- > 0;) t.frames.push(inner[inner_first[i] + k]);
      t.count.push(inner_count[i]);
      continue;
    }
    // The symbol table: the function containing the address.
    ElfFile* f = objfile[i];
    Str name;
    if (f) {
      u32 lo = 0, hi = f->syms.len;
      while (lo < hi) {
        u32 mid = (lo + hi) / 2;
        if (f->syms[mid].addr <= obj[i]) lo = mid + 1;
        else hi = mid;
      }
      if (lo && obj[i] - f->syms[lo - 1].addr < max<u64>(f->syms[lo - 1].size, 1)) name = f->syms[lo - 1].name;
    }
    char buf[1024];
    if (name.len()) {
      any = true;
      t.frames.push(name_id(demangle_simple(name, buf, sizeof buf)));
    } else if (const ExecMap* m = map_of(t.addrs[i])) {
      Str p = m->path;
      isize slash = -1;
      for (usize q = 0; q < p.len(); q++)
        if (p.ptr[q] == '/') slash = (isize)q;
      Str base = sub(p, (usize)(slash + 1));
      int k = base.len() && base.ptr[0] == '[' ? snprintf(buf, sizeof buf, "%.*s", (int)base.len(), base.ptr)
                                               : snprintf(buf, sizeof buf, "[%.*s]", (int)base.len(), base.ptr);
      usize out_len = k > 0 ? min<usize>((usize)k, sizeof buf - 1) : 0;
      t.frames.push(name_id(Str(buf, out_len)));
    } else {
      t.frames.push(hex_id(t.addrs[i]));
    }
    t.count.push(1);
  }
  for (ElfFile* f : files) heap_delete(f);
  if (!any && err) err->append("no symbols (install llvm-symbolizer, or build with symbols)");
  (void)symbolized;
  return any;
}

}  // namespace sampler_impl

#else

namespace sampler_impl {
bool platform_start(String* err) {
  if (err) err->append("the sampling profiler is not implemented on this platform yet");
  return false;
}
void platform_stop() {}
bool symbolize(String*) { return false; }
}  // namespace sampler_impl

#endif

// ---------------------------------------------------------------------------------------------
// Common

bool sampler_start(const SamplerOptions& o, String* err) {
  using namespace sampler_impl;
  if (__atomic_load_n(&g_run.running, __ATOMIC_ACQUIRE)) {
    if (err) err->append("a sampling run is active");
    return false;
  }
  if (!g_run.buf) {
    g_run.buf = (u64*)vm_reserve(kBufferBytes);
    vm_commit(g_run.buf, kBufferBytes);
    g_run.cap = kBufferBytes / sizeof(u64);
  }
  g_run.opt = o;
  __atomic_store_n(&g_run.skip, false, __ATOMIC_RELEASE);
  g_run.len = 0;
  __atomic_store_n(&g_run.count, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&g_run.failed, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&g_run.truncated, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&g_run.dropped, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&g_run.paused_ns, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&g_run.paused_max_ns, 0, __ATOMIC_RELAXED);
  g_syms.ready = false;
  __atomic_store_n(&g_run.t_start, time_ns(), __ATOMIC_RELEASE);
  __atomic_store_n(&g_run.t_end, 0, __ATOMIC_RELEASE);
  if (!platform_start(err)) {
    __atomic_store_n(&g_run.running, false, __ATOMIC_RELEASE);
    return false;
  }
#if IW_OS_WINDOWS
  __atomic_store_n(&g_run.running, true, __ATOMIC_RELEASE);
#endif
  return true;
}

void sampler_stop() {
  using namespace sampler_impl;
  if (!__atomic_load_n(&g_run.running, __ATOMIC_ACQUIRE)) return;
#if IW_OS_WINDOWS
  platform_stop();
  __atomic_store_n(&g_run.t_end, time_ns(), __ATOMIC_RELEASE);
  __atomic_store_n(&g_run.running, false, __ATOMIC_RELEASE);
#else
  __atomic_store_n(&g_run.running, false, __ATOMIC_RELEASE);
  platform_stop();
  __atomic_store_n(&g_run.t_end, time_ns(), __ATOMIC_RELEASE);
#endif
}

bool sampler_running() { return __atomic_load_n(&sampler_impl::g_run.running, __ATOMIC_ACQUIRE); }

void sampler_pause(bool paused) { __atomic_store_n(&sampler_impl::g_run.skip, paused, __ATOMIC_RELEASE); }

SamplerStats sampler_stats() {
  using namespace sampler_impl;
  SamplerStats s;
  u64 count = __atomic_load_n(&g_run.count, __ATOMIC_RELAXED);
  u64 failed = __atomic_load_n(&g_run.failed, __ATOMIC_RELAXED);
  u64 dropped = __atomic_load_n(&g_run.dropped, __ATOMIC_RELAXED);
  u64 truncated = __atomic_load_n(&g_run.truncated, __ATOMIC_RELAXED);
  u64 t_start = __atomic_load_n(&g_run.t_start, __ATOMIC_ACQUIRE);
  u64 t_end = __atomic_load_n(&g_run.t_end, __ATOMIC_ACQUIRE);
  u64 paused_ns = __atomic_load_n(&g_run.paused_ns, __ATOMIC_RELAXED);
  u64 paused_max_ns = __atomic_load_n(&g_run.paused_max_ns, __ATOMIC_RELAXED);
  s.samples = count;
  s.failed = failed + dropped;
  s.truncated = truncated;
  u64 end = t_end ? t_end : time_ns();
  s.seconds = t_start && end >= t_start ? (f64)(end - t_start) * 1e-9 : 0;
  s.hz = s.seconds > 0 ? (f64)count / s.seconds : 0;
  s.paused_ms = (f64)paused_ns * 1e-6;
  s.paused_us_max = (f64)paused_max_ns * 1e-3;
  return s;
}

namespace sampler_impl {

// Builds the symbol table of the current run's addresses (once per run).
bool prepare_symbols(String* err) {
  SymTable& t = g_syms;
  if (t.ready) return t.frames.len > 0;
  arena_reset(t.mem, 0);
  t.names.clear();
  t.ids.clear();
  t.index.clear();
  t.addrs.clear();
  t.first.clear();
  t.count.clear();
  t.frames.clear();
  t.lines.clear();
  each_sample([&](const u64* f, u32 n) {
    for (u32 k = 0; k < n; k++) {
      u64 a = k ? f[k] - 1 : f[k];
      bool added;
      u32& idx = t.index.get_or_add(a, &added);
      if (added) {
        idx = t.addrs.len;
        t.addrs.push(a);
      }
    }
  });
  bool ok = symbolize(err);
  t.ready = true;
  return ok;
}

}  // namespace sampler_impl

bool sampler_fold(String* out, const char* root, String* err) {
  using namespace sampler_impl;
  bool ok = prepare_symbols(err);
  SymTable& t = g_syms;
  SamplerStats st = sampler_stats();
  out->appendf("# samples %llu\n# hz %.1f\n# seconds %.3f\n# paused_ms %.3f\n# failed %llu\n# truncated %llu\n",
               (unsigned long long)st.samples, st.hz, st.seconds, st.paused_ms, (unsigned long long)st.failed,
               (unsigned long long)st.truncated);
  u32 root_id = 0xFFFFFFFF;
  if (root) {
    if (const u32* id = t.ids.find(cstr(root))) root_id = *id;
  }
  // Distinct stacks (name id sequences, root first) with their counts.
  Arena mem;
  HashMap<Str, u64> stacks;
  Array<u32> ids;
  each_sample([&](const u64* f, u32 n) {
    ids.clear();
    for (u32 k = n; k-- > 0;) {
      u64 a = k ? f[k] - 1 : f[k];
      u32 e = *t.index.find(a);
      for (u32 j = 0; j < t.count[e]; j++) ids.push(t.frames[t.first[e] + j]);
    }
    u32 from = 0;
    if (root_id != 0xFFFFFFFF)
      for (u32 k = 0; k < ids.len; k++)
        if (ids[k] == root_id) {
          from = k;
          break;
        }
    ArenaScope scope(scratch());
    usize len = 0;
    for (u32 k = from; k < ids.len; k++) len += t.names[ids[k]].len() + 1;
    char* s = arena_array<char>(scratch(), len + 1);
    usize o = 0;
    for (u32 k = from; k < ids.len; k++) {
      Str nm = t.names[ids[k]];
      if (o) s[o++] = ';';
      for (usize q = 0; q < nm.len(); q++) s[o++] = nm.ptr[q] == ';' ? ':' : nm.ptr[q];  // ';' separates frames
    }
    Str key(s, o);
    if (u64* c = stacks.find(key)) {
      (*c)++;
      return;
    }
    char* p = arena_array<char>(mem, o + 1);
    memcpy(p, s, o);
    p[o] = 0;
    stacks.set(Str(p, o), 1);
  });
  Array<Str> keys;
  stacks.each([&](const Str& k, u64&) { keys.push(k); });
  sort(keys.data, keys.len, [](Str a, Str b) { return str_less(a, b); });
  for (Str k : keys) {
    out->append(k);
    out->appendf(" %llu\n", (unsigned long long)*stacks.find(k));
  }
  arena_destroy(mem);
  return ok;
}

void sampler_hot_lines(String* out, u32 top) {
  using namespace sampler_impl;
  prepare_symbols(nullptr);
  SymTable& t = g_syms;
  // Samples per leaf entry, then per (line, innermost function).
  Array<u64> per_entry;
  per_entry.resize(t.addrs.len);
  for (u64& c : per_entry) c = 0;
  u64 total = 0;
  each_sample([&](const u64* f, u32 n) {
    if (!n) return;
    per_entry[*t.index.find(f[0])]++;
    total++;
  });
  struct Row {
    u32 line;
    u32 fn;
    u64 count;
  };
  Array<Row> rows;
  HashMap<u64, u32> row_of;  // (line, function) -> row
  for (u32 e = 0; e < t.addrs.len; e++) {
    if (!per_entry[e]) continue;
    u32 fn = t.count[e] ? t.frames[t.first[e] + t.count[e] - 1] : 0;
    bool added;
    u32& r = row_of.get_or_add((u64)t.lines[e] << 32 | fn, &added);
    if (added) {
      r = rows.len;
      rows.push({t.lines[e], fn, 0});
    }
    rows[r].count += per_entry[e];
  }
  sort(rows.data, rows.len, [](const Row& a, const Row& b) { return a.count > b.count; });
  for (u32 i = 0; i < rows.len && i < top; i++) {
    const Row& r = rows[i];
    Str fn = r.fn < t.names.len ? t.names[r.fn] : Str("?");
    Str line = r.line != kNoLine ? t.names[r.line] : Str("?");
    out->appendf("%6.2f%% %7llu  %-44.*s  %.*s\n", total ? 100.0 * (f64)r.count / (f64)total : 0.0, (unsigned long long)r.count,
                 (int)line.len(), line.ptr, (int)fn.len(), fn.ptr);
  }
}

}  // namespace iw::perf
