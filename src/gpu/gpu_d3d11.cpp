// Direct3D 11 backend, the default on Windows.
//
// Device creation is split from window binding. d3d11_create_device loads d3d11.dll and builds the
// pipeline on any thread: that is the slow part (driver loading, about 65 ms on Iris Xe), so it
// runs on a worker while the CPU backend draws the first frame. create_d3d11_backend then binds
// the window (swap chain) on the window's thread.
//
// Frame: upload the quads (one Map), clear the damage rects, draw every batch once per damage rect
// (scissored, instanced triangle strips) straight into the back buffer, Present1 with the damage
// as dirty rects. The swap chain is flip-sequential: on present, DXGI copies the previous frame's
// dirty area minus the current one into the new back buffer, so outside the current damage the
// back buffer always holds the last frame. No canvas texture, no full-window copy per frame. A
// scroll (DrawList::move) is Present1's scroll rect: DXGI copies it from the last frame too.
// Shaders are bytecode compiled by fxc at build time (no shader compiler at runtime).
#include "gpu/layer_pool.h"
#include "gpu/surface_d3d11_internal.h"

#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_5.h>
#include <d3d12.h>  // D3D11Options::removable: 11 on 12
#include <d3d11on12.h>

#include "quad_vs.h"  // build\<config>\gen, from src\gpu\shaders\quad.hlsl
#include "quad_vs_plain.h"
#include "quad_ps.h"
#include "quad_ps_plain.h"
#include "quad_ps_effects.h"
#include "quad_ps_side_border.h"

namespace iw::gpu {

namespace {

template<typename T> void release(T*& p) {
  if (p) {
    p->Release();
    p = nullptr;
  }
}

bool failed(HRESULT hr, String* err, const char* what) {
  if (SUCCEEDED(hr)) return false;
  err->appendf("%s failed (hr 0x%08lx)", what, (unsigned long)hr);
  return true;
}

void append_wide(String& s, const wchar_t* w) {
  char buf[512];
  int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, (int)sizeof buf, nullptr, nullptr);
  if (n > 1) s.append(Str(buf, (usize)n - 1));
}

struct Timings {
  Timing items[12];
  u32 count = 0;
  u64 t = 0;
  void mark(Str step) {
    u64 now = time_ns();
    if (count < IW_COUNT(items)) items[count++] = {step, (f64)(now - t) * 1e-6};
    t = now;
    if (init_step_hook) {
      init_step_hook(step);
      t = time_ns();  // not charged to the next step
    }
  }
};



struct D3D11Texture {
  ID3D11Texture2D* tex;
  ID3D11ShaderResourceView* srv;
  i32 w, h;
  TexFormat format;
};

// A layer's render target (group opacity), pooled across frames.
struct D3D11Layer : LayerSlot {
  ID3D11Texture2D* tex = nullptr;
  ID3D11RenderTargetView* rtv = nullptr;
  ID3D11ShaderResourceView* srv = nullptr;
  explicit operator bool() const { return tex != nullptr; }
};

void d3d11_free_layer(D3D11Layer& l) {
  release(l.srv);
  release(l.rtv);
  release(l.tex);
  l = {};
}

HRESULT d3d11_create_layer(ID3D11Device* device, D3D11Layer& l, bool prefer_shared) {
  D3D11_TEXTURE2D_DESC td = {};
  td.Width = (UINT)l.w;
  td.Height = (UINT)l.h;
  td.MipLevels = 1;
  td.ArraySize = 1;
  td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
  td.SampleDesc.Count = 1;
  td.Usage = D3D11_USAGE_DEFAULT;
  td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
  // On the measured Iris Xe, ordinary small targets leave ~2 MiB in the driver after trim.
  // Shareable storage avoids that allocation. No handle is exported and no synchronization changes.
  // The cap is the largest rounded Button slot measured (192 x 128); larger targets keep the stock path.
  if (prefer_shared && (i64)l.w * l.h <= 192 * 128) td.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
  HRESULT hr = device->CreateTexture2D(&td, nullptr, &l.tex);
  if (FAILED(hr) && td.MiscFlags && hr != DXGI_ERROR_DEVICE_REMOVED && hr != DXGI_ERROR_DEVICE_RESET) {
    td.MiscFlags = 0;
    hr = device->CreateTexture2D(&td, nullptr, &l.tex);
  }
  if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(l.tex, nullptr, &l.rtv);
  if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(l.tex, nullptr, &l.srv);
  if (FAILED(hr)) d3d11_free_layer(l);
  return hr;
}

}  // namespace

struct D3D11Device {
  HMODULE dll = nullptr;  // stays loaded: the driver DLLs it pulled in would stay anyway
  ID3D12Device* d12 = nullptr;  // D3D11Options::removable: the device under device
  ID3D11Device* device = nullptr;
  ID3D11DeviceContext* ctx = nullptr;
  ID3D11DeviceContext1* ctx1 = nullptr;  // ClearView with rects (D3D 11.1)
  IDXGIFactory2* factory = nullptr;
  // vs_plain neither loads a transform nor passes one on. Mixed batches containing side
  // borders use the full vertex interface to keep a single copy of their pixel shader.
  ID3D11VertexShader* vs = nullptr;
  ID3D11VertexShader* vs_plain = nullptr;
  ID3D11PixelShader* ps = nullptr;
  ID3D11PixelShader* ps_effects = nullptr;
  ID3D11PixelShader* ps_side_border = nullptr;
  ID3D11PixelShader* ps_plain = nullptr;
  ID3D11InputLayout* layout = nullptr;
  ID3D11Buffer* frame_cb = nullptr;
  ID3D11SamplerState* sampler = nullptr;
  ID3D11BlendState* blend = nullptr;
  ID3D11RasterizerState* raster = nullptr;
  D3D11Texture dummy[2] = {};  // 1x1 zero R8 and RGBA8, bound for batches without that texture
  String name, device_name;
  bool software = false;  // WARP (the Microsoft Basic Render Driver)
  bool prefer_shared_layers = false;
  Timings timings;
  D3D11Layer first_layer;

  ~D3D11Device() {
    d3d11_free_layer(first_layer);
    for (D3D11Texture& t : dummy) {
      release(t.srv);
      release(t.tex);
    }
    release(raster);
    release(blend);
    release(sampler);
    release(frame_cb);
    release(layout);
    release(ps_plain);
    release(ps_effects);
    release(ps_side_border);
    release(ps);
    release(vs_plain);
    release(vs);
    release(factory);
    if (ctx) ctx->ClearState();
    release(ctx1);
    release(ctx);
    release(device);
    release(d12);
  }

  // D3D11Options::removable: a Direct3D 12 device (on adapter, else WARP or the default adapter)
  // and the Direct3D 11 device over it.
  HRESULT create_on12(IDXGIAdapter1* adapter, bool warp, UINT flags, const D3D_FEATURE_LEVEL* levels, UINT nlevels,
                      D3D_FEATURE_LEVEL* level) {
    HMODULE d12_dll = LoadLibraryW(L"d3d12.dll");
    auto create12 = d12_dll ? (PFN_D3D12_CREATE_DEVICE)(void*)GetProcAddress(d12_dll, "D3D12CreateDevice") : nullptr;
    auto create11 = (PFN_D3D11ON12_CREATE_DEVICE)(void*)GetProcAddress(dll, "D3D11On12CreateDevice");
    if (!create12 || !create11) return E_NOTIMPL;
    IUnknown* on = adapter;
    IDXGIAdapter* warp_adapter = nullptr;
    if (!adapter && warp) {
      using PfnCreateFactory = HRESULT(WINAPI*)(REFIID, void**);
      auto create_factory = (PfnCreateFactory)(void*)GetProcAddress(LoadLibraryW(L"dxgi.dll"), "CreateDXGIFactory1");
      IDXGIFactory4* f4 = nullptr;
      HRESULT hr = create_factory ? create_factory(__uuidof(IDXGIFactory4), (void**)&f4) : E_NOTIMPL;
      if (SUCCEEDED(hr)) hr = f4->EnumWarpAdapter(__uuidof(IDXGIAdapter), (void**)&warp_adapter);
      release(f4);
      if (FAILED(hr)) return hr;
      on = warp_adapter;
    }
    HRESULT hr = create12(on, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), (void**)&d12);
    release(warp_adapter);
    ID3D12CommandQueue* queue = nullptr;
    if (SUCCEEDED(hr)) {
      D3D12_COMMAND_QUEUE_DESC qd = {};
      qd.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
      hr = d12->CreateCommandQueue(&qd, __uuidof(ID3D12CommandQueue), (void**)&queue);
    }
    IUnknown* queues[] = {queue};
    if (SUCCEEDED(hr)) hr = create11(d12, flags, levels, nlevels, queues, 1, 0, &device, &ctx, level);
    release(queue);  // the device keeps it
    if (FAILED(hr)) release(d12);
    return hr;
  }

  // Textures start zeroed: the GPU clears them (cheaper than uploading zeros).
  HRESULT create_texture(i32 w, i32 h, TexFormat format, D3D11Texture* out) {
    *out = {nullptr, nullptr, w, h, format};
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)w;
    td.Height = (UINT)h;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = format == TexFormat::R8 ? DXGI_FORMAT_R8_UNORM : DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    HRESULT hr = device->CreateTexture2D(&td, nullptr, &out->tex);
    if (SUCCEEDED(hr)) hr = device->CreateShaderResourceView(out->tex, nullptr, &out->srv);
    ID3D11RenderTargetView* rt = nullptr;
    if (SUCCEEDED(hr)) hr = device->CreateRenderTargetView(out->tex, nullptr, &rt);
    if (SUCCEEDED(hr)) {
      const f32 zero[4] = {};
      ctx->ClearRenderTargetView(rt, zero);
      rt->Release();
    } else {
      release(out->srv);
      release(out->tex);
    }
    return hr;
  }

  bool init(const D3D11Options& opt, String* err) {
    timings.t = time_ns();
    dll = LoadLibraryW(L"d3d11.dll");
    auto create = dll ? (PFN_D3D11_CREATE_DEVICE)(void*)GetProcAddress(dll, "D3D11CreateDevice") : nullptr;
    if (!create) {
      err->append("d3d11.dll is not available");
      return false;
    }
    timings.mark("load d3d11");

    // An explicit adapter comes from a DXGI factory (dxgi.dll is loaded by d3d11.dll anyway).
    IDXGIAdapter1* chosen = nullptr;
    if (opt.adapter >= 0 && !opt.warp) {
      using PfnCreateFactory = HRESULT(WINAPI*)(REFIID, void**);
      HMODULE dxgi_dll = LoadLibraryW(L"dxgi.dll");
      auto create_factory = dxgi_dll ? (PfnCreateFactory)(void*)GetProcAddress(dxgi_dll, "CreateDXGIFactory1") : nullptr;
      IDXGIFactory1* f1 = nullptr;
      HRESULT hr = create_factory ? create_factory(__uuidof(IDXGIFactory1), (void**)&f1) : E_FAIL;
      if (SUCCEEDED(hr)) hr = f1->EnumAdapters1((UINT)opt.adapter, &chosen);
      release(f1);
      if (FAILED(hr)) {
        err->appendf("no DXGI adapter %d", opt.adapter);
        return false;
      }
    }

    static const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                               D3D_FEATURE_LEVEL_10_0};
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | (opt.debug ? D3D11_CREATE_DEVICE_DEBUG : 0) |
                 (opt.driver_threads ? 0 : D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS);
    bool warp = opt.warp;
    D3D_FEATURE_LEVEL level = {};
    HRESULT hr = E_FAIL;
    for (;;) {
      D3D_DRIVER_TYPE type = chosen ? D3D_DRIVER_TYPE_UNKNOWN : (warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE);
      if (opt.removable) hr = create_on12(chosen, warp, flags, levels, (UINT)IW_COUNT(levels), &level);
      else hr = create(chosen, type, nullptr, flags, levels, (UINT)IW_COUNT(levels), D3D11_SDK_VERSION, &device, &level, &ctx);
      if (SUCCEEDED(hr)) break;
      if (flags & D3D11_CREATE_DEVICE_DEBUG) flags &= ~(UINT)D3D11_CREATE_DEVICE_DEBUG;  // debug layer not installed
      else if (!warp && !chosen) warp = true;  // no usable GPU driver: software rasterizer
      else break;
    }
    release(chosen);
    if (failed(hr, err, "D3D11CreateDevice")) return false;
    timings.mark("D3D11CreateDevice");

    if (failed(ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&ctx1), err, "ID3D11DeviceContext1")) return false;
    IDXGIDevice* dxgi = nullptr;
    IDXGIAdapter* adapter = nullptr;
    DXGI_ADAPTER_DESC ad = {};
    hr = device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi);
    if (SUCCEEDED(hr)) hr = dxgi->GetAdapter(&adapter);
    if (SUCCEEDED(hr)) hr = adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory);
    if (SUCCEEDED(hr)) adapter->GetDesc(&ad);
    release(adapter);
    release(dxgi);
    if (failed(hr, err, "DXGI factory")) return false;
    append_wide(device_name, ad.Description);
    software = warp || find(device_name.str(), Str("Basic Render")) >= 0;
    // Measured on Iris Xe 8086:A7A1 (driver 32.0.101.7088): 1.834 MiB saved, pixels identical (#251).
    // Assumed for other Intel adapters, which share the driver's allocator; a rejected descriptor
    // falls back to ordinary allocation, so the risk is memory only, never correctness.
    prefer_shared_layers = !d12 && !software && ad.VendorId == 0x8086;
    name.appendf("Direct3D 11%s (feature level %d_%d)", warp ? " WARP" : "", ((int)level >> 12) & 0xF,
                 ((int)level >> 8) & 0xF);

    if (failed(device->CreateVertexShader(kQuadVS, sizeof kQuadVS, nullptr, &vs), err, "CreateVertexShader") ||
        failed(device->CreateVertexShader(kQuadVSPlain, sizeof kQuadVSPlain, nullptr, &vs_plain), err, "CreateVertexShader") ||
        failed(device->CreatePixelShader(kQuadPS, sizeof kQuadPS, nullptr, &ps), err, "CreatePixelShader") ||
        failed(device->CreatePixelShader(kQuadPSSideBorder, sizeof kQuadPSSideBorder, nullptr, &ps_side_border), err, "CreatePixelShader") ||
        failed(device->CreatePixelShader(kQuadPSEffects, sizeof kQuadPSEffects, nullptr, &ps_effects), err, "CreatePixelShader") ||
        failed(device->CreatePixelShader(kQuadPSPlain, sizeof kQuadPSPlain, nullptr, &ps_plain), err, "CreatePixelShader"))
      return false;
    // One instance per Quad (48 bytes); the vertex shader expands it with SV_VertexID.
    static const D3D11_INPUT_ELEMENT_DESC elements[] = {
        {"RECT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(Quad, x0), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"UV", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, offsetof(Quad, u0), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"COLOR", 0, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(Quad, color), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"COLOR", 1, DXGI_FORMAT_R8G8B8A8_UNORM, 0, offsetof(Quad, border_color), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"RADIUS", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, offsetof(Quad, radius), D3D11_INPUT_PER_INSTANCE_DATA, 1},
        {"PARAMS", 0, DXGI_FORMAT_R16G16B16A16_UINT, 0, offsetof(Quad, border), D3D11_INPUT_PER_INSTANCE_DATA, 1},
    };
    if (failed(device->CreateInputLayout(elements, (UINT)IW_COUNT(elements), kQuadVS, sizeof kQuadVS, &layout), err,
               "CreateInputLayout"))
      return false;

    D3D11_BUFFER_DESC cb = {};
    cb.ByteWidth = 16;
    cb.Usage = D3D11_USAGE_DEFAULT;
    cb.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sd = {};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sd.MaxLOD = D3D11_FLOAT32_MAX;
    D3D11_BLEND_DESC bd = {};
    D3D11_RENDER_TARGET_BLEND_DESC& rb = bd.RenderTarget[0];
    rb.BlendEnable = TRUE;  // premultiplied alpha
    rb.SrcBlend = rb.SrcBlendAlpha = D3D11_BLEND_ONE;
    rb.DestBlend = rb.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    rb.BlendOp = rb.BlendOpAlpha = D3D11_BLEND_OP_ADD;
    rb.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_RASTERIZER_DESC rd = {};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.DepthClipEnable = TRUE;
    rd.ScissorEnable = TRUE;
    if (failed(device->CreateBuffer(&cb, nullptr, &frame_cb), err, "CreateBuffer (constants)") ||
        failed(device->CreateSamplerState(&sd, &sampler), err, "CreateSamplerState") ||
        failed(device->CreateBlendState(&bd, &blend), err, "CreateBlendState") ||
        failed(device->CreateRasterizerState(&rd, &raster), err, "CreateRasterizerState") ||
        failed(create_texture(1, 1, TexFormat::R8, &dummy[0]), err, "CreateTexture2D") ||
        failed(create_texture(1, 1, TexFormat::RGBA8, &dummy[1]), err, "CreateTexture2D"))
      return false;
    timings.mark("pipeline");
    return true;
  }
};

D3D11Device* d3d11_create_device(const D3D11Options& options, String* err) {
  D3D11Device* d = heap_new<D3D11Device>();
  if (!d->init(options, err)) {
    heap_delete(d);
    return nullptr;
  }
  return d;
}

void d3d11_destroy_device(D3D11Device* device) { heap_delete(device); }

void surface_detail::warm_layer(D3D11Device* device, V2i size) {
  D3D11Layer& l = device->first_layer;
  l.w = (i32)align_up((usize)size.x, kLayerStep);
  l.h = (i32)align_up((usize)size.y, kLayerStep);
  d3d11_create_layer(device->device, l, device->prefer_shared_layers);  // best effort; normal acquire retries
}

// Waits at most ms for the swap chain's frame latency semaphore (a count per frame it can take):
// true only once the count is taken. An APC run on the thread meanwhile (the wait is alertable)
// does not end the wait early; the time running out does (false: the count is left for later).
bool d3d11_wait_display(HANDLE waitable, u32 ms) {
  u64 end = time_ns() + (u64)ms * 1000000;
  for (;;) {
    u64 now = time_ns();
    DWORD left = now >= end ? 0 : (DWORD)((end - now + 999999) / 1000000);
    DWORD r = WaitForSingleObjectEx(waitable, left, TRUE);
    if (r == WAIT_OBJECT_0) return true;
    if (r != WAIT_IO_COMPLETION) return false;
  }
}

namespace {

struct D3D11Backend final : Backend {
  D3D11Device* d = nullptr;  // owned
  HWND hwnd = nullptr;
  IDXGISwapChain1* swap = nullptr;
  UINT swap_flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;  // every ResizeBuffers repeats them
  bool tearing = false;               // presents without vsync never wait (DXGI_PRESENT_ALLOW_TEARING)
  HANDLE waitable = nullptr;          // signaled when the swap chain can take another frame
  ID3D11Texture2D* target = nullptr;  // offscreen canvas (no window)
  ID3D11RenderTargetView* rtv = nullptr;
  V2i size, buffers;  // drawable size, size of the swap chain buffers (or offscreen canvas)
  ID3D11Buffer* quad_buf = nullptr;
  u32 quad_cap = 0;
  // RGBA32F texels for the shaders: clip entries (four texels each) and gradients (eleven).
  struct TexelBuffer {
    ID3D11Buffer* buf = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;
    u32 cap = 0;  // texels
  };
  TexelBuffer clips, gradients;
  f32 cb_frame[4] = {};  // what the frame constants hold (scale and origin of the bound target)
  Array<D3D11Texture> textures;  // handle = index + 1, tex null = free slot
  Array<u8> clip_flags, needs;  // batch_needs, reused every frame
  LayerPool<D3D11Layer> layers;
  FramePlan plan;
  // The target stack of a frame: the back buffer (or offscreen canvas), then open layers.
  struct Bound {
    ID3D11RenderTargetView* rtv;
    i32 w, h;   // target size
    V2i origin;  // device px of its top-left pixel
    u32 layer;  // layers index, kNoLayer for the canvas
  };
  Array<Bound> bound;
  struct Timer {
    ID3D11Query* disjoint;
    ID3D11Query* begin;
    ID3D11Query* end;
    bool pending;
  };
  Timer timers[4] = {};
  u32 timer_next = 0;
  ID3D11Query* idle_query = nullptr;
  ID3D11Texture2D* move_tex = nullptr;  // DrawList::move goes through it (the canvas' format)
  i32 move_w = 0, move_h = 0;
  bool vsync = true;
  bool waited = false;  // the waitable's count is taken for the next frame (wait_frame, or a frame not presented)
  UINT buffer_count = 2;
  bool lost = false;
  Stats st;
  Timings timings;

  ~D3D11Backend() override {
    for (D3D11Texture& t : textures) {
      release(t.srv);
      release(t.tex);
    }
    layers.clear(*this);
    for (Timer& t : timers) {
      release(t.disjoint);
      release(t.begin);
      release(t.end);
    }
    release(idle_query);
    release(move_tex);
    TexelBuffer* texel_buffers[] = {&clips, &gradients};
    for (TexelBuffer* b : texel_buffers) {
      release(b->srv);
      release(b->buf);
    }
    release(quad_buf);
    release(rtv);
    release(target);
    if (d && d->ctx) d->ctx->ClearState();
    release(swap);
    if (waitable) CloseHandle(waitable);
    heap_delete(d);
  }

  Str name() override { return d->name.str(); }
  Str device() override { return d->device_name.str(); }
  Slice<const Timing> init_timings() override { return {timings.items, timings.count}; }
  const Stats& stats() override { return st; }
  bool device_lost() override { return lost; }

  // The waitable is a semaphore: one wait per present, here or in render (again when this one
  // timed out: the display has not taken the frame). A frame that presented nothing (its upload
  // or Present1 failed) keeps the count it took: true at once, the display has nothing to take.
  bool wait_frame(u32 ms) override {
    if (!waitable || !vsync || waited || lost) return true;
    waited = d3d11_wait_display(waitable, ms);
    return waited;
  }

  GpuMemory memory() override {
    GpuMemory m;
    IDXGIDevice* dxgi = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIAdapter3* a3 = nullptr;
    if (SUCCEEDED(d->device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgi)) && SUCCEEDED(dxgi->GetAdapter(&adapter)) &&
        SUCCEEDED(adapter->QueryInterface(__uuidof(IDXGIAdapter3), (void**)&a3))) {
      DXGI_QUERY_VIDEO_MEMORY_INFO info = {};
      if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
        m.local = info.CurrentUsage;
        m.local_budget = info.Budget;
      }
      if (SUCCEEDED(a3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &info))) {
        m.non_local = info.CurrentUsage;
        m.non_local_budget = info.Budget;
      }
    }
    release(a3);
    release(adapter);
    release(dxgi);
    return m;
  }

  // Vsync on: two buffers, the lowest latency and memory. Off, when tearing is not available: a
  // third buffer, so rendering waits less for DWM to release the displayed one.
  void set_vsync(bool on) override {
    vsync = on;
    UINT count = on || tearing ? 2 : 3;
    if (!swap || lost || count == buffer_count) return;
    d->ctx->OMSetRenderTargets(0, nullptr, nullptr);
    release(rtv);
    HRESULT hr = swap->ResizeBuffers(count, (UINT)buffers.x, (UINT)buffers.y, DXGI_FORMAT_UNKNOWN, swap_flags);
    if (FAILED(hr)) {
      error(hr, "ResizeBuffers");
      return;
    }
    buffer_count = count;
    String err;
    if (!create_rtv(&err)) log_info("d3d11: %s", err.c_str());
  }

  // A removed device reports why with any of these (removed while working: an internal error).
  static bool removal(HRESULT hr) {
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET || hr == DXGI_ERROR_DEVICE_HUNG ||
           hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
  }

  void error(HRESULT hr, const char* what) {
    if (removal(hr)) {
      lost = true;
      log_info("d3d11: device lost in %s (hr 0x%08lx, reason 0x%08lx)", what, (unsigned long)hr,
               (unsigned long)d->device->GetDeviceRemovedReason());
    } else {
      log_info("d3d11: %s failed (hr 0x%08lx)", what, (unsigned long)hr);
    }
  }

  bool init(HWND window, String* err) {
    if (d->first_layer) {
      layers.adopt_first(d->first_layer, time_ns());
      st.layers = layers.count();
    }
    hwnd = window;
    timings = d->timings;
    timings.t = time_ns();
    D3D11_QUERY_DESC qd = {D3D11_QUERY_EVENT, 0};
    if (failed(d->device->CreateQuery(&qd, &idle_query), err, "CreateQuery")) return false;
    for (Timer& t : timers) {
      D3D11_QUERY_DESC dj = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, ts = {D3D11_QUERY_TIMESTAMP, 0};
      if (failed(d->device->CreateQuery(&dj, &t.disjoint), err, "CreateQuery") ||
          failed(d->device->CreateQuery(&ts, &t.begin), err, "CreateQuery") ||
          failed(d->device->CreateQuery(&ts, &t.end), err, "CreateQuery"))
        return false;
    }
    if (!hwnd) return true;  // offscreen: the canvas comes with the first resize

    RECT rc = {};
    GetClientRect(hwnd, &rc);
    V2i s = {max((i32)(rc.right - rc.left), 1), max((i32)(rc.bottom - rc.top), 1)};
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.Width = (UINT)s.x;
    sd.Height = (UINT)s.y;
    sd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    sd.SampleDesc.Count = 1;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.BufferCount = 2;
    sd.Scaling = DXGI_SCALING_NONE;  // live resizing shows old content unstretched until the next frame
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;  // keeps buffer contents: needed for dirty rects
    sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    // Without vsync a flip model window still waits for DWM to release a buffer (one frame per
    // refresh) unless the swap chain allows tearing (Windows 10 1607+ with a capable driver).
    IDXGIFactory5* f5 = nullptr;
    if (SUCCEEDED(d->factory->QueryInterface(__uuidof(IDXGIFactory5), (void**)&f5))) {
      BOOL allow = FALSE;
      tearing = SUCCEEDED(f5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allow, sizeof allow)) && allow;
      f5->Release();
    }
    if (tearing) swap_flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
    sd.Flags = swap_flags;
    if (failed(d->factory->CreateSwapChainForHwnd(d->device, hwnd, &sd, nullptr, nullptr, &swap), err,
               "CreateSwapChainForHwnd"))
      return false;
    d->factory->MakeWindowAssociation(hwnd, DXGI_MWA_NO_ALT_ENTER | DXGI_MWA_NO_WINDOW_CHANGES);
    IDXGISwapChain2* s2 = nullptr;
    if (SUCCEEDED(swap->QueryInterface(__uuidof(IDXGISwapChain2), (void**)&s2))) {
      s2->SetMaximumFrameLatency(1);  // a frame waits for at most one queued frame: lowest latency
      waitable = s2->GetFrameLatencyWaitableObject();
      s2->Release();
    }
    buffers = size = s;
    if (!create_rtv(err)) return false;
    timings.mark("swap chain");
    return true;
  }

  bool create_rtv(String* err) {
    ID3D11Texture2D* bb = nullptr;
    HRESULT hr = swap ? swap->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb) : S_OK;
    if (failed(hr, err, "GetBuffer")) return false;
    hr = d->device->CreateRenderTargetView(swap ? bb : target, nullptr, &rtv);
    release(bb);
    return !failed(hr, err, "CreateRenderTargetView");
  }

  D3D11Texture& tex(Texture h) {
    IW_CHECK(h && h <= textures.len && textures[h - 1].tex);
    return textures[h - 1];
  }

  Texture texture_create(i32 w, i32 h, TexFormat format) override {
    IW_CHECK(w > 0 && h > 0);
    D3D11Texture t;
    HRESULT hr = d->create_texture(w, h, format, &t);
    if (FAILED(hr)) {
      error(hr, "CreateTexture2D");
      return 0;
    }
    for (u32 i = 0; i < textures.len; i++) {
      if (!textures[i].tex) {
        textures[i] = t;
        return i + 1;
      }
    }
    textures.push(t);
    return textures.len;
  }

  void texture_update(Texture handle, RectI r, const void* pixels, i32 stride) override {
    if (lost || r.empty()) return;
    D3D11Texture& t = tex(handle);
    IW_CHECK(r.x0 >= 0 && r.y0 >= 0 && r.x1 <= t.w && r.y1 <= t.h && stride >= r.w());
    usize bpp = t.format == TexFormat::R8 ? 1 : 4;
    const u8* src = (const u8*)pixels;
    D3D11_BOX box = {(UINT)r.x0, (UINT)r.y0, 0, (UINT)r.x1, (UINT)r.y1, 1};
    d->ctx->UpdateSubresource(t.tex, 0, &box, src, (UINT)((usize)stride * bpp), 0);
  }

  void texture_destroy(Texture handle) override {
    if (!handle || handle > textures.len) return;  // a lost device can hand out empty slots
    D3D11Texture& t = textures[handle - 1];
    release(t.srv);
    release(t.tex);
    t = {};
  }

  // Buffers match the drawable size exactly: flip model presents without scaling.
  void resize(V2i s) override {
    size = {max(s.x, 0), max(s.y, 0)};
    if (lost || size.x == 0 || size.y == 0 || size == buffers) return;
    d->ctx->OMSetRenderTargets(0, nullptr, nullptr);
    release(rtv);
    String err;
    if (swap) {
      HRESULT hr = swap->ResizeBuffers(0, (UINT)size.x, (UINT)size.y, DXGI_FORMAT_UNKNOWN, swap_flags);
      if (FAILED(hr)) {
        error(hr, "ResizeBuffers");
        return;
      }
    } else {
      release(target);
      D3D11_TEXTURE2D_DESC td = {};
      td.Width = (UINT)size.x;
      td.Height = (UINT)size.y;
      td.MipLevels = 1;
      td.ArraySize = 1;
      td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
      td.SampleDesc.Count = 1;
      td.Usage = D3D11_USAGE_DEFAULT;
      td.BindFlags = D3D11_BIND_RENDER_TARGET;
      HRESULT hr = d->device->CreateTexture2D(&td, nullptr, &target);
      if (FAILED(hr)) {
        error(hr, "CreateTexture2D (canvas)");
        return;
      }
    }
    buffers = size;
    if (!create_rtv(&err)) log_info("d3d11: %s", err.c_str());
  }

  // Timer queries finish in order: read the oldest first, stop at the first one not ready.
  void poll_timers(bool wait) {
    for (u32 k = 0; k < IW_COUNT(timers); k++) {
      Timer& t = timers[(timer_next + k) % IW_COUNT(timers)];
      if (!t.pending) continue;
      D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj = {};
      HRESULT hr;
      while ((hr = d->ctx->GetData(t.disjoint, &dj, sizeof dj, wait ? 0 : D3D11_ASYNC_GETDATA_DONOTFLUSH)) == S_FALSE &&
             wait)
        SwitchToThread();
      if (hr != S_OK) break;
      UINT64 a = 0, b = 0;
      if (d->ctx->GetData(t.begin, &a, sizeof a, 0) == S_OK && d->ctx->GetData(t.end, &b, sizeof b, 0) == S_OK &&
          !dj.Disjoint && dj.Frequency)
        st.gpu_ms = (f64)(b - a) * 1000.0 / (f64)dj.Frequency;
      t.pending = false;
    }
  }

  // The frame's quads, then the plan's layer composites, the clips and the gradients.
  bool upload(const DrawList& dl) {
#ifdef IW_TEST_D3D11_FAIL
    if (IW_TEST_D3D11_FAIL(uploads)) return false;
#endif
    ID3D11DeviceContext* c = d->ctx;
    D3D11_MAPPED_SUBRESOURCE m;
    u32 total = dl.quads.len + plan.composites.len;
    if (total > quad_cap) {
      release(quad_buf);
      quad_cap = max(total + total / 2, 1024u);
      D3D11_BUFFER_DESC bd = {};
      bd.ByteWidth = quad_cap * (UINT)sizeof(Quad);
      bd.Usage = D3D11_USAGE_DYNAMIC;
      bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
      bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      HRESULT hr = d->device->CreateBuffer(&bd, nullptr, &quad_buf);
      if (FAILED(hr)) {
        quad_cap = 0;
        error(hr, "CreateBuffer (quads)");
        return false;
      }
    }
    if (total) {
      HRESULT hr = c->Map(quad_buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
      if (FAILED(hr)) {
        error(hr, "Map (quads)");
        return false;
      }
      if (dl.quads.len) memcpy(m.pData, dl.quads.data, dl.quads.len * sizeof(Quad));
      if (plan.composites.len)
        memcpy((Quad*)m.pData + dl.quads.len, plan.composites.data, plan.composites.len * sizeof(Quad));
      c->Unmap(quad_buf, 0);
    }
    if (!upload_texels(&clips, dl.clips.data, dl.clips.len * (u32)(sizeof(Clip) / 16), "clips")) return false;
    return dl.gradients.empty() ||
           upload_texels(&gradients, dl.gradients.data, dl.gradients.len * (u32)(sizeof(Gradient) / 16), "gradients");
  }

  // Fills b with n RGBA32F texels from data, growing it first when it is too small.
  bool upload_texels(TexelBuffer* b, const void* data, u32 n, const char* what) {
    if (n > b->cap) {
      release(b->srv);
      release(b->buf);
      b->cap = max(n * 2, 256u);
      D3D11_BUFFER_DESC bd = {};
      bd.ByteWidth = b->cap * 16;
      bd.Usage = D3D11_USAGE_DYNAMIC;
      bd.BindFlags = D3D11_BIND_SHADER_RESOURCE;
      bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
      D3D11_SHADER_RESOURCE_VIEW_DESC sv = {};
      sv.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
      sv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
      sv.Buffer.FirstElement = 0;
      sv.Buffer.NumElements = b->cap;
      HRESULT hr = d->device->CreateBuffer(&bd, nullptr, &b->buf);
      if (SUCCEEDED(hr)) hr = d->device->CreateShaderResourceView(b->buf, &sv, &b->srv);
      if (FAILED(hr)) {
        b->cap = 0;
        error(hr, what);
        return false;
      }
    }
    D3D11_MAPPED_SUBRESOURCE m;
    HRESULT hr = d->ctx->Map(b->buf, 0, D3D11_MAP_WRITE_DISCARD, 0, &m);
    if (FAILED(hr)) {
      error(hr, what);
      return false;
    }
    memcpy(m.pData, data, (usize)n * 16);
    d->ctx->Unmap(b->buf, 0);
    return true;
  }

  void layer_free(D3D11Layer& l) { d3d11_free_layer(l); }

  bool layer_create(D3D11Layer& l) {
    HRESULT hr = d3d11_create_layer(d->device, l, d->prefer_shared_layers);
    if (FAILED(hr)) {
      error(hr, "CreateTexture2D (layer)");
      return false;
    }
    return true;
  }

  void trim() override {
    if (st.layers) {
      layers.trim(*this, 0, 0);
      d->ctx->Flush();  // releases are deferred until the context flushes
    }
    st.layers = 0;
  }

  // A swap chain moves them on present (Present1's scroll rect: one copy DXGI makes anyway, and DWM
  // learns the scroll). Offscreen, only WARP: a GPU draws a scrolled list again faster than it copies
  // its pixels twice (Iris Xe: 0.07 ms drawing the gallery's list, 0.18 moving it).
  bool moves_pixels() override { return swap || d->software; }

  // DrawList::move: a copy within one resource must not overlap, so the pixels go through a
  // scratch texture (kept, grown in 256 px steps) and back, delta away.
  void move_pixels(const PixelMove& m) {
    RectI r = intersect(m.rect, {0, 0, size.x, size.y});
    i32 dx = m.delta.x, dy = m.delta.y;
    RectI src = intersect(r, {r.x0 - dx, r.y0 - dy, r.x1 - dx, r.y1 - dy});
    if (src.empty() || (dx == 0 && dy == 0)) return;
    ID3D11Resource* canvas = nullptr;
    rtv->GetResource(&canvas);
    if (!move_tex || move_w < src.w() || move_h < src.h()) {
      D3D11_TEXTURE2D_DESC td = {};
      ((ID3D11Texture2D*)canvas)->GetDesc(&td);
      release(move_tex);
      move_w = max(move_w, (i32)align_up((usize)src.w(), 256));
      move_h = max(move_h, (i32)align_up((usize)src.h(), 256));
      td.Width = (UINT)move_w;
      td.Height = (UINT)move_h;
      td.BindFlags = 0;
      td.MiscFlags = 0;
      HRESULT hr = d->device->CreateTexture2D(&td, nullptr, &move_tex);
      if (FAILED(hr)) {
        move_w = move_h = 0;
        canvas->Release();
        error(hr, "CreateTexture2D (move)");
        return;
      }
    }
    D3D11_BOX from = {(UINT)src.x0, (UINT)src.y0, 0, (UINT)src.x1, (UINT)src.y1, 1};
    d->ctx->CopySubresourceRegion(move_tex, 0, 0, 0, 0, canvas, 0, &from);
    D3D11_BOX back = {0, 0, 0, (UINT)src.w(), (UINT)src.h(), 1};
    d->ctx->CopySubresourceRegion(canvas, 0, (UINT)(src.x0 + dx), (UINT)(src.y0 + dy), 0, move_tex, 0, &back);
    canvas->Release();
  }

  // Makes b the render target: its viewport and frame constants (scale and origin).
  void bind_target(const Bound& b) {
    ID3D11DeviceContext* c = d->ctx;
    c->OMSetRenderTargets(1, &b.rtv, nullptr);
    D3D11_VIEWPORT vp = {0, 0, (f32)b.w, (f32)b.h, 0, 1};
    c->RSSetViewports(1, &vp);
    const f32 constants[4] = {2.0f / (f32)b.w, -2.0f / (f32)b.h, (f32)b.origin.x, (f32)b.origin.y};
    if (memcmp(constants, cb_frame, sizeof constants) != 0) {
      c->UpdateSubresource(d->frame_cb, 0, nullptr, constants, 0, 0);
      memcpy(cb_frame, constants, sizeof constants);
    }
  }

  // A large opaque, pixel-aligned background is a hardware fill. Only inspect the first quad
  // on full repaints: no search or extra draw calls in scrolling and small damage batches.
  bool clear_background(const Quad& q) {
    if (q.kind != QuadRect || q.clip || q.color.a != 255 || q.v0 || q.border || q.softness ||
        (q.radius[0] | q.radius[1] | q.radius[2] | q.radius[3])) return false;
    if (floorf(q.x0) != q.x0 || floorf(q.y0) != q.y0 || floorf(q.x1) != q.x1 || floorf(q.y1) != q.y1) return false;
    Rect r = intersect(Rect{q.x0, q.y0, q.x1, q.y1}, {0, 0, (f32)size.x, (f32)size.y});
    if (r.empty() || r.w() * r.h() < 65536) return false;  // small rects are cheaper in the existing batch
    const D3D11_RECT box = {(LONG)r.x0, (LONG)r.y0, (LONG)r.x1, (LONG)r.y1};
    const f32 color[4] = {q.color.r / 255.0f, q.color.g / 255.0f, q.color.b / 255.0f, 1};
    d->ctx1->ClearView(rtv, color, &box, 1);
    return true;
  }

  void render(const DrawList& dl) override {
    if (lost || !rtv || !(size == buffers)) return;
    RectI rects[kMaxDamageRects];
    u32 n = merge_damage(dl.damage.slice(), {0, 0, size.x, size.y}, rects, kMaxDamageRects);
    if (n == 0) return;
    IW_ASSERT(dl.clips.len > 0 && dl.batches.len > 0);
    u64 wait_start = time_ns();
    // Vsync on: wait for the swap chain to take a frame (latency 1), unless wait_frame did already
    // (a render thread waits after its present). Off: render unthrottled, the newest frame replaces
    // a queued one. held: this frame has the waitable's count (a wait timed out has not).
    bool held = waited || (waitable && vsync && d3d11_wait_display(waitable, 1000));
    waited = false;
    f64 wait_ms = ms_since(wait_start);

    u64 t0 = time_ns();
    // A removed device (driver update, reset) is reported here, before drawing into it: Present1
    // would report it too, but an offscreen canvas has none, and some calls keep succeeding.
    HRESULT removed = d->device->GetDeviceRemovedReason();
    if (FAILED(removed)) {  // whatever the reason, the device is gone
      lost = true;
      log_info("d3d11: device lost (reason 0x%08lx)", (unsigned long)removed);
      return;
    }
    poll_timers(false);
    ID3D11DeviceContext* c = d->ctx;
    plan_frame(dl, rects, n, &plan);
    layers.trim(*this, t0);
    if (!upload(dl)) {
      waited = held;  // nothing presented: no signal gives the count back, the next frame has it
      return;
    }
    Timer& timer = timers[timer_next];
    bool timed = !timer.pending;

    // A swap chain's move happens on present: DXGI fills the scroll rect from the last frame,
    // except under the dirty rects (drawn now, they take priority). Offscreen it is copied now.
    RectI moved = intersect(dl.move.rect, {0, 0, size.x, size.y});
    V2i dv = dl.move.delta;
    RectI scroll = intersect(moved, {moved.x0 + dv.x, moved.y0 + dv.y, moved.x1 + dv.x, moved.y1 + dv.y});  // lands
    bool scrolls = swap && !scroll.empty() && !(dv == V2i{0, 0});
    if (!swap) move_pixels(dl.move);
    // The dirty rects are the damage only: DXGI does not carry the last frame under them, so a
    // move's rect (drawn only where damaged) is never one. A move by 0 px keeps its pixels.
    D3D11_RECT drects[kMaxDamageRects];
    u64 damage_px = 0;
    for (u32 i = 0; i < n; i++) {
      drects[i] = {rects[i].x0, rects[i].y0, rects[i].x1, rects[i].y1};
      damage_px += (u64)rects[i].area();
    }
    f32 a = (f32)dl.clear.a / 255.0f;
    const f32 clear[4] = {(f32)dl.clear.r / 255.0f * a, (f32)dl.clear.g / 255.0f * a, (f32)dl.clear.b / 255.0f * a, a};
    d->ctx1->ClearView(rtv, clear, drects, n);
    // After the first write to the back buffer: GPU time excludes waiting for DWM to release it.
    if (timed) {
      c->Begin(timer.disjoint);
      c->End(timer.begin);
    }

    UINT stride = sizeof(Quad), offset = 0;
    bound.clear();
    bound.push({rtv, size.x, size.y, {0, 0}, kNoLayer});
    bind_target(bound.last());
    c->OMSetBlendState(d->blend, nullptr, 0xFFFFFFFF);
    c->RSSetState(d->raster);
    c->IASetInputLayout(d->layout);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c->IASetVertexBuffers(0, 1, &quad_buf, &stride, &offset);
    c->VSSetConstantBuffers(0, 1, &d->frame_cb);
    c->PSSetConstantBuffers(0, 1, &d->frame_cb);  // the target's origin
    c->PSSetSamplers(0, 1, &d->sampler);
    batch_needs(dl, &clip_flags, &needs);
    ID3D11VertexShader* bound_vs = nullptr;
    ID3D11PixelShader* bound_ps = nullptr;
    auto shaders = [&](ID3D11VertexShader* vs, ID3D11PixelShader* ps) {
      if (vs != bound_vs) c->VSSetShader(bound_vs = vs, nullptr, 0);
      if (ps != bound_ps) c->PSSetShader(bound_ps = ps, nullptr, 0);
    };

    // Scissor rects of a region set, in the bound target's pixels.
    D3D11_RECT srects[kMaxDamageRects];
    auto scissors = [&](const RegionSet& set) {
      V2i o = bound.last().origin;
      for (u32 i = 0; i < set.count; i++) {
        const RectI& r = plan.rects[set.first + i];
        srects[i] = {r.x0 - o.x, r.y0 - o.y, r.x1 - o.x, r.y1 - o.y};
      }
    };

    // Batch outer, region rect inner: the rects are disjoint, so every pixel still sees the quads
    // in list order.
    u32 batches = 0, draws = 0;
    const bool full = n == 1 && rects[0] == RectI{0, 0, size.x, size.y};
    for (const DrawStep& step : plan.steps) {
      const RegionSet& set = plan.sets[step.set];
      if (step.kind == StepBatches) {
        scissors(set);
        for (u32 b = step.a; b < step.b; b++) {
          const Batch& batch = dl.batches[b];
          u32 first = batch.first;
          u32 end = b + 1 < dl.batches.len ? dl.batches[b + 1].first : dl.quads.len;
          if (end <= first) continue;
          if (!first && full && !step.set && clear_background(dl.quads[0])) {
            ++first;
            if (first == end) continue;
          }
          QuadShader variant = quad_shader(needs[b]);
          if (variant == ShaderSideBorder) shaders(d->vs, d->ps_side_border);
          else if (variant == ShaderTransform) shaders(d->vs, d->ps);
          else shaders(d->vs_plain, variant == ShaderEffects ? d->ps_effects : d->ps_plain);
          ID3D11ShaderResourceView* srvs[4] = {batch.gray ? tex(batch.gray).srv : d->dummy[0].srv,
                                               batch.image ? tex(batch.image).srv : d->dummy[1].srv, clips.srv,
                                               gradients.srv};
          c->VSSetShaderResources(0, 3, srvs);  // the vertex shader reads texture sizes and clips
          c->PSSetShaderResources(0, 4, srvs);  // and the pixel shader gradients (t3; t2 unused)
          for (u32 i = 0; i < set.count; i++) {
            c->RSSetScissorRects(1, &srects[i]);
            c->DrawInstanced(4, end - first, 0, first);
          }
          batches++;
          draws += set.count;
        }
      } else if (step.kind == StepLayerBegin) {
        u32 li = layers.acquire(*this, set.bounds.w(), set.bounds.h(), t0);
        if (li == kNoLayer) {
          IW_CHECK(lost);  // out of video memory is fatal; a lost device is recreated by the app
          break;
        }
        const D3D11Layer& l = layers[li];
        bound.push({l.rtv, l.w, l.h, {set.bounds.x0, set.bounds.y0}, li});
        bind_target(bound.last());
        scissors(set);
        const f32 transparent[4] = {};
        d->ctx1->ClearView(l.rtv, transparent, srects, set.count);
      } else {
        // The layer over the enclosing target: its texels at whole pixels (exact), times the opacity.
        Bound layer = bound.last();
        bound.pop();
        bind_target(bound.last());
        shaders(d->vs_plain, d->ps_plain);
        ID3D11ShaderResourceView* srvs[3] = {d->dummy[0].srv, layers[layer.layer].srv, clips.srv};
        c->VSSetShaderResources(0, 3, srvs);
        c->PSSetShaderResources(0, 3, srvs);
        scissors(set);
        for (u32 i = 0; i < set.count; i++) {
          c->RSSetScissorRects(1, &srects[i]);
          c->DrawInstanced(4, 1, 0, dl.quads.len + step.b);
        }
        draws += set.count;
        // Unbound before the target can be drawn into again (a later layer may take it).
        ID3D11ShaderResourceView* none = d->dummy[1].srv;
        c->VSSetShaderResources(1, 1, &none);
        c->PSSetShaderResources(1, 1, &none);
        layers.release(layer.layer);
      }
    }
    if (timed) {
      c->End(timer.end);
      c->End(timer.disjoint);
      timer.pending = true;
      timer_next = (timer_next + 1) % IW_COUNT(timers);
    }
    st.cpu_ms = ms_since(t0);

    u64 t1 = time_ns();
    if (swap && !lost) {
      // Dirty rects tell DWM what changed and make DXGI carry the rest of the last frame forward.
      DXGI_PRESENT_PARAMETERS pp = {};
      RECT scroll_rect = {scroll.x0, scroll.y0, scroll.x1, scroll.y1};
      POINT scroll_by = {dl.move.delta.x, dl.move.delta.y};
      if (!full) {
        pp.DirtyRectsCount = n;
        pp.pDirtyRects = drects;
        if (scrolls) {
          pp.pScrollRect = &scroll_rect;
          pp.pScrollOffset = &scroll_by;
        }
      }
      // DXGI_STATUS_OCCLUDED is a success code: a flip model frame is still presented.
      HRESULT hr;
#ifdef IW_TEST_D3D11_FAIL
      if (IW_TEST_D3D11_FAIL(presents)) hr = E_OUTOFMEMORY;
      else
#endif
        hr = swap->Present1(vsync ? 1 : 0, !vsync && tearing ? DXGI_PRESENT_ALLOW_TEARING : 0, &pp);
      if (FAILED(hr)) {
        error(hr, "Present1");
        waited = held;  // likewise: the display got no frame
      }
#ifdef IW_TEST_D3D11_PRESENTED
      if (SUCCEEDED(hr)) IW_TEST_D3D11_PRESENTED();
#endif
    }
    st.swap_ms = wait_ms + ms_since(t1);
    st.quads = dl.quads.len;
    st.batches = batches;
    st.draw_calls = draws;
    st.damage_rects = n;
    st.damage_px = damage_px;
    st.layers = layers.count();
  }

  // Offscreen canvases only: a swap chain's latest frame is not readable after present.
  bool read_pixels(RectI r, u8* rgba) override {
    if (!target || lost || r.empty() || r.x0 < 0 || r.y0 < 0 || r.x1 > size.x || r.y1 > size.y) return false;
    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)r.w();
    td.Height = (UINT)r.h();
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_STAGING;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    ID3D11Texture2D* staging = nullptr;
    HRESULT hr = d->device->CreateTexture2D(&td, nullptr, &staging);
    if (FAILED(hr)) {
      error(hr, "CreateTexture2D (read)");
      return false;
    }
    D3D11_BOX box = {(UINT)r.x0, (UINT)r.y0, 0, (UINT)r.x1, (UINT)r.y1, 1};
    d->ctx->CopySubresourceRegion(staging, 0, 0, 0, 0, target, 0, &box);
    D3D11_MAPPED_SUBRESOURCE m;
    hr = d->ctx->Map(staging, 0, D3D11_MAP_READ, 0, &m);
    bool ok = SUCCEEDED(hr);
    if (!ok) error(hr, "Map (read)");
    if (ok) {
      usize row = (usize)r.w() * 4;
      for (i32 y = 0; y < r.h(); y++) memcpy(rgba + (usize)y * row, (const u8*)m.pData + (usize)y * m.RowPitch, row);
      d->ctx->Unmap(staging, 0);
    }
    staging->Release();
    return ok;
  }

  void finish() override {
    if (lost) return;
    d->ctx->End(idle_query);
    BOOL done = FALSE;
    while (d->ctx->GetData(idle_query, &done, sizeof done, 0) == S_FALSE) SwitchToThread();
    poll_timers(true);
  }
};

}  // namespace

Backend* create_d3d11_backend(D3D11Device* device, void* native_window, String* err) {
  D3D11Backend* b = heap_new<D3D11Backend>();
  b->d = device;
  if (!b->init((HWND)native_window, err)) {
    heap_delete(b);  // destroys the device too
    return nullptr;
  }
  return b;
}

bool d3d11_remove_device(Backend* b) {
  ID3D12Device* d12 = static_cast<D3D11Backend*>(b)->d->d12;
  ID3D12Device5* d5 = nullptr;
  if (!d12 || FAILED(d12->QueryInterface(__uuidof(ID3D12Device5), (void**)&d5))) return false;
  d5->RemoveDevice();
  d5->Release();
  return true;
}

}  // namespace iw::gpu
