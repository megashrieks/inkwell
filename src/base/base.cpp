// Base runtime: diagnostics, heap, virtual memory, arenas, strings, hashing, files, clock.
#include "base/base.h"
#include "base/diagnostics_internal.h"
#include "base/file_read_internal.h"
#include "base/parked_pool.h"

#include <stdio.h>
#include <stdlib.h>

#if IW_OS_WINDOWS
#include <windows.h>
#include "base/win_file_path.h"
#pragma comment(lib, "synchronization")
#pragma comment(lib, "user32")  // wake_event_wait answers sent messages
#elif IW_OS_MACOS
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif
#if !IW_OS_WINDOWS
#include <fcntl.h>
#include <limits.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#endif

#if IW_MSVC
#include <intrin.h>
#endif

// ASan's manual poisoning interface (declared here so no sanitizer header is needed).
#if IW_ASAN
extern "C" void __asan_poison_memory_region(void const volatile* addr, size_t size);
extern "C" void __asan_unpoison_memory_region(void const volatile* addr, size_t size);
#define IW_POISON(p, n) __asan_poison_memory_region((p), (n))
#define IW_UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#else
#define IW_POISON(p, n) ((void)(p), (void)(n))
#define IW_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

namespace iw {

// ------------------------------------------------------------------------------------------
// Diagnostics

static void (*g_panic_hook)(const char*);

void set_panic_hook(void (*hook)(const char*)) { g_panic_hook = hook; }
bool has_panic_hook() { return g_panic_hook != nullptr; }

static void write_diag(const char* prefix, const char* msg) {
  fprintf(stderr, "%s%s\n", prefix, msg);
  fflush(stderr);
#if IW_OS_WINDOWS
  OutputDebugStringA(prefix);
  OutputDebugStringA(msg);
  OutputDebugStringA("\n");
#endif
}

void panic(const char* file, int line, const char* fmt, ...) {
  char msg[2048];
  int n = snprintf(msg, sizeof msg, "%s:%d: ", file, line);
  if (n < 0 || n >= (int)sizeof msg) n = 0;
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg + n, sizeof msg - (usize)n, fmt, args);
  va_end(args);
  write_diag("panic: ", msg);
#if IW_OS_WINDOWS
  if (IsDebuggerPresent()) IW_BREAK();
#endif
  if (g_panic_hook) {
    void (*hook)(const char*) = g_panic_hook;
    g_panic_hook = nullptr;  // a panic inside the hook must not recurse
    hook(msg);
  }
  IW_TRAP();
}

#if IW_DEBUG
void diagnostics_internal::write_log(const char* msg) {
#ifdef IW_TEST_OBSERVE_LOG
  IW_TEST_OBSERVE_LOG(msg);
#endif
  write_diag("", msg);
}
#endif

void log_info(const char* fmt, ...) {
  char msg[2048];
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg, sizeof msg, fmt, args);
  va_end(args);
#if IW_DEBUG
  diagnostics_internal::write_log(msg);
#else
  write_diag("", msg);
#endif
}

// ------------------------------------------------------------------------------------------
// Heap

static thread_local u64 t_heap_allocs = 0;

u64 heap_alloc_count() { return t_heap_allocs; }

#ifndef IW_HEAP_ACQUIRE
#define IW_HEAP_ACQUIRE(p, n) ((void)0)
#define IW_HEAP_RELEASE(p) ((void)0)
#endif

#if IW_OS_WINDOWS && !IW_ASAN
// Windows: a heap of our own (HeapCreate), as fast as malloc (which is HeapAlloc on the process
// heap behind a C runtime layer). Memory reports tell our blocks from the drivers' and system
// DLLs' (they allocate from the process heap) without counting anything per allocation.
// Sanitizer builds keep malloc: ASan instruments it, not private heaps.
static HANDLE g_heap = nullptr;

static IW_NOINLINE HANDLE heap_create() {
  HANDLE h = HeapCreate(0, 0, 0);
  if (!h) IW_PANIC("HeapCreate failed: %lu", GetLastError());
  HANDLE seen = nullptr;
  if (!__atomic_compare_exchange_n(&g_heap, &seen, h, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
    HeapDestroy(h);  // another thread's first allocation won
    return seen;
  }
  return h;
}

static IW_INLINE HANDLE our_heap() {
  HANDLE h = __atomic_load_n(&g_heap, __ATOMIC_ACQUIRE);
  return h ? h : heap_create();
}

void* heap_alloc(usize size) {
  t_heap_allocs++;
  void* p = HeapAlloc(our_heap(), 0, size ? size : 1);
  if (IW_UNLIKELY(!p)) IW_PANIC("out of memory allocating %zu bytes", size);
  IW_HEAP_ACQUIRE(p, size);
  return p;
}

void* heap_alloc_zero(usize size) {
  t_heap_allocs++;
  void* p = HeapAlloc(our_heap(), HEAP_ZERO_MEMORY, size ? size : 1);
  if (IW_UNLIKELY(!p)) IW_PANIC("out of memory allocating %zu bytes", size);
  IW_HEAP_ACQUIRE(p, size);
  return p;
}

void* heap_realloc(void* p, usize size) {
  t_heap_allocs++;
  IW_HEAP_RELEASE(p);
  void* q = p ? HeapReAlloc(our_heap(), 0, p, size ? size : 1) : HeapAlloc(our_heap(), 0, size ? size : 1);
  if (IW_UNLIKELY(!q)) IW_PANIC("out of memory reallocating %zu bytes", size);
  IW_HEAP_ACQUIRE(q, size);
  return q;
}

void heap_free(void* p) {
  IW_HEAP_RELEASE(p);
  if (p) HeapFree(our_heap(), 0, p);
}

HeapUse heap_use() {
  HEAP_SUMMARY s = {};
  s.cb = sizeof s;
  if (!HeapSummary(our_heap(), 0, &s)) return {};
  return {s.cbAllocated, s.cbCommitted, true};
}

void* heap_os_handle() { return our_heap(); }
#else
void* heap_alloc(usize size) {
  t_heap_allocs++;
  void* p = malloc(size ? size : 1);
  if (IW_UNLIKELY(!p)) IW_PANIC("out of memory allocating %zu bytes", size);
  IW_HEAP_ACQUIRE(p, size);
  return p;
}

void* heap_alloc_zero(usize size) {
  t_heap_allocs++;
  void* p = calloc(1, size ? size : 1);
  if (IW_UNLIKELY(!p)) IW_PANIC("out of memory allocating %zu bytes", size);
  IW_HEAP_ACQUIRE(p, size);
  return p;
}

void* heap_realloc(void* p, usize size) {
  t_heap_allocs++;
  IW_HEAP_RELEASE(p);
  void* q = realloc(p, size ? size : 1);
  if (IW_UNLIKELY(!q)) IW_PANIC("out of memory reallocating %zu bytes", size);
  IW_HEAP_ACQUIRE(q, size);
  return q;
}

void heap_free(void* p) {
  IW_HEAP_RELEASE(p);
  free(p);
}

HeapUse heap_use() {
#if IW_ASAN
  return {};  // the sanitizer's allocator: not comparable
#elif IW_OS_MACOS
  malloc_statistics_t s = {};
  malloc_zone_statistics(nullptr, &s);  // every zone: the whole process
  return {(u64)s.size_in_use, (u64)s.size_allocated, false};
#else
  struct mallinfo2 m = mallinfo2();  // every arena: the whole process
  return {(u64)(m.uordblks + m.hblkhd), (u64)(m.arena + m.hblkhd), false};
#endif
}

void* heap_os_handle() { return nullptr; }
#endif
// ------------------------------------------------------------------------------------------
// Virtual memory

#if IW_OS_WINDOWS
void* vm_reserve(usize size) {
  void* p = VirtualAlloc(nullptr, size, MEM_RESERVE, PAGE_NOACCESS);
  if (!p) IW_PANIC("vm_reserve(%zu) failed: %lu", size, GetLastError());
  return p;
}
void vm_commit(void* p, usize size) {
  if (!VirtualAlloc(p, size, MEM_COMMIT, PAGE_READWRITE)) IW_PANIC("vm_commit(%zu) failed: %lu", size, GetLastError());
}
void vm_decommit(void* p, usize size) { VirtualFree(p, size, MEM_DECOMMIT); }
void vm_release(void* p, usize) { VirtualFree(p, 0, MEM_RELEASE); }
#else
void* vm_reserve(usize size) {
  void* p = mmap(nullptr, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
  if (p == MAP_FAILED) IW_PANIC("vm_reserve(%zu) failed", size);
  return p;
}
void vm_commit(void* p, usize size) {
  if (mprotect(p, size, PROT_READ | PROT_WRITE) != 0) IW_PANIC("vm_commit(%zu) failed", size);
}
void vm_decommit(void* p, usize size) {
  madvise(p, size, MADV_DONTNEED);  // the pages go back now (a later commit gets zeros)
  mprotect(p, size, PROT_NONE);
}
void vm_release(void* p, usize size) { munmap(p, size); }
#endif

// ------------------------------------------------------------------------------------------
// Arena

static constexpr usize kCommitGranule = 64 * 1024;
static u64 g_arena_committed = 0, g_arena_peak = 0;  // bytes, every arena (atomics)

u64 arena_committed_bytes() { return __atomic_load_n(&g_arena_committed, __ATOMIC_RELAXED); }
u64 arena_peak_committed_bytes() { return __atomic_load_n(&g_arena_peak, __ATOMIC_RELAXED); }

static void arena_committed(usize add, usize sub) {
  u64 live = __atomic_add_fetch(&g_arena_committed, (u64)add - (u64)sub, __ATOMIC_RELAXED);
  u64 seen = __atomic_load_n(&g_arena_peak, __ATOMIC_RELAXED);
  while (add > sub && live > seen &&
         !__atomic_compare_exchange_n(&g_arena_peak, &seen, live, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
  }
}

// The live arenas' bases (arena_bases), under a spin lock: arenas come and go rarely.
static const void* g_arena_list[1024];
static u32 g_arena_list_len = 0;
static bool g_arena_list_lock = false;

static void arena_listed(const void* base, bool add) {
  while (__atomic_test_and_set(&g_arena_list_lock, __ATOMIC_ACQUIRE)) {
  }
  if (add) {
    u32 i = 0;
    while (i < g_arena_list_len && g_arena_list[i]) i++;
    if (i < IW_COUNT(g_arena_list)) {
      g_arena_list[i] = base;
      if (i == g_arena_list_len) g_arena_list_len++;
    }
  } else {
    for (u32 i = 0; i < g_arena_list_len; i++)
      if (g_arena_list[i] == base) g_arena_list[i] = nullptr;
  }
  __atomic_clear(&g_arena_list_lock, __ATOMIC_RELEASE);
}

u32 arena_bases(const void** bases, u32 cap) {
  while (__atomic_test_and_set(&g_arena_list_lock, __ATOMIC_ACQUIRE)) {
  }
  u32 n = 0;
  for (u32 i = 0; i < g_arena_list_len && n < cap; i++)
    if (g_arena_list[i]) bases[n++] = g_arena_list[i];
  __atomic_clear(&g_arena_list_lock, __ATOMIC_RELEASE);
  return n;
}

void arena_init(Arena& a, usize reserve) {
  IW_CHECK(!a.base);
  reserve = align_up(reserve, kCommitGranule);
  a.base = (u8*)vm_reserve(reserve);
  a.reserved = reserve;
  arena_listed(a.base, true);
  a.committed = 0;
  a.pos = 0;
  a.peak = 0;
}

void arena_destroy(Arena& a) {
  if (a.base) {
    IW_UNPOISON(a.base, a.committed);  // the address range may be reused by a later mapping
    vm_release(a.base, a.reserved);
    arena_committed(0, a.committed);
    arena_listed(a.base, false);
  }
  a = Arena{};
}

void arena_trim(Arena& a, usize keep) {
  if (!a.base || keep >= a.committed) return;
  usize want = align_up(max(a.pos, keep), kCommitGranule);
  if (want >= a.committed) return;
  IW_UNPOISON(a.base + want, a.committed - want);
  vm_decommit(a.base + want, a.committed - want);
  arena_committed(0, a.committed - want);
  a.committed = want;
}

void* arena_alloc_slow(Arena& a, usize size, usize align) {
  IW_CHECK(align && (align & (align - 1)) == 0);
  if (!a.base) arena_init(a);
  IW_CHECK(a.pos <= ~(usize)0 - (align - 1));
  usize start = align_up(a.pos, align);
  IW_CHECK(size <= ~(usize)0 - start);
  usize end = start + size;
  if (end > a.committed) {
    if (end > a.reserved) IW_PANIC("arena exhausted: %zu of %zu bytes", end, a.reserved);
    // Commit geometrically so a growing arena makes O(log n) commit calls.
    usize grow = a.committed <= a.reserved - a.committed / 2 ? a.committed + a.committed / 2 : a.reserved;
    usize target = min(align_up(max(end, grow), kCommitGranule), a.reserved);
    vm_commit(a.base + a.committed, target - a.committed);
    IW_POISON(a.base + a.committed, target - a.committed);
    arena_committed(target - a.committed, 0);
    a.committed = target;
  }
  a.pos = end;
  if (end > a.peak) a.peak = end;
  IW_UNPOISON(a.base + start, size);
  return a.base + start;
}

void arena_reset(Arena& a, usize pos) {
  IW_CHECK(pos <= a.pos);
  if (a.pos > a.peak) a.peak = a.pos;
  if (pos == a.pos) return;
#if IW_ASAN
  IW_POISON(a.base + pos, a.pos - pos);
#elif IW_DEBUG
  memset(a.base + pos, 0xDD, a.pos - pos);
#endif
  a.pos = pos;
}

Arena& scratch() {
  // Constant-initialized (no TLS guard). The reservation lives as long as the thread.
  static thread_local Arena a;
  return a;
}

// ------------------------------------------------------------------------------------------
// Strings

isize find(Str s, char c, usize from) {
  if (from >= s.len()) return -1;
  const void* p = memchr(s.ptr + from, (unsigned char)c, s.len() - from);
  return p ? (const char*)p - s.ptr : -1;
}

isize find(Str s, Str needle, usize from) {
  if (needle.len() == 0) return from <= s.len() ? (isize)from : -1;
  if (needle.len() > s.len()) return -1;
  usize last = s.len() - needle.len();
  for (usize i = from; i <= last;) {
    const char* p = (const char*)memchr(s.ptr + i, (unsigned char)needle.ptr[0], last + 1 - i);
    if (!p) return -1;
    usize at = (usize)(p - s.ptr);
    if (memcmp(p, needle.ptr, needle.len()) == 0) return (isize)at;
    i = at + 1;
  }
  return -1;
}

u32 utf8_decode(const char* s, usize n, u32* cp) {
#ifdef IW_TEST_UTF8_DECODE
  IW_TEST_UTF8_DECODE();
#endif
#ifdef IW_TEST_BASE_INPUT_BYTES
  IW_TEST_BASE_INPUT_BYTES(1);
#endif
  const u8* p = (const u8*)s;
  u32 c = p[0];
  if (c < 0x80) {
    *cp = c;
    return 1;
  }
  u32 len, lo;
  if ((c & 0xE0) == 0xC0) {
    len = 2, c &= 0x1F, lo = 0x80;
  } else if ((c & 0xF0) == 0xE0) {
    len = 3, c &= 0x0F, lo = 0x800;
  } else if ((c & 0xF8) == 0xF0) {
    len = 4, c &= 0x07, lo = 0x10000;
  } else {
    *cp = 0xFFFD;
    return 1;
  }
  if (n < len) {
    *cp = 0xFFFD;
    return 1;
  }
  for (u32 i = 1; i < len; i++) {
#ifdef IW_TEST_BASE_INPUT_BYTES
    IW_TEST_BASE_INPUT_BYTES(1);
#endif
    u32 b = p[i];
    if ((b & 0xC0) != 0x80) {
      *cp = 0xFFFD;
      return 1;
    }
    c = (c << 6) | (b & 0x3F);
  }
  if (c < lo || c > 0x10FFFF || (c >= 0xD800 && c <= 0xDFFF)) {
    *cp = 0xFFFD;
    return 1;
  }
  *cp = c;
  return len;
}

u32 utf8_encode(u32 cp, char* out) {
  if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
  if (cp < 0x80) {
    out[0] = (char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (char)(0xC0 | (cp >> 6));
    out[1] = (char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (char)(0xF0 | (cp >> 18));
  out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (char)(0x80 | (cp & 0x3F));
  return 4;
}

void String::append(Str s) {
  if (s.len() == 0) return;
  usize old = len();
  usize need = old + s.len() + 1;
  IW_CHECK(need <= 0xFFFFFFFFu);
  // s may point into this string (self append): keep its offset across the reallocation.
  uintptr_t sp = (uintptr_t)s.ptr, bp = (uintptr_t)buf.data;
  if (buf.data && sp >= bp && sp < bp + buf.len) {
    usize off = sp - bp;
    buf.grow_for((u32)need);
    s.ptr = buf.data + off;
  } else {
    buf.grow_for((u32)need);
  }
  memcpy(buf.data + old, s.ptr, s.len());
  buf.data[old + s.len()] = 0;
  buf.len = (u32)need;
}

void String::appendf(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vappendf(fmt, args);
  va_end(args);
}

void String::vappendf(const char* fmt, va_list args) {
  char stack[256];
  va_list copy;
  va_copy(copy, args);
  int n = vsnprintf(stack, sizeof stack, fmt, copy);
  va_end(copy);
  if (n < 0) return;
  if ((usize)n < sizeof stack) {
    append(Str(stack, (usize)n));
    return;
  }
  // Long output: format into scratch first, so arguments pointing into this string stay valid.
  ArenaScope scope(scratch());
  char* tmp = arena_array<char>(scratch(), (usize)n + 1);
  vsnprintf(tmp, (usize)n + 1, fmt, args);
  append(Str(tmp, (usize)n));
}

// ------------------------------------------------------------------------------------------
// Hashing: wyhash (final version 4 structure, public domain, github.com/wangyi-fudan/wyhash).

static IW_INLINE void mum(u64* a, u64* b) {
#if IW_CLANG
  __uint128_t r = (__uint128_t)*a * *b;
  *a = (u64)r;
  *b = (u64)(r >> 64);
#else
  u64 hi;
  u64 lo = _umul128(*a, *b, &hi);
  *a = lo;
  *b = hi;
#endif
}
static IW_INLINE u64 mix(u64 a, u64 b) {
  mum(&a, &b);
  return a ^ b;
}
static IW_INLINE u64 rd64(const u8* p) {
  u64 v;
  memcpy(&v, p, 8);
  return v;
}
static IW_INLINE u64 rd32(const u8* p) {
  u32 v;
  memcpy(&v, p, 4);
  return v;
}

u64 hash_bytes(const void* data, usize len, u64 seed) {
#ifdef IW_TEST_BASE_INPUT_BYTES
  IW_TEST_BASE_INPUT_BYTES(len);
#endif
  static constexpr u64 s0 = 0x2d358dccaa6c78a5ull, s1 = 0x8bb84b93962eacc9ull, s2 = 0x4b33a62ed433d4a3ull,
                       s3 = 0x4d5a2da51de1aa47ull;
  const u8* p = (const u8*)data;
  seed ^= mix(seed ^ s0, s1);
  u64 a, b;
  if (IW_LIKELY(len <= 16)) {
    if (len >= 4) {
      a = (rd32(p) << 32) | rd32(p + ((len >> 3) << 2));
      b = (rd32(p + len - 4) << 32) | rd32(p + len - 4 - ((len >> 3) << 2));
    } else if (len > 0) {
      a = ((u64)p[0] << 16) | ((u64)p[len >> 1] << 8) | p[len - 1];
      b = 0;
    } else {
      a = b = 0;
    }
  } else {
    usize i = len;
    if (IW_UNLIKELY(i > 48)) {
      u64 see1 = seed, see2 = seed;
      do {
        seed = mix(rd64(p) ^ s1, rd64(p + 8) ^ seed);
        see1 = mix(rd64(p + 16) ^ s2, rd64(p + 24) ^ see1);
        see2 = mix(rd64(p + 32) ^ s3, rd64(p + 40) ^ see2);
        p += 48;
        i -= 48;
      } while (IW_LIKELY(i > 48));
      seed ^= see1 ^ see2;
    }
    while (IW_UNLIKELY(i > 16)) {
      seed = mix(rd64(p) ^ s1, rd64(p + 8) ^ seed);
      i -= 16;
      p += 16;
    }
    a = rd64(p + i - 16);
    b = rd64(p + i - 8);
  }
  a ^= s1;
  b ^= seed;
  mum(&a, &b);
  return mix(a ^ s0 ^ len, b ^ s1);
}

// ------------------------------------------------------------------------------------------
// Files and clock

static u32 base_utf16_next(const u16* s, usize n, usize& i) {
  u32 c = s[i++];
  if (c >= 0xD800 && c <= 0xDBFF && i < n && s[i] >= 0xDC00 && s[i] <= 0xDFFF)
    return 0x10000 + ((c - 0xD800) << 10) + (s[i++] - 0xDC00u);
  if (c >= 0xD800 && c <= 0xDFFF) return 0xFFFD;
  return c;
}

Str utf16_to_utf8(Arena& a, const u16* s, usize n) {
  usize bytes = 0, end = 0;
  for (usize i = 0; i < n && s[i];) {
    u32 cp = base_utf16_next(s, n, i);
    bytes += cp < 0x80 ? 1 : cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
    end = i;
  }
  char* out = arena_array<char>(a, bytes + 1);
  usize o = 0;
  for (usize i = 0; i < end;) o += utf8_encode(base_utf16_next(s, n, i), out + o);
  out[o] = 0;
  return Str(out, o);
}

#if IW_OS_WINDOWS

wchar_t* utf8_to_wide(Arena& a, Str s) {
  IW_CHECK(s.len() < 0x7FFFFFFF);
  int n = s.len() ? MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len(), nullptr, 0) : 0;
  wchar_t* w = arena_array<wchar_t>(a, (usize)n + 1);
  if (n) MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len(), w, n);
  w[n] = 0;
  return w;
}

static HANDLE open_read(Str path, DWORD flags) {
  ArenaScope scope(scratch());
  return CreateFileW(utf8_to_wide(scratch(), path), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                     nullptr, OPEN_EXISTING, flags, nullptr);
}

bool file_map(Str path, FileMap* out) {
  *out = {};
  HANDLE f = open_read(path, FILE_ATTRIBUTE_NORMAL);
  if (f == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size;
  if (GetFileType(f) != FILE_TYPE_DISK || !GetFileSizeEx(f, &size)) {
    CloseHandle(f);
    return false;
  }
  if (size.QuadPart == 0) {  // mapping an empty file fails; an empty view is valid
    CloseHandle(f);
    return true;
  }
  HANDLE m = CreateFileMappingW(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
  CloseHandle(f);  // the mapping keeps the file open
  if (!m) return false;
  void* p = MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
  CloseHandle(m);  // the view keeps the mapping alive
  if (!p) return false;
  out->data = (const u8*)p;
  out->size = (usize)size.QuadPart;
  return true;
}

void file_unmap(FileMap* f) {
  if (f->data) UnmapViewOfFile(f->data);
  *f = {};
}

static bool read_file_handle(HANDLE f, Array<u8>* out) {
  out->clear();
  if (f == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER size;
  bool ok = GetFileType(f) == FILE_TYPE_DISK && GetFileSizeEx(f, &size) && size.QuadPart >= 0 && size.QuadPart < 0xFFFFFFFF;
  if (ok) {
    u32 n = (u32)size.QuadPart;
    out->reserve(n);
    DWORD got = 0;
    ok = n == 0 || ReadFile(f, out->data, n, &got, nullptr);
    out->len = ok ? got : 0;
  }
  CloseHandle(f);
  return ok;
}

bool file_read(Str path, Array<u8>* out) { return read_file_handle(open_read(path, FILE_FLAG_SEQUENTIAL_SCAN), out); }

bool file_read_detail::read_listed_local(Str path, Array<u8>* out) {
  ArenaScope scope(scratch());
  out->clear();
  HANDLE f = CreateFileW(win_path_detail::win_path(scratch(), path), GENERIC_READ,
                         FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                         FILE_FLAG_OPEN_REPARSE_POINT | FILE_FLAG_OPEN_NO_RECALL | FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  FILE_ATTRIBUTE_TAG_INFO info;
  if (!GetFileInformationByHandleEx(f, FileAttributeTagInfo, &info, sizeof info) ||
      !win_path_detail::local_data(info.FileAttributes, info.ReparseTag)) {
    CloseHandle(f);
    return false;
  }
  return read_file_handle(f, out);
}

bool file_write(Str path, const void* data, usize size) {
  if (size > 0xFFFFFFFF) return false;
  ArenaScope scope(scratch());
  HANDLE f = CreateFileW(utf8_to_wide(scratch(), path), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  DWORD put = 0;
  bool ok = size == 0 || (WriteFile(f, data, (DWORD)size, &put, nullptr) && put == size);
  CloseHandle(f);
  return ok;
}

bool dir_create(Str path) {
  ArenaScope scope(scratch());
  wchar_t* w = utf8_to_wide(scratch(), path);
  // Each folder from the top: the ones that exist fail with ERROR_ALREADY_EXISTS (or access denied
  // for a drive's root), which the last check sorts out.
  for (wchar_t* p = w; *p; p++) {
    if ((*p != '\\' && *p != '/') || p == w || p[-1] == ':') continue;
    wchar_t c = *p;
    *p = 0;
    CreateDirectoryW(w, nullptr);
    *p = c;
  }
  CreateDirectoryW(w, nullptr);
  DWORD a = GetFileAttributesW(w);
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static u64 qpc_frequency() {
  LARGE_INTEGER f;
  QueryPerformanceFrequency(&f);
  return (u64)f.QuadPart;
}

u64 ticks_to_ns(u64 t) {
  static const u64 freq = qpc_frequency();
  if (IW_LIKELY(freq == 10000000)) return t * 100;  // the common 10 MHz QPC: exact and cheap
  return (t / freq) * 1000000000ull + (t % freq) * 1000000000ull / freq;
}

u64 time_ns() {
  LARGE_INTEGER c;
  QueryPerformanceCounter(&c);
  return ticks_to_ns((u64)c.QuadPart);
}

struct Thread {
  HANDLE handle;
  Fn<void()> fn;
  u32 state = 0;  // atomic: 0 running, 1 detached, 2 fn returned
};

static void thread_free(Thread* t) {
  CloseHandle(t->handle);
  heap_delete(t);
}

static DWORD WINAPI thread_main(void* p) {
  Thread* t = (Thread*)p;
  t->fn();
  profile_thread_exit();
  arena_destroy(scratch());
  if (__atomic_exchange_n(&t->state, 2u, __ATOMIC_ACQ_REL) == 1) thread_free(t);
  return 0;
}

static Thread* thread_start_reserved(Fn<void()> fn, const char* name, usize reserve) {
  Thread* t = heap_new<Thread>();
  t->fn = fn;
  t->handle = CreateThread(nullptr, reserve, thread_main, t, reserve ? STACK_SIZE_PARAM_IS_A_RESERVATION : 0, nullptr);
  if (!t->handle) {
    heap_delete(t);
    return nullptr;
  }
  if (name) {
    wchar_t w[64];
    if (MultiByteToWideChar(CP_UTF8, 0, name, -1, w, (int)IW_COUNT(w))) SetThreadDescription(t->handle, w);
  }
  return t;
}

void thread_join(Thread* t) {
  WaitForSingleObject(t->handle, INFINITE);
  thread_free(t);
}

void thread_detach(Thread* t) {
  if (__atomic_exchange_n(&t->state, 1u, __ATOMIC_ACQ_REL) == 2) thread_free(t);
}

bool in_sent_message() {
  DWORD r = InSendMessageEx(nullptr);
  return (r & ISMEX_SEND) && !(r & ISMEX_REPLIED);
}

u32 cpu_count() {
  DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
  return n ? (u32)n : 1;
}

static_assert(sizeof(SRWLOCK) <= sizeof(Mutex::os) && sizeof(CONDITION_VARIABLE) <= sizeof(CondVar::os));
Mutex::Mutex() { InitializeSRWLock((SRWLOCK*)os); }
Mutex::~Mutex() {}
void mutex_lock(Mutex* m) { AcquireSRWLockExclusive((SRWLOCK*)m->os); }
void mutex_unlock(Mutex* m) { ReleaseSRWLockExclusive((SRWLOCK*)m->os); }
CondVar::CondVar() { InitializeConditionVariable((CONDITION_VARIABLE*)os); }
CondVar::~CondVar() {}
void cond_wait(CondVar* c, Mutex* m) {
  SleepConditionVariableSRW((CONDITION_VARIABLE*)c->os, (SRWLOCK*)m->os, INFINITE, 0);
}
bool cond_wait_for(CondVar* c, Mutex* m, u64 timeout_ns) {
  DWORD ms = (DWORD)min<u64>((timeout_ns + 999999) / 1000000, INFINITE - 1);
  return SleepConditionVariableSRW((CONDITION_VARIABLE*)c->os, (SRWLOCK*)m->os, ms, 0) != 0;
}
void cond_wake_one(CondVar* c) { WakeConditionVariable((CONDITION_VARIABLE*)c->os); }
void cond_wake_all(CondVar* c) { WakeAllConditionVariable((CONDITION_VARIABLE*)c->os); }

WakeEvent::WakeEvent() {
  handle = CreateEventW(nullptr, FALSE, FALSE, nullptr);
  IW_CHECK(handle);
}
WakeEvent::~WakeEvent() {
  CloseHandle(handle);
  if (timer) CloseHandle(timer);
}
void wake_event_set(WakeEvent* e) { SetEvent(e->handle); }
static bool wake_event_wait_ms(WakeEvent* e, DWORD ms) {
  DWORD r = MsgWaitForMultipleObjectsEx(1, &e->handle, ms, QS_SENDMESSAGE, 0);
  if (r == WAIT_OBJECT_0 + 1) {  // a sent message: answered here, posted ones stay queued
    MSG m;
    PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
  }
  return r == WAIT_OBJECT_0 || r == WAIT_OBJECT_0 + 1;
}
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
bool wake_event_wait(WakeEvent* e, u64 timeout_ns) {
  if (timeout_ns >= (u64)(INFINITE - 1) * 1000000) return wake_event_wait_ms(e, INFINITE);
  if (!timeout_ns) return wake_event_wait_ms(e, 0);
  // A millisecond timeout ends on the scheduler's next tick (15.6 ms, unless the process raised the
  // timer resolution, which it does not): a 2 ms wait took up to 17 ms. A high-resolution timer ends
  // it at the deadline.
  if (!e->timer) {
    e->timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    if (!e->timer) e->timer = CreateWaitableTimerExW(nullptr, nullptr, 0, TIMER_ALL_ACCESS);  // before Windows 10 1803
  }
  u64 deadline = time_ns() + timeout_ns;
  for (;;) {
    u64 now = time_ns();
    if (now >= deadline) return false;
    LARGE_INTEGER due;
    due.QuadPart = -(LONGLONG)max<u64>((deadline - now) / 100, 1);  // relative, 100 ns units
    if (!e->timer || !SetWaitableTimer(e->timer, &due, 0, nullptr, nullptr, FALSE))
      return wake_event_wait_ms(e, (DWORD)((deadline - now + 999999) / 1000000));
    HANDLE h[2] = {e->handle, e->timer};
    DWORD r = MsgWaitForMultipleObjectsEx(2, h, INFINITE, QS_SENDMESSAGE, 0);
    if (r == WAIT_OBJECT_0) return true;
    if (r == WAIT_OBJECT_0 + 2) {  // a sent message: answered here, posted ones stay queued
      MSG m;
      PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
      return true;
    }
    if (r != WAIT_OBJECT_0 + 1) return false;
    // The timer ran out: at the deadline, or a moment before it by this clock (it is set again for
    // the rest).
  }
}
#else
}  // namespace iw
#include <errno.h>
namespace iw {

static bool posix_file_map(Str path, FileMap* out, int flags) {
  *out = {};
  if (path.empty()) return false;
  ArenaScope scope(scratch());
  char* z = arena_array<char>(scratch(), path.len() + 1);
  memcpy(z, path.ptr, path.len());
  z[path.len()] = 0;
  int fd;
  do {
    fd = open(z, O_RDONLY | O_NONBLOCK | O_CLOEXEC | flags);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) return false;
  struct stat st;
  if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
    close(fd);
    return false;
  }
  if (st.st_size == 0) {
    close(fd);
    return true;
  }
  void* p = mmap(nullptr, (usize)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
  close(fd);
  if (p == MAP_FAILED) return false;
  out->data = (const u8*)p;
  out->size = (usize)st.st_size;
  return true;
}

bool file_map(Str path, FileMap* out) { return posix_file_map(path, out, 0); }

void file_unmap(FileMap* f) {
  if (f->data) munmap((void*)f->data, f->size);
  *f = {};
}

static bool posix_file_read(Str path, Array<u8>* out, int flags) {
  out->clear();
  FileMap m;
  if (!posix_file_map(path, &m, flags)) return false;
  if (m.size >= 0xFFFFFFFF) {
    file_unmap(&m);
    return false;
  }
  out->append(m.data, (u32)m.size);
  file_unmap(&m);
  return true;
}

bool file_read(Str path, Array<u8>* out) { return posix_file_read(path, out, 0); }
bool file_read_detail::read_listed_local(Str path, Array<u8>* out) { return posix_file_read(path, out, O_NOFOLLOW); }

bool file_write(Str path, const void* data, usize size) {
  if (path.empty()) return false;
  ArenaScope scope(scratch());
  char* z = arena_array<char>(scratch(), path.len() + 1);
  memcpy(z, path.ptr, path.len());
  z[path.len()] = 0;
  int fd;
  do {
    fd = open(z, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0) return false;
  const u8* p = (const u8*)data;
  while (size) {
    ssize_t n = write(fd, p, size);
    if (n < 0 && errno == EINTR) continue;
    if (n <= 0) {
      close(fd);
      return false;
    }
    p += n;
    size -= (usize)n;
  }
  return close(fd) == 0;
}

bool dir_create(Str path) {
  if (path.empty()) return false;
  ArenaScope scope(scratch());
  char* z = arena_array<char>(scratch(), path.len() + 1);
  memcpy(z, path.ptr, path.len());
  z[path.len()] = 0;
  // Each folder from the top: the ones that exist fail with EEXIST, which the last check sorts out.
  for (char* p = z + 1; *p; p++) {
    if (*p != '/') continue;
    *p = 0;
    mkdir(z, 0755);
    *p = '/';
  }
  mkdir(z, 0755);
  struct stat st;
  return stat(z, &st) == 0 && S_ISDIR(st.st_mode);
}

u64 time_ns() {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (u64)ts.tv_sec * 1000000000ull + (u64)ts.tv_nsec;
}

u64 ticks_to_ns(u64 ticks) { return ticks; }

struct Thread {
  pthread_t handle;
  Fn<void()> fn;
  char name[16];  // Linux limits thread names to 15 bytes
  u32 state = 0;  // atomic: 0 running, 1 detached, 2 fn returned
};

static void* thread_main(void* p) {
  Thread* t = (Thread*)p;
#if IW_OS_MACOS
  if (t->name[0]) pthread_setname_np(t->name);
#else
  if (t->name[0]) pthread_setname_np(pthread_self(), t->name);
#endif
  t->fn();
  profile_thread_exit();
  arena_destroy(scratch());
  if (__atomic_exchange_n(&t->state, 2u, __ATOMIC_ACQ_REL) == 1) heap_delete(t);
  return nullptr;
}

static Thread* thread_start_reserved(Fn<void()> fn, const char* name, usize reserve) {
  Thread* t = heap_new<Thread>();
  t->fn = fn;
  t->name[0] = 0;
  if (name) {
    usize n = min(strlen(name), sizeof t->name - 1);
    memcpy(t->name, name, n);
    t->name[n] = 0;
  }
  pthread_attr_t attr;
  int err = 0;
  if (reserve) {
    if (pthread_attr_init(&attr) != 0) {
      heap_delete(t);
      return nullptr;
    }
    long page = sysconf(_SC_PAGESIZE);
    usize size = max(reserve, (usize)PTHREAD_STACK_MIN);
    err = page > 0 && size <= SIZE_MAX - ((usize)page - 1)
            ? pthread_attr_setstacksize(&attr, align_up(size, (usize)page)) : -1;
  }
  if (!err) err = pthread_create(&t->handle, reserve ? &attr : nullptr, thread_main, t);
  if (reserve) pthread_attr_destroy(&attr);
  if (err) {
    heap_delete(t);
    return nullptr;
  }
  return t;
}

void thread_join(Thread* t) {
  pthread_join(t->handle, nullptr);
  heap_delete(t);
}

void thread_detach(Thread* t) {
  pthread_detach(t->handle);
  if (__atomic_exchange_n(&t->state, 1u, __ATOMIC_ACQ_REL) == 2) heap_delete(t);
}

bool in_sent_message() { return false; }

u32 cpu_count() {
  long n = sysconf(_SC_NPROCESSORS_ONLN);
  return n > 0 ? (u32)n : 1;
}

static_assert(sizeof(pthread_mutex_t) <= sizeof(Mutex::os) && sizeof(pthread_cond_t) <= sizeof(CondVar::os));
Mutex::Mutex() { IW_CHECK(pthread_mutex_init((pthread_mutex_t*)os, nullptr) == 0); }
Mutex::~Mutex() { pthread_mutex_destroy((pthread_mutex_t*)os); }
void mutex_lock(Mutex* m) { pthread_mutex_lock((pthread_mutex_t*)m->os); }
void mutex_unlock(Mutex* m) { pthread_mutex_unlock((pthread_mutex_t*)m->os); }
// Timed waits are relative and follow the monotonic clock (a wall clock change neither shortens nor
// extends them): Linux sets the condition variable's clock, macOS waits for a relative time.
CondVar::CondVar() {
#if IW_OS_MACOS
  IW_CHECK(pthread_cond_init((pthread_cond_t*)os, nullptr) == 0);
#else
  pthread_condattr_t a;
  IW_CHECK(pthread_condattr_init(&a) == 0);
  IW_CHECK(pthread_condattr_setclock(&a, CLOCK_MONOTONIC) == 0);
  IW_CHECK(pthread_cond_init((pthread_cond_t*)os, &a) == 0);
  pthread_condattr_destroy(&a);
#endif
}
CondVar::~CondVar() { pthread_cond_destroy((pthread_cond_t*)os); }
void cond_wait(CondVar* c, Mutex* m) { pthread_cond_wait((pthread_cond_t*)c->os, (pthread_mutex_t*)m->os); }
bool cond_wait_for(CondVar* c, Mutex* m, u64 timeout_ns) {
  timespec ts;
#if IW_OS_MACOS
  ts.tv_sec = (time_t)(timeout_ns / 1000000000ull);
  ts.tv_nsec = (long)(timeout_ns % 1000000000ull);
  return pthread_cond_timedwait_relative_np((pthread_cond_t*)c->os, (pthread_mutex_t*)m->os, &ts) == 0;
#else
  clock_gettime(CLOCK_MONOTONIC, &ts);
  u64 ns = (u64)ts.tv_nsec + timeout_ns % 1000000000ull;
  ts.tv_sec += (time_t)(timeout_ns / 1000000000ull + ns / 1000000000ull);
  ts.tv_nsec = (long)(ns % 1000000000ull);
  return pthread_cond_timedwait((pthread_cond_t*)c->os, (pthread_mutex_t*)m->os, &ts) == 0;
#endif
}
void cond_wake_one(CondVar* c) { pthread_cond_signal((pthread_cond_t*)c->os); }
void cond_wake_all(CondVar* c) { pthread_cond_broadcast((pthread_cond_t*)c->os); }

WakeEvent::WakeEvent() {}
WakeEvent::~WakeEvent() {}
void wake_event_set(WakeEvent* e) {
  {
    MutexLock l(e->mu);
    e->set = true;
  }
  cond_wake_one(&e->cv);
}
bool wake_event_wait(WakeEvent* e, u64 timeout_ns) {
  MutexLock l(e->mu);
  if (!e->set) cond_wait_for(&e->cv, &e->mu, timeout_ns);
  bool was = e->set;
  e->set = false;
  return was;
}
#endif

Thread* thread_try_start(Fn<void()> fn, const char* name) {
#ifdef IW_TEST_THREAD_RESERVE
  return thread_start_reserved(fn, name, IW_TEST_THREAD_RESERVE);
#else
  return thread_start_reserved(fn, name, 0);
#endif
}

Thread* thread_start(Fn<void()> fn, const char* name) {
  Thread* t = thread_try_start(fn, name);
  IW_CHECK(t);
  return t;
}

ParkedPool::ParkedPool(Options options)
    : name_(cstr(options.name)), stack_reserve_(options.stack_reserve),
      init_worker_(options.init_worker), limit_(options.threads) {
  if (const char* why = options.diagnostic()) IW_PANIC("%s", why);
}

u32 ParkedPool::grow(u32 participants) {
  while (slots_.len + 1 < participants) {
    Slot* slot = heap_new<Slot>();
    u32 index = slots_.len + 1;
    slot->thread = thread_start_reserved([this, slot, index] { worker(slot, index); },
                                         name_.len() ? name_.c_str() : nullptr, stack_reserve_);
    if (!slot->thread) {
      heap_delete(slot);
      limit_ = index;
      break;
    }
    slots_.push(slot);
  }
  return slots_.len + 1;
}

ParkedPool::~ParkedPool() {
  for (Slot* slot : slots_) {
    __atomic_store_n(&slot->ready.value, 2u, __ATOMIC_RELEASE);
    wake(slot->ready);
  }
  for (Slot* slot : slots_) {
    thread_join(slot->thread);
    heap_delete(slot);
  }
}

void ParkedPool::wait(Signal& s, u32 expected) {
#ifdef IW_TEST_POOL_WAITING
  if (&s == &remaining_) IW_TEST_POOL_WAITING();
#endif
#if IW_OS_WINDOWS
  IW_CHECK(WaitOnAddress(&s.value, &expected, sizeof(expected), INFINITE));
#else
  MutexLock hold(lock_);
  while (__atomic_load_n(&s.value, __ATOMIC_ACQUIRE) == expected) cond_wait(&s.cv, &lock_);
#endif
}

void ParkedPool::wake(Signal& s) {
#if IW_OS_WINDOWS
  WakeByAddressSingle(&s.value);
#else
  // Pair the predicate check in wait with the notification, including the unlock-to-sleep gap.
  MutexLock hold(lock_);
  cond_wake_one(&s.cv);
#endif
}

void ParkedPool::worker(Slot* slot, u32 index) {
  if (init_worker_) init_worker_();
  for (;;) {
    u32 ready = __atomic_load_n(&slot->ready.value, __ATOMIC_ACQUIRE);
    if (!ready) {
      wait(slot->ready, 0);
      continue;
    }
    if (ready == 2) return;
    drain_(job_, index);
    __atomic_store_n(&slot->ready.value, 0u, __ATOMIC_RELAXED);
    if (!__atomic_sub_fetch(&remaining_.value, 1u, __ATOMIC_ACQ_REL)) wake(remaining_);
  }
}

void ParkedPool::dispatch(u32 helpers, void* job, Drain drain) {
  IW_ASSERT(!job_ && "ParkedPool::run: finish this batch before starting another on the same pool");
  job_ = job;
  drain_ = drain;
  __atomic_store_n(&remaining_.value, helpers, __ATOMIC_RELAXED);
  for (u32 i = 0; i < helpers; ++i) {
    __atomic_store_n(&slots_[i]->ready.value, 1u, __ATOMIC_RELEASE);
    wake(slots_[i]->ready);
  }
  drain(job, 0);
  for (;;) {
    u32 n = __atomic_load_n(&remaining_.value, __ATOMIC_ACQUIRE);
    if (!n) break;
    wait(remaining_, n);
  }
  job_ = nullptr;
}

}  // namespace iw

// Profiler zones (base/profile.h).
#include "base/profile.cpp"
