#include <dwrite_3.h>

namespace iw::text::native_shape {
namespace {
template<class T> struct Com {
  T* p = nullptr;
  ULONG reset() {
    if (!p) return 0;
    ULONG refs = p->Release();
    p = nullptr;
    return refs;
  }
  ~Com() { reset(); }
};

// The memory loader owns a copy of every file given to it until the loader dies.
// One isolated factory/loader per cached (or temporary) face bounds that lifetime.
struct OwnedFace {
  Com<IDWriteFactory5> factory;
  Com<IDWriteInMemoryFontFileLoader> loader;
  Com<IDWriteTextAnalyzer> analyzer;
  Com<IDWriteFontFace> face;
  bool ready = false;
  OwnedFace() {
    static HMODULE dll = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dll) return;
    auto create = reinterpret_cast<decltype(&DWriteCreateFactory)>(GetProcAddress(dll, "DWriteCreateFactory"));
    if (create && SUCCEEDED(create(DWRITE_FACTORY_TYPE_ISOLATED, __uuidof(IDWriteFactory5),
                                   reinterpret_cast<IUnknown**>(&factory.p))) &&
        SUCCEEDED(factory.p->CreateTextAnalyzer(&analyzer.p)) &&
        SUCCEEDED(factory.p->CreateInMemoryFontFileLoader(&loader.p)))
      ready = SUCCEEDED(factory.p->RegisterFontFileLoader(loader.p));
    // Keep the module loaded for the lifetime of the factory and its COM objects.
  }
  ~OwnedFace() {
    face.reset();
    analyzer.reset();
    if (ready) factory.p->UnregisterFontFileLoader(loader.p);
    factory.reset();
#ifdef IW_TEST_NATIVE_LOADER_RELEASE
    if (loader.p) {
      u32 files = loader.p->GetFileCount();
      ULONG refs = loader.reset();
      IW_TEST_NATIVE_LOADER_RELEASE(files, refs);
    }
#endif
  }
};

// Analyze one representative letter: the caller has already isolated each script.
struct ScriptProbe final : IDWriteTextAnalysisSource, IDWriteTextAnalysisSink {
  WCHAR letter;
  DWRITE_SCRIPT_ANALYSIS analysis{};
  explicit ScriptProbe(WCHAR c) : letter(c) {}
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
    *out = nullptr;
    if (id == __uuidof(IUnknown) || id == __uuidof(IDWriteTextAnalysisSource))
      *out = static_cast<IDWriteTextAnalysisSource*>(this);
    else if (id == __uuidof(IDWriteTextAnalysisSink)) *out = static_cast<IDWriteTextAnalysisSink*>(this);
    return *out ? S_OK : E_NOINTERFACE;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
  ULONG STDMETHODCALLTYPE Release() override { return 1; }
  HRESULT STDMETHODCALLTYPE GetTextAtPosition(UINT32 at, WCHAR const** s, UINT32* n) override {
    *s = at ? nullptr : &letter; *n = at ? 0 : 1; return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetTextBeforePosition(UINT32 at, WCHAR const** s, UINT32* n) override {
    *s = at == 1 ? &letter : nullptr; *n = at == 1; return S_OK;
  }
  DWRITE_READING_DIRECTION STDMETHODCALLTYPE GetParagraphReadingDirection() override {
    return DWRITE_READING_DIRECTION_LEFT_TO_RIGHT;
  }
  HRESULT STDMETHODCALLTYPE GetLocaleName(UINT32, UINT32* n, WCHAR const** s) override {
    *n = 1; *s = L"und"; return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetNumberSubstitution(UINT32, UINT32* n, IDWriteNumberSubstitution** sub) override {
    *n = 1; *sub = nullptr; return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetScriptAnalysis(UINT32, UINT32, DWRITE_SCRIPT_ANALYSIS const* s) override {
    analysis = *s; return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetLineBreakpoints(UINT32, UINT32, DWRITE_LINE_BREAKPOINT const*) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE SetBidiLevel(UINT32, UINT32, UINT8, UINT8) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE SetNumberSubstitution(UINT32, UINT32, IDWriteNumberSubstitution*) override { return S_OK; }
};

}  // namespace

static IDWriteFontFace* create_face(OwnedFace& service, const Font& f, u32 index) {
  Com<IDWriteFontFile> file;
  if (FAILED(service.loader.p->CreateInMemoryFontFileReference(service.factory.p, f.data, f.size,
                                                               nullptr, &file.p))) return nullptr;
  BOOL supported;
  DWRITE_FONT_FILE_TYPE type;
  DWRITE_FONT_FACE_TYPE face_type;
  UINT32 faces;
  if (FAILED(file.p->Analyze(&supported, &type, &face_type, &faces)) || !supported || index >= faces) return nullptr;
  IDWriteFontFace* face = nullptr;
  if (FAILED(service.factory.p->CreateFontFace(face_type, 1, &file.p, index, DWRITE_FONT_SIMULATIONS_NONE,
                                               &face))) return nullptr;
  return face;
}

bool run(FaceHandle& h, const ShapeChar* chars, u32 n, u32 script, bool rtl, const ShapeParams& p,
         Arena& a, Array<Glyph>* out) {
  if (!n) return false;
  auto* service = static_cast<OwnedFace*>(h.object);
  if (!service) {
    service = heap_new<OwnedFace>();
    if (!service->ready || !(service->face.p = create_face(*service, *h.font, h.index))) {
      heap_delete(service);
      return false;
    }
    h.object = service;
    h.release = [](void* obj) { heap_delete(static_cast<OwnedFace*>(obj)); };
  }
  auto* face = service->face.p;
  ScriptProbe probe(probe_letter(script));
  if (FAILED(service->analyzer.p->AnalyzeScript(&probe, 0, 1, &probe))) return false;
  Utf16Run<WCHAR> text(a, chars, n);
  auto* s = text.units;
  n = text.len;
  auto* map = arena_array<UINT16>(a, n);
  auto* tp = arena_array<DWRITE_SHAPING_TEXT_PROPERTIES>(a, n);
  DWRITE_FONT_FEATURE features[] = {{DWRITE_FONT_FEATURE_TAG_KERNING, !!(p.features & FeatureKern)},
      {DWRITE_FONT_FEATURE_TAG_STANDARD_LIGATURES, !!(p.features & FeatureLiga) && !p.letter_spacing},
      {DWRITE_FONT_FEATURE_TAG_TABULAR_FIGURES, !!(p.features & FeatureTnum)}};
  DWRITE_TYPOGRAPHIC_FEATURES settings{features, IW_COUNT(features)};
  const DWRITE_TYPOGRAPHIC_FEATURES* sets = &settings;
  for (u32 cap = n + n/2 + 16;; cap = min(cap * 2, 65535u)) {
    ArenaScope attempt(a);
    auto* ids = arena_array<UINT16>(a, cap);
    auto* gp = arena_array<DWRITE_SHAPING_GLYPH_PROPERTIES>(a, cap);
    UINT32 len = 0;
    HRESULT hr = service->analyzer.p->GetGlyphs(s, n, face, FALSE, rtl, &probe.analysis, L"und", nullptr,
        &sets, &n, 1, cap, map, tp, ids, gp, &len);
    if (hr == HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER) && cap < 65535) continue;
    if (FAILED(hr) || !len || len > cap) return false;
    auto* adv = arena_array<FLOAT>(a, len);
    auto* offsets = arena_array<DWRITE_GLYPH_OFFSET>(a, len);
    if (FAILED(service->analyzer.p->GetGlyphPlacements(s, map, tp, n, ids, gp, len, face, p.size, FALSE,
        rtl, &probe.analysis, L"und", &sets, &n, 1, adv, offsets))) return false;
    auto* starts = arena_array<u32>(a, len);
    for (u32 j = 0; j < len; j++) starts[j] = n;
    for (u32 j = 0; j < n; j++) {
      if (map[j] >= len) return false;
      starts[map[j]] = min(starts[map[j]], j);
    }
    u32 g0 = out->len;
    for (u32 j = 0, ch = 0; j < len; j++) {
      if (ids[j] >= h.font->num_glyphs) {
        out->len = g0;
        return false;
      }
      if (starts[j] < n) ch = starts[j];
      Glyph g{.id = ids[j], .advance = adv[j], .ch = text.scalar_index(ch)};
      // Glyphs come in logical order; a right to left run's advance offsets point left.
      glyph_offset_add(g, rtl ? -offsets[j].advanceOffset : offsets[j].advanceOffset, -offsets[j].ascenderOffset);
      out->push(g);
    }
    return true;
  }
}
}  // namespace iw::text::native_shape
