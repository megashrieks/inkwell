// gpu (Windows): a Direct3D 11 swap chain in a real window, read back through DWM (PrintWindow),
// for what only a window has: scrolls applied on present (Present1's scroll rect). Included after
// windows.h.
#include "test.h"
#include "win32_test_compositor.h"

namespace iw::test_gpu_win32 {

using gpu::DrawList;
using test_gpu::Canvas;

TEST(d3d11_intel_small_layers_use_shared_allocation) {
  String err;
  gpu::D3D11Device* d = gpu::d3d11_create_device({.debug = false}, &err);
  if (!d) return test::skip("no D3D11 device");
  IDXGIDevice* dxgi = nullptr;
  IDXGIAdapter* adapter = nullptr;
  DXGI_ADAPTER_DESC desc = {};
  REQUIRE(SUCCEEDED(d->device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi)));
  REQUIRE(SUCCEEDED(dxgi->GetAdapter(&adapter)));
  REQUIRE(SUCCEEDED(adapter->GetDesc(&desc)));
  adapter->Release();
  dxgi->Release();
  if (desc.VendorId != 0x8086) {
    gpu::d3d11_destroy_device(d);
    return test::skip("requires an Intel adapter");
  }
  auto* b = static_cast<gpu::D3D11Backend*>(gpu::create_d3d11_backend(d, nullptr, &err));
  REQUIRE(b);
  b->resize({256, 128});
  DrawList dl;
  dl.reset();
  dl.damage.push({0, 0, 256, 128});
  dl.push_layer({0, 0, 175, 56}, 0.5f);
  dl.rect({0, 0, 175, 56}, rgb(0xff0000));
  dl.rect({8, 8, 80, 40}, rgb(0x00ff00));
  dl.pop_layer();
  b->render(dl);
  REQUIRE_EQ(b->stats().layers, 1u);
  IDXGIResource* resource = nullptr;
  REQUIRE(SUCCEEDED(b->layers[0].tex->QueryInterface(__uuidof(IDXGIResource), (void**)&resource)));
  HANDLE handle = nullptr;
  EXPECT(SUCCEEDED(resource->GetSharedHandle(&handle)) && handle);
  resource->Release();  // the legacy handle belongs to the resource
  b->trim();
  EXPECT_EQ(b->stats().layers, 0u);
  heap_delete(b);
}

TEST(gpu_d3d11_quad_shader_size) {
  // Leave room for coverage changes, but catch the 62/69 KB side-border path leaking back
  // into ordinary effects or transforms, or a duplicate expensive variant in the binary.
  EXPECT(sizeof kQuadPSEffects < 40 * 1024);
  EXPECT(sizeof kQuadPS < 45 * 1024);
  EXPECT(sizeof kQuadPSPlain + sizeof kQuadPSEffects + sizeof kQuadPS + sizeof kQuadPSSideBorder < 128 * 1024);
}

// A small window off to the side that never takes focus, client area w x h physical pixels.
struct TestWindow {
  HWND hwnd = nullptr;
  DPI_AWARENESS_CONTEXT dpi = nullptr;
  TestWindow(i32 w, i32 h) {
    dpi = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"iw_test_gpu";
    RegisterClassExW(&wc);  // fails harmlessly the second time
    hwnd = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"iw_test_gpu", L"", WS_POPUP, 0, 0, w, h, nullptr,
                           nullptr, wc.hInstance, nullptr);
    if (hwnd) ShowWindow(hwnd, SW_SHOWNOACTIVATE);
  }
  ~TestWindow() {
    if (hwnd) DestroyWindow(hwnd);
    if (dpi) SetThreadDpiAwarenessContext(dpi);
  }
  // The presented client area (RGBA8, opaque), once DWM has composed the last present.
  bool capture(i32 w, i32 h, u8* rgba) {
    if (FAILED(DwmFlush())) return false;
    BITMAPINFO bi = {};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), w, -h, 1, 32, BI_RGB};
    void* bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP bmp = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    HDC dc = CreateCompatibleDC(screen);
    HGDIOBJ old = SelectObject(dc, bmp);
    bool ok = bits && old && PrintWindow(hwnd, dc, PW_CLIENTONLY | PW_RENDERFULLCONTENT);
    GdiFlush();
    if (ok) {
      const u8* p = (const u8*)bits;
      for (i32 i = 0; i < w * h; i++) {
        rgba[i * 4 + 0] = p[i * 4 + 2];
        rgba[i * 4 + 1] = p[i * 4 + 1];
        rgba[i * 4 + 2] = p[i * 4 + 0];
        rgba[i * 4 + 3] = 255;
      }
    }
    SelectObject(dc, old);
    DeleteDC(dc);
    if (bmp) DeleteObject(bmp);
    ReleaseDC(nullptr, screen);
    return ok;
  }
};

// Scroll after scroll (both swap chain buffers carry forward, each frame the last one's pixels),
// the window shows what drawing each scrolled frame whole shows. A move by 0 px after a scroll
// (damage elsewhere) keeps the last frame's pixels, not the older back buffer's.
DESKTOP_TEST(gpu_d3d11_window_scrolls_on_present) {
  if (!test::compositor_ready()) return test::skip("no DWM client capture on this desktop");
  constexpr i32 W = 64, H = 48;
  TestWindow win(W, H);
  REQUIRE(win.hwnd);
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({}, &err);
  if (!device) return test::skip("D3D11 device unavailable");
  gpu::Backend* b = gpu::create_d3d11_backend(device, win.hwnd, &err);
  REQUIRE(b);
  EXPECT(b->moves_pixels());
  b->set_vsync(false);
  b->resize({W, H});
  Canvas ref(W, H);
  Array<u8> shown;
  shown.resize(W * H * 4);
  const RectI region = {8, 8, 56, 42};
  const V2i offsets[] = {{0, 0}, {0, 7}, {0, 9}, {0, 2}, {3, 2}, {1, 6}, {1, 6}, {1, 30}, {1, 31}, {1, 31}, {0, 0}};
  for (u32 f = 0; f < sizeof(offsets) / sizeof(offsets[0]); f++) {
    DrawList dl;
    dl.reset();
    if (f == 0) {
      dl.damage.push({0, 0, W, H});
    } else {
      V2i delta = {offsets[f - 1].x - offsets[f].x, offsets[f - 1].y - offsets[f].y};
      RectI r = region;
      dl.move = {r, delta};
      if (delta.y < 0) dl.damage.push({r.x0, r.y1 + delta.y, r.x1, r.y1});
      if (delta.y > 0) dl.damage.push({r.x0, r.y0, r.x1, r.y0 + delta.y});
      if (delta.x < 0) dl.damage.push({r.x1 + delta.x, r.y0, r.x1, r.y1});
      if (delta.x > 0) dl.damage.push({r.x0, r.y0, r.x0 + delta.x, r.y1});
      if (delta == V2i{0, 0}) dl.damage.push({0, 0, 4, 4});
    }
    test_gpu::scrolled_list(dl, offsets[f], region);
    b->render(dl);
    DrawList full;
    full.reset();
    test_gpu::scrolled_list(full, offsets[f], region);
    ref.render(full);
    if (!win.capture(W, H, shown.data)) {
      EXPECTF(false, "DWM capture failed after capability probe, frame %u", f);
      break;
    }
    u32 over = 0, worst = 0;
    i32 wx = 0, wy = 0;
    for (i32 i = 0; i < W * H * 4; i++) {
      u32 d = (u32)abs((i32)shown[(u32)i] - (i32)ref.px[(u32)i]);
      if (d > 1) over++;
      if (d > worst) worst = d, wx = i / 4 % W, wy = i / 4 / W;
    }
    EXPECTF(!over, "frame %u, offset (%d, %d): %u channels differ, worst %u at (%d, %d)", f, offsets[f].x, offsets[f].y,
            over, worst, wx, wy);
  }
  heap_delete(b);
}

// A swap chain's backend sends the UI thread's windows messages and waits for the answers (DXGI
// does, presenting and resizing): every wait of the UI thread on its render thread answers them,
// with the queue full (a resize behind two frames) and while it joins the thread at close (the
// backend's destructor sends one too). An unanswered message would stall each for its 2 s timeout.
static HWND g_owner;
static u32 g_owner_sent, g_owner_missed;  // atomic
struct OwnerFake final : gpu::Backend {
  gpu::Stats st;
  void ask() {
    DWORD_PTR r = 0;
    __atomic_add_fetch(&g_owner_sent, 1u, __ATOMIC_ACQ_REL);
    if (!SendMessageTimeoutW(g_owner, WM_USER, 0, 0, SMTO_NORMAL, 2000, &r)) __atomic_add_fetch(&g_owner_missed, 1u, __ATOMIC_ACQ_REL);
  }
  ~OwnerFake() override { ask(); }
  Str name() override { return "owner fake"; }
  Str device() override { return "owner fake"; }
  Slice<const gpu::Timing> init_timings() override { return {}; }
  gpu::Texture texture_create(i32, i32, gpu::TexFormat) override { return 1; }
  void texture_update(gpu::Texture, RectI, const void*, i32) override {}
  void texture_destroy(gpu::Texture) override {}
  void resize(V2i) override { ask(); }
  void render(const DrawList&) override {
    Sleep(15);
    ask();
  }
  bool read_pixels(RectI, u8*) override { return true; }
  const gpu::Stats& stats() override { return st; }
  void set_vsync(bool) override {}
  void finish() override {}
};

TEST(render_thread_answers_window_messages_while_the_ui_thread_waits) {
  HWND owner = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
  REQUIRE(owner);
  g_owner = owner;
  g_owner_sent = g_owner_missed = 0;
  gpu::Backend* b = gpu::create_render_thread(heap_new<OwnerFake>());
  for (u32 round = 0; round < 3; round++) {
    DrawList dl = test_gpu::rt_frame(0, 0);
    b->submit(dl);
    dl = test_gpu::rt_frame(0, 0);
    b->submit(dl);  // both slots taken
    b->resize({64 + (i32)round, 48});
    dl = test_gpu::rt_frame(0, 0);
    b->submit(dl);  // waits for a slot, then for its frame
  }
  DrawList dl = test_gpu::rt_frame(0, 0);
  b->submit(dl);
  u64 t0 = time_ns();
  heap_delete(b);  // a frame may still be queued
  u64 close_ms = (time_ns() - t0) / 1000000;
  DestroyWindow(owner);
  u32 sent = __atomic_load_n(&g_owner_sent, __ATOMIC_ACQUIRE);
  EXPECTF(sent >= 13, "%u messages sent", sent);  // 9 frames, 3 resizes, the close (the frame queued may be dropped)
  EXPECT_EQ(__atomic_load_n(&g_owner_missed, __ATOMIC_ACQUIRE), 0u);
  EXPECTF(close_ms < 1500, "close took %llu ms", (unsigned long long)close_ms);
}

// A message-only window whose WM_USER handler runs g_owner_hook: the app's handler of a message the
// render thread's backend sends (OwnerFake asks it).
static void (*g_owner_hook)();
static u32 g_hooks;  // hook runs
static LRESULT CALLBACK owner_proc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  if (m == WM_USER && g_owner_hook) {
    g_hooks++;
    g_owner_hook();
  }
  return DefWindowProcW(h, m, wp, lp);
}
static HWND owner_window() {
  static bool registered = false;
  if (!registered) {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = owner_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"iw_render_thread_owner";
    registered = RegisterClassW(&wc) != 0;
  }
  return CreateWindowExW(0, L"iw_render_thread_owner", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
}
// The app's loop: answers messages (sent ones included) until *v reaches want or 3 s passed.
static void owner_pump_until(const u32* v, u32 want) {
  for (u64 end = time_ns() + 3000000000ull; __atomic_load_n(v, __ATOMIC_ACQUIRE) < want && time_ns() < end;) {
    MsgWaitForMultipleObjectsEx(0, nullptr, 5, QS_ALLINPUT, 0);
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
  }
}

// Handlers of the messages the render thread sends ask it for its memory, a readback and finish:
// while the wrapper waits for the thread, and from the app's own loop (no wait of the wrapper
// running). The thread waits for the handler, so none of them may wait for the thread: they return
// at once (the last memory measured, no pixels, nothing to finish) and no message times out.
static gpu::Backend* g_query_backend;
static u64 g_query_worst_ns;
TEST(render_thread_queries_from_its_message_handlers_do_not_wait_for_it) {
  HWND owner = owner_window();
  REQUIRE(owner);
  g_owner = owner;
  gpu::Backend* b = gpu::create_render_thread(heap_new<OwnerFake>());
  DrawList dl = test_gpu::rt_frame(0, 0);
  b->submit(dl);
  b->finish();  // the first frame (its message answered in the wait)
  g_owner_sent = g_owner_missed = 0;
  g_hooks = 0;
  g_query_backend = b;
  g_query_worst_ns = 0;
  g_owner_hook = [] {
    u64 t = time_ns();
    gpu::Backend* q = g_query_backend;
    (void)q->memory();
    u8 px[4];
    (void)q->read_pixels({0, 0, 1, 1}, px);
    q->finish();
    g_query_worst_ns = max(g_query_worst_ns, time_ns() - t);
  };
  dl = test_gpu::rt_frame(0, 0);
  b->submit(dl);
  b->finish();  // 1. answered during the wrapper's wait
  EXPECT(g_hooks >= 1);
  u32 hooks = g_hooks;
  dl = test_gpu::rt_frame(0, 0);
  b->submit(dl);
  owner_pump_until(&g_hooks, hooks + 1);  // 2. answered by the app's loop
  EXPECT(g_hooks >= hooks + 1);
  b->finish();
  g_owner_hook = nullptr;
  g_query_backend = nullptr;
  heap_delete(b);
  DestroyWindow(owner);
  EXPECT_EQ(__atomic_load_n(&g_owner_missed, __ATOMIC_ACQUIRE), 0u);
  EXPECTF(g_query_worst_ns < 500000000ull, "a handler's queries took %llu ms", (unsigned long long)(g_query_worst_ns / 1000000));
}

// The app destroys the wrapper from the handler of a message its render thread sent: during the
// spin of a resized frame, the wait for finish or for a free slot, and from the app's own loop.
// Each call returns; the backend is destroyed on its thread once the outermost call returns (at
// once from the app's loop, where the thread waits for the handler: it destroys the backend and
// itself after the handler returns), and the ready callback never runs after the destruction.
static gpu::Backend* g_doomed;
static u32 g_ready_after_delete, g_destroyed, g_deleted;  // atomic
struct DoomedFake final : gpu::Backend {
  gpu::Stats st;
  void ask() {
    DWORD_PTR r = 0;
    if (!SendMessageTimeoutW(g_owner, WM_USER, 0, 0, SMTO_NORMAL, 2000, &r)) __atomic_add_fetch(&g_owner_missed, 1u, __ATOMIC_ACQ_REL);
  }
  ~DoomedFake() override {
    ask();
    __atomic_add_fetch(&g_destroyed, 1u, __ATOMIC_ACQ_REL);
  }
  Str name() override { return "doomed fake"; }
  Str device() override { return "doomed fake"; }
  Slice<const gpu::Timing> init_timings() override { return {}; }
  gpu::Texture texture_create(i32, i32, gpu::TexFormat) override { return 1; }
  void texture_update(gpu::Texture, RectI, const void*, i32) override {}
  void texture_destroy(gpu::Texture) override {}
  void resize(V2i) override { ask(); }
  void render(const DrawList&) override {
    Sleep(15);
    ask();
  }
  bool read_pixels(RectI, u8*) override { return true; }
  const gpu::Stats& stats() override { return st; }
  void set_vsync(bool) override {}
  void finish() override {}
};

TEST(render_thread_destroyed_by_its_message_handler) {
  HWND owner = owner_window();
  REQUIRE(owner);
  g_owner = owner;
  for (u32 c = 0; c < 4; c++) {
    g_owner_sent = g_owner_missed = 0;
    g_ready_after_delete = g_destroyed = 0;
    g_deleted = 0;
    gpu::Backend* b = gpu::create_render_thread(heap_new<DoomedFake>(), {.ready = [] {
      if (__atomic_load_n(&g_deleted, __ATOMIC_ACQUIRE)) __atomic_add_fetch(&g_ready_after_delete, 1u, __ATOMIC_ACQ_REL);
    }});
    DrawList dl = test_gpu::rt_frame(0, 0);
    b->submit(dl);
    b->finish();
    g_doomed = b;
    g_owner_hook = [] {
      if (gpu::Backend* d = g_doomed) {
        g_doomed = nullptr;
        heap_delete(d);
        __atomic_store_n(&g_deleted, 1u, __ATOMIC_RELEASE);
      }
    };
    u64 t0 = time_ns();
    if (c == 0) {  // the resized frame's wait (the resize sends the first message), as long as it takes
      test_gpu::rt_set_resize_wait(b, test::kWatchdogNs);
      b->resize({70, 50});
      dl = test_gpu::rt_frame(0, 0);
      b->submit(dl);
    } else if (c == 1) {  // finish's
      dl = test_gpu::rt_frame(0, 0);
      b->submit(dl);
      b->finish();
    } else if (c == 2) {  // a full queue's
      for (u32 i = 0; i < 3 && g_doomed; i++) {
        dl = test_gpu::rt_frame(0, 0);
        b->submit(dl);
      }
    } else {  // the app's loop
      dl = test_gpu::rt_frame(0, 0);
      b->submit(dl);
      owner_pump_until(&g_deleted, 1);
    }
    u64 call_ms = (time_ns() - t0) / 1000000;
    EXPECTF(!g_doomed, "case %u: not destroyed", c);
    owner_pump_until(&g_destroyed, 1);  // the backend's destructor sends one more message
    g_owner_hook = nullptr;
    EXPECTF(__atomic_load_n(&g_destroyed, __ATOMIC_ACQUIRE) == 1, "case %u: the backend was not destroyed", c);
    EXPECTF(call_ms < 1500, "case %u: took %llu ms", c, (unsigned long long)call_ms);
    EXPECTF(__atomic_load_n(&g_owner_missed, __ATOMIC_ACQUIRE) == 0, "case %u: %u messages timed out", c, g_owner_missed);
    Sleep(50);  // a late ready callback would come now
    EXPECTF(__atomic_load_n(&g_ready_after_delete, __ATOMIC_ACQUIRE) == 0, "case %u: ready after the destruction", c);
  }
  DestroyWindow(owner);
}

// Answers the messages sent to this thread until the wrapper is ready (the display took its last
// frame: the render thread asks it again while idle), at most the watchdog's time.
static bool rt_ready(gpu::Backend* b) {
  for (u64 end = time_ns() + test::kWatchdogNs; !b->ready();) {
    if (time_ns() >= end) return false;
    MsgWaitForMultipleObjectsEx(0, nullptr, 1, QS_SENDMESSAGE, 0);
    MSG m;
    PeekMessageW(&m, nullptr, 0, 0, PM_NOREMOVE | PM_QS_SENDMESSAGE);
  }
  return true;
}

// A frame the swap chain never got (its upload or its Present1 failed) gives the display nothing
// to take: the render thread does not wait for it, the wrapper is ready at once, and the next frame
// is presented. (The frame latency count the failed frame took stays for the next one: no present
// gives it back.)
DESKTOP_TEST(render_thread_d3d11_frame_not_presented_stays_ready) {
  constexpr i32 W = 64, H = 48;
  TestWindow win(W, H);
  REQUIRE(win.hwnd);
  String err;
  gpu::D3D11Device* device = gpu::d3d11_create_device({}, &err);
  if (!device) return test::skip("D3D11 device unavailable");
  gpu::Backend* inner = gpu::create_d3d11_backend(device, win.hwnd, &err);
  REQUIRE(inner);
  gpu::Backend* b = gpu::create_render_thread(inner);
  b->resize({W, H});
  auto frame = [&] {
    DrawList dl;
    dl.reset();
    dl.rect({0, 0, W, H}, rgb(0x336699));
    dl.damage.push({0, 0, W, H});
    b->submit(dl);
    b->finish();
  };
  frame();
  REQUIRE(rt_ready(b));
  unsigned* fails[] = {&iw_test_d3d11_fail_uploads, &iw_test_d3d11_fail_presents};
  for (unsigned* fail : fails) {
    u32 presents = __atomic_load_n(&iw_test_d3d11_presents, __ATOMIC_ACQUIRE);
    __atomic_store_n(fail, 1u, __ATOMIC_RELEASE);
    frame();
    EXPECT_EQ(__atomic_load_n(fail, __ATOMIC_ACQUIRE), 0u);
    EXPECT_EQ(__atomic_load_n(&iw_test_d3d11_presents, __ATOMIC_ACQUIRE), presents);
    EXPECTF(b->ready(), "%s: the frame not presented left the wrapper waiting for the display",
            fail == fails[0] ? "upload" : "present");
    frame();  // the next frame goes
    EXPECT_EQ(__atomic_load_n(&iw_test_d3d11_presents, __ATOMIC_ACQUIRE), presents + 1);
    EXPECT(rt_ready(b));
  }
  EXPECT(!b->device_lost());
  heap_delete(b);
}

// A wait for the display that an APC interrupts goes on waiting: only the signal grants the frame
// (not the interruption, not a timeout).
static void CALLBACK count_apc(ULONG_PTR p) { __atomic_add_fetch((u32*)p, 1u, __ATOMIC_ACQ_REL); }

TEST(gpu_d3d11_display_wait_grants_only_the_signal) {
  HANDLE sem = CreateSemaphoreW(nullptr, 0, 1, nullptr);
  REQUIRE(sem);
  EXPECT(!gpu::d3d11_wait_display(sem, 5));  // timed out
  struct Shared {
    HANDLE sem;
    HANDLE thread = nullptr;
    u32 started = 0, apcs = 0, done = 0;
    bool granted = false;
  } sh{sem};
  Thread* waiter = thread_start([p = &sh] {
    DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &p->thread, 0, FALSE, DUPLICATE_SAME_ACCESS);
    __atomic_store_n(&p->started, 1u, __ATOMIC_RELEASE);
    p->granted = gpu::d3d11_wait_display(p->sem, 10000);
    __atomic_store_n(&p->done, 1u, __ATOMIC_RELEASE);
  }, "display wait");
  while (!__atomic_load_n(&sh.started, __ATOMIC_ACQUIRE)) Sleep(1);
  Sleep(20);  // in its wait (an APC queued before the wait runs at its start: the same case)
  for (u32 i = 0; i < 3; i++) {
    QueueUserAPC(count_apc, sh.thread, (ULONG_PTR)&sh.apcs);
    Sleep(10);
  }
  for (u64 end = time_ns() + 1000000000; __atomic_load_n(&sh.apcs, __ATOMIC_ACQUIRE) < 3 && time_ns() < end;) Sleep(1);
  Sleep(30);
  EXPECT_EQ(__atomic_load_n(&sh.apcs, __ATOMIC_ACQUIRE), 3u);
  EXPECT(!__atomic_load_n(&sh.done, __ATOMIC_ACQUIRE));  // interrupted, still waiting
  ReleaseSemaphore(sem, 1, nullptr);
  thread_join(waiter);
  EXPECT(sh.granted);
  CloseHandle(sh.thread);
  CloseHandle(sem);
}

}  // namespace iw::test_gpu_win32
