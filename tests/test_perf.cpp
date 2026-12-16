// perf: the sampler's symbol names and the flame graph's memory. Included after sampler.cpp and
// flame.cpp (same translation unit: the tests reach the sampler's internals).
#include "test.h"

#include "../tools/caption_compare_internal.h"
#if IW_OS_WINDOWS
#include "../tools/launch_internal.h"
#endif

namespace iw::test_perf {

#if IW_OS_WINDOWS || IW_OS_LINUX
// An address no module maps is named by its hex text, which name_id copies while it is in scope.
TEST(perf_sampler_unmapped_address_named_by_hex) {
  using namespace perf::sampler_impl;
  EXPECT(!g_run.running);
  u64* saved_buf = g_run.buf;
  usize saved_cap = g_run.cap;
  u64 buf[16];
  g_run.buf = buf;
  g_run.cap = IW_COUNT(buf);
  g_run.len = 0;
  g_run.count = 0;
  u64 addr = 0x10;  // the null page: never mapped
  append_sample(1, &addr, 1, false);
  g_syms.ready = false;
  String folded;
  perf::sampler_fold(&folded, nullptr);
  EXPECTF(find(folded.str(), Str("\n0x10 1\n")) >= 0, "folded:\n%s", folded.c_str());
  g_run.buf = saved_buf;
  g_run.cap = saved_cap;
  g_run.len = 0;
  g_run.count = 0;
  g_syms.ready = false;
}
#endif

TEST(perf_flame_empty_metadata) {
  perf::Flame f;
  REQUIRE(perf::flame_add(&f, "#\nmain 1\n"));
  REQUIRE_EQ(f.meta.len, 1);
  EXPECT(f.meta[0].empty());
  EXPECT(f.meta[0].ptr && f.meta[0].ptr[0] == '\0');
  EXPECT_EQ(f.nodes[0].value, 1);
}

TEST(perf_checkpoint_empty_name) {
  using namespace perf::procmem_detail;
  perf::mem_checkpoint(Str{});
  EXPECT_EQ(g_snap_count, 1);
  EXPECT_EQ(g_snaps[0].name[0], '\0');
  perf::mem_checkpoints_clear();
}

// A Flame releases its arena (names) with it: building graphs one after another keeps no
// committed pages or address space reservations.
TEST(perf_flame_releases_its_memory) {
  auto graph = [] {
    perf::Flame* f = heap_new<perf::Flame>();
    perf::flame_add(f, "# ns_per_iteration 1000\nmain;paint;emit 30\nmain;layout 12\n");
    String html;
    perf::flame_html(&html, *f, "test");
    EXPECT(find(html.str(), Str("emit")) >= 0);
    heap_delete(f);
    perf::Flame g;
    perf::flame_add(&g, "main;style 5\n");
    EXPECT(g.names.len >= 2);
  };
  graph();  // the scratch arena and the heap grow to what one graph needs
  const void* bases[256];
  u32 arenas = arena_bases(bases, IW_COUNT(bases));
  u64 committed = arena_committed_bytes();
  for (u32 i = 0; i < 8; i++) graph();
  EXPECTF(arena_bases(bases, IW_COUNT(bases)) == arenas, "arenas %u, were %u", arena_bases(bases, IW_COUNT(bases)), arenas);
  EXPECTF(arena_committed_bytes() == committed, "committed %llu, was %llu", (unsigned long long)arena_committed_bytes(),
          (unsigned long long)committed);
}

TEST(perf_flame_rejects_non_finite_and_negative) {
  const char* bad_counts[] = {
      "main NaN\n", "main inf\n", "main +inf\n", "main -inf\n", "main -1.0\n", "main \t5\n",
  };
  for (const char* line : bad_counts) {
    perf::Flame f;
    EXPECTF(!perf::flame_add(&f, cstr(line)), "should reject: %s", line);
    EXPECT_EQ(f.samples, 0.0);
    EXPECT_EQ(f.nodes[0].value, 0.0);
  }
  const char* bad_meta[] = {
      "# ns_per_iteration NaN\nmain 2\n",
      "# ns_per_iteration inf\nmain 2\n",
      "# ns_per_iteration -1.0\nmain 2\n",
  };
  for (const char* text : bad_meta) {
    perf::Flame f;
    EXPECTF(!perf::flame_add(&f, cstr(text)), "should reject meta: %s", text);
    EXPECT_EQ(f.ns_per_iteration, 0.0);
    EXPECT_EQ(f.samples, 2.0);
    EXPECTF(!perf::flame_add(&f, cstr(text), true), "should reject base meta: %s", text);
    EXPECT_EQ(f.base_ns_per_iteration, 0.0);
  }
  perf::Flame ok;
  REQUIRE(perf::flame_add(&ok, "# ns_per_iteration 125.5\nmain;work 4\nmain 0\n"));
  EXPECT_EQ(ok.ns_per_iteration, 125.5);
  EXPECT_EQ(ok.samples, 4.0);
  String html;
  perf::flame_html(&html, ok, "finite");
  EXPECT(find(html.str(), Str("nan")) < 0);
  EXPECT(find(html.str(), Str("inf")) < 0);
}

TEST(perf_checkpoints_concurrent_stress) {
  perf::mem_checkpoints_clear();
  perf::mem_checkpoint("seed0");
  perf::mem_checkpoint("seed1");
  bool done = false;
  Thread* writer = thread_start(
      [&] {
        for (u32 i = 0; i < 12; i++) perf::mem_checkpoint("worker");
        __atomic_store_n(&done, true, __ATOMIC_RELEASE);
      },
      "ckpt-writer");
  Thread* clearer = thread_start(
      [&] {
        for (u32 i = 0; !__atomic_load_n(&done, __ATOMIC_ACQUIRE); i++) {
          if ((i & 31) == 0) perf::sleep_ms(1);
          perf::mem_checkpoints_clear();
        }
      },
      "ckpt-clearer");
  String report;
  while (!__atomic_load_n(&done, __ATOMIC_ACQUIRE)) {
    report.clear();
    perf::mem_checkpoints_report(&report, 0);
  }
  thread_join(writer);
  thread_join(clearer);
  perf::mem_checkpoints_clear();
}

#if IW_OS_WINDOWS || IW_OS_LINUX
TEST(perf_sampler_zero_max_depth) {
  String err;
  REQUIRE(perf::sampler_start({.hz = 2000, .max_depth = 0}, &err));
  EXPECT(perf::sampler_running());
  perf::sampler_pause(true);
  perf::sampler_pause(false);
  u64 end = time_ns() + 15000000ull;
  volatile u64 sink = 0;
  while (time_ns() < end) {
    sink = sink + 1;
    (void)perf::sampler_stats();
  }
  perf::sampler_stop();
  EXPECT(!perf::sampler_running());
  perf::SamplerStats st = perf::sampler_stats();
  EXPECT_EQ(st.samples, 0);
}
#endif

#if IW_OS_LINUX
TEST(perf_sampler_elf_bounds_and_strtab) {
  using namespace perf::sampler_impl;
  dir_create("build");
  // 1. Unterminated string table at the exact end of the file buffer.
  {
    const char raw_name[] = "unterminated_fn";  // 15 bytes, no NUL written
    usize name_len = sizeof(raw_name) - 1;
    usize shoff = sizeof(Elf64_Ehdr);
    usize symoff = shoff + 3 * sizeof(Elf64_Shdr);
    usize stroff = symoff + sizeof(Elf64_Sym);
    usize total = stroff + name_len;
    Array<u8> buf;
    buf.resize((u32)total);
    memset(buf.data, 0, total);
    Elf64_Ehdr eh = {};
    memcpy(eh.e_ident, ELFMAG, SELFMAG);
    eh.e_ident[EI_CLASS] = ELFCLASS64;
    eh.e_shoff = shoff;
    eh.e_shentsize = sizeof(Elf64_Shdr);
    eh.e_shnum = 3;
    memcpy(buf.data, &eh, sizeof eh);
    Elf64_Shdr sh[3] = {};
    sh[1].sh_type = SHT_SYMTAB;
    sh[1].sh_link = 2;
    sh[1].sh_offset = symoff;
    sh[1].sh_size = sizeof(Elf64_Sym);
    sh[2].sh_type = SHT_STRTAB;
    sh[2].sh_offset = stroff;
    sh[2].sh_size = name_len;
    memcpy(buf.data + shoff, sh, sizeof sh);
    Elf64_Sym sym = {};
    sym.st_name = 0;
    sym.st_info = ELF64_ST_INFO(STB_GLOBAL, STT_FUNC);
    sym.st_value = 0x1000;
    sym.st_size = 0x40;
    memcpy(buf.data + symoff, &sym, sizeof sym);
    memcpy(buf.data + stroff, raw_name, name_len);
    const char* path = "build/perf_test_elf_unterm.bin";
    REQUIRE(file_write(cstr(path), buf.data, buf.len));
    ElfFile f;
    f.path = cstr(path);
    elf_load(f);
    unlink(path);
    EXPECT(f.ok);
    REQUIRE_EQ(f.syms.len, 1);
    EXPECT(f.syms[0].name == Str(raw_name, name_len));
  }
  // 2. u64 offset wrap in e_shoff, sh_offset, and e_phoff.
  {
    Array<u8> buf;
    buf.resize((u32)(sizeof(Elf64_Ehdr) + 2 * sizeof(Elf64_Shdr)));
    memset(buf.data, 0, buf.len);
    Elf64_Ehdr eh = {};
    memcpy(eh.e_ident, ELFMAG, SELFMAG);
    eh.e_ident[EI_CLASS] = ELFCLASS64;
    eh.e_shoff = ~(u64)0 - 15;
    eh.e_shentsize = sizeof(Elf64_Shdr);
    eh.e_shnum = 1;
    eh.e_phoff = ~(u64)0 - 7;
    eh.e_phentsize = sizeof(Elf64_Phdr);
    eh.e_phnum = 1;
    memcpy(buf.data, &eh, sizeof eh);
    u64 v = 0;
    EXPECT(!elf_vaddr(buf, 0, &v));
    const char* path = "build/perf_test_elf_wrap.bin";
    REQUIRE(file_write(cstr(path), buf.data, buf.len));
    ElfFile f;
    f.path = cstr(path);
    elf_load(f);
    unlink(path);
    EXPECT(f.ok);
    EXPECT(f.syms.empty());
  }
  {
    usize shoff = sizeof(Elf64_Ehdr);
    Array<u8> buf;
    buf.resize((u32)(shoff + 3 * sizeof(Elf64_Shdr)));
    memset(buf.data, 0, buf.len);
    Elf64_Ehdr eh = {};
    memcpy(eh.e_ident, ELFMAG, SELFMAG);
    eh.e_ident[EI_CLASS] = ELFCLASS64;
    eh.e_shoff = shoff;
    eh.e_shentsize = sizeof(Elf64_Shdr);
    eh.e_shnum = 3;
    memcpy(buf.data, &eh, sizeof eh);
    Elf64_Shdr sh[3] = {};
    sh[1].sh_type = SHT_SYMTAB;
    sh[1].sh_link = 2;
    sh[1].sh_offset = ~(u64)0 - 7;
    sh[1].sh_size = 64;
    sh[2].sh_type = SHT_STRTAB;
    sh[2].sh_offset = 0;
    sh[2].sh_size = 16;
    memcpy(buf.data + shoff, sh, sizeof sh);
    const char* path = "build/perf_test_elf_shwrap.bin";
    REQUIRE(file_write(cstr(path), buf.data, buf.len));
    ElfFile f;
    f.path = cstr(path);
    elf_load(f);
    unlink(path);
    EXPECT(f.ok);
    EXPECT(f.syms.empty());
  }
}

TEST(perf_sampler_symbolizer_no_shell_injection) {
  using namespace perf::sampler_impl;
  dir_create("build");
  const char* marker = "build/perf_test_shell_injected";
  unlink(marker);
  struct stat st;
  const char* echo = stat("/bin/echo", &st) == 0 ? "/bin/echo" : "/usr/bin/echo";
  // Single quotes, semicolons, subshell, spaces: popen() quoting would execute the payload.
  Str quoted = "build/a'b; touch build/perf_test_shell_injected; echo '$(id)' c.so";
  u64 addrs[2] = {0x1234, 0xdeadbeef};
  String out;
  REQUIRE(run_symbolizer_batch(echo, quoted, Slice<const u64>(addrs, 2), &out));
  EXPECT(stat(marker, &st) != 0);
  String expected;
  expected.append("--inlining --demangle --obj=");
  expected.append(quoted);
  expected.append(" 0x1234 0xdeadbeef\n");
  EXPECT(out.str() == expected.str());
  // Missing executable fails cleanly and reaps child without leaking fds.
  EXPECT(!run_symbolizer_batch("/nonexistent/iw-symbolizer", quoted, Slice<const u64>(addrs, 1), &out));
}

TEST(perf_sampler_linux_fp_wrap) {
  using namespace perf::sampler_impl;
  alignas(8) u64 fake_stack[8] = {};
  u64 stack_lo = (u64)(uintptr_t)fake_stack;
  u64 stack_hi = stack_lo + sizeof fake_stack;

  // Unsigned fp + 16 wrap against both a valid [lo, hi) stack range and empty [0, 0).
  EXPECT(!frame_ptr_in_stack(~(u64)15, stack_lo, stack_hi));
  EXPECT(!frame_ptr_in_stack(~(u64)7, stack_lo, stack_hi));
  EXPECT(!frame_ptr_in_stack(~(u64)15, 0, 0));
  EXPECT(!frame_ptr_in_stack(~(u64)7, 0, 0));
  EXPECT(!frame_ptr_in_stack(0, 0, 0));
  EXPECT(frame_ptr_in_stack(stack_lo, stack_lo, stack_hi));
  EXPECT(frame_ptr_in_stack(stack_hi - 16, stack_lo, stack_hi));
  EXPECT(!frame_ptr_in_stack(stack_hi - 8, stack_lo, stack_hi));
  EXPECT(!frame_ptr_in_stack(stack_lo + 4, stack_lo, stack_hi));
  EXPECT(!frame_ptr_in_stack(stack_lo, stack_hi, stack_lo));

#if defined(__x86_64__) || defined(__aarch64__)
  EXPECT(!g_run.running);
  Run saved_run = g_run;
  u64 saved_lo = g_lx.lo, saved_hi = g_lx.hi;
  u64 sample_buf[64];
  g_run.buf = sample_buf;
  g_run.cap = IW_COUNT(sample_buf);
  g_run.opt.max_depth = 16;
  __atomic_store_n(&g_run.skip, false, __ATOMIC_RELEASE);
  __atomic_store_n(&g_run.running, true, __ATOMIC_RELEASE);

  auto make_ctx = [](u64 pc, u64 fp) {
    ucontext_t uc = {};
#if defined(__x86_64__)
    uc.uc_mcontext.gregs[REG_RIP] = (greg_t)pc;
    uc.uc_mcontext.gregs[REG_RBP] = (greg_t)fp;
#elif defined(__aarch64__)
    uc.uc_mcontext.pc = pc;
    uc.uc_mcontext.regs[29] = fp;
#endif
    return uc;
  };
  auto run_one = [&](u64 lo, u64 hi, u64 pc, u64 fp) -> u32 {
    g_lx.lo = lo;
    g_lx.hi = hi;
    g_run.len = 0;
    __atomic_store_n(&g_run.count, 0, __ATOMIC_RELAXED);
    ucontext_t uc = make_ctx(pc, fp);
    on_sigprof(SIGPROF, nullptr, &uc);
    EXPECT_EQ(__atomic_load_n(&g_run.count, __ATOMIC_RELAXED), 1);
    return g_run.len >= 2 ? (u32)sample_buf[1] : 0;
  };

  const u64 wrap_fps[] = {~(u64)15, ~(u64)7};
  for (u64 fp : wrap_fps) {
    EXPECT_EQ(run_one(stack_lo, stack_hi, 0x1000, fp), 1);
    EXPECT_EQ(sample_buf[2], 0x1000);
    EXPECT_EQ(run_one(0, 0, 0x1000, fp), 1);
    EXPECT_EQ(sample_buf[2], 0x1000);
  }

  // Valid chain followed by a wrapping next pointer and an 8-byte tail boundary.
  fake_stack[0] = (u64)(uintptr_t)&fake_stack[4];
  fake_stack[1] = 0x2000;
  fake_stack[4] = ~(u64)15;
  fake_stack[5] = 0x3000;
  EXPECT_EQ(run_one(stack_lo, stack_hi, 0x1000, (u64)(uintptr_t)&fake_stack[0]), 3);
  EXPECT_EQ(sample_buf[2], 0x1000);
  EXPECT_EQ(sample_buf[3], 0x2000);
  EXPECT_EQ(sample_buf[4], 0x3000);
  EXPECT_EQ(run_one(stack_lo, stack_hi, 0x1000, (u64)(uintptr_t)&fake_stack[7]), 1);

  g_lx.lo = saved_lo;
  g_lx.hi = saved_hi;
  g_run = saved_run;
#endif
}
#endif

#if IW_OS_WINDOWS
TEST(perf_sampler_windows_running_quiescence) {
  using namespace perf::sampler_impl;
  String err;
  REQUIRE(perf::sampler_start({.hz = 2000}, &err));
  EXPECT(perf::sampler_running());
  u64 spin_end = time_ns() + 5000000ull;
  volatile u64 sink = 0;
  while (time_ns() < spin_end) sink = sink + 1;
  bool ready = false;
  u64 observed_t_end = 0;
  usize observed_len = 0;
  Thread* observer = thread_start(
      [&] {
        __atomic_store_n(&ready, true, __ATOMIC_RELEASE);
        while (perf::sampler_running()) {
        }
        observed_t_end = __atomic_load_n(&g_run.t_end, __ATOMIC_ACQUIRE);
        observed_len = g_run.len;
      },
      "sampler-obs");
  while (!__atomic_load_n(&ready, __ATOMIC_ACQUIRE)) {
  }
  perf::sampler_stop();
  thread_join(observer);
  EXPECT(!perf::sampler_running());
  EXPECT(observed_t_end != 0);
  EXPECT_EQ(observed_len, g_run.len);
}
#endif

TEST(perf_sort_stable_runs) {
  struct Item {
    u32 key;
    u32 seq;
  };
  auto check = [](u32 n) {
    Array<Item> a;
    a.resize(n);
    Rng rng;
    for (u32 i = 0; i < n; i++) a[i] = {rng.below(17), i};
    perf::sort(a.data, a.len, [](const Item& x, const Item& y) { return x.key < y.key; });
    for (u32 i = 1; i < n; i++) {
      EXPECT(a[i - 1].key <= a[i].key);
      if (a[i - 1].key == a[i].key) EXPECT(a[i - 1].seq < a[i].seq);
    }
  };
  check(12);
  check(200);
}

TEST(perf_caption_compare_bounds) {
  auto make_image = [](i32 w, i32 h, Color fill) {
    cc::Image im;
    im.w = w;
    im.h = h;
    im.rgba.resize((u32)((usize)w * (usize)h * 4));
    for (i32 y = 0; y < h; y++)
      for (i32 x = 0; x < w; x++) {
        u8* p = im.at(x, y);
        p[0] = fill.r;
        p[1] = fill.g;
        p[2] = fill.b;
        p[3] = fill.a;
      }
    return im;
  };

  // Negative r.x0 with dx = -1 (ox = 0 is in bounds of ours, x = -1 is out of bounds of n.window).
  {
    cc::Native n;
    n.window = make_image(4, 2, Color{20, 30, 40, 255});
    n.window.at(0, 0)[0] = 120;
    n.buttons = {0, 0, 4, 2};
    n.caption = Color{20, 30, 40, 255};
    cc::Image ours = make_image(4, 2, Color{20, 30, 40, 255});

    cc::Diff d = cc::compare(n, ours, {-1, 0, 2, 1}, -1, 0);
    EXPECT_EQ(d.max, 100);
    EXPECT_EQ(d.ink, 1u);
    EXPECT_EQ(d.mean, 50.0);
    EXPECT_EQ(d.ink_mean, 100.0);

    cc::Diff d0 = cc::compare(n, ours, {-1, 0, 2, 1}, 0, 0);
    EXPECT_EQ(d0.max, 100);
    EXPECT_EQ(d0.ink, 1u);
    EXPECT_EQ(d0.mean, 50.0);
  }

  // n.buttons.y0 + r.y1 > n.window.h (oy is in bounds of ours, ny reaches past n.window.h).
  {
    cc::Native n;
    n.window = make_image(4, 3, Color{10, 10, 10, 255});
    n.buttons = {0, 2, 4, 3};
    n.caption = Color{10, 10, 10, 255};
    cc::Image ours = make_image(4, 3, Color{10, 10, 10, 255});
    cc::Diff d = cc::compare(n, ours, {0, 0, 2, 2});
    EXPECT_EQ(d.max, 0);
    EXPECT_EQ(d.ink, 0u);
    EXPECT_EQ(d.mean, 0.0);
  }

  // r.x1 > n.window.w and n.buttons.y0 + r.y0 < 0 (dy = -1 keeps oy = 0 in bounds of ours).
  {
    cc::Native n;
    n.window = make_image(2, 1, Color{10, 10, 10, 255});
    n.buttons = {0, 0, 2, 1};
    n.caption = Color{10, 10, 10, 255};
    cc::Image ours = make_image(4, 2, Color{10, 10, 10, 255});
    EXPECT_EQ(cc::compare(n, ours, {0, 0, 4, 1}).max, 0);
    EXPECT_EQ(cc::compare(n, ours, {0, -1, 2, 1}, 0, -1).max, 0);
  }

  // Button-rect validation in sample_caption_colors: x0 < 40 and out-of-window bounds.
  {
    cc::Native out;
    out.window = make_image(60, 1, Color{240, 240, 240, 255});
    out.buttons = {10, 0, 40, 1};  // x0 < 40 would read at(-30, 0)
    EXPECT(!cc::sample_caption_colors(&out));
    out.buttons = {38, 0, 58, 1};  // x0 < 40 would read at(-2, 0) in left redzone
    EXPECT(!cc::sample_caption_colors(&out));
  }
  {
    cc::Native out;
    out.window = make_image(60, 10, Color{240, 240, 240, 255});
    out.buttons = {45, 0, 75, 10};  // x1 > window.w
    EXPECT(!cc::sample_caption_colors(&out));
  }
  {
    cc::Native out;
    out.window = make_image(80, 10, Color{240, 240, 240, 255});
    out.buttons = {40, 4, 70, 12};  // y1 > window.h
    EXPECT(!cc::sample_caption_colors(&out));
    out.buttons = {40, -2, 70, 8};  // y0 < 0
    EXPECT(!cc::sample_caption_colors(&out));
    out.buttons = {40, 0, 42, 8};  // w() < 3
    EXPECT(!cc::sample_caption_colors(&out));
    out.buttons = {40, 4, 70, 4};  // h() <= 0
    EXPECT(!cc::sample_caption_colors(&out));
  }
  {
    cc::Native out;
    out.window = make_image(80, 20, Color{240, 242, 245, 255});
    out.buttons = {40, 2, 70, 12};
    u8* cap = out.window.at(0, 7);
    cap[0] = 200;
    cap[1] = 210;
    cap[2] = 220;
    u8* glyph = out.window.at(45, 6);
    glyph[0] = 10;
    glyph[1] = 20;
    glyph[2] = 30;
    REQUIRE(cc::sample_caption_colors(&out));
    EXPECT_EQ(out.caption, (Color{200, 210, 220, 255}));
    EXPECT_EQ(out.glyph, (Color{10, 20, 30, 255}));
  }
}

#if IW_OS_WINDOWS
static bool resolve_launch_exe(wchar_t* out, DWORD cap) {
  DWORD n = GetEnvironmentVariableW(L"IW_TEST_LAUNCH_EXE", out, cap);
  if (n > 0 && n < cap) return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
  n = GetModuleFileNameW(nullptr, out, cap);
  if (n == 0 || n >= cap) return false;
  wchar_t* slash = wcsrchr(out, L'\\');
  if (!slash) return false;
  static const wchar_t kName[] = L"launch.exe";
  size_t prefix = (size_t)(slash + 1 - out);
  if (prefix + IW_COUNT(kName) > cap) return false;
  memcpy(slash + 1, kName, sizeof kName);
  return GetFileAttributesW(out) != INVALID_FILE_ATTRIBUTES;
}

static bool run_launch_cli(const wchar_t* exe, const wchar_t* args, String* out_stdout, String* out_stderr, DWORD* out_exit) {
  SECURITY_ATTRIBUTES sa = {sizeof sa, nullptr, TRUE};
  HANDLE out_r = nullptr, out_w = nullptr, err_r = nullptr, err_w = nullptr;
  if (!CreatePipe(&out_r, &out_w, &sa, 0)) return false;
  if (!CreatePipe(&err_r, &err_w, &sa, 0)) {
    CloseHandle(out_r);
    CloseHandle(out_w);
    return false;
  }
  SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
  SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

  size_t exe_len = wcslen(exe), args_len = wcslen(args);
  Array<wchar_t> cmd;
  cmd.resize((u32)(exe_len + args_len + 5));
  int cmd_len = swprintf(cmd.data, cmd.len, L"\"%ls\" %ls", exe, args);
  if (cmd_len < 0 || (u32)cmd_len >= cmd.len) {
    CloseHandle(out_r);
    CloseHandle(out_w);
    CloseHandle(err_r);
    CloseHandle(err_w);
    return false;
  }

  STARTUPINFOW si = {};
  si.cb = sizeof si;
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  si.hStdOutput = out_w;
  si.hStdError = err_w;
  PROCESS_INFORMATION pi = {};
  BOOL ok = CreateProcessW(exe, cmd.data, nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
  CloseHandle(out_w);
  CloseHandle(err_w);
  if (!ok) {
    CloseHandle(out_r);
    CloseHandle(err_r);
    return false;
  }

  auto drain = [](HANDLE h, String* dst) {
    char buf[1024];
    DWORD got = 0;
    while (ReadFile(h, buf, sizeof buf, &got, nullptr) && got > 0) dst->append(Str(buf, got));
  };
  Thread* err_thread = thread_start([&] { drain(err_r, out_stderr); }, "launch-err");
  drain(out_r, out_stdout);
  thread_join(err_thread);
  CloseHandle(out_r);
  CloseHandle(err_r);

  if (WaitForSingleObject(pi.hProcess, 30000) == WAIT_TIMEOUT) {
    TerminateProcess(pi.hProcess, 1);
    WaitForSingleObject(pi.hProcess, 5000);
  }
  DWORD code = 0;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  *out_exit = code;
  return true;
}

TEST(perf_launch_helpers) {
  // 1. format_launch_cmd rejects truncation instead of leaving an unterminated buffer.
  {
    wchar_t buf[16] = {};
    EXPECT(launch_detail::format_launch_cmd(buf, IW_COUNT(buf), L"a", L"b"));
    EXPECT(wcscmp(buf, L"\"a\" b") == 0);
    EXPECT(launch_detail::format_launch_cmd(buf, 6, L"a", L"b"));
    EXPECT(!launch_detail::format_launch_cmd(buf, 5, L"a", L"b"));
    EXPECT(!launch_detail::format_launch_cmd(buf, 0, L"a", L"b"));

    Array<wchar_t> long_extra;
    long_extra.resize(4501);
    for (u32 i = 0; i < 4500; i++) long_extra[i] = L'a';
    long_extra[4500] = 0;
    wchar_t cmd[4096] = {};
    EXPECT(!launch_detail::format_launch_cmd(cmd, IW_COUNT(cmd), L"cmd.exe", long_extra.data));
  }

  // 2. dup_reacquire nulls dup before and after DuplicateOutput failure so dup_close never double-releases.
  {
    struct FakeRef {
      int releases = 0;
      ULONG Release() { return (ULONG)++releases; }
    };
    struct FakeOut {
      int releases = 0;
      HRESULT hr = E_FAIL;
      FakeRef* next = nullptr;
      bool overwrite_on_fail = false;
      ULONG Release() { return (ULONG)++releases; }
      HRESULT DuplicateOutput(FakeRef*, FakeRef** out) {
        if (FAILED(hr)) {
          if (overwrite_on_fail) *out = next;
          return hr;
        }
        *out = next;
        return S_OK;
      }
    };
    struct FakeDup {
      FakeRef* dev = nullptr;
      FakeRef* ctx = nullptr;
      FakeOut* out = nullptr;
      FakeRef* dup = nullptr;
      FakeRef* staging = nullptr;
      DWORD* rows = nullptr;
      int rows_w = 0;
    };

    // Failure leaving *out untouched (DXGI_ERROR_ACCESS_LOST -> DuplicateOutput failure).
    {
      FakeRef dev, ctx, old_dup, staging;
      FakeOut out;
      out.hr = E_ACCESSDENIED;
      FakeDup d = {&dev, &ctx, &out, &old_dup, &staging, (DWORD*)malloc(16), 4};
      EXPECT(!launch_detail::dup_reacquire(&d));
      EXPECT(d.dup == nullptr);
      EXPECT_EQ(old_dup.releases, 1);
      launch_detail::dup_close(&d);
      EXPECT_EQ(old_dup.releases, 1);
      EXPECT_EQ(staging.releases, 1);
      EXPECT_EQ(out.releases, 1);
      EXPECT_EQ(ctx.releases, 1);
      EXPECT_EQ(dev.releases, 1);
      EXPECT(d.rows == nullptr);
      EXPECT_EQ(d.rows_w, 0);
      launch_detail::dup_close(&d);
      EXPECT_EQ(old_dup.releases, 1);
      EXPECT_EQ(out.releases, 1);
    }

    // Failure overwriting *out with a stale pointer.
    {
      FakeRef dev, ctx, old_dup, stale_dup;
      FakeOut out;
      out.hr = E_FAIL;
      out.next = &stale_dup;
      out.overwrite_on_fail = true;
      FakeDup d = {&dev, &ctx, &out, &old_dup, nullptr, nullptr, 0};
      EXPECT(!launch_detail::dup_reacquire(&d));
      EXPECT(d.dup == nullptr);
      EXPECT_EQ(old_dup.releases, 1);
      launch_detail::dup_close(&d);
      EXPECT_EQ(stale_dup.releases, 0);
    }

    // Successful reacquire replaces dup and transfers ownership cleanly.
    {
      FakeRef dev, ctx, old_dup, new_dup;
      FakeOut out;
      out.hr = S_OK;
      out.next = &new_dup;
      FakeDup d = {&dev, &ctx, &out, &old_dup, nullptr, nullptr, 0};
      EXPECT(launch_detail::dup_reacquire(&d));
      EXPECT(d.dup == &new_dup);
      EXPECT_EQ(old_dup.releases, 1);
      EXPECT_EQ(new_dup.releases, 0);
      launch_detail::dup_close(&d);
      EXPECT_EQ(new_dup.releases, 1);
    }
  }

  // 3. compute_idle_rates guards zero/negative elapsed time against NaN/Inf.
  {
    auto ft = [](u64 v) { return FILETIME{(DWORD)v, (DWORD)(v >> 32)}; };
    launch_detail::IdleRates z0 = launch_detail::compute_idle_rates(0, 0, ft(0), ft(0), ft(0), ft(0), 50.0, 50.0);
    EXPECT(isfinite(z0.mcycles_per_s));
    EXPECT(isfinite(z0.cpu_ms_per_s));
    EXPECT_EQ(z0.mcycles_per_s, 0.0);
    EXPECT_EQ(z0.cpu_ms_per_s, 0.0);

    launch_detail::IdleRates z1 = launch_detail::compute_idle_rates(0, 1000, ft(0), ft(0), ft(10000), ft(5000), 50.0, 50.0);
    EXPECT(isfinite(z1.mcycles_per_s));
    EXPECT(isfinite(z1.cpu_ms_per_s));
    EXPECT_EQ(z1.mcycles_per_s, 0.0);
    EXPECT_EQ(z1.cpu_ms_per_s, 0.0);

    launch_detail::IdleRates neg = launch_detail::compute_idle_rates(0, 1000, ft(0), ft(0), ft(10000), ft(5000), 60.0, 50.0);
    EXPECT_EQ(neg.mcycles_per_s, 0.0);
    EXPECT_EQ(neg.cpu_ms_per_s, 0.0);

    launch_detail::IdleRates pos =
        launch_detail::compute_idle_rates(100, 2'000'100, ft(1000), ft(2000), ft(301'000), ft(202'000), 100.0, 600.0);
    EXPECT(fabs(pos.mcycles_per_s - 4.0) < 1e-9);
    EXPECT(fabs(pos.cpu_ms_per_s - 100.0) < 1e-9);
  }
}

TEST(perf_launch_cli_long_args) {
  wchar_t launch_exe[MAX_PATH] = {};
  REQUIRE(resolve_launch_exe(launch_exe, IW_COUNT(launch_exe)));
  wchar_t sysdir[MAX_PATH] = {};
  UINT sn = GetSystemDirectoryW(sysdir, IW_COUNT(sysdir));
  REQUIRE(sn > 0 && sn < IW_COUNT(sysdir));

  Array<wchar_t> arg_val;
  arg_val.resize(4501);
  static const wchar_t kPrefix[] = L"/c exit 0 ";
  size_t plen = wcslen(kPrefix);
  memcpy(arg_val.data, kPrefix, plen * sizeof(wchar_t));
  for (u32 i = (u32)plen; i < 4500; i++) arg_val[i] = L'a';
  arg_val[4500] = 0;

  Array<wchar_t> cli;
  cli.resize(5120);
  int n = swprintf(cli.data, cli.len, L"\"%ls\\cmd.exe\" --direct 1 --args \"%ls\"", sysdir, arg_val.data);
  REQUIRE(n > 0 && (u32)n < cli.len);

  String out, err;
  DWORD code = 0;
  REQUIRE(run_launch_cli(launch_exe, cli.data, &out, &err, &code));
  EXPECT_EQ(code, 2u);
  EXPECTF(find(err.str(), Str("command line too long")) >= 0, "stderr: %s", err.c_str());
}

DESKTOP_TEST(perf_launch_cli_idle_zero) {
  wchar_t launch_exe[MAX_PATH] = {};
  REQUIRE(resolve_launch_exe(launch_exe, IW_COUNT(launch_exe)));
  wchar_t sysdir[MAX_PATH] = {};
  UINT sn = GetSystemDirectoryW(sysdir, IW_COUNT(sysdir));
  REQUIRE(sn > 0 && sn < IW_COUNT(sysdir));

  wchar_t cli[1024] = {};
  int n = swprintf(cli, IW_COUNT(cli), L"\"%ls\\cmd.exe\" --args \"/c exit 0\" --observe 0 --idle 0", sysdir);
  REQUIRE(n > 0 && (u32)n < IW_COUNT(cli));

  String out, err;
  DWORD code = 0;
  REQUIRE(run_launch_cli(launch_exe, cli, &out, &err, &code));
  if (code == 1 && find(err.str(), Str("desktop duplication unavailable")) >= 0)
    return test::skip("desktop duplication unavailable");
  EXPECT_EQ(code, 0u);
  EXPECTF(find(out.str(), Str("\tidle_mcycles_per_s=0.000\tidle_cpu_ms_per_s=0.000")) >= 0, "stdout: %s\nstderr: %s", out.c_str(),
          err.c_str());
  isize idx = find(out.str(), Str("\tidle_mcycles_per_s="));
  REQUIRE(idx >= 0);
  Str tail = sub(out.str(), (usize)idx);
  for (usize i = 0; i + 2 < tail.len(); i++) {
    char c0 = (char)(tail[i] | 32), c1 = (char)(tail[i + 1] | 32), c2 = (char)(tail[i + 2] | 32);
    EXPECTF(!(c0 == 'n' && c1 == 'a' && c2 == 'n'), "non-finite idle output: %s", out.c_str());
    EXPECTF(!(c0 == 'i' && c1 == 'n' && c2 == 'f'), "non-finite idle output: %s", out.c_str());
  }
}
#endif

}  // namespace iw::test_perf
