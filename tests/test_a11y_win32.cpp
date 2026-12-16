// UI Automation from a client's side (Windows): a real window with inkwell ui components, inspected
// and driven by an IUIAutomation client on another thread, the way assistive technologies and test
// tools see it. Each pattern the bridge implements (Invoke, Toggle, Value, RangeValue,
// ExpandCollapse, Selection and SelectionItem, Scroll, Text), focus, property and structure events,
// providers of removed nodes, and a window nobody inspects building nothing. Included after
// ui/a11y_win32.cpp (same translation unit: its function table converts strings).
#include "test.h"
#include "ui/components/components.h"
#include "ui/testing.h"

#include <psapi.h>

namespace iw::ui::test_a11y_win32 {

using namespace components;
using uia_detail::g_uia;

// ---------------------------------------------------------------------------------------------
// Client helpers (they run on the client thread)

template <class T>
struct Com {
  T* p = nullptr;
  Com() = default;
  Com(const Com&) = delete;
  Com& operator=(const Com&) = delete;
  ~Com() { reset(); }
  void reset() {
    if (p) p->Release();
    p = nullptr;
  }
  T** out() {
    reset();
    return &p;
  }
  T* operator->() const { return p; }
  explicit operator bool() const { return p != nullptr; }
};

struct Bstr {
  BSTR b = nullptr;
  explicit Bstr(Str s) : b(uia_detail::uia_bstr(s)) {}
  Bstr() = default;
  Bstr(const Bstr&) = delete;
  Bstr& operator=(const Bstr&) = delete;
  ~Bstr() {
    if (b) g_uia.free_string(b);
  }
  String utf8() const {
    String s;
    if (b) uia_detail::uia_utf8(b, (int)g_uia.string_len(b), &s);
    return s;
  }
};

// Polls f for up to 5 s (the UI thread runs frames and delivers events meanwhile).
template <class F>
bool eventually(F f) {
  for (u64 end = time_ns() + 5'000'000'000ull; time_ns() < end; Sleep(5))
    if (f()) return true;
  return f();
}

struct Client {
  IUIAutomation* a = nullptr;
  IUIAutomationElement* root = nullptr;

  // The first descendant with the property (a string) and, unless 0, the control type.
  bool find(PROPERTYID prop, Str value, CONTROLTYPEID type, Com<IUIAutomationElement>* out) {
    VARIANT v;
    uia_detail::var_bstr(&v, value);
    Com<IUIAutomationCondition> by, of_type, both;
    HRESULT hr = a->CreatePropertyCondition(prop, v, by.out());
    uia_detail::var_clear(&v);
    if (FAILED(hr)) return false;
    IUIAutomationCondition* cond = by.p;
    if (type) {
      VARIANT t;
      uia_detail::var_i4(&t, type);
      if (FAILED(a->CreatePropertyCondition(UIA_ControlTypePropertyId, t, of_type.out())) ||
          FAILED(a->CreateAndCondition(by.p, of_type.p, both.out())))
        return false;
      cond = both.p;
    }
    return SUCCEEDED(root->FindFirst(TreeScope_Descendants, cond, out->out())) && out->p;
  }
  bool named(Str name, CONTROLTYPEID type, Com<IUIAutomationElement>* out) { return find(UIA_NamePropertyId, name, type, out); }
  template <class P>
  bool pattern(IUIAutomationElement* e, PATTERNID id, Com<P>* out) {
    return SUCCEEDED(e->GetCurrentPatternAs(id, __uuidof(P), (void**)out->out())) && out->p;
  }
};

String name_of(IUIAutomationElement* e) {
  Bstr b;
  if (FAILED(e->get_CurrentName(&b.b))) return String("<gone>");
  return b.utf8();
}

String text_of(IUIAutomationTextRange* r) {
  Bstr b;
  if (!r || FAILED(r->GetText(-1, &b.b))) return String("<none>");
  return b.utf8();
}

// Event handlers: counts and what was heard, written on UI Automation's threads.
struct Handler final : IUIAutomationFocusChangedEventHandler,
                       IUIAutomationPropertyChangedEventHandler,
                       IUIAutomationStructureChangedEventHandler {
  LONG refs = 1;
  LONG focus_name_heard = 0;  // a focus event from the element named "Name"
  LONG toggled_on = 0;        // a toggle state property event with ToggleState_On
  LONG structure = 0;         // structure changed events
  bool quiet = false;         // counts only: no calls back into the providers

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IUIAutomationFocusChangedEventHandler))
      *out = static_cast<IUIAutomationFocusChangedEventHandler*>(this);
    else if (riid == __uuidof(IUIAutomationPropertyChangedEventHandler))
      *out = static_cast<IUIAutomationPropertyChangedEventHandler*>(this);
    else if (riid == __uuidof(IUIAutomationStructureChangedEventHandler))
      *out = static_cast<IUIAutomationStructureChangedEventHandler*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override { return (ULONG)InterlockedDecrement(&refs); }  // on the stack

  HRESULT STDMETHODCALLTYPE HandleFocusChangedEvent(IUIAutomationElement* sender) override {
    // Focus events come from every window on the desktop: count only ours.
    if (!quiet && sender && name_of(sender).str() == "Name") InterlockedExchange(&focus_name_heard, 1);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE HandlePropertyChangedEvent(IUIAutomationElement*, PROPERTYID id, VARIANT v) override {
    if (id == UIA_ToggleToggleStatePropertyId && v.vt == VT_I4 && v.lVal == ToggleState_On) InterlockedExchange(&toggled_on, 1);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE HandleStructureChangedEvent(IUIAutomationElement*, StructureChangeType, SAFEARRAY*) override {
    InterlockedIncrement(&structure);
    return S_OK;
  }
  bool seen(const LONG& x) { return InterlockedCompareExchange((LONG*)&x, 0, 0) != 0; }
  LONG count(const LONG& x) { return InterlockedCompareExchange((LONG*)&x, 0, 0); }
};

// A client's focus handler makes UI Automation ask the desktop's focused window for its element:
// while that window does not answer (the lock screen, a remote session's window), registering the
// handler does not return, in any client process. Probed once per process, before the test opens
// its window, on a thread left behind if it hangs: the tests that listen to the focus skip then
// instead of hanging the suite.
Handler g_probe_handler;
DWORD WINAPI probe_focus_tracking(void*) {
  platform::g.ole.CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  IUIAutomation* a = nullptr;
  if (SUCCEEDED(platform::g.ole.CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                                 __uuidof(IUIAutomation), (void**)&a)) &&
      a) {
    g_probe_handler.quiet = true;
    if (SUCCEEDED(a->AddFocusChangedEventHandler(nullptr, &g_probe_handler))) a->RemoveAllEventHandlers();
    a->Release();
  }
  platform::g.ole.CoUninitialize();
  return 0;
}

bool skip_without_focus_tracking() {
  static int state = 0;  // 0: not probed, 1: answers, 2: blocked
  if (!state) {
    HANDLE t = CreateThread(nullptr, 0, probe_focus_tracking, nullptr, 0, nullptr);
    state = !t || WaitForSingleObject(t, 15'000) == WAIT_OBJECT_0 ? 1 : 2;
    if (t) CloseHandle(t);
  }
  if (state == 1) return false;
  test::skip("UI Automation's focus tracking does not return on this desktop (its focused window does not answer)");
  return true;
}

// Runs body on a client thread (COM multithreaded apartment, an IUIAutomation, the window's
// element) while this thread pumps messages and runs the frames the providers' actions ask for.
template <class F>
void with_client(AppWindow& app, F&& body) {
  HWND hwnd = (HWND)platform::window_native(app.window);
  test::ThreadFlag done;
  Thread* t = thread_start(
      [&] {
        platform::g.ole.CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        Client c;
        if (FAILED(platform::g.ole.CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                                    __uuidof(IUIAutomation), (void**)&c.a)) ||
            !c.a) {
          test::fail(__FILE__, __LINE__, "no IUIAutomation");
        } else {
          if (FAILED(c.a->ElementFromHandle(hwnd, &c.root)) || !c.root) test::fail(__FILE__, __LINE__, "no element for the window");
          else {
            body(c);
            c.a->RemoveAllEventHandlers();
            c.root->Release();
          }
          c.a->Release();
        }
        platform::g.ole.CoUninitialize();
        done = true;
      },
      "uia client");
  while (!done) {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&m);
      DispatchMessageW(&m);
    }
    for (u32 i = 0; i < 10 && app.rt.pending(); i++) app.on_frame(app.window);
    Sleep(1);
  }
  thread_join(t);
}

// ---------------------------------------------------------------------------------------------
// The window

Node* Controls() {
  StateHandle<i32> count = use_state(0), value = use_state(50);
  StateHandle<bool> extra = use_state(true);
  i32 v = value.get();
  return div(
      "flex flex-col gap-2 p-4",
      Button({.on_click = [count] { count.set(count.get() + 1); }}, fmt("Count %d", count.get()))->attr("id", "count"),
      Button({.on_click = [extra] { extra.set(false); }}, "Remove"), extra.get() ? Button({}, "Extra") : nullptr,
      Checkbox({.label = "Accept"}), Input({.placeholder = "Name"})->aria("label", "Name"),
      Input({.type = "password", .default_value = "secret word"})->aria("label", "Password"),
      Textarea({.default_value = "Hello world\nSecond line"})->aria("label", "Notes"),
      div("h-2 w-40")
          ->role("slider")
          ->aria("label", "Volume")
          ->aria("valuemin", "0")
          ->aria("valuemax", "100")
          ->aria("valuenow", fmt("%d", v))
          ->tab_index(0)
          ->on_key_down([value](Event& e) {
            i32 x = value.get();
            if (e.key == platform::Key::Right || e.key == platform::Key::Up) x++;
            else if (e.key == platform::Key::Left || e.key == platform::Key::Down) x--;
            value.set(clamp(x, 0, 100));
          }),
      Collapsible({},
                  CollapsibleTrigger({.label = "Details"}),
                  CollapsibleContent({}, Button({}, "Inside"))),
      Tabs({.default_value = "one"},
           TabsList({.label = "Sections"}, TabsTrigger({.value = "one"}, "One"),
                    TabsTrigger({.value = "two"}, "Two")),
           TabsContent({.value = "one"}, "First"), TabsContent({.value = "two"}, "Second")),
      div("h-24 w-40 overflow-y-auto", div("h-[600px]", "Long"))->attr("id", "scroller"));
}

TEST(a11y_win32_client_drives_the_patterns) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  if (skip_without_focus_tracking()) return;
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(Controls);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  // Nobody asked: no bridge, no tree.
  for (u64 end = time_ns() + 200'000'000; time_ns() < end; Sleep(5)) {
    MSG m;
    while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
  }
  EXPECT(!app.access);
  EXPECT(!app.rt.doc.access);

  Handler h;
  with_client(app, [&](Client& c) {
    PROPERTYID props[] = {UIA_ToggleToggleStatePropertyId};
    EXPECT(SUCCEEDED(c.a->AddFocusChangedEventHandler(nullptr, &h)));
    EXPECT(SUCCEEDED(c.a->AddPropertyChangedEventHandlerNativeArray(c.root, TreeScope_Subtree, nullptr, &h, props, 1)));
    EXPECT(SUCCEEDED(c.a->AddStructureChangedEventHandler(c.root, TreeScope_Subtree, nullptr, &h)));

    // Invoke, and the name following the state.
    Com<IUIAutomationElement> count;
    REQUIRE(c.named("Count 0", UIA_ButtonControlTypeId, &count));
    RECT r{};
    EXPECT(SUCCEEDED(count->get_CurrentBoundingRectangle(&r)) && r.right > r.left && r.bottom > r.top);
    Com<IUIAutomationInvokePattern> invoke;
    REQUIRE(c.pattern(count.p, UIA_InvokePatternId, &invoke));
    EXPECT(SUCCEEDED(invoke->Invoke()));
    EXPECT(eventually([&] { return name_of(count.p).str() == "Count 1"; }));

    // Toggle, and its property event.
    Com<IUIAutomationElement> accept;
    REQUIRE(c.named("Accept", UIA_CheckBoxControlTypeId, &accept));
    Com<IUIAutomationTogglePattern> toggle;
    REQUIRE(c.pattern(accept.p, UIA_TogglePatternId, &toggle));
    EXPECT(SUCCEEDED(toggle->Toggle()));
    EXPECT(eventually([&] {
      ToggleState s = ToggleState_Off;
      return SUCCEEDED(toggle->get_CurrentToggleState(&s)) && s == ToggleState_On;
    }));
    EXPECT(eventually([&] { return h.seen(h.toggled_on); }));

    // Value; focus and its event.
    Com<IUIAutomationElement> name;
    REQUIRE(c.named("Name", UIA_EditControlTypeId, &name));
    Com<IUIAutomationValuePattern> value;
    REQUIRE(c.pattern(name.p, UIA_ValuePatternId, &value));
    Bstr ada(Str("Ada"));
    EXPECT(SUCCEEDED(value->SetValue(ada.b)));
    EXPECT(eventually([&] {
      Bstr now;
      return SUCCEEDED(value->get_CurrentValue(&now.b)) && now.utf8().str() == "Ada";
    }));
    EXPECT(SUCCEEDED(name->SetFocus()));
    EXPECT(eventually([&] {
      BOOL f = FALSE;
      return SUCCEEDED(name->get_CurrentHasKeyboardFocus(&f)) && f;
    }));
    EXPECT(eventually([&] { return h.seen(h.focus_name_heard); }));

    // RangeValue: in range, out of range, not a number.
    Com<IUIAutomationElement> volume;
    REQUIRE(c.named("Volume", UIA_SliderControlTypeId, &volume));
    Com<IUIAutomationRangeValuePattern> range;
    REQUIRE(c.pattern(volume.p, UIA_RangeValuePatternId, &range));
    EXPECT(SUCCEEDED(range->SetValue(55)));
    EXPECT(eventually([&] {
      double now = 0;
      return SUCCEEDED(range->get_CurrentValue(&now)) && now == 55;
    }));
    EXPECT_EQ(range->SetValue(500), E_INVALIDARG);
    f64 nan = __builtin_nan("");
    EXPECT_EQ(range->SetValue(nan), E_INVALIDARG);

    // ExpandCollapse, and the structure event as the content appears.
    Com<IUIAutomationElement> details;
    REQUIRE(c.named("Details", UIA_ButtonControlTypeId, &details));
    Com<IUIAutomationExpandCollapsePattern> expand;
    REQUIRE(c.pattern(details.p, UIA_ExpandCollapsePatternId, &expand));
    ExpandCollapseState es = ExpandCollapseState_LeafNode;
    EXPECT(SUCCEEDED(expand->get_CurrentExpandCollapseState(&es)) && es == ExpandCollapseState_Collapsed);
    LONG structure = h.count(h.structure);
    EXPECT(SUCCEEDED(expand->Expand()));
    EXPECT(eventually([&] {
      return SUCCEEDED(expand->get_CurrentExpandCollapseState(&es)) && es == ExpandCollapseState_Expanded;
    }));
    EXPECT(eventually([&] {
      Com<IUIAutomationElement> inside;
      return c.named("Inside", UIA_ButtonControlTypeId, &inside);
    }));
    EXPECT(eventually([&] { return h.count(h.structure) > structure; }));
    EXPECT(SUCCEEDED(expand->Collapse()));
    EXPECT(eventually([&] {
      return SUCCEEDED(expand->get_CurrentExpandCollapseState(&es)) && es == ExpandCollapseState_Collapsed;
    }));

    // SelectionItem and Selection.
    Com<IUIAutomationElement> two, list;
    REQUIRE(c.named("Two", UIA_TabItemControlTypeId, &two));
    REQUIRE(c.named("Sections", UIA_TabControlTypeId, &list));
    Com<IUIAutomationSelectionItemPattern> item;
    REQUIRE(c.pattern(two.p, UIA_SelectionItemPatternId, &item));
    EXPECT(SUCCEEDED(item->Select()));
    EXPECT(eventually([&] {
      BOOL on = FALSE;
      return SUCCEEDED(item->get_CurrentIsSelected(&on)) && on;
    }));
    Com<IUIAutomationSelectionPattern> selection;
    REQUIRE(c.pattern(list.p, UIA_SelectionPatternId, &selection));
    Com<IUIAutomationElementArray> selected;
    int n = 0;
    EXPECT(SUCCEEDED(selection->GetCurrentSelection(selected.out())) && SUCCEEDED(selected->get_Length(&n)) && n == 1);
    if (n == 1) {
      Com<IUIAutomationElement> first;
      EXPECT(SUCCEEDED(selected->GetElement(0, first.out())) && name_of(first.p).str() == "Two");
    }

    // Scroll.
    Com<IUIAutomationElement> scroller;
    REQUIRE(c.find(UIA_AutomationIdPropertyId, "scroller", UIA_PaneControlTypeId, &scroller));
    Com<IUIAutomationScrollPattern> scroll;
    REQUIRE(c.pattern(scroller.p, UIA_ScrollPatternId, &scroll));
    EXPECT(SUCCEEDED(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, 100)));
    EXPECT(eventually([&] {
      double pct = 0;
      return SUCCEEDED(scroll->get_CurrentVerticalScrollPercent(&pct)) && pct > 99.5;
    }));
    EXPECT_EQ(scroll->SetScrollPercent(UIA_ScrollPatternNoScroll, nan), E_INVALIDARG);

    // A removed node's provider is disconnected.
    Com<IUIAutomationElement> extra, remove;
    REQUIRE(c.named("Extra", UIA_ButtonControlTypeId, &extra));
    REQUIRE(c.named("Remove", UIA_ButtonControlTypeId, &remove));
    REQUIRE(c.pattern(remove.p, UIA_InvokePatternId, &invoke));
    EXPECT(SUCCEEDED(invoke->Invoke()));
    EXPECT(eventually([&] {
      Bstr b;
      return extra->get_CurrentName(&b.b) == (HRESULT)UIA_E_ELEMENTNOTAVAILABLE;
    }));
  });
  EXPECT(app.access);
  EXPECT(app.rt.doc.access);
}

TEST(a11y_win32_client_reads_text) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y text test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(Controls);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);

  with_client(app, [&](Client& c) {
    Com<IUIAutomationElement> notes;
    REQUIRE(c.named("Notes", UIA_EditControlTypeId, &notes));
    Com<IUIAutomationTextPattern> text;
    REQUIRE(c.pattern(notes.p, UIA_TextPatternId, &text));
    Com<IUIAutomationTextRange> doc, r, word, line, para;
    REQUIRE(SUCCEEDED(text->get_DocumentRange(doc.out())) && doc);
    EXPECT_EQ(text_of(doc.p).str(), "Hello world\nSecond line");

    // Find, select, and the selection back.
    Bstr world(Str("world"));
    REQUIRE(SUCCEEDED(doc->FindText(world.b, FALSE, FALSE, r.out())) && r);
    EXPECT_EQ(text_of(r.p).str(), "world");
    EXPECT(SUCCEEDED(r->Select()));
    EXPECT(eventually([&] {
      Com<IUIAutomationTextRangeArray> sel;
      Com<IUIAutomationTextRange> first;
      int n = 0;
      return SUCCEEDED(text->GetSelection(sel.out())) && SUCCEEDED(sel->get_Length(&n)) && n == 1 &&
             SUCCEEDED(sel->GetElement(0, first.out())) && text_of(first.p).str() == "world";
    }));
    Bstr case_folded(Str("WORLD"));
    EXPECT(SUCCEEDED(doc->FindText(case_folded.b, FALSE, TRUE, r.out())) && text_of(r.p).str() == "world");
    EXPECT(SUCCEEDED(doc->FindText(case_folded.b, FALSE, FALSE, r.out())) && !r);

    // Units: word, line, paragraph; moving by words.
    Bstr wor(Str("wor")), second(Str("Second")), hello(Str("Hello"));
    REQUIRE(SUCCEEDED(doc->FindText(wor.b, FALSE, FALSE, word.out())) && word);
    EXPECT(SUCCEEDED(word->ExpandToEnclosingUnit(TextUnit_Word)));
    EXPECT_EQ(text_of(word.p).str(), "world");
    REQUIRE(SUCCEEDED(doc->FindText(second.b, FALSE, FALSE, line.out())) && line);
    EXPECT(SUCCEEDED(line->ExpandToEnclosingUnit(TextUnit_Line)));
    EXPECT_EQ(text_of(line.p).str(), "Second line");
    REQUIRE(SUCCEEDED(doc->FindText(hello.b, FALSE, FALSE, para.out())) && para);
    int moved = 0;
    EXPECT(SUCCEEDED(para->Move(TextUnit_Word, 1, &moved)) && moved == 1);
    EXPECT_EQ(text_of(para.p).str(), "world");
    EXPECT(SUCCEEDED(para->ExpandToEnclosingUnit(TextUnit_Paragraph)));
    EXPECT_EQ(text_of(para.p).str(), "Hello world\n");

    // A password: bullets, nothing to find, no word or line boundaries.
    Com<IUIAutomationElement> pw;
    REQUIRE(c.named("Password", UIA_EditControlTypeId, &pw));
    BOOL is_password = FALSE;
    EXPECT(SUCCEEDED(pw->get_CurrentIsPassword(&is_password)) && is_password);
    Com<IUIAutomationTextPattern> pw_text;
    REQUIRE(c.pattern(pw.p, UIA_TextPatternId, &pw_text));
    Com<IUIAutomationTextRange> all, found;
    REQUIRE(SUCCEEDED(pw_text->get_DocumentRange(all.out())) && all);
    String bullets;
    for (u32 i = 0; i < 11; i++) bullets.append("\xE2\x80\xA2");
    EXPECT_EQ(text_of(all.p).str(), bullets.str());
    Bstr secret(Str("secret"));
    EXPECT(SUCCEEDED(all->FindText(secret.b, FALSE, FALSE, found.out())) && !found);
    EXPECT(SUCCEEDED(all->MoveEndpointByRange(TextPatternRangeEndpoint_End, all.p, TextPatternRangeEndpoint_Start)));
    EXPECT(SUCCEEDED(all->ExpandToEnclosingUnit(TextUnit_Word)));
    EXPECT_EQ(text_of(all.p).str(), bullets.str());
    EXPECT(SUCCEEDED(all->ExpandToEnclosingUnit(TextUnit_Character)));
    EXPECT_EQ(text_of(all.p).str(), "\xE2\x80\xA2");
  });
}

Element* by_attr(Element* el, Str name, Str value) {
  if (const Attr* a = find_attr(el, name); a && a->value == value) return el;
  for (Element* c = el->first; c; c = c->next)
    if (Element* f = by_attr(c, name, value)) return f;
  return nullptr;
}

void pump() {
  MSG m;
  while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
}

// Setting a field's value runs its handlers before the text goes in; one that reaches the bridge
// (a client's call answered while a handler waits on another thread's window, here a direct read of
// another field's value) must not change the text being set.
TEST(a11y_win32_set_value_survives_reentry) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y reentry test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(Controls);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  uia_detail::UiaBridge* b = uia_detail::uia_bridge(&app);
  REQUIRE(b);
  Element* name = by_attr(app.rt.doc.root, "aria-label", "Name");
  Element* notes = by_attr(app.rt.doc.root, "aria-label", "Notes");
  REQUIRE(name && notes);
  uia_detail::UiaNode* pn = uia_detail::uia_provider(b, access_node_make(b->tree, name));
  uia_detail::UiaNode* pt = uia_detail::uia_provider(b, access_node_make(b->tree, notes));
  REQUIRE(pn && pt);
  EXPECT(SUCCEEDED(pn->SetValue(L"Ada")));
  TextField* f = text_field(&app.rt.text_input, name);
  REQUIRE(f);
  u32 reads = 0, *rp = &reads;
  f->on_selection_change = [pt, rp] {
    Bstr v;
    if (SUCCEEDED(pt->get_Value(&v.b)) && v.utf8().str() == "Hello world\nSecond line") (*rp)++;
  };
  EXPECT(SUCCEEDED(pn->SetValue(L"Grace")));
  f->on_selection_change = {};
  EXPECT_EQ(reads, 1u);
  EXPECT_EQ(text_field_state(&app.rt.text_input, name).value, "Grace");
  Bstr now;
  EXPECT(SUCCEEDED(pn->get_Value(&now.b)) && now.utf8().str() == "Grace");
}

// A client keeps a text range while the text changes: an end that falls inside a character after
// the edit goes back to the character's start, so the range never splits a UTF-8 sequence.
TEST(a11y_win32_text_range_survives_an_edit) {
  REQUIRE(uia_detail::uia_load());
  uia_detail::UiaBridge bridge;
  testing::Screen screen;
  screen.mount([]() { return div("flex flex-col", Input({.placeholder = "Name"}), Input({.placeholder = "Other"})); });
  bridge.doc = &screen.doc;
  bridge.tree = access_enable(bridge.doc, &screen.rt.text_input);
  bridge.tree->release_platform = uia_detail::uia_release;
  Element* name = screen.get_by_placeholder("Name");
  REQUIRE(name);
  uia_detail::UiaNode* pn = uia_detail::uia_provider(&bridge, access_node_make(bridge.tree, name));
  REQUIRE(pn);
  EXPECT(SUCCEEDED(pn->SetValue(L"a\u00e9")));  // 61 C3 A9
  Com<IUnknown> unk;
  REQUIRE(SUCCEEDED(pn->GetPatternProvider(UIA_TextPatternId, unk.out())) && unk);
  Com<ITextProvider> text;
  REQUIRE(SUCCEEDED(unk->QueryInterface(__uuidof(ITextProvider), (void**)text.out())) && text);
  Com<ITextRangeProvider> r;
  REQUIRE(SUCCEEDED(text->get_DocumentRange(r.out())) && r);
  int moved = 0;
  EXPECT(SUCCEEDED(r->MoveEndpointByUnit(TextPatternRangeEndpoint_Start, TextUnit_Character, 1, &moved)) && moved == 1);
  Bstr before;
  EXPECT(SUCCEEDED(r->GetText(-1, &before.b)) && before.utf8().str() == "\xC3\xA9");
  Com<ITextRangeProvider> endpoints, donor;
  REQUIRE(SUCCEEDED(r->Clone(endpoints.out())) && SUCCEEDED(r->Clone(donor.out())));
  // Bytes 1..3 of the new text are the end of one character and the start of the next.
  EXPECT(SUCCEEDED(pn->SetValue(L"\u00e9\u00e9")));  // C3 A9 C3 A9
  Com<ITextRangeProvider> first, copy;
  REQUIRE(SUCCEEDED(text->get_DocumentRange(first.out())) && SUCCEEDED(first->Clone(copy.out())));
  constexpr auto start = TextPatternRangeEndpoint_Start, end = TextPatternRangeEndpoint_End;
  REQUIRE(SUCCEEDED(first->MoveEndpointByUnit(end, TextUnit_Character, -1, &moved)) && moved == -1);
  REQUIRE(SUCCEEDED(copy->MoveEndpointByRange(end, donor.p, end)));
  auto compare = [&] {
    BOOL equal = FALSE;
    EXPECT(SUCCEEDED(r->Compare(first.p, &equal)) && equal);
    int order = 1;
    EXPECT(SUCCEEDED(first->CompareEndpoints(start, endpoints.p, start, &order)) && order == 0);
  };
  compare();
  Bstr after;
  EXPECT(SUCCEEDED(r->GetText(-1, &after.b)));
  EXPECT_EQ(after.utf8().str(), "\xC3\xA9");
  Bstr read;
  EXPECT(SUCCEEDED(endpoints->GetText(-1, &read.b)) && read.utf8().str() == "\xC3\xA9");
  compare();
  // An ASCII edit makes offsets 2 and 3 distinct boundaries again. The copy must have taken 2.
  REQUIRE(SUCCEEDED(pn->SetValue(L"abcd")));
  Bstr copied;
  EXPECT(SUCCEEDED(copy->GetText(-1, &copied.b)) && copied.utf8().str() == "ab");

  // The caret at byte 1501 is now inside a single grapheme longer than the navigation look-back.
  wchar_t ascii[1502] = {}, cluster[1002] = {L'x'};
  for (int i = 0; i < 1501; i++) ascii[i] = L'a';
  for (int i = 1; i <= 1000; i++) cluster[i] = L'\u0301';
  REQUIRE(SUCCEEDED(pn->SetValue(ascii)));
  Com<ITextRangeProvider> caret, caret_endpoints, zero;
  REQUIRE(SUCCEEDED(text->get_DocumentRange(caret.out())));
  REQUIRE(SUCCEEDED(caret->MoveEndpointByRange(start, caret.p, end)));
  REQUIRE(SUCCEEDED(caret->Clone(caret_endpoints.out())));
  REQUIRE(SUCCEEDED(pn->SetValue(cluster)));
  REQUIRE(SUCCEEDED(text->get_DocumentRange(zero.out())));
  REQUIRE(SUCCEEDED(zero->MoveEndpointByRange(end, zero.p, start)));
  auto compare_carets = [&] {
    BOOL equal = FALSE;
    EXPECT(SUCCEEDED(caret->Compare(zero.p, &equal)) && equal);
    int order = 1;
    EXPECT(SUCCEEDED(caret_endpoints->CompareEndpoints(end, zero.p, start, &order)) && order == 0);
  };
  compare_carets();
  compare_carets();
  Bstr caret_text;
  EXPECT(SUCCEEDED(caret->GetText(-1, &caret_text.b)) && caret_text.utf8().str().empty());
  Bstr endpoint_text;
  EXPECT(SUCCEEDED(caret_endpoints->GetText(-1, &endpoint_text.b)) && endpoint_text.utf8().str().empty());
  compare_carets();

  // A range of another field is never equal, gives no endpoint order and lends no endpoint: no
  // offset of either field is resolved against the other's text.
  Element* other = screen.get_by_placeholder("Other");
  REQUIRE(other);
  uia_detail::UiaNode* po = uia_detail::uia_provider(&bridge, access_node_make(bridge.tree, other));
  REQUIRE(po && po != pn);
  REQUIRE(SUCCEEDED(po->SetValue(L"zz")));
  Com<IUnknown> other_unk;
  REQUIRE(SUCCEEDED(po->GetPatternProvider(UIA_TextPatternId, other_unk.out())) && other_unk);
  Com<ITextProvider> other_text;
  REQUIRE(SUCCEEDED(other_unk->QueryInterface(__uuidof(ITextProvider), (void**)other_text.out())) && other_text);
  Com<ITextRangeProvider> foreign;
  REQUIRE(SUCCEEDED(other_text->get_DocumentRange(foreign.out())) && foreign);
  BOOL equal = TRUE;
  EXPECT(SUCCEEDED(zero->Compare(foreign.p, &equal)) && !equal);
  int order = 7;
  EXPECT_EQ(zero->CompareEndpoints(start, foreign.p, start, &order), E_INVALIDARG);
  EXPECT_EQ(order, 7);
  EXPECT_EQ(zero->MoveEndpointByRange(end, foreign.p, end), E_INVALIDARG);
  Bstr foreign_text;
  EXPECT(SUCCEEDED(foreign->GetText(-1, &foreign_text.b)) && foreign_text.utf8().str() == "zz");
  compare_carets();
}

// A resize handle (a focusable separator with a value) offers RangeValue to read and set its
// position; a decorative separator offers none.
TEST(a11y_win32_resizable_separator_range_value) {
  REQUIRE(uia_detail::uia_load());
  uia_detail::UiaBridge bridge;
  testing::Screen screen({.viewport = {208, 80}});
  screen.mount([]() {
    ResizablePanel p[] = {{"One", nullptr}, {"Two", nullptr}};
    return div("flex flex-col", ResizablePanelGroup({.classes = "h-16"}, p), el(Tag::Hr, "")->attr("id", "rule"));
  });
  bridge.doc = &screen.doc;
  bridge.tree = access_enable(bridge.doc, &screen.rt.text_input);
  bridge.tree->release_platform = uia_detail::uia_release;
  Element* handle = screen.get_by_role(testing::Role::Separator, "One");
  Element* rule = by_attr(screen.doc.root, "id", "rule");
  REQUIRE(handle && rule);
  uia_detail::UiaNode* ph = uia_detail::uia_provider(&bridge, access_node_make(bridge.tree, handle));
  uia_detail::UiaNode* pr = uia_detail::uia_provider(&bridge, access_node_make(bridge.tree, rule));
  REQUIRE(ph && pr);
  Com<IUnknown> none;
  EXPECT(SUCCEEDED(pr->GetPatternProvider(UIA_RangeValuePatternId, none.out())) && !none);
  Com<IUnknown> unk;
  REQUIRE(SUCCEEDED(ph->GetPatternProvider(UIA_RangeValuePatternId, unk.out())) && unk);
  Com<IRangeValueProvider> range;
  REQUIRE(SUCCEEDED(unk->QueryInterface(__uuidof(IRangeValueProvider), (void**)range.out())) && range);
  double v = 0;
  BOOL ro = TRUE;
  EXPECT(SUCCEEDED(range->get_Value(&v)) && v == 50);
  EXPECT(SUCCEEDED(range->get_IsReadOnly(&ro)) && !ro);
  EXPECT(SUCCEEDED(range->SetValue(60)));
  screen.act();
  EXPECT(SUCCEEDED(range->get_Value(&v)) && v == 60);
  EXPECT_NEAR(handle->prev->rect.w(), 120, 0.1);
  EXPECT(SUCCEEDED(range->SetValue(0)));
  screen.act();
  EXPECT(SUCCEEDED(range->get_Value(&v)) && v == 0);
  EXPECT_EQ(range->SetValue(101), E_INVALIDARG);
}

TEST(a11y_win32_resizable_refuses_immovable_range_writes) {
  REQUIRE(uia_detail::uia_load());
  uia_detail::UiaBridge bridge;
  testing::Screen screen({.viewport = {316, 80}});
  screen.mount([]() {
    ResizablePanel p[] = {{"One", nullptr}, {"Two", nullptr}, {"Three", nullptr}};
    return ResizablePanelGroup({.classes = "h-20"}, p);
  });
  bridge.doc = &screen.doc;
  bridge.tree = access_enable(bridge.doc, &screen.rt.text_input);
  bridge.tree->release_platform = uia_detail::uia_release;
  Element* a = screen.get_by_role(testing::Role::Separator, "One");
  Element* b = screen.get_by_role(testing::Role::Separator, "Two");
  REQUIRE(a && b);
  auto* provider = uia_detail::uia_provider(&bridge, access_node_make(bridge.tree, a));
  Com<IUnknown> unk;
  REQUIRE(provider && SUCCEEDED(provider->GetPatternProvider(UIA_RangeValuePatternId, unk.out())) && unk);
  Com<IRangeValueProvider> range;
  REQUIRE(SUCCEEDED(unk->QueryInterface(__uuidof(IRangeValueProvider), (void**)range.out())) && range);

  screen.focus(a);
  screen.key(platform::Key::Home);
  screen.focus(b);
  screen.key(platform::Key::Home);
  EXPECT_NEAR(b->next->rect.w(), 300, 0.1);
  u32 keys = 0;
  u32 listener = add_document_listener(&screen.doc, EventType::KeyDown, [&keys](Event&) { ++keys; }, true);
  BOOL ro = FALSE;
  double v = -1;
  EXPECT(SUCCEEDED(range->get_IsReadOnly(&ro)) && ro);
  EXPECT_EQ(range->SetValue(60), (HRESULT)UIA_E_ELEMENTNOTENABLED);
  screen.act();
  EXPECT(SUCCEEDED(range->get_Value(&v)) && v == 0);
  EXPECT_EQ(keys, 0u);

  screen.focus(b);
  screen.key(platform::Key::End);  // [0, 3, 0]: the first divider has space again.
  EXPECT(SUCCEEDED(range->get_IsReadOnly(&ro)) && !ro);
  Rect box = screen.box(b);
  V2 at{box.x0 + box.w() / 2, box.y0 + box.h() / 2};
  keys = 0;
  // The neighboring press owns the middle panel even before the next frame publishes read-only.
  screen.rt.input({.kind = platform::EventKind::MouseDown, .button = platform::MouseButton::Left, .pos = at});
  EXPECT_EQ(range->SetValue(60), (HRESULT)UIA_E_ELEMENTNOTENABLED);
  screen.act();
  EXPECT(SUCCEEDED(range->get_IsReadOnly(&ro)) && ro);
  EXPECT_EQ(range->SetValue(60), (HRESULT)UIA_E_ELEMENTNOTENABLED);
  EXPECT(SUCCEEDED(range->get_Value(&v)) && v == 0);
  EXPECT_EQ(keys, 0u);
  remove_document_listener(&screen.doc, listener);

  screen.pointer_up(at);
  EXPECT(SUCCEEDED(range->get_IsReadOnly(&ro)) && !ro);
  EXPECT_EQ(range->SetValue(60), S_OK);
  screen.act();
  EXPECT(SUCCEEDED(range->get_Value(&v)) && v == 60);
  EXPECT_NEAR(a->prev->rect.w(), 180, 0.1);
}

void check_visible(testing::Screen& screen, Element* notes, Slice<const Str> expected) {
  REQUIRE(uia_detail::uia_load());
  REQUIRE(notes);
  AccessTree tree{.doc = &screen.doc, .text_input = &screen.rt.text_input};
  AccessNode node{.el = notes};
  uia_detail::UiaBridge bridge{.doc = &screen.doc, .tree = &tree};
  uia_detail::UiaNode owner;
  owner.bridge = &bridge;
  owner.node = &node;
  uia_detail::UiaText provider(&owner);
  SAFEARRAY* ranges = nullptr;
  REQUIRE(SUCCEEDED(provider.GetVisibleRanges(&ranges)) && ranges);
  u32 count = ranges->rgsabound[0].cElements;
  EXPECT_EQ(count, expected.len);
  for (u32 i = 0; i < min<u32>(count, expected.len); ++i) {
    Com<ITextRangeProvider> range;
    auto* entry = ((IUnknown**)ranges->pvData)[i];
    Bstr text;
    if (entry && SUCCEEDED(entry->QueryInterface(__uuidof(ITextRangeProvider), (void**)range.out())) &&
        SUCCEEDED(range->GetText(-1, &text.b)))
      EXPECT_EQ(text.utf8().str(), expected[i]);
    else EXPECT(false);
  }
  g_uia.array_destroy(ranges);
}

Node* visible_notes(const Str& value) {
  return Textarea({.classes = "w-[400px] min-w-[400px] h-24", .default_value = value})->aria("label", "Notes");
}

TEST(a11y_win32_text_visible_ranges_horizontal_clip) {
  constexpr Str value = "WWé-first\nWWè-second";
  testing::Screen screen({.viewport = {480, 160}});
  screen.mount(visible_notes, value);
  Element* notes = by_attr(screen.doc.root, "aria-label", "Notes");
  REQUIRE(notes);
  check_visible(screen, notes, {&value, 1});
  Array<Rect> glyph;
  text_field_range_rects(&screen.rt.text_input, notes, 2, 4, &glyph);
  REQUIRE(glyph.len == 1 && glyph[0].w() > 0);
  screen.resize({glyph[0].x0 + glyph[0].w() * 0.25f, 160});
  const Str clipped[] = {"WWé", "WWè"};
  check_visible(screen, notes, {clipped, 2});
}

// A line with right to left runs, cut by the window inside the glyph of value bytes [from, to):
// what shows is found in visual order, and its logical runs need not be contiguous.
void check_bidi_clip(Str value, u32 from, u32 to, Slice<const Str> expected) {
  testing::Screen screen({.viewport = {480, 160}});
  screen.mount(visible_notes, value);
  Element* notes = by_attr(screen.doc.root, "aria-label", "Notes");
  REQUIRE(notes);
  Array<Rect> glyph;
  text_field_range_rects(&screen.rt.text_input, notes, from, to, &glyph);
  REQUIRE(glyph.len == 1 && glyph[0].w() > 0);
  screen.resize({glyph[0].x0 + glyph[0].w() * 0.5f, 160});
  check_visible(screen, notes, expected);
}

TEST(a11y_win32_text_visible_ranges_rtl_clip) {
  // From the left: the third word, the second, the first. The window ends inside the second
  // word's middle letter, so the logical end shows, not the start.
  const Str shown = "\u05D4\u05D5 \u05D6\u05D7\u05D8";
  check_bidi_clip("\u05D0\u05D1\u05D2 \u05D3\u05D4\u05D5 \u05D6\u05D7\u05D8", 9, 11, {&shown, 1});
}

TEST(a11y_win32_text_visible_ranges_mixed_clip) {
  // From the left: "abc ", the Hebrew word last letter first, " def". The window ends inside
  // its middle letter: "abc " and the word's last two letters, not its first.
  const Str shown[] = {"abc ", "\u05D1\u05D2"};
  check_bidi_clip("abc \u05D0\u05D1\u05D2 def", 6, 8, {shown, 2});
}

TEST(a11y_win32_text_visible_ranges_unicode_breaks) {
  const Str values[] = {"A\u2028B", "A\u2029B"};
  for (Str value : values) {
    testing::Screen screen({.viewport = {480, 160}});
    screen.mount(visible_notes, value);
    check_visible(screen, by_attr(screen.doc.root, "aria-label", "Notes"), {&value, 1});
  }
}

Node* uppercase_notes(const Str& value) {
  return div("w-full overflow-x-auto", Textarea({.classes = "w-[400px] min-w-[400px] h-24 uppercase",
                                                       .default_value = value})->aria("label", "Notes"));
}

void check_expanded_strips(Str value, Str expected) {
  testing::Screen screen({.viewport = {480, 160}});
  screen.mount(uppercase_notes, value);
  Element* notes = by_attr(screen.doc.root, "aria-label", "Notes");
  REQUIRE(notes);
  Array<Rect> glyph;
  text_field_range_rects(&screen.rt.text_input, notes, 0, (u32)expected.len(), &glyph);
  REQUIRE(glyph.len == 1 && glyph[0].w() > 0);
  // Show a narrow strip strictly inside each half of the displayed SS, never the following X.
  f32 width = glyph[0].w();
  screen.resize({width / 8, 160});
  const f32 fractions[] = {0.25f, 0.75f};
  for (f32 fraction : fractions) {
    REQUIRE(scroll_to(notes->parent, {glyph[0].x0 + width * fraction, 0}));
    check_visible(screen, notes, {&expected, 1});
  }
}

TEST(a11y_win32_text_visible_ranges_expanded_source) {
  check_expanded_strips("ßx", "ß");
}

TEST(a11y_win32_text_visible_ranges_expanded_grapheme) {
  check_expanded_strips("ß\u0301x", "ß\u0301");
}

// One source grapheme far longer than the cluster look-back, uppercased (each mark shows as its
// own letter) on one line: a strip deep inside it exposes the whole grapheme, not the X after it
// nor a boundary inside it, in work linear in the grapheme.
TEST(a11y_win32_text_visible_ranges_long_grapheme_work) {
  constexpr u32 marks = 4000;
  String value("a");
  for (u32 i = 0; i < marks; ++i) value.append("\u0345");
  value.append('x');
  testing::Screen screen({.viewport = {480, 160}});
  screen.mount(+[](const Str& v) -> Node* {
    return div("w-full overflow-x-auto",
                  Textarea({.classes = "w-[60000px] min-w-[60000px] h-24 uppercase", .default_value = v})
                      ->aria("label", "Notes"));
  }, value.str());
  Element* notes = by_attr(screen.doc.root, "aria-label", "Notes");
  REQUIRE(notes);
  TextInput* ti = &screen.rt.text_input;
  u32 grapheme = (u32)value.len() - 1;
  Array<Rect> glyph;
  text_field_range_rects(ti, notes, 0, grapheme, &glyph);
  REQUIRE(glyph.len == 1 && glyph[0].w() > 0);
  f32 width = glyph[0].w();
  screen.resize({8, 160});
  const f32 fractions[] = {0.5f, 0.99f};
  for (f32 fraction : fractions) {
    REQUIRE(scroll_to(notes->parent, {glyph[0].x0 + width * fraction, 0}));
    Array<text_input_detail::VisibleSpan> spans;
    auto before = iw_test_utf8_decodes;
    text_input_detail::visible_ranges(ti, notes, &spans);
    auto work = iw_test_utf8_decodes - before;
    if (test::verbose()) printf("  strip at %.2f: %llu UTF-8 decodes\n", fraction, work);
    REQUIRE_EQ(spans.len, 1u);
    EXPECT_EQ(spans[0].from, 0u);
    EXPECT_EQ(spans[0].to, grapheme);
    EXPECTF(work <= 2 * marks, "strip at %.2f: %llu UTF-8 decodes", fraction, work);
  }
  Str whole = sub(value.str(), 0, grapheme);
  check_visible(screen, notes, {&whole, 1});
}
// The visible text is what the field shows, and scrolling a range into view moves the field's text
// so the range's first line is at the top (or its last at the bottom).
Node* FixedNotes() {
  return div("p-4", Textarea({.classes = "field-sizing-fixed h-24 min-h-0"})->aria("label", "Notes"));
}
TEST(a11y_win32_text_visible_ranges_follow_scrolling) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y visible text test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(FixedNotes);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  uia_detail::UiaBridge* b = uia_detail::uia_bridge(&app);
  REQUIRE(b);
  Element* notes = by_attr(app.rt.doc.root, "aria-label", "Notes");
  REQUIRE(notes);
  uia_detail::UiaNode* pt = uia_detail::uia_provider(b, access_node_make(b->tree, notes));
  REQUIRE(pt);
  String lines;
  for (u32 i = 1; i <= 40; i++) lines.appendf("line %u\n", i);
  Bstr all(lines.str());
  EXPECT(SUCCEEDED(pt->SetValue(all.b)));
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  Com<IUnknown> unk;
  REQUIRE(SUCCEEDED(pt->GetPatternProvider(UIA_TextPatternId, unk.out())) && unk);
  Com<ITextProvider> text;
  REQUIRE(SUCCEEDED(unk->QueryInterface(__uuidof(ITextProvider), (void**)text.out())) && text);
  auto visible = [&] {
    SAFEARRAY* arr = nullptr;
    String s("<none>");
    if (FAILED(text->GetVisibleRanges(&arr)) || !arr) return s;
    Com<ITextRangeProvider> r;
    if (arr->rgsabound[0].cElements >= 1 && ((IUnknown**)arr->pvData)[0] &&
        SUCCEEDED(((IUnknown**)arr->pvData)[0]->QueryInterface(__uuidof(ITextRangeProvider), (void**)r.out()))) {
      Bstr t;
      if (SUCCEEDED(r->GetText(-1, &t.b))) s = t.utf8();
    }
    g_uia.array_destroy(arr);
    return s;
  };
  auto has = [](const String& s, Str what) { return find(s.str(), what) >= 0; };
  String v = visible();
  EXPECT(starts_with(v.str(), "line 1\n"));
  EXPECT(!has(v, "line 40"));

  Com<ITextRangeProvider> doc, r20, r30;
  REQUIRE(SUCCEEDED(text->get_DocumentRange(doc.out())) && doc);
  Bstr l20(Str("line 20")), l30(Str("line 30"));
  REQUIRE(SUCCEEDED(doc->FindText(l20.b, FALSE, FALSE, r20.out())) && r20);
  REQUIRE(SUCCEEDED(doc->FindText(l30.b, FALSE, FALSE, r30.out())) && r30);
  EXPECT(SUCCEEDED(r20->ScrollIntoView(TRUE)));
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  v = visible();
  EXPECT(starts_with(v.str(), "line 20\n"));
  EXPECT(SUCCEEDED(r30->ScrollIntoView(FALSE)));
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  v = visible();
  EXPECT(has(v, "line 30") && !has(v, "line 31") && !has(v, "line 20\n"));
}

// A Scroll handler releases the field while a range scrolls into view (its element stays): the
// reveal is cancelled, and the provider does not retry with the element (the page around it stays).
static AppWindow* g_release_app;
static Element* g_release_el;
static u32 g_page_scrolls;
Node* ReleasedNotes() {
  return div("h-40 overflow-auto", div("h-96"),
                Textarea({.classes = "field-sizing-fixed h-24 min-h-0"})
                    ->aria("label", "Notes")
                    ->on(EventType::Scroll,
                         [](Event&) {
                           if (g_release_app && g_release_el) text_input_release(&g_release_app->rt.text_input, g_release_el);
                         }),
                div("h-96"))
      ->on(EventType::Scroll, [](Event&) { g_page_scrolls++; });
}
TEST(a11y_win32_range_scroll_cancelled_is_not_retried) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y released field test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(ReleasedNotes);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  uia_detail::UiaBridge* b = uia_detail::uia_bridge(&app);
  REQUIRE(b);
  Element* notes = by_attr(app.rt.doc.root, "aria-label", "Notes");
  REQUIRE(notes);
  uia_detail::UiaNode* pt = uia_detail::uia_provider(b, access_node_make(b->tree, notes));
  REQUIRE(pt);
  String lines;
  for (u32 i = 1; i <= 40; i++) lines.appendf("line %u\n", i);
  Bstr all(lines.str());
  EXPECT(SUCCEEDED(pt->SetValue(all.b)));
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  Com<IUnknown> unk;
  REQUIRE(SUCCEEDED(pt->GetPatternProvider(UIA_TextPatternId, unk.out())) && unk);
  Com<ITextProvider> text;
  REQUIRE(SUCCEEDED(unk->QueryInterface(__uuidof(ITextProvider), (void**)text.out())) && text);
  Com<ITextRangeProvider> doc, r30;
  REQUIRE(SUCCEEDED(text->get_DocumentRange(doc.out())) && doc);
  Bstr what("line 30");
  REQUIRE(SUCCEEDED(doc->FindText(what.b, FALSE, FALSE, r30.out())) && r30);
  g_release_app = &app;
  g_release_el = notes;
  g_page_scrolls = 0;
  EXPECT(SUCCEEDED(r30->ScrollIntoView(TRUE)));
  g_release_app = nullptr;
  g_release_el = nullptr;
  EXPECT(!notes->text_field());
  EXPECT_EQ(g_page_scrolls, 0u);
}
// A screen reader that leaves, the page changing from code alone (no input), and one that comes
// back. What decides the work is what is subscribed, not whether a client calls: while UI
// Automation keeps subscriptions for the window (it keeps the ones it made, past their client),
// the tree reports every change; once none is left, frames do no accessibility work and raise
// nothing (counted, not timed). Either way, the client that comes back reads the page as it is.
// Its own process: no earlier client's subscriptions are left.
ISOLATED_TEST(a11y_win32_client_leaves_and_returns) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y client gone test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(Controls);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  Handler h;
  h.quiet = true;
  with_client(app, [&](Client& c) {
    PROPERTYID props[] = {UIA_NamePropertyId};
    EXPECT(SUCCEEDED(c.a->AddPropertyChangedEventHandlerNativeArray(c.root, TreeScope_Subtree, nullptr, &h, props, 1)));
    EXPECT(SUCCEEDED(c.a->AddStructureChangedEventHandler(c.root, TreeScope_Subtree, nullptr, &h)));
    Com<IUIAutomationElement> count;
    REQUIRE(c.named("Count 0", UIA_ButtonControlTypeId, &count));
    Com<IUIAutomationInvokePattern> invoke;
    REQUIRE(c.pattern(count.p, UIA_InvokePatternId, &invoke));
    EXPECT(SUCCEEDED(invoke->Invoke()));
    EXPECT(eventually([&] { return name_of(count.p).str() == "Count 1"; }));
  });
  auto* b = (uia_detail::UiaBridge*)app.access;
  REQUIRE(b && app.rt.doc.access);
  AccessTree* t = app.rt.doc.access;
  EXPECT(t->stats.work > 0);
  // What goes, goes as UI Automation tells the root (on this thread, through messages).
  for (u64 end = time_ns() + 2'000'000'000ull; time_ns() < end; Sleep(5)) pump();
  bool kept = b->advised > 0;
  u64 raised = 0;
  Fn<void(AccessTree*)> inner = t->on_events;
  t->on_events = [&raised, &inner](AccessTree* x) {
    raised += x->events.len;
    inner(x);
  };
  Element* button = by_attr(app.rt.doc.root, "id", "count");
  REQUIRE(button);
  // The page changes from code alone, no input.
  u64 work = t->stats.work - t->stats.synced, skipped = t->stats.skipped;
  u32 presses = 30;
  for (u32 i = 0; i < presses; i++) {
    access_activate(&app.rt.doc, button);
    for (u32 k = 0; k < 10 && app.rt.pending(); k++) clock += 16'000'000, app.on_frame(app.window);
    pump();
  }
  if (kept) {
    EXPECT(raised >= presses);  // a name change each
  } else {
    EXPECT_EQ(t->stats.work - t->stats.synced, work);
    EXPECT_EQ(raised, 0ull);
    EXPECT(t->stats.skipped >= skipped + presses);
  }

  // It comes back: the tree it reads is current.
  String label, now;
  label.appendf("Count %u", 1 + presses);
  access_name(&app.rt.doc, button, &now);
  EXPECT_EQ(now.str(), label.str());
  with_client(app, [&](Client& c) {
    Com<IUIAutomationElement> count;
    EXPECT(c.named(label.str(), UIA_ButtonControlTypeId, &count));
  });
  if (!kept) {
    EXPECT(t->stats.syncs > 0);  // it caught the sleeping tree up
  }
  t->on_events = inner;
}

// ---------------------------------------------------------------------------------------------
// Subscriptions (the root's IRawElementProviderAdviseEvents, called directly as UI Automation does)

struct Heard {
  u32 n[(u32)AccessEventType::Count] = {};
  u32 operator[](AccessEventType t) const { return n[(u32)t]; }
};

// Counts the events the tree hands the bridge, and runs frames.
struct Advising {
  u64 clock = 1000000000;
  AppWindow app{RuntimeOptions{.now = [this] { return clock; }}};
  uia_detail::UiaBridge* b = nullptr;
  Com<IRawElementProviderAdviseEvents> adv;
  Heard heard;
  Fn<void(AccessTree*)> inner;
  bool open(Node* (*component)() = Controls) {
    if (!app.open({.title = "inkwell a11y advise test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None})) return false;
    app.window->shown = true;
    app.rt.mount(component);
    frames();
    b = uia_detail::uia_bridge(&app);
    if (!b) return false;
    uia_detail::UiaNode* root = uia_detail::uia_provider(b, access_node_make(b->tree, app.rt.doc.root));
    if (!root || FAILED(root->QueryInterface(__uuidof(IRawElementProviderAdviseEvents), (void**)adv.out())) || !adv) return false;
    inner = b->tree->on_events;
    b->tree->on_events = [this](AccessTree* x) {
      for (const AccessEvent& e : x->events) heard.n[(u32)e.type]++;
      inner(x);
    };
    frames();
    return true;
  }
  ~Advising() {
    if (b && app.rt.doc.access) app.rt.doc.access->on_events = inner;
  }
  void frames() {
    for (u32 i = 0; i < 10; i++) clock += 16'000'000, app.on_frame(app.window);
  }
  // A property change subscription's array (the properties).
  static SAFEARRAY* props(PROPERTYID id) {
    SAFEARRAY* sa = g_uia.array_create(VT_I4, 0, 1);
    if (sa) ((LONG*)sa->pvData)[0] = id;
    return sa;
  }
  // A subscription, then frames (the first change after it is the next test's).
  void add(EVENTID ev, PROPERTYID prop = 0) {
    SAFEARRAY* sa = prop ? props(prop) : nullptr;
    adv->AdviseEventAdded(ev, sa);
    if (sa) g_uia.array_destroy(sa);
    frames();
  }
  void remove(EVENTID ev, PROPERTYID prop = 0) {
    SAFEARRAY* sa = prop ? props(prop) : nullptr;
    adv->AdviseEventRemoved(ev, sa);
    if (sa) g_uia.array_destroy(sa);
  }
  // The count button's name changes; the name events that came of it.
  u32 rename() {
    u32 was = heard[AccessEventType::Name];
    access_activate(&app.rt.doc, by_attr(app.rt.doc.root, "id", "count"));
    frames();
    return heard[AccessEventType::Name] - was;
  }
  u32 refocus(Str label) {
    u32 was = heard[AccessEventType::Focus];
    focus(&app.rt.doc, by_attr(app.rt.doc.root, "aria-label", label), true);
    frames();
    return heard[AccessEventType::Focus] - was;
  }
  // User inputs that reach no client (a key nobody handles), frames after each.
  void inputs(u32 n) {
    for (u32 i = 0; i < n; i++) {
      app.rt.input({.kind = platform::EventKind::KeyDown, .key = platform::Key::Shift});
      app.rt.input({.kind = platform::EventKind::KeyUp, .key = platform::Key::Shift});
      frames();
    }
  }
  // The Name field's value changes now, no frame: the tree hears of it at once (the next frame
  // reports it).
  void type(Str s) { text_field_insert(&app.rt.text_input, by_attr(app.rt.doc.root, "aria-label", "Name"), s); }
};

// UI Automation tracking the focus subscribes with no property array: that is a listener (the
// only one, for a client listening to the focus alone).
TEST(a11y_win32_advise_focus_only) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  EXPECT_EQ(a.refocus("Name"), 0u);  // nobody listens
  a.add(UIA_AutomationFocusChangedEventId);
  EXPECT_EQ(a.refocus("Notes"), 1u);
  a.remove(UIA_AutomationFocusChangedEventId);
  EXPECT_EQ(a.refocus("Name"), 0u);
}

// A subscription with no array followed by a client's property subscription: both count.
TEST(a11y_win32_advise_interleaved) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_StructureChangedEventId);
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.rename(), 1u);
  a.remove(UIA_StructureChangedEventId);
  EXPECT_EQ(a.rename(), 1u);  // the property subscription is still there
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.rename(), 0u);
}

// Two listeners to the same event, with and without arrays, leave one at a time.
TEST(a11y_win32_advise_two_listeners_leave_apart) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_AutomationFocusChangedEventId);
  a.add(UIA_AutomationFocusChangedEventId);
  a.remove(UIA_AutomationFocusChangedEventId);
  EXPECT_EQ(a.refocus("Name"), 1u);
  a.remove(UIA_AutomationFocusChangedEventId);
  EXPECT_EQ(a.refocus("Notes"), 0u);
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.rename(), 1u);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.rename(), 0u);
}

// A client subscribes to a sleeping tree, the page changes once, one frame runs: that change is
// reported, once, and none made before the subscription is.
TEST(a11y_win32_first_change_after_subscribing) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  EXPECT_EQ(a.rename(), 0u);  // asleep
  EXPECT_EQ(a.rename(), 0u);
  EXPECT(a.app.rt.doc.access->asleep);
  SAFEARRAY* sa = Advising::props(UIA_NamePropertyId);
  a.adv->AdviseEventAdded(UIA_AutomationPropertyChangedEventId, sa);
  g_uia.array_destroy(sa);
  u32 was = a.heard[AccessEventType::Name];
  access_activate(&a.app.rt.doc, by_attr(a.app.rt.doc.root, "id", "count"));
  a.clock += 16'000'000;
  a.app.on_frame(a.app.window);
  EXPECT_EQ(a.heard[AccessEventType::Name] - was, 1u);
  a.frames();
  EXPECT_EQ(a.heard[AccessEventType::Name] - was, 1u);
}

// A passive listener (it subscribed, then only waits for events, calling nothing) keeps hearing
// through any number of user inputs.
TEST(a11y_win32_passive_listener_keeps_hearing) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.inputs(6);
  EXPECT_EQ(a.rename(), 1u);
  a.inputs(6);
  EXPECT_EQ(a.rename(), 1u);
}

// A client that left with no input after it: what it subscribed goes, what is left (a focus
// subscription) costs a look at the focus, not a walk, and still hears the focus move.
TEST(a11y_win32_departed_client_no_inputs) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_AutomationFocusChangedEventId);
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.rename(), 1u);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.frames();
  AccessTree* t = a.app.rt.doc.access;
  u64 work = t->stats.work - t->stats.synced;
  EXPECT_EQ(a.rename(), 0u);
  EXPECT_EQ(a.rename(), 0u);
  EXPECT_EQ(t->stats.work - t->stats.synced, work);
  EXPECT_EQ(a.refocus("Notes"), 1u);
}

// The focus moves A (listening to the focus alone), B (listening to all), then back to A as the
// tree goes back to the focus alone: the move to A is reported, from the focus last reported (B).
TEST(a11y_win32_focus_back_after_waking) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_AutomationFocusChangedEventId);
  a.inputs(6);
  EXPECT_EQ(a.refocus("Name"), 1u);
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.refocus("Notes"), 1u);
  a.inputs(5);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  Element* name = by_attr(a.app.rt.doc.root, "aria-label", "Name");
  u32 was = a.heard[AccessEventType::Focus];
  focus(&a.app.rt.doc, name, true);
  a.inputs(1);
  EXPECT_EQ(a.heard[AccessEventType::Focus] - was, 1u);
  AccessTree* t = a.app.rt.doc.access;
  EXPECT(t->focus && t->focus->el == name);
}

// Nobody listens and no frame ran since (the tree did not sleep): a change made then is not news
// to a subscription that comes before the next frame. One made after it is.
TEST(a11y_win32_resubscribe_before_a_frame) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT(!a.app.rt.doc.access->asleep);
  u32 was = a.heard[AccessEventType::TextChanged];
  a.type("x");
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.heard[AccessEventType::TextChanged] - was, 0u);
  a.type("y");
  a.frames();
  EXPECT_EQ(a.heard[AccessEventType::TextChanged] - was, 1u);
}

// A second subscription at the level already heard consumes nothing: a change made before it, after
// the first, is reported. The same from the focus alone to all: a focus move is still reported.
TEST(a11y_win32_second_subscription_consumes_nothing) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open());
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.inputs(6);
  u32 was = a.heard[AccessEventType::TextChanged];
  a.type("x");
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.heard[AccessEventType::TextChanged] - was, 1u);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.remove(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  a.add(UIA_AutomationFocusChangedEventId);
  was = a.heard[AccessEventType::Focus];
  focus(&a.app.rt.doc, by_attr(a.app.rt.doc.root, "aria-label", "Notes"), true);
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  EXPECT_EQ(a.heard[AccessEventType::Focus] - was, 1u);
}
// Parts a test shows and hides (bits of the state): 1 renames the label button, 2 hides First, 4
// shows Second (a leaf each, so Second may get First's address), 8 shows a menu, 16 focuses
// Second once it is there (an effect: before the frame's accessibility update).
StateHandle<i32> g_shift;
Node* Shifting() {
  StateHandle<i32> s = use_state(0);
  g_shift = s;
  i32 v = s.get();
  Document* doc = document();
  use_effect(
      [doc] {
        if (g_shift.get() & 16) focus(doc, by_attr(doc->root, "aria-label", "Second"), true);
      },
      v);
  return div("flex flex-col gap-2 p-4", Button({}, fmt("%s", (v & 1) ? "Beta" : "Alpha"))->attr("id", "label"),
                (v & 2) ? nullptr : div("h-6 w-20")->tab_index(0)->aria("label", "First"),
                (v & 4) ? div("h-6 w-20")->tab_index(0)->aria("label", "Second") : nullptr,
                (v & 8) ? div("flex flex-col", div("p-1", "Open")->role("menuitem")->tab_index(-1))->role("menu")->aria("label", "Actions")
                        : nullptr);
}

// Listening to the focus alone: the focused element goes and a new one, at its address, takes the
// focus before the next accessibility update. That is a focus move.
TEST(a11y_win32_focus_moves_to_a_reused_address) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(Shifting));
  a.add(UIA_AutomationFocusChangedEventId);
  Document* doc = &a.app.rt.doc;
  Element* first = by_attr(doc->root, "aria-label", "First");
  EXPECT_EQ(a.refocus("First"), 1u);
  g_shift.set(2);
  a.app.rt.ui.render();  // First goes, no frame
  u32 was = a.heard[AccessEventType::Focus];
  g_shift.set(2 | 4 | 16);
  a.frames();
  Element* second = by_attr(doc->root, "aria-label", "Second");
  REQUIRE(second && second == first);  // the pool gave it the address
  EXPECT_EQ(a.heard[AccessEventType::Focus] - was, 1u);
  AccessTree* t = doc->access;
  EXPECT(t->focus && t->focus->el == second);
}

// A menu open while nobody listens, the first subscription (menus closing), the menu goes before
// the next frame: its closing is reported.
TEST(a11y_win32_menu_closes_after_the_first_subscription) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(Shifting));
  g_shift.set(8);
  a.frames();
  EXPECT(a.app.rt.doc.access->asleep);
  a.adv->AdviseEventAdded(UIA_MenuClosedEventId, nullptr);
  u32 was = a.heard[AccessEventType::MenuClosed];
  g_shift.set(0);
  a.frames();
  EXPECT_EQ(a.heard[AccessEventType::MenuClosed] - was, 1u);
}

// While the focus move is raised (a focus-only listener), the handler renames Alpha to Beta,
// subscribes to names and renames back before the next frame: Beta to Alpha is reported.
TEST(a11y_win32_subscribe_while_the_focus_is_raised) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(Shifting));
  a.add(UIA_AutomationFocusChangedEventId);
  AccessTree* t = a.app.rt.doc.access;
  Fn<void(AccessTree*)> outer = t->on_events;
  bool once = false;
  t->on_events = [&](AccessTree* x) {
    outer(x);
    if (once) return;
    once = true;
    g_shift.set(1);
    a.app.rt.ui.render();
    SAFEARRAY* sa = Advising::props(UIA_NamePropertyId);
    a.adv->AdviseEventAdded(UIA_AutomationPropertyChangedEventId, sa);
    g_uia.array_destroy(sa);
    g_shift.set(0);
    a.app.rt.ui.render();
  };
  u32 was = a.heard[AccessEventType::Name];
  EXPECT_EQ(a.refocus("First"), 1u);
  EXPECT(once);
  EXPECT_EQ(a.heard[AccessEventType::Name] - was, 1u);
  t->on_events = outer;
}

// Menu closings as UI Automation raises them (the native call), around the real one.
static decltype(g_uia.raise_event) g_raise_real;
static u32 g_menus_closed;
static HRESULT WINAPI counting_raise(IRawElementProviderSimple* p, EVENTID id) {
  if (id == UIA_MenuClosedEventId) g_menus_closed++;
  return g_raise_real(p, id);
}
struct CountRaises {
  CountRaises() {
    g_raise_real = g_uia.raise_event;
    g_uia.raise_event = counting_raise;
    g_menus_closed = 0;
  }
  ~CountRaises() { g_uia.raise_event = g_raise_real; }
};

// The menu nobody asked for (no provider) closes after the first subscription: UI Automation
// raises the closing (from the menu's retained node).
TEST(a11y_win32_unqueried_menu_close_is_raised) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(Shifting));
  g_shift.set(8);
  a.frames();
  a.adv->AdviseEventAdded(UIA_MenuClosedEventId, nullptr);
  Element* menu = by_attr(a.app.rt.doc.root, "aria-label", "Actions");
  AccessNode* n = menu ? access_node(a.app.rt.doc.access, menu) : nullptr;
  REQUIRE(n && !n->platform);
  CountRaises raises;
  g_shift.set(0);
  a.frames();
  EXPECT_EQ(g_menus_closed, 1u);
}

// While the focus move is raised (a focus-only listener), the handler closes a menu a client had
// asked for, then subscribes to menus closing: that closing came before the subscription and is
// not raised.
TEST(a11y_win32_subscribe_after_a_menu_closed_in_delivery) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(Shifting));
  g_shift.set(8);
  a.frames();
  a.add(UIA_AutomationFocusChangedEventId);
  Element* menu = by_attr(a.app.rt.doc.root, "aria-label", "Actions");
  REQUIRE(menu);
  IRawElementProviderFragment* asked = uia_detail::uia_fragment(a.b, menu);
  REQUIRE(asked);
  asked->Release();
  AccessTree* t = a.app.rt.doc.access;
  Fn<void(AccessTree*)> outer = t->on_events;
  bool once = false;
  t->on_events = [&](AccessTree* x) {
    outer(x);
    if (once) return;
    once = true;
    g_shift.set(0);
    a.app.rt.ui.render();
    a.adv->AdviseEventAdded(UIA_MenuClosedEventId, nullptr);
  };
  CountRaises raises;
  u32 was = a.heard[AccessEventType::MenuClosed];
  EXPECT_EQ(a.refocus("First"), 1u);
  EXPECT(once);
  EXPECT_EQ(a.heard[AccessEventType::MenuClosed] - was, 0u);
  EXPECT_EQ(g_menus_closed, 0u);
  t->on_events = outer;
}
// Reentrant access_disable during uia_raise: provider must stay alive across the in-flight raise,
// follow-up raises in Selected/States must not run on a disconnected/freed provider, and a
// subsequent MenuClosed event must not allocate a leaked UiaNode onto a disabled tree.
static StateHandle<i32> g_disable_raise;
static Node* DisableDuringRaiseApp() {
  StateHandle<i32> s = use_state(0);
  g_disable_raise = s;
  i32 v = s.get();
  return div("flex flex-col gap-2 p-4",
           div("h-6 w-20", "Item")->role("option")->aria("selected", (v & 1) ? Str("true") : Str("false")),
           div("h-6 w-20")
               ->role("textbox")
               ->aria("label", "Field")
               ->aria("readonly", (v & 2) ? Str("true") : Str("false"))
               ->aria("required", (v & 2) ? Str("true") : Str("false")),
           div((v & 8) ? Str("hidden") : Str("flex flex-col"), div("p-1", "Open")->role("menuitem")->tab_index(-1))
               ->role("menu")
               ->aria("label", "Actions"))
      ->role("region")
      ->aria("label", (v & 4) ? Str("Beta") : Str("Alpha"));
}

static decltype(g_uia.raise_property) g_prop_real;
static Document* g_disable_doc;
static PROPERTYID g_disable_on_prop;
static u32 g_disable_hits;
static u32 g_prop_after_disable;
static u32 g_event_after_disable;
static bool g_disabled_fired;

static HRESULT WINAPI disable_on_prop(IRawElementProviderSimple* p, PROPERTYID id, VARIANT old_v, VARIANT new_v) {
  if (g_disabled_fired) {
    g_prop_after_disable++;
    // Touch the provider: if access_disable already freed UiaNode, ASan reports heap-use-after-free.
    p->AddRef();
    p->Release();
    return S_OK;
  }
  if (id == g_disable_on_prop && g_disable_doc) {
    g_disable_hits++;
    g_disabled_fired = true;
    access_disable(g_disable_doc);
    // Provider must remain alive until the current raise call returns.
    p->AddRef();
    p->Release();
    return S_OK;
  }
  return g_prop_real(p, id, old_v, new_v);
}

static HRESULT WINAPI check_event_after_disable(IRawElementProviderSimple* p, EVENTID id) {
  if (g_disabled_fired) {
    g_event_after_disable++;
    p->AddRef();
    p->Release();
    return S_OK;
  }
  return g_raise_real(p, id);
}

struct DisableRaiseHooks {
  DisableRaiseHooks(Document* doc, PROPERTYID prop) {
    g_prop_real = g_uia.raise_property;
    g_raise_real = g_uia.raise_event;
    g_disable_doc = doc;
    g_disable_on_prop = prop;
    g_disable_hits = 0;
    g_prop_after_disable = 0;
    g_event_after_disable = 0;
    g_disabled_fired = false;
    g_uia.raise_property = disable_on_prop;
    g_uia.raise_event = check_event_after_disable;
  }
  ~DisableRaiseHooks() {
    g_uia.raise_property = g_prop_real;
    g_uia.raise_event = g_raise_real;
    g_disable_doc = nullptr;
  }
};

TEST(a11y_win32_disable_during_selected_raise_no_uaf) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(DisableDuringRaiseApp));
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  DisableRaiseHooks hooks(&a.app.rt.doc, UIA_SelectionItemIsSelectedPropertyId);
  g_disable_raise.set(1);
  a.frames();
  EXPECT_EQ(g_disable_hits, 1u);
  EXPECT_EQ(g_prop_after_disable, 0u);
  EXPECT_EQ(g_event_after_disable, 0u);
  EXPECT(!a.app.rt.doc.access);
}

TEST(a11y_win32_disable_during_states_raise_no_uaf) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(DisableDuringRaiseApp));
  a.add(UIA_AutomationPropertyChangedEventId, UIA_NamePropertyId);
  DisableRaiseHooks hooks(&a.app.rt.doc, UIA_ValueIsReadOnlyPropertyId);
  g_disable_raise.set(2);
  a.frames();
  EXPECT_EQ(g_disable_hits, 1u);
  EXPECT_EQ(g_prop_after_disable, 0u);
  EXPECT_EQ(g_event_after_disable, 0u);
  EXPECT(!a.app.rt.doc.access);
}

TEST(a11y_win32_disable_before_menu_closed_no_leak) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  Advising a;
  REQUIRE(a.open(DisableDuringRaiseApp));
  a.add(UIA_MenuClosedEventId);
  Element* menu = by_attr(a.app.rt.doc.root, "aria-label", "Actions");
  AccessNode* mn = menu ? access_node(a.app.rt.doc.access, menu) : nullptr;
  REQUIRE(mn && !mn->platform);
  u32 names_before = a.heard[AccessEventType::Name];
  u32 closed_before = a.heard[AccessEventType::MenuClosed];
  struct Probe {
    Fn<void(AccessTree*)> outer;
    AccessNode* mn = nullptr;
    bool saw_menu_after_name = false;
    bool menu_platform_stayed_null = false;
  } probe{a.app.rt.doc.access->on_events, mn};
  a.app.rt.doc.access->on_events = [&probe](AccessTree* x) {
    bool saw_name = false;
    for (const AccessEvent& e : x->events) {
      if (e.type == AccessEventType::Name) saw_name = true;
      if (e.type == AccessEventType::MenuClosed && saw_name) probe.saw_menu_after_name = true;
    }
    probe.outer(x);
    probe.menu_platform_stayed_null = (probe.mn->platform == nullptr);
  };
  DisableRaiseHooks hooks(&a.app.rt.doc, UIA_NamePropertyId);
  // Same frame: rename the earlier button (Name) and hide the menu (MenuClosed).
  g_disable_raise.set(4 | 8);
  a.frames();
  EXPECT(probe.saw_menu_after_name);
  EXPECT_EQ(a.heard[AccessEventType::Name] - names_before, 1u);
  EXPECT_EQ(a.heard[AccessEventType::MenuClosed] - closed_before, 1u);
  EXPECT_EQ(g_disable_hits, 1u);
  EXPECT_EQ(g_event_after_disable, 0u);
  EXPECT(probe.menu_platform_stayed_null);
  EXPECT(!a.app.rt.doc.access);
}

// A second screen reader listening only to the focus: UI Automation does not subscribe again (it
// kept what it subscribed for the first, which left), yet the second hears the focus move.
TEST(a11y_win32_second_focus_client_hears) {
  if (!iw::test_platform::platform_ready()) return;
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  if (skip_without_focus_tracking()) return;
  u64 clock = 1000000000;
  AppWindow app(RuntimeOptions{.now = [&clock] { return clock; }});
  REQUIRE(app.open({.title = "inkwell a11y second client test", .width = 640, .height = 900}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(Controls);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  Handler first;
  first.quiet = true;
  with_client(app, [&](Client& c) {
    EXPECT(SUCCEEDED(c.a->AddFocusChangedEventHandler(nullptr, &first)));
    Com<IUIAutomationElement> accept;
    REQUIRE(c.named("Accept", 0, &accept));
    EXPECT(SUCCEEDED(accept->SetFocus()));
  });
  for (u64 end = time_ns() + 1'000'000'000ull; time_ns() < end; Sleep(5)) {
    pump();
    for (u32 i = 0; i < 10 && app.rt.pending(); i++) clock += 16'000'000, app.on_frame(app.window);
  }
  Handler second;
  with_client(app, [&](Client& c) {
    EXPECT(SUCCEEDED(c.a->AddFocusChangedEventHandler(nullptr, &second)));
    Com<IUIAutomationElement> name;
    REQUIRE(c.named("Name", UIA_EditControlTypeId, &name));
    EXPECT(SUCCEEDED(name->SetFocus()));
    EXPECT(eventually([&] { return second.seen(second.focus_name_heard); }));
  });
}

// ---------------------------------------------------------------------------------------------
// Overhead (#99): the gallery's frames without a client, with one that walked the whole tree and
// listens for events, and after it left. Prints its numbers with -v.

struct Cost {
  f64 frame_ms = 0, access_ms = 0, allocs = 0;
  f64 raise_ms = 0, events = 0;  // of access_ms: handing the events to UI Automation (UiaRaise*)
};

// Times the bridge's on_events (the UiaRaise* calls) inside access_frame.
struct Raise {
  Fn<void(AccessTree*)> inner;
  u64 ns = 0, events = 0;
  u64 type_ns[(u32)AccessEventType::Count] = {}, type_n[(u32)AccessEventType::Count] = {};
};
Raise* g_raise = nullptr;

// rounds of: toggle the checkbox (a small change), then navigate away and back (a page replaced).
Cost workload(AppWindow& app, Router& router, u32 rounds, u64* clock) {
  Cost c;
  u32 frames = 0;
  auto run = [&] {
    for (u32 i = 0; i < 100 && app.rt.pending(); i++) {
      *clock += 16'000'000;
      u64 a0 = heap_alloc_count(), t0 = time_ns(), r0 = g_raise ? g_raise->ns : 0, e0 = g_raise ? g_raise->events : 0;
      app.on_frame(app.window);
      c.frame_ms += (f64)(time_ns() - t0) / 1e6;
      if (g_raise) c.raise_ms += (f64)(g_raise->ns - r0) / 1e6, c.events += (f64)(g_raise->events - e0);
      c.allocs += (f64)(heap_alloc_count() - a0);
      c.access_ms += app.rt.stats.access_ms;
      frames++;
      pump();
    }
  };
  for (u32 r = 0; r < rounds; r++) {
    Element* terms = by_attr(app.rt.doc.root, "id", "terms");
    if (!terms) break;
    access_activate(&app.rt.doc, terms);
    run();
    router.navigate("/card");
    run();
    router.navigate("/checkbox");
    run();
  }
  if (frames) c.frame_ms /= frames, c.access_ms /= frames, c.allocs /= frames, c.raise_ms /= frames, c.events /= frames;
  return c;
}

usize private_bytes() {
  PROCESS_MEMORY_COUNTERS_EX m{};
  m.cb = sizeof m;
  return K32GetProcessMemoryInfo(GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*)&m, sizeof m) ? m.PrivateUsage : 0;
}

// The tree's own storage: node blocks, its maps and the bridge's providers.
usize tree_bytes(const AccessTree* t, u32* providers) {
  usize b = sizeof(AccessTree) + t->blocks.len * kAccessNodeBlock * sizeof(AccessNode);
  b += t->nodes.cap * (sizeof(u32) + sizeof(const Element*) + sizeof(AccessNode*));
  b += t->ids.cap * (sizeof(u32) + sizeof(u64) + sizeof(Element*));
  b += t->id_keys.cap * (sizeof(u32) + sizeof(const Element*) + sizeof(u64));
  *providers = 0;
  for (const AccessNode* blk : t->blocks)
    for (u32 i = 0; i < kAccessNodeBlock; i++)
      if (blk[i].platform) (*providers)++;
  return b + *providers * sizeof(uia_detail::UiaNode) + sizeof(uia_detail::UiaBridge);
}

// The overhead test's client thread: walks every element (a provider each) and listens to focus,
// property and structure events, as a screen reader does, until told to leave.
struct Listener {
  test::ThreadFlag ready, leave, done;
  Handler h;
  u32 elements = 0;
  HWND hwnd = nullptr;
};

void listen(Listener* l) {
  platform::g.ole.CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  Client c;
  if (SUCCEEDED(platform::g.ole.CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IUIAutomation),
                                                 (void**)&c.a)) &&
      c.a && SUCCEEDED(c.a->ElementFromHandle(l->hwnd, &c.root)) && c.root) {
    PROPERTYID props[] = {UIA_NamePropertyId, UIA_ToggleToggleStatePropertyId, UIA_ValueValuePropertyId};
    c.a->AddFocusChangedEventHandler(nullptr, &l->h);
    c.a->AddPropertyChangedEventHandlerNativeArray(c.root, TreeScope_Subtree, nullptr, &l->h, props, 3);
    c.a->AddStructureChangedEventHandler(c.root, TreeScope_Subtree, nullptr, &l->h);
    Com<IUIAutomationCondition> all;
    Com<IUIAutomationElementArray> found;
    int n = 0;
    if (SUCCEEDED(c.a->get_RawViewCondition(all.out())) && SUCCEEDED(c.root->FindAll(TreeScope_Subtree, all.p, found.out())) &&
        SUCCEEDED(found->get_Length(&n)))
      l->elements = (u32)n;
    found.reset();
    l->ready = true;
    while (!l->leave) Sleep(1);
    c.a->RemoveAllEventHandlers();
    c.root->Release();
  }
  if (c.a) c.a->Release();
  l->ready = true;
  platform::g.ole.CoUninitialize();
  l->done = true;
}
// Its own process: UI Automation is not loaded yet, so the private bytes measure what loading it
// costs (an app loads it at a client's first request), apart from a client attaching.
ISOLATED_TEST(a11y_win32_overhead) {
  if (!iw::test_platform::platform_ready()) return;
  usize unloaded = private_bytes();
  REQUIRE(uia_detail::uia_load() && platform::load_ole());
  usize loaded = private_bytes();
  // After the load is measured (the probe is a client: what a client's arrival costs below leaves
  // out UI Automation's one-time client setup).
  if (skip_without_focus_tracking()) return;
  u32 rounds = test::verbose() ? 60 : 3;
  u64 clock = 1000000000;
  Router router(gallery::routes::kTable, {.initial = "/checkbox"});
  AppWindow app(RuntimeOptions{.stage_times = true, .now = [&clock] { return clock; }});  // stage times: access_ms
  REQUIRE(app.open({.title = "inkwell a11y overhead", .width = 1280, .height = 820}, {.gpu = gpu::SurfaceGpu::None}));
  app.window->shown = true;
  app.rt.mount(gallery::Gallery, gallery::GalleryProps{.app = &app, .router = &router, .stats = false});
  app.rt.theme.set_root_classes(gallery::kRootLight);
  for (u32 i = 0; i < 100 && app.rt.pending(); i++) app.on_frame(app.window);
  REQUIRE(by_attr(app.rt.doc.root, "id", "terms"));
  workload(app, router, 2, &clock);  // warm caches
  Cost none = workload(app, router, rounds, &clock);
  EXPECT(!app.access);
  EXPECT_EQ(none.access_ms, 0.0);
  // What freeing an unused tree would save and cost: building it again (a client's first call).
  f64 build_ms = 1e9;
  usize build_bytes = 0;
  if (test::verbose()) {
    for (u32 i = 0; i < 20; i++) {
      u64 t0 = time_ns();
      AccessTree* bt = access_enable(&app.rt.doc, &app.rt.text_input);
      f64 ms = (f64)(time_ns() - t0) / 1e6;
      build_ms = ms < build_ms ? ms : build_ms;
      u32 unused = 0;
      build_bytes = tree_bytes(bt, &unused) - sizeof(uia_detail::UiaBridge);
      access_disable(&app.rt.doc);
    }
  }

  // A client arrives (listen).
  usize before = private_bytes();
  Listener l;
  l.h.quiet = true;
  l.hwnd = (HWND)platform::window_native(app.window);
  Thread* t = thread_start([l = &l] { listen(l); }, "uia client");
  while (!l.ready) {
    pump();
    for (u32 i = 0; i < 10 && app.rt.pending(); i++) app.on_frame(app.window);
    Sleep(1);
  }
  bool connected = app.access && app.rt.doc.access;
  EXPECT(connected);
  usize after = private_bytes();
  u32 providers = 0, nodes = 0;
  usize tree = connected ? tree_bytes(app.rt.doc.access, &providers) : 0;
  Raise raise;
  if (connected) {
    AccessTree* at = app.rt.doc.access;
    nodes = at->stats.nodes;
    raise.inner = at->on_events;
    at->on_events = [r = &raise](AccessTree* x) {
      // One event at a time, to see which kinds cost.
      AccessEvent* all = x->events.data;
      u32 len = x->events.len;
      for (u32 i = 0; i < len; i++) {
        x->events.data = all + i;
        x->events.len = 1;
        u64 t0 = time_ns();
        r->inner(x);
        u64 d = time_ns() - t0;
        r->ns += d;
        r->type_ns[(u32)all[i].type] += d;
        r->type_n[(u32)all[i].type]++;
      }
      x->events.data = all;
      x->events.len = len;
      r->events += len;
    };
    g_raise = &raise;
  }
  Cost listening = workload(app, router, rounds, &clock);
  l.leave = true;
  while (!l.done) {
    pump();
    Sleep(1);
  }
  thread_join(t);
  // Its subscriptions go (UI Automation tells the root through messages).
  for (u64 end = time_ns() + 5'000'000'000ull; app.access && ((uia_detail::UiaBridge*)app.access)->advised > 0 && time_ns() < end;
       Sleep(5))
    pump();
  // With no subscription left, frames do nothing; a request (UI Automation's own, after its client
  // left) catches the tree up. One UI Automation keeps (its own, past the client) keeps the tree
  // reporting.
  bool kept = app.access && ((uia_detail::UiaBridge*)app.access)->advised > 0;
  AccessStats was = connected ? app.rt.doc.access->stats : AccessStats{};
  Cost left = workload(app, router, rounds, &clock);
  AccessStats now = connected ? app.rt.doc.access->stats : AccessStats{};
  EXPECT(l.elements > 50);
  EXPECT(listening.access_ms > 0);
  if (!kept) {
    EXPECT_EQ(now.work - now.synced, was.work - was.synced);
  }
  if (test::verbose()) {
    printf("  gallery /checkbox <-> /card, %u rounds; %u elements walked, %u nodes, %u providers\n", rounds, l.elements, nodes,
           providers);
    printf("  %-26s %9s %9s %9s %9s %12s\n", "", "frame ms", "access ms", "raise ms", "events", "allocs/frame");
    auto row = [](const char* label, const Cost& c) {
      printf("  %-26s %9.3f %9.3f %9.3f %9.1f %12.1f\n", label, c.frame_ms, c.access_ms, c.raise_ms, c.events, c.allocs);
    };
    row("no client", none);
    row("client listening", listening);
    row(kept ? "client gone (kept subs)" : "client gone (tree asleep)", left);
    printf("  gone: %llu requests caught the tree up (%llu elements walked and nodes compared)\n",
           (unsigned long long)(now.syncs - was.syncs), (unsigned long long)(now.synced - was.synced));
    printf("  tree + providers: %zu bytes (%zu per node)\n", tree, nodes ? tree / nodes : 0);
    printf("  process private bytes: +%zu KiB loading UI Automation, +%zu KiB a client attaching (the test's client is in "
           "process: its own objects count)\n",
           (loaded - unloaded) / 1024, (after - before) / 1024);
    printf("  sizeof AccessNode %zu, UiaNode %zu\n", sizeof(AccessNode), sizeof(uia_detail::UiaNode));
    printf("  building the tree (no providers): %.3f ms (best of 20), %zu bytes\n", build_ms, build_bytes);
    printf("  raise cost by event (listening and gone):\n");
    for (u32 i = 0; i < (u32)AccessEventType::Count; i++)
      if (raise.type_n[i])
        printf("    %-14.*s %6llu events %9.3f ms each\n", (int)access_event_name((AccessEventType)i).len(),
               access_event_name((AccessEventType)i).ptr, (unsigned long long)raise.type_n[i], (f64)raise.type_ns[i] / 1e6 / raise.type_n[i]);
  }
  if (connected) app.rt.doc.access->on_events = raise.inner;
  g_raise = nullptr;
}

}  // namespace iw::ui::test_a11y_win32
