// gpu (Linux GLX): deterministic tests for GLX extension token checks, WSL d3d12 driver selection,
// and DXCore hardware-adapter probing / library lifecycle. Included after gpu/gl_context_glx.cpp.
#include "test.h"

namespace iw::test_gpu_glx {

namespace d = gpu::glx_detail;

static bool guid_eq(const d::DxGuid& a, const d::DxGuid& b) {
  if (a.d1 != b.d1 || a.d2 != b.d2 || a.d3 != b.d3) return false;
  for (u32 i = 0; i < 8; i++)
    if (a.d4[i] != b.d4[i]) return false;
  return true;
}

TEST(gpu_glx_extension_matching) {
  EXPECT(!d::has_extension(nullptr, "GLX_ARB_create_context"));
  EXPECT(!d::has_extension("", "GLX_ARB_create_context"));
  EXPECT(!d::has_extension("GLX_ARB_create_context", nullptr));
  EXPECT(!d::has_extension("GLX_ARB_create_context", ""));

  // Exact space-delimited tokens only: prefixes and suffixes must not match.
  EXPECT(d::has_extension("GLX_ARB_create_context", "GLX_ARB_create_context"));
  EXPECT(d::has_extension("  GLX_ARB_create_context  ", "GLX_ARB_create_context"));
  EXPECT(d::has_extension("GLX_A   GLX_ARB_create_context   GLX_B", "GLX_ARB_create_context"));
  EXPECT(!d::has_extension("GLX_ARB_create_context_profile", "GLX_ARB_create_context"));
  EXPECT(!d::has_extension("GLX_ARB_create_context_no_error", "GLX_ARB_create_context"));
  EXPECT(!d::has_extension("X_GLX_ARB_create_context", "GLX_ARB_create_context"));

  // Failed-drisw screens omit GLX_ARB_create_context and GLX_ARB_create_context_profile.
  const char* failed_drisw =
      "GLX_ARB_fbconfig_float GLX_ARB_framebuffer_sRGB GLX_ARB_get_proc_address GLX_SGIX_fbconfig GLX_SGIX_pbuffer";
  EXPECT(!d::can_create_core_context(nullptr));
  EXPECT(!d::can_create_core_context(""));
  EXPECT(!d::can_create_core_context(failed_drisw));
  EXPECT(!d::can_create_core_context("GLX_ARB_create_context"));
  EXPECT(!d::can_create_core_context("GLX_ARB_create_context_profile"));
  EXPECT(!d::can_create_core_context("GLX_ARB_create_context_profile GLX_ARB_create_context_no_error"));
  EXPECT(d::can_create_core_context("GLX_ARB_create_context GLX_ARB_create_context_profile"));
  EXPECT(d::can_create_core_context(
      "GLX_ARB_context_flush_control GLX_ARB_create_context GLX_ARB_create_context_profile GLX_MESA_query_renderer"));
}

static u32 g_probe_calls = 0;
static bool g_probe_result = false;
static bool fake_probe() {
  g_probe_calls++;
  return g_probe_result;
}

TEST(gpu_glx_wsl_d3d12_selection) {
  // ASan and explicit GALLIUM_DRIVER values bypass the probe completely.
  g_probe_calls = 0;
  g_probe_result = true;
  EXPECT(!d::should_prefer_wsl_d3d12(true, nullptr, fake_probe));
  EXPECT_EQ(g_probe_calls, 0u);
  EXPECT(!d::should_prefer_wsl_d3d12(false, "llvmpipe", fake_probe));
  EXPECT(!d::should_prefer_wsl_d3d12(false, "d3d12", fake_probe));
  EXPECT(!d::should_prefer_wsl_d3d12(false, "", fake_probe));
  EXPECT_EQ(g_probe_calls, 0u);
  EXPECT(!d::should_prefer_wsl_d3d12(false, nullptr, nullptr));

  // Unset driver outside ASan follows the hardware adapter probe.
  g_probe_calls = 0;
  g_probe_result = false;
  EXPECT(!d::should_prefer_wsl_d3d12(false, nullptr, fake_probe));
  EXPECT_EQ(g_probe_calls, 1u);

  g_probe_calls = 0;
  g_probe_result = true;
  EXPECT(d::should_prefer_wsl_d3d12(false, nullptr, fake_probe));
  EXPECT_EQ(g_probe_calls, 1u);
}

namespace {

struct FakeAdapterSpec {
  i32 get_adapter_hr = 0;
  i32 get_property_hr = 0;
  u8 is_hardware = 0;
};

struct FakeDxState {
  i32 factory_hr = 0;
  i32 list_hr = 0;
  const FakeAdapterSpec* adapters = nullptr;
  u32 adapter_count = 0;
  i32 factory_refs = 0;
  i32 list_refs = 0;
  i32 adapter_refs = 0;
  u32 adapters_checked = 0;
  bool bad_args = false;
};

FakeDxState* g_dx = nullptr;

struct FakeAdapterObj {
  d::DxAdapter base;
  u32 index;
};

u32 fake_adapter_release(d::DxAdapter*) {
  g_dx->adapter_refs--;
  return 0;
}

i32 fake_adapter_get_property(d::DxAdapter* self, u32 property, usize size, void* data) {
  auto* a = (FakeAdapterObj*)self;
  if (property != d::kPropIsHardware || size != 1 || !data) {
    g_dx->bad_args = true;
    return -1;
  }
  g_dx->adapters_checked++;
  const FakeAdapterSpec& spec = g_dx->adapters[a->index];
  if (spec.get_property_hr < 0) return spec.get_property_hr;
  *(u8*)data = spec.is_hardware;
  return 0;
}

const d::DxAdapterVtbl kFakeAdapterVtbl = {
    nullptr, nullptr, fake_adapter_release, nullptr, nullptr, nullptr, fake_adapter_get_property,
};
FakeAdapterObj g_fake_adapters[4];

u32 fake_list_release(d::DxAdapterList*) {
  g_dx->list_refs--;
  return 0;
}

i32 fake_list_get_adapter(d::DxAdapterList*, u32 index, const d::DxGuid* riid, void** out) {
  if (!riid || !guid_eq(*riid, d::kIidDxCoreAdapter) || !out || index >= g_dx->adapter_count) {
    g_dx->bad_args = true;
    return -1;
  }
  if (g_dx->adapters[index].get_adapter_hr < 0) return g_dx->adapters[index].get_adapter_hr;
  g_fake_adapters[index] = {{&kFakeAdapterVtbl}, index};
  g_dx->adapter_refs++;
  *out = &g_fake_adapters[index].base;
  return 0;
}

u32 fake_list_get_adapter_count(d::DxAdapterList*) { return g_dx->adapter_count; }

const d::DxAdapterListVtbl kFakeListVtbl = {
    nullptr, nullptr, fake_list_release, fake_list_get_adapter, fake_list_get_adapter_count,
};
d::DxAdapterList g_fake_list = {&kFakeListVtbl};

u32 fake_factory_release(d::DxFactory*) {
  g_dx->factory_refs--;
  return 0;
}

i32 fake_factory_create_list(d::DxFactory*, u32 num_attributes, const d::DxGuid* attributes, const d::DxGuid* riid, void** out) {
  if (num_attributes != 1 || !attributes || !guid_eq(attributes[0], d::kAttrD3D12Graphics) || !riid ||
      !guid_eq(*riid, d::kIidDxCoreAdapterList) || !out) {
    g_dx->bad_args = true;
    return -1;
  }
  if (g_dx->list_hr < 0) return g_dx->list_hr;
  g_dx->list_refs++;
  *out = &g_fake_list;
  return 0;
}

const d::DxFactoryVtbl kFakeFactoryVtbl = {nullptr, nullptr, fake_factory_release, fake_factory_create_list};
d::DxFactory g_fake_factory = {&kFakeFactoryVtbl};

i32 fake_create_factory(const d::DxGuid* riid, void** out) {
  if (!riid || !guid_eq(*riid, d::kIidDxCoreAdapterFactory) || !out) {
    g_dx->bad_args = true;
    return -1;
  }
  if (g_dx->factory_hr < 0) return g_dx->factory_hr;
  g_dx->factory_refs++;
  *out = &g_fake_factory;
  return 0;
}

}  // namespace

TEST(gpu_glx_dxcore_adapter_probe) {
  EXPECT(!d::dxcore_has_hardware_d3d12_adapter(nullptr));

  // Factory failure (e.g. headless WSL returning 0xd0000001 when /dev/dxg cannot open).
  {
    FakeDxState s = {.factory_hr = (i32)0xd0000001u};
    g_dx = &s;
    EXPECT(!d::dxcore_has_hardware_d3d12_adapter(fake_create_factory));
    EXPECT(!s.bad_args);
    EXPECT_EQ(s.factory_refs, 0);
  }

  // Adapter list creation failure still releases the factory.
  {
    FakeDxState s = {.list_hr = -1};
    g_dx = &s;
    EXPECT(!d::dxcore_has_hardware_d3d12_adapter(fake_create_factory));
    EXPECT(!s.bad_args);
    EXPECT_EQ(s.factory_refs, 0);
    EXPECT_EQ(s.list_refs, 0);
  }

  // Zero D3D12 graphics adapters.
  {
    FakeDxState s = {};
    g_dx = &s;
    EXPECT(!d::dxcore_has_hardware_d3d12_adapter(fake_create_factory));
    EXPECT(!s.bad_args);
    EXPECT_EQ(s.factory_refs, 0);
    EXPECT_EQ(s.list_refs, 0);
  }

  // Only software / unreadable adapters: do not force d3d12.
  {
    const FakeAdapterSpec specs[] = {
        {.get_adapter_hr = -1},
        {.get_property_hr = -1, .is_hardware = 1},
        {.is_hardware = 0},
    };
    FakeDxState s = {.adapters = specs, .adapter_count = IW_COUNT(specs)};
    g_dx = &s;
    EXPECT(!d::dxcore_has_hardware_d3d12_adapter(fake_create_factory));
    EXPECT(!s.bad_args);
    EXPECT_EQ(s.adapters_checked, 2u);
    EXPECT_EQ(s.factory_refs, 0);
    EXPECT_EQ(s.list_refs, 0);
    EXPECT_EQ(s.adapter_refs, 0);
  }

  // A hardware D3D12 graphics adapter after a software adapter selects d3d12 and releases all objects.
  {
    const FakeAdapterSpec specs[] = {
        {.is_hardware = 0},
        {.is_hardware = 1},
        {.is_hardware = 1},
    };
    FakeDxState s = {.adapters = specs, .adapter_count = IW_COUNT(specs)};
    g_dx = &s;
    EXPECT(d::dxcore_has_hardware_d3d12_adapter(fake_create_factory));
    EXPECT(!s.bad_args);
    EXPECT_EQ(s.adapters_checked, 2u);
    EXPECT_EQ(s.factory_refs, 0);
    EXPECT_EQ(s.list_refs, 0);
    EXPECT_EQ(s.adapter_refs, 0);
  }
}

namespace {

struct FakeDxLibState {
  void* existing_handle = nullptr;
  void* fresh_handle = nullptr;
  bool probe_result = false;
  u32 load_existing_calls = 0;
  u32 load_fresh_calls = 0;
  u32 probe_calls = 0;
  void* probed_handle = nullptr;
};

FakeDxLibState* g_dx_lib = nullptr;

void* fake_dx_load_existing() {
  g_dx_lib->load_existing_calls++;
  return g_dx_lib->existing_handle;
}

void* fake_dx_load_fresh() {
  g_dx_lib->load_fresh_calls++;
  return g_dx_lib->fresh_handle;
}

bool fake_dx_probe(void* handle) {
  g_dx_lib->probe_calls++;
  g_dx_lib->probed_handle = handle;
  return g_dx_lib->probe_result;
}

const d::DxCoreProbeOps kFakeDxLibOps = {
    .load_existing = fake_dx_load_existing,
    .load_fresh = fake_dx_load_fresh,
    .probe = fake_dx_probe,
};

}  // namespace

TEST(gpu_glx_dxcore_library_lifecycle) {
  int existing_token = 0;
  int fresh_token = 0;

  // Already loaded: reuse existing handle and keep our RTLD_NOLOAD reference on every path
  // (DxCoreProbeOps has no close_device or unload op so another owner's dlclose cannot unmap
  // libdxcore.so's libc++abi pthread key destructor before a worker thread exits).
  for (int found_case = 0; found_case < 2; found_case++) {
    FakeDxLibState s = {
        .existing_handle = &existing_token,
        .fresh_handle = &fresh_token,
        .probe_result = found_case != 0,
    };
    g_dx_lib = &s;
    EXPECT_EQ(d::probe_dxcore_library(kFakeDxLibOps), s.probe_result);
    EXPECT_EQ(s.load_existing_calls, 1u);
    EXPECT_EQ(s.load_fresh_calls, 0u);
    EXPECT_EQ(s.probe_calls, 1u);
    EXPECT_EQ(s.probed_handle, (void*)&existing_token);
  }

  // Fresh load (hardware found or no hardware): probe once and keep loaded on every path.
  for (int found_case = 0; found_case < 2; found_case++) {
    FakeDxLibState s = {
        .fresh_handle = &fresh_token,
        .probe_result = found_case != 0,
    };
    g_dx_lib = &s;
    EXPECT_EQ(d::probe_dxcore_library(kFakeDxLibOps), s.probe_result);
    EXPECT_EQ(s.load_existing_calls, 1u);
    EXPECT_EQ(s.load_fresh_calls, 1u);
    EXPECT_EQ(s.probe_calls, 1u);
    EXPECT_EQ(s.probed_handle, (void*)&fresh_token);
  }

  // Library unavailable: do not probe.
  {
    FakeDxLibState s = {};
    g_dx_lib = &s;
    EXPECT(!d::probe_dxcore_library(kFakeDxLibOps));
    EXPECT_EQ(s.load_existing_calls, 1u);
    EXPECT_EQ(s.load_fresh_calls, 1u);
    EXPECT_EQ(s.probe_calls, 0u);
  }

  // Null probe callback: bail out before attempting any dlopen.
  {
    FakeDxLibState s = {.fresh_handle = &fresh_token};
    g_dx_lib = &s;
    d::DxCoreProbeOps ops = kFakeDxLibOps;
    ops.probe = nullptr;
    EXPECT(!d::probe_dxcore_library(ops));
    EXPECT_EQ(s.load_existing_calls, 0u);
    EXPECT_EQ(s.load_fresh_calls, 0u);
    EXPECT_EQ(s.probe_calls, 0u);
  }
}

TEST(gpu_glx_dxcore_worker_thread_exit) {
  // Exercise the real libdxcore.so probe on worker threads so glibc runs thread-key destructors
  // on exit. Unloading libdxcore.so after a failed probe leaves libc++abi's pthread key destructor
  // pointing at unmapped code and segfaults on worker exit. Skip under ASan when /dev/dxg opens
  // (real GPU-PV WSL), matching load_glx()'s ASan exclusion.
#if IW_ASAN
  int dxg = open("/dev/dxg", O_RDONLY | O_CLOEXEC);
  if (dxg >= 0) {
    close(dxg);
    return test::skip("libdxcore live probe skipped under ASan with active /dev/dxg");
  }
#endif
  bool first_done = false;
  Thread* first = thread_start(
      [&first_done]() {
        (void)d::probe_dxcore_library(d::dxcore_live_probe_ops());
        first_done = true;
      },
      "gpu_glx_dxcore");
  thread_join(first);
  EXPECT(first_done);

  // Second worker exercises the RTLD_NOLOAD path when libdxcore.so is installed and confirms
  // our reference keeps the mapping resident across an extra dlopen/dlclose pair.
  bool second_done = false;
  Thread* second = thread_start(
      [&second_done]() {
        (void)d::probe_dxcore_library(d::dxcore_live_probe_ops());
        second_done = true;
      },
      "gpu_glx_dxcore_noload");
  thread_join(second);
  EXPECT(second_done);

  if (void* resident = dlopen("libdxcore.so", RTLD_LAZY | RTLD_NOLOAD | RTLD_LOCAL)) {
    dlclose(resident);
    void* still_resident = dlopen("libdxcore.so", RTLD_LAZY | RTLD_NOLOAD | RTLD_LOCAL);
    EXPECT(still_resident != nullptr);
    if (still_resident) dlclose(still_resident);
  }
}

}  // namespace iw::test_gpu_glx
