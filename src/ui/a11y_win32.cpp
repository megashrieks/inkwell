// Windows UI Automation bridge (ui/a11y.h): the providers assistive technologies (Narrator, NVDA in
// UIA mode, Voice Access, Inspect, test tools) talk to, over the window's accessibility tree.
//
// - The window answers WM_GETOBJECT (platform::window_set_access_handler) through
//   UiaReturnRawElementProvider with the fragment root: the document root's provider, hosted by the
//   window (UiaHostProviderFromHwnd supplies the window's name, type and runtime id). UI Automation's
//   MSAA bridge serves OBJID_CLIENT requests from the same providers. The first request loads
//   UIAutomationCore.dll and oleaut32.dll, makes the UI thread a COM single-threaded apartment
//   (OleInitialize) and enables the tree; a window nobody inspects loads and builds nothing.
// - One provider per node (AccessNode::platform holds a reference), created when UI Automation first
//   asks for the node (navigation, hit testing, focus, events): IRawElementProviderSimple and
//   Fragment (the root also FragmentRoot), with the patterns the node's role and states call for:
//   Invoke (buttons, links, menu items), Toggle (checkboxes, switches, toggle buttons, checkable menu
//   items), ExpandCollapse (aria-expanded, comboboxes), Selection (tab lists, list boxes, radio
//   groups, trees, grids), SelectionItem (tabs, options, radios, tree items), Value (text controls,
//   comboboxes), RangeValue (sliders, spin buttons, progress bars, scroll bars, meters, focusable
//   separators: splitter handles), Scroll (scroll containers), ScrollItem (every node), Text (text
//   controls: ranges over the value with character, word, line, paragraph and document units, their
//   screen rects, selection, the caret).
//   ProviderOptions_UseComThreading: UI Automation calls in on the UI thread, between frames.
// - Coordinates: screen pixels (the window's client origin plus logical px times the window's scale).
// - Events: access_frame's events become UiaRaiseAutomationEvent (focus, live region, system alert,
//   text selection and text changes, menu opened and closed, selection item selected),
//   UiaRaiseAutomationPropertyChangedEvent (name, full description, value, range value, toggle
//   state, expand state, is selected, is enabled, read-only, required, valid) and
//   UiaRaiseStructureChangedEvent (children invalidated).
// - Nobody listening costs nothing per frame: the root provider counts the subscriptions to the
//   window's events (IRawElementProviderAdviseEvents; UiaClientsAreListening is no use, it stays
//   true for any listener on the desktop). With none, access_frame skips the tree; a client's call
//   brings it up to date first (access_sync), so answers are current. With focus subscriptions
//   alone, frames report focus changes and walk nothing. A subscription stands until it is removed
//   (a client that never calls in may still listen), even one UI Automation keeps after its client
//   left.
// - A node that goes away disconnects its provider (UiaDisconnectProvider) and drops it: clients
//   holding it get UIA_E_ELEMENTNOTAVAILABLE. Closing the window disconnects every provider and tells
//   UI Automation to forget the window (UiaReturnRawElementProvider(hwnd, 0, 0, null)).
//
// Included after platform/platform_win32.cpp (windows.h; its window and OLE helpers).
#include "text/boundaries.h"
#include "ui/a11y.h"
#include "ui/app_window.h"
#include "ui/text_visible_internal.h"

#include <uiautomation.h>

namespace iw::ui {

// Defined in a11y.cpp, which may be in another translation unit (the tests build it apart).
namespace a11y_detail { Str ax_field_value(const Element* el); }

namespace uia_detail {

struct UiaApi {
  bool tried = false;
  decltype(&UiaReturnRawElementProvider) return_provider = nullptr;
  decltype(&UiaHostProviderFromHwnd) host_provider = nullptr;
  decltype(&UiaRaiseAutomationEvent) raise_event = nullptr;
  decltype(&UiaRaiseAutomationPropertyChangedEvent) raise_property = nullptr;
  decltype(&UiaRaiseStructureChangedEvent) raise_structure = nullptr;
  decltype(&UiaClientsAreListening) listening = nullptr;
  decltype(&UiaDisconnectProvider) disconnect = nullptr;  // Windows 8 and later
  decltype(&UiaGetReservedNotSupportedValue) not_supported = nullptr;
  decltype(&SysAllocStringLen) alloc_string = nullptr;
  decltype(&SysFreeString) free_string = nullptr;
  decltype(&SysStringLen) string_len = nullptr;
  decltype(&SafeArrayCreateVector) array_create = nullptr;
  decltype(&SafeArrayPutElement) array_put = nullptr;
  decltype(&SafeArrayDestroy) array_destroy = nullptr;
};
UiaApi g_uia;

bool uia_load() {
  UiaApi& u = g_uia;
  if (u.tried) return u.return_provider != nullptr;
  u.tried = true;
  HMODULE m = LoadLibraryW(L"UIAutomationCore.dll");
  HMODULE o = LoadLibraryW(L"oleaut32.dll");
  bool ok = platform::sym(m, "UiaReturnRawElementProvider", &u.return_provider) &&
            platform::sym(m, "UiaHostProviderFromHwnd", &u.host_provider) &&
            platform::sym(m, "UiaRaiseAutomationEvent", &u.raise_event) &&
            platform::sym(m, "UiaRaiseAutomationPropertyChangedEvent", &u.raise_property) &&
            platform::sym(m, "UiaRaiseStructureChangedEvent", &u.raise_structure) &&
            platform::sym(m, "UiaClientsAreListening", &u.listening) &&
            platform::sym(m, "UiaGetReservedNotSupportedValue", &u.not_supported) &&
            platform::sym(o, "SysAllocStringLen", &u.alloc_string) && platform::sym(o, "SysFreeString", &u.free_string) &&
            platform::sym(o, "SysStringLen", &u.string_len) && platform::sym(o, "SafeArrayCreateVector", &u.array_create) &&
            platform::sym(o, "SafeArrayPutElement", &u.array_put) && platform::sym(o, "SafeArrayDestroy", &u.array_destroy);
  platform::sym(m, "UiaDisconnectProvider", &u.disconnect);
  if (!ok) {
    u.return_provider = nullptr;
    log_info("ui: UI Automation is not available (UIAutomationCore.dll)");
  }
  return ok;
}

// ---------------------------------------------------------------------------------------------
// Strings and variants

// UTF-8 to UTF-16 in the scratch arena (n: its length in code units).
wchar_t* uia_wide(Str s, int* n) {
  int len = s.len() ? MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len(), nullptr, 0) : 0;
  wchar_t* w = arena_array<wchar_t>(scratch(), (usize)len + 1);
  if (len) MultiByteToWideChar(CP_UTF8, 0, s.ptr, (int)s.len(), w, len);
  w[len] = 0;
  *n = len;
  return w;
}

BSTR uia_bstr(Str s) {
  ArenaScope scope(scratch());
  int n = 0;
  wchar_t* w = uia_wide(s, &n);
  return g_uia.alloc_string(w, (UINT)n);
}

// UTF-16 to UTF-8 into out.
void uia_utf8(const wchar_t* w, int n, String* out) {
  out->clear();
  if (!w || n <= 0) return;
  ArenaScope scope(scratch());
  int len = WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
  char* buf = arena_array<char>(scratch(), (usize)len + 1);
  WideCharToMultiByte(CP_UTF8, 0, w, n, buf, len, nullptr, nullptr);
  out->append(Str(buf, (usize)len));
}

void var_bstr(VARIANT* v, Str s) {
  v->vt = VT_BSTR;
  v->bstrVal = uia_bstr(s);
}
void var_bool(VARIANT* v, bool b) {
  v->vt = VT_BOOL;
  v->boolVal = b ? VARIANT_TRUE : VARIANT_FALSE;
}
void var_i4(VARIANT* v, i32 x) {
  v->vt = VT_I4;
  v->lVal = x;
}
void var_r8(VARIANT* v, f64 x) {
  v->vt = VT_R8;
  v->dblVal = x;
}
void var_clear(VARIANT* v) {
  if (v->vt == VT_BSTR && v->bstrVal) g_uia.free_string(v->bstrVal);
  else if (v->vt == VT_UNKNOWN && v->punkVal) v->punkVal->Release();
  else if ((v->vt & VT_ARRAY) && v->parray) g_uia.array_destroy(v->parray);
  v->vt = VT_EMPTY;
}

// ---------------------------------------------------------------------------------------------
// Roles

LONG uia_control_type(Role r, u32 st, const Element* el) {
  switch (r) {
    case Role::Button: return UIA_ButtonControlTypeId;
    case Role::Switch: return UIA_ButtonControlTypeId;  // with Toggle, like WinUI's ToggleSwitch
    case Role::Checkbox: return UIA_CheckBoxControlTypeId;
    case Role::Radio: return UIA_RadioButtonControlTypeId;
    case Role::Combobox: return UIA_ComboBoxControlTypeId;
    case Role::Textbox:
    case Role::SearchBox: return UIA_EditControlTypeId;
    case Role::Link: return UIA_HyperlinkControlTypeId;
    case Role::Img: return UIA_ImageControlTypeId;
    case Role::List:
    case Role::ListBox: return UIA_ListControlTypeId;
    case Role::ListItem:
    case Role::Option: return UIA_ListItemControlTypeId;
    case Role::Menu: return UIA_MenuControlTypeId;
    case Role::MenuBar: return UIA_MenuBarControlTypeId;
    case Role::MenuItem:
    case Role::MenuItemCheckbox:
    case Role::MenuItemRadio: return UIA_MenuItemControlTypeId;
    case Role::ProgressBar:
    case Role::Meter: return UIA_ProgressBarControlTypeId;
    case Role::ScrollBar: return UIA_ScrollBarControlTypeId;
    case Role::Slider: return UIA_SliderControlTypeId;
    case Role::SpinButton: return UIA_SpinnerControlTypeId;
    case Role::Tab: return UIA_TabItemControlTypeId;
    case Role::TabList: return UIA_TabControlTypeId;
    case Role::TabPanel: return UIA_PaneControlTypeId;
    case Role::Text:
    case Role::Heading:
    case Role::Caption:
    case Role::Code:
    case Role::Term:
    case Role::Definition: return UIA_TextControlTypeId;
    case Role::Toolbar: return UIA_ToolBarControlTypeId;
    case Role::Tooltip: return UIA_ToolTipControlTypeId;
    case Role::Tree:
    case Role::TreeGrid: return UIA_TreeControlTypeId;
    case Role::TreeItem: return UIA_TreeItemControlTypeId;
    case Role::Separator: return UIA_SeparatorControlTypeId;
    case Role::Table: return UIA_TableControlTypeId;
    case Role::Grid: return UIA_DataGridControlTypeId;
    case Role::Row:
    case Role::Cell:
    case Role::GridCell: return UIA_DataItemControlTypeId;
    case Role::ColumnHeader:
    case Role::RowHeader: return UIA_HeaderItemControlTypeId;
    case Role::Document: return UIA_DocumentControlTypeId;
    case Role::Dialog:
    case Role::AlertDialog:
    case Role::Application: return UIA_PaneControlTypeId;
    default: break;
  }
  (void)st;
  // Generic containers: scroll containers are panes, the rest groups.
  const Style* s = el ? computed_style(el) : nullptr;
  if (s && is_scroll_container(s)) return UIA_PaneControlTypeId;
  return UIA_GroupControlTypeId;
}

// What the control type leaves out ("dialog" for a pane, "switch" for a button...).
Str uia_localized_type(Role r) {
  switch (r) {
    case Role::Switch: return "switch";
    case Role::Dialog: return "dialog";
    case Role::AlertDialog: return "alert dialog";
    case Role::Alert: return "alert";
    case Role::Status: return "status";
    case Role::Log: return "log";
    case Role::Region: return "region";
    case Role::Navigation: return "navigation";
    case Role::Main: return "main";
    case Role::Banner: return "banner";
    case Role::ContentInfo: return "content information";
    case Role::Complementary: return "complementary";
    case Role::Form: return "form";
    case Role::Search: return "search";
    case Role::Article: return "article";
    case Role::Heading: return "heading";
    case Role::TabPanel: return "tab panel";
    case Role::Paragraph: return "paragraph";
    case Role::Figure: return "figure";
    case Role::Note: return "note";
    case Role::Blockquote: return "blockquote";
    case Role::Feed: return "feed";
    case Role::Timer: return "timer";
    case Role::Marquee: return "marquee";
    case Role::Meter: return "meter";
    case Role::RadioGroup: return "radio group";
    default: return {};
  }
}

LONG uia_landmark(Role r) {
  switch (r) {
    case Role::Navigation: return UIA_NavigationLandmarkTypeId;
    case Role::Main: return UIA_MainLandmarkTypeId;
    case Role::Form: return UIA_FormLandmarkTypeId;
    case Role::Search: return UIA_SearchLandmarkTypeId;
    case Role::Banner:
    case Role::ContentInfo:
    case Role::Complementary:
    case Role::Region: return UIA_CustomLandmarkTypeId;
    default: return 0;
  }
}

Str uia_attr(const Element* el, Str name) {
  const Attr* a = find_attr(el, name);
  return a ? a->value : Str();
}

bool uia_range_role(Role r) {
  return r == Role::Slider || r == Role::SpinButton || r == Role::ProgressBar || r == Role::ScrollBar || r == Role::Meter;
}

// A focusable separator has a value (a splitter's position, ui/a11y.h AccessRange) a user moves.
bool uia_range_value(const Element* el, Role r) { return uia_range_role(r) || (r == Role::Separator && el->focusable); }

bool uia_container_role(Role r) {
  return r == Role::TabList || r == Role::ListBox || r == Role::RadioGroup || r == Role::Tree || r == Role::TreeGrid ||
         r == Role::Grid || r == Role::Menu || r == Role::MenuBar;
}

bool uia_text_control(const Element* el) {
  return (el->tag == Tag::Input || el->tag == Tag::TextArea) && (access_role(el) == Role::Textbox || access_role(el) == Role::SearchBox);
}

bool uia_toggles(Role r, u32 st) {
  return (st & AxPressable) || ((st & AxCheckable) && (r == Role::Checkbox || r == Role::Switch || r == Role::MenuItemCheckbox));
}

bool uia_selection_item(Role r, u32 st) {
  return r == Role::Tab || r == Role::Option || r == Role::Radio || r == Role::MenuItemRadio || r == Role::TreeItem ||
         ((st & AxSelectable) && (r == Role::Row || r == Role::GridCell || r == Role::Cell));
}

bool uia_invokes(Role r, u32 st) {
  if (uia_toggles(r, st)) return false;
  return r == Role::Button || r == Role::Link || r == Role::MenuItem || r == Role::TreeItem;
}

bool uia_scrolls(const Element* el) {
  const Style* s = computed_style(el);
  return el->parent && s && is_scroll_container(s) && (user_scrollable(s, 0) || user_scrollable(s, 1));
}

ToggleState uia_toggle_state(u32 st) {
  if (st & AxMixed) return ToggleState_Indeterminate;
  return st & (AxChecked | AxPressed) ? ToggleState_On : ToggleState_Off;
}

ExpandCollapseState uia_expand_state(u32 st) {
  if (!(st & AxExpandable)) return ExpandCollapseState_LeafNode;
  return st & AxExpanded ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
}

// ---------------------------------------------------------------------------------------------
// Providers

constexpr u32 kUiaEventIds = 64;

struct UiaBridge {
  AppWindow* app = nullptr;
  HWND hwnd = nullptr;
  Document* doc = nullptr;
  AccessTree* tree = nullptr;
  String scratch;
  Array<Rect> rects;
  Array<text_input_detail::VisibleSpan> visible;
  Array<Element*> list;
  i32 advised = 0;                     // subscriptions (none: the tree sleeps)
  i32 advised_by[kUiaEventIds] = {};   // by event id, from UIA_ToolTipOpenedEventId
  i32 advised_other = 0;               // past those
  u32 raising = 0;      // uia_raise is running (a client may act from inside, even close the window)
  bool closed = false;  // the window closed while raising: uia_raise frees the bridge
};

// What the subscriptions ask for: focus subscriptions alone need no walk.
AccessHears uia_hears(const UiaBridge* b) {
  if (b->advised <= 0) return AccessHears::Nothing;
  i32 focus = b->advised_by[UIA_AutomationFocusChangedEventId - UIA_ToolTipOpenedEventId];
  return b->advised == focus ? AccessHears::Focus : AccessHears::All;
}

struct UiaNode;
UiaNode* uia_provider(UiaBridge* b, AccessNode* n);
IRawElementProviderFragment* uia_fragment(UiaBridge* b, Element* el);

// Our COM objects answer this IID with themselves (ranges compare their endpoints).
constexpr GUID kUiaRangeIid = {0x6b1f63a2, 0x2c1e, 0x4d8e, {0x9a, 0x1f, 0x4e, 0x0b, 0x6f, 0x31, 0x52, 0x77}};

struct UiaNode final : IRawElementProviderSimple,
                       IRawElementProviderFragment,
                       IRawElementProviderFragmentRoot,
                       IInvokeProvider,
                       IToggleProvider,
                       IExpandCollapseProvider,
                       ISelectionProvider,
                       ISelectionItemProvider,
                       IValueProvider,
                       IRangeValueProvider,
                       IScrollProvider,
                       IScrollItemProvider,
                       IRawElementProviderAdviseEvents {
  LONG refs = 1;
  UiaBridge* bridge = nullptr;  // null once disconnected
  AccessNode* node = nullptr;   // null once disconnected
  u32 id = 0;                   // the node's id (runtime ids outlive the node)

  // Every call starts here: a tree that fell asleep (not walked) catches up first. Not UI
  // Automation's own calls while it takes the events being raised (the tree is current then).
  bool alive() const {
    if (bridge && !bridge->raising) access_sync(bridge->doc);
    return bridge && node && node->el;
  }
  Element* el() const { return node->el; }
  Document* doc() const { return bridge->doc; }
  bool is_root() const { return !node->el->parent; }
  // A user handler ran: it may have closed the window, which disconnects this provider (bridge
  // null).
  void after_action() {
    if (bridge && bridge->app) bridge->app->schedule();
  }

  // IUnknown
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(IRawElementProviderSimple)) *out = static_cast<IRawElementProviderSimple*>(this);
    else if (riid == __uuidof(IRawElementProviderFragment)) *out = static_cast<IRawElementProviderFragment*>(this);
    else if (riid == __uuidof(IRawElementProviderFragmentRoot)) {
      if (!alive() || !is_root()) return E_NOINTERFACE;
      *out = static_cast<IRawElementProviderFragmentRoot*>(this);
    } else if (riid == __uuidof(IRawElementProviderAdviseEvents)) {
      if (!alive() || !is_root()) return E_NOINTERFACE;
      *out = static_cast<IRawElementProviderAdviseEvents*>(this);
    } else if (riid == __uuidof(IInvokeProvider)) *out = static_cast<IInvokeProvider*>(this);
    else if (riid == __uuidof(IToggleProvider)) *out = static_cast<IToggleProvider*>(this);
    else if (riid == __uuidof(IExpandCollapseProvider)) *out = static_cast<IExpandCollapseProvider*>(this);
    else if (riid == __uuidof(ISelectionProvider)) *out = static_cast<ISelectionProvider*>(this);
    else if (riid == __uuidof(ISelectionItemProvider)) *out = static_cast<ISelectionItemProvider*>(this);
    else if (riid == __uuidof(IValueProvider)) *out = static_cast<IValueProvider*>(this);
    else if (riid == __uuidof(IRangeValueProvider)) *out = static_cast<IRangeValueProvider*>(this);
    else if (riid == __uuidof(IScrollProvider)) *out = static_cast<IScrollProvider*>(this);
    else if (riid == __uuidof(IScrollItemProvider)) *out = static_cast<IScrollItemProvider*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG r = InterlockedDecrement(&refs);
    if (r == 0) heap_delete(this);
    return (ULONG)r;
  }

  // IRawElementProviderAdviseEvents (the root): subscriptions to the window's events, each added
  // once and removed once, whoever made it (a client, or UI Automation tracking the focus for its
  // clients) and whatever its property array (null for events other than property changes, or
  // empty). A subscription stands until it is removed: its client need not call in to hear. Only
  // focus subscriptions: frames report focus changes and walk nothing; none: the tree sleeps
  // (AccessTree::listening). As that rises, the tree catches up (access_listen): what changed
  // before is not news, what changes after is (the next frame reports it).
  void advise(EVENTID ev, bool on) {
    if (!bridge) return;
    AccessHears was = uia_hears(bridge);
    u32 i = (u32)(ev - UIA_ToolTipOpenedEventId);  // the first event id
    i32& n = i < kUiaEventIds ? bridge->advised_by[i] : bridge->advised_other;
    if (on) n++, bridge->advised++;
    else if (n > 0) n--, bridge->advised--;
    if (uia_hears(bridge) > was) access_listen(bridge->doc, was);
  }
  HRESULT STDMETHODCALLTYPE AdviseEventAdded(EVENTID ev, SAFEARRAY*) override {
    advise(ev, true);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE AdviseEventRemoved(EVENTID ev, SAFEARRAY*) override {
    advise(ev, false);
    return S_OK;
  }

  // IRawElementProviderSimple
  HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* ret) override {
    if (!ret) return E_POINTER;
    *ret = (ProviderOptions)(ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** ret) override;
  HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID prop, VARIANT* ret) override;
  HRESULT STDMETHODCALLTYPE get_HostRawElementProvider(IRawElementProviderSimple** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (is_root()) return g_uia.host_provider(bridge->hwnd, ret);
    return S_OK;
  }

  // IRawElementProviderFragment
  HRESULT STDMETHODCALLTYPE Navigate(NavigateDirection dir, IRawElementProviderFragment** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    const Document* d = doc();
    Element* e = el();
    Element* t = nullptr;
    switch (dir) {
      case NavigateDirection_Parent: t = e->parent ? access_parent(d, e) : nullptr; break;
      case NavigateDirection_NextSibling: t = e->parent ? access_next_sibling(d, e) : nullptr; break;
      case NavigateDirection_PreviousSibling: t = e->parent ? access_prev_sibling(d, e) : nullptr; break;
      case NavigateDirection_FirstChild: t = access_first_child(d, e); break;
      case NavigateDirection_LastChild: t = access_last_child(d, e); break;
    }
    if (t) *ret = uia_fragment(bridge, t);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (node && node->el && !node->el->parent) return S_OK;  // the root: the window's
    SAFEARRAY* sa = g_uia.array_create(VT_I4, 0, 2);
    if (!sa) return E_OUTOFMEMORY;
    LONG i = 0;
    int v = UiaAppendRuntimeId;
    g_uia.array_put(sa, &i, &v);
    i = 1;
    v = (int)id;
    g_uia.array_put(sa, &i, &v);
    *ret = sa;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* ret) override;
  HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE SetFocus() override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (!access_set_focus(doc(), el())) return UIA_E_NOTSUPPORTED;
    after_action();
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    IRawElementProviderFragment* f = uia_fragment(bridge, doc()->root);
    if (!f) return S_OK;
    HRESULT hr = f->QueryInterface(__uuidof(IRawElementProviderFragmentRoot), (void**)ret);
    f->Release();
    return hr;
  }

  // IRawElementProviderFragmentRoot
  HRESULT STDMETHODCALLTYPE ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    POINT p = {(LONG)floor(x), (LONG)floor(y)};
    ScreenToClient(bridge->hwnd, &p);
    f32 s = doc()->scale > 0 ? doc()->scale : 1;
    if (Element* hit = access_hit(doc(), {(f32)p.x / s, (f32)p.y / s})) *ret = uia_fragment(bridge, hit);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    Element* f = access_focus(doc());
    if (f && f->parent) *ret = uia_fragment(bridge, f);
    return S_OK;
  }

  // IInvokeProvider
  HRESULT STDMETHODCALLTYPE Invoke() override { return activate(); }

  // IToggleProvider
  HRESULT STDMETHODCALLTYPE Toggle() override { return activate(); }
  HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* ret) override {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = uia_toggle_state(access_states(doc(), el()));
    return S_OK;
  }

  // IExpandCollapseProvider
  HRESULT STDMETHODCALLTYPE Expand() override { return expand(true); }
  HRESULT STDMETHODCALLTYPE Collapse() override { return expand(false); }
  HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState* ret) override {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = uia_expand_state(access_states(doc(), el()));
    return S_OK;
  }

  // ISelectionProvider
  HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** ret) override;
  HRESULT STDMETHODCALLTYPE get_CanSelectMultiple(BOOL* ret) override {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = (access_states(doc(), el()) & AxMultiselectable) ? TRUE : FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_IsSelectionRequired(BOOL* ret) override {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = access_role(el()) == Role::TabList ? TRUE : FALSE;
    return S_OK;
  }

  // ISelectionItemProvider
  HRESULT STDMETHODCALLTYPE Select() override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (selected()) return S_OK;
    return activate();
  }
  HRESULT STDMETHODCALLTYPE AddToSelection() override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (selected()) return S_OK;
    Element* c = container();
    if (c && (access_states(doc(), c) & AxMultiselectable)) return activate();
    return UIA_E_INVALIDOPERATION;
  }
  HRESULT STDMETHODCALLTYPE RemoveFromSelection() override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (!selected()) return S_OK;
    Element* c = container();
    if (c && (access_states(doc(), c) & AxMultiselectable)) return activate();
    return UIA_E_INVALIDOPERATION;
  }
  HRESULT STDMETHODCALLTYPE get_IsSelected(BOOL* ret) override {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = selected() ? TRUE : FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_SelectionContainer(IRawElementProviderSimple** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (Element* c = container()) *ret = static_cast<IRawElementProviderSimple*>((UiaNode*)uia_fragment(bridge, c));
    return S_OK;
  }

  // IValueProvider
  HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR val) override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (!val) return E_INVALIDARG;
    String text;  // not the bridge's scratch: the input handlers that run may query names
    uia_utf8(val, (int)wcslen(val), &text);
    if (!access_set_value(doc(), bridge->tree->text_input, el(), text.str())) return UIA_E_ELEMENTNOTENABLED;
    after_action();
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_Value(BSTR* ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    access_value(doc(), el(), &bridge->scratch);
    *ret = uia_bstr(bridge->scratch.str());
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* ret) override {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    Role r = access_role(el());
    u32 st = access_states(doc(), el());
    bool ro = (st & (AxDisabled | AxReadOnly)) != 0;
    if (uia_range_value(el(), r))
      ro = ro || !(r == Role::Slider || r == Role::SpinButton || r == Role::ScrollBar || r == Role::Separator);
    else if (uia_text_control(el())) ro = !(st & AxEditable);
    else ro = true;
    *ret = ro ? TRUE : FALSE;
    return S_OK;
  }

  // IRangeValueProvider
  HRESULT STDMETHODCALLTYPE SetValue(double val) override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    AccessProps p = access_props(doc(), el());
    if (!p.range.has) return UIA_E_INVALIDOPERATION;
    if (!(val >= p.range.min && val <= p.range.max)) return E_INVALIDARG;  // NaN too
    BOOL ro = TRUE;
    get_IsReadOnly(&ro);
    if (ro) return UIA_E_ELEMENTNOTENABLED;  // a progress bar or meter: before any focus or key
    if (!access_set_range(doc(), el(), val, small_change(p))) return UIA_E_ELEMENTNOTENABLED;
    after_action();
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_Value(double* ret) override { return range(ret, 0); }
  HRESULT STDMETHODCALLTYPE get_Maximum(double* ret) override { return range(ret, 2); }
  HRESULT STDMETHODCALLTYPE get_Minimum(double* ret) override { return range(ret, 1); }
  HRESULT STDMETHODCALLTYPE get_LargeChange(double* ret) override { return range(ret, 3); }
  HRESULT STDMETHODCALLTYPE get_SmallChange(double* ret) override { return range(ret, 4); }

  // IScrollProvider
  HRESULT STDMETHODCALLTYPE Scroll(ScrollAmount h, ScrollAmount v) override;
  HRESULT STDMETHODCALLTYPE SetScrollPercent(double h, double v) override;
  HRESULT STDMETHODCALLTYPE get_HorizontalScrollPercent(double* ret) override { return scroll_info(ret, 0); }
  HRESULT STDMETHODCALLTYPE get_VerticalScrollPercent(double* ret) override { return scroll_info(ret, 1); }
  HRESULT STDMETHODCALLTYPE get_HorizontalViewSize(double* ret) override { return scroll_info(ret, 2); }
  HRESULT STDMETHODCALLTYPE get_VerticalViewSize(double* ret) override { return scroll_info(ret, 3); }
  HRESULT STDMETHODCALLTYPE get_HorizontallyScrollable(BOOL* ret) override {
    if (!ret) return E_POINTER;
    double v = 0;
    HRESULT hr = scroll_info(&v, 4);
    *ret = v > 0 ? TRUE : FALSE;
    return hr;
  }
  HRESULT STDMETHODCALLTYPE get_VerticallyScrollable(BOOL* ret) override {
    if (!ret) return E_POINTER;
    double v = 0;
    HRESULT hr = scroll_info(&v, 5);
    *ret = v > 0 ? TRUE : FALSE;
    return hr;
  }

  // IScrollItemProvider
  HRESULT STDMETHODCALLTYPE ScrollIntoView() override {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    access_scroll_into_view(el());
    after_action();
    return S_OK;
  }

  // Helpers.
  HRESULT activate() {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (!access_activate(doc(), el())) return UIA_E_ELEMENTNOTENABLED;
    after_action();
    return S_OK;
  }
  HRESULT expand(bool open) {
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    u32 st = access_states(doc(), el());
    if (!(st & AxExpandable) && access_role(el()) != Role::Combobox) return UIA_E_INVALIDOPERATION;
    if (((st & AxExpanded) != 0) == open) return S_OK;
    return activate();
  }
  bool selected() {
    u32 st = access_states(doc(), el());
    Role r = access_role(el());
    if (r == Role::Radio || r == Role::MenuItemRadio) return (st & AxChecked) != 0;
    return (st & AxSelected) != 0;
  }
  // The selection container above a selection item.
  Element* container() {
    for (Element* p = access_parent(doc(), el()); p; p = access_parent(doc(), p))
      if (uia_container_role(access_role(p))) return p;
    return nullptr;
  }
  static f64 small_change(const AccessProps& p) {
    if (p.range.step > 0) return p.range.step;
    f64 span = p.range.max - p.range.min;
    return span > 0 && span <= 1 ? span / 100 : 1;
  }
  HRESULT range(double* ret, u32 which) {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    AccessProps p = access_props(doc(), el());
    switch (which) {
      case 0: *ret = p.range.now; break;
      case 1: *ret = p.range.min; break;
      case 2: *ret = p.range.max; break;
      case 3: *ret = max(small_change(p), (p.range.max - p.range.min) / 10); break;
      default: *ret = small_change(p); break;
    }
    return S_OK;
  }
  // 0, 1: scroll percent x, y; 2, 3: view size percent; 4, 5: scrollable.
  HRESULT scroll_info(double* ret, u32 which) {
    if (!ret) return E_POINTER;
    if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    Element* e = el();
    V2 m = scroll_max(e);
    const Style* s = computed_style(e);
    u32 axis = which % 2 ? 1 : 0;
    if (which == 4 || which == 5) axis = which - 4;
    f32 mx = axis ? m.y : m.x, pos = axis ? e->scroll().y : e->scroll().x, size = axis ? e->scroll_size().y : e->scroll_size().x;
    bool can = s && user_scrollable(s, axis) && mx > 0;
    if (which < 2) *ret = can ? (double)pos / mx * 100 : UIA_ScrollPatternNoScroll;
    else if (which < 4) *ret = can && size > 0 ? (double)(size - mx) / size * 100 : 100;
    else *ret = can ? 1 : 0;
    return S_OK;
  }
};

// Text pattern: a text control's value as ranges of byte offsets.
struct UiaRange;
ITextRangeProvider* uia_range(UiaNode* owner, u32 start, u32 end);

struct UiaText final : ITextProvider {
  LONG refs = 1;
  UiaNode* owner = nullptr;  // holds a reference

  explicit UiaText(UiaNode* o) : owner(o) { owner->AddRef(); }
  ~UiaText() { owner->Release(); }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(ITextProvider)) *out = static_cast<ITextProvider*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG r = InterlockedDecrement(&refs);
    if (r == 0) heap_delete(this);
    return (ULONG)r;
  }

  HRESULT STDMETHODCALLTYPE GetSelection(SAFEARRAY** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    Element* e = owner->el();
    u32 a = (u32)a11y_detail::ax_field_value(e).len(), b = a;
    if (const TextField* f = e->text_field()) {
      a = f->edit.sel.start();
      b = f->edit.sel.end();
    }
    text_input_detail::VisibleSpan selection{a, b};
    return ranges(ret, {&selection, 1});
  }
  HRESULT STDMETHODCALLTYPE GetVisibleRanges(SAFEARRAY** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    auto* bridge = owner->bridge;
    if (TextInput* ti = bridge->tree->text_input) {
      text_input_detail::visible_ranges(ti, owner->el(), &bridge->visible);
      return ranges(ret, bridge->visible.slice());
    }
    text_input_detail::VisibleSpan value{0, (u32)a11y_detail::ax_field_value(owner->el()).len()};
    return ranges(ret, {&value, 1});
  }
  HRESULT STDMETHODCALLTYPE RangeFromChild(IRawElementProviderSimple*, ITextRangeProvider** ret) override {
    if (ret) *ret = nullptr;
    return E_INVALIDARG;  // a text control has no children
  }
  HRESULT STDMETHODCALLTYPE RangeFromPoint(UiaPoint pt, ITextRangeProvider** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    POINT p = {(LONG)floor(pt.x), (LONG)floor(pt.y)};
    ScreenToClient(owner->bridge->hwnd, &p);
    f32 s = owner->doc()->scale > 0 ? owner->doc()->scale : 1;
    u32 i = text_field_offset_at(owner->bridge->tree->text_input, owner->el(), {(f32)p.x / s, (f32)p.y / s});
    *ret = uia_range(owner, i, i);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_DocumentRange(ITextRangeProvider** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = uia_range(owner, 0, (u32)a11y_detail::ax_field_value(owner->el()).len());
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE get_SupportedTextSelection(SupportedTextSelection* ret) override {
    if (!ret) return E_POINTER;
    *ret = SupportedTextSelection_Single;
    return S_OK;
  }

  HRESULT ranges(SAFEARRAY** ret, Slice<const text_input_detail::VisibleSpan> spans) {
    SAFEARRAY* sa = g_uia.array_create(VT_UNKNOWN, 0, (ULONG)spans.len);
    if (!sa) return E_OUTOFMEMORY;
    for (u32 k = 0; k < spans.len; ++k) {
      ITextRangeProvider* r = uia_range(owner, spans[k].from, spans[k].to);
      LONG i = (LONG)k;
      HRESULT hr = g_uia.array_put(sa, &i, r);  // takes its own reference
      r->Release();
      if (FAILED(hr)) {
        g_uia.array_destroy(sa);
        return hr;
      }
    }
    *ret = sa;
    return S_OK;
  }
};

struct UiaRange final : ITextRangeProvider {
  LONG refs = 1;
  UiaNode* owner = nullptr;  // holds a reference
  u32 start = 0, end = 0;    // value byte offsets, start <= end

  UiaRange(UiaNode* o, u32 a, u32 b) : owner(o), start(a), end(b) { owner->AddRef(); }
  ~UiaRange() { owner->Release(); }

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** out) override {
    if (!out) return E_POINTER;
    *out = nullptr;
    if (riid == __uuidof(IUnknown) || riid == __uuidof(ITextRangeProvider) || riid == kUiaRangeIid)
      *out = static_cast<ITextRangeProvider*>(this);
    else return E_NOINTERFACE;
    AddRef();
    return S_OK;
  }
  ULONG STDMETHODCALLTYPE AddRef() override { return (ULONG)InterlockedIncrement(&refs); }
  ULONG STDMETHODCALLTYPE Release() override {
    LONG r = InterlockedDecrement(&refs);
    if (r == 0) heap_delete(this);
    return (ULONG)r;
  }

  Str value() const { return a11y_detail::ax_field_value(owner->el()); }
  // The text may have changed since the range was made: ends past it, or inside a character, go
  // back to the boundary before them.
  void clamp_ends(Str v) {
    u32 a = text::detail::cluster_floor_exact(v, start);
    end = start == end ? a : text::detail::cluster_floor_exact(v, end);
    start = a;
  }
  void clamp_ends() { clamp_ends(value()); }
  // Both ranges belong to this field. Resolve their offsets against the same current text.
  bool clamp_pair(UiaRange* other) {
    if (!owner->alive()) return false;
    Str v = value();
    clamp_ends(v);
    if (other != this) other->clamp_ends(v);
    return true;
  }
  static UiaRange* ours(ITextRangeProvider* r) {
    UiaRange* o = nullptr;
    if (!r || FAILED(r->QueryInterface(kUiaRangeIid, (void**)&o))) return nullptr;
    o->Release();  // the caller's reference keeps it alive
    return o;
  }

  // A password field: no unit but characters and the whole, so word and line boundaries do not
  // tell a client where the spaces are.
  TextUnit effective(TextUnit unit) const {
    if (unit == TextUnit_Character || !(access_states(owner->doc(), owner->el()) & AxProtected)) return unit;
    return TextUnit_Document;
  }

  // Unit boundaries around i.
  u32 unit_next(TextUnit unit, u32 i) {
    unit = effective(unit);
    Str v = value();
    u32 len = (u32)v.len();
    if (i >= len) return len;
    switch (unit) {
      case TextUnit_Character: return text::cluster_next(v, i);
      case TextUnit_Word: return text::word_next(v, i);
      case TextUnit_Line: {
        u32 a, b;
        text_field_line(owner->bridge->tree->text_input, owner->el(), i, &a, &b);
        if (b < len && v[b] == '\n') b++;  // the next line starts after the line feed
        return b > i ? b : len;
      }
      case TextUnit_Paragraph: {
        isize nl = find(v, '\n', i);
        return nl < 0 ? len : (u32)nl + 1;
      }
      default: return len;
    }
  }
  u32 unit_prev(TextUnit unit, u32 i) {
    unit = effective(unit);
    Str v = value();
    if (i == 0) return 0;
    switch (unit) {
      case TextUnit_Character: return text::cluster_prev(v, i);
      case TextUnit_Word: return text::word_prev(v, i);
      case TextUnit_Line: {
        u32 a, b;
        u32 at = i - 1;
        text_field_line(owner->bridge->tree->text_input, owner->el(), at, &a, &b);
        return a < i ? a : 0;
      }
      case TextUnit_Paragraph: {
        u32 j = i - 1;  // the paragraph holding the byte before i
        while (j > 0 && v[j - 1] != '\n') j--;
        return j;
      }
      default: return 0;
    }
  }
  // The unit around i: [*a, *b).
  void unit_at(TextUnit unit, u32 i, u32* a, u32* b) {
    unit = effective(unit);
    Str v = value();
    u32 len = (u32)v.len();
    switch (unit) {
      case TextUnit_Character:
        *a = text::cluster_snap(v, min(i, len), -1);
        *b = *a < len ? text::cluster_next(v, *a) : len;
        return;
      case TextUnit_Word:
        text::word_range(v, min(i, len), a, b);
        return;
      case TextUnit_Line:
        text_field_line(owner->bridge->tree->text_input, owner->el(), min(i, len), a, b);
        if (*b < len && v[*b] == '\n') (*b)++;
        return;
      case TextUnit_Paragraph: {
        u32 s = min(i, len);
        while (s > 0 && v[s - 1] != '\n') s--;
        isize nl = find(v, '\n', min(i, len));
        *a = s;
        *b = nl < 0 ? len : (u32)nl + 1;
        return;
      }
      default:
        *a = 0;
        *b = len;
        return;
    }
  }
  // Moves offset i by count units (stopping at the ends); the units moved.
  i32 move_by(TextUnit unit, i32 count, u32* i) {
    i32 moved = 0;
    while (count > 0) {
      u32 n = unit_next(unit, *i);
      if (n == *i) break;
      *i = n;
      count--;
      moved++;
    }
    while (count < 0) {
      u32 p = unit_prev(unit, *i);
      if (p == *i) break;
      *i = p;
      count++;
      moved--;
    }
    return moved;
  }

  HRESULT STDMETHODCALLTYPE Clone(ITextRangeProvider** ret) override {
    if (!ret) return E_POINTER;
    *ret = uia_range(owner, start, end);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Compare(ITextRangeProvider* other, BOOL* ret) override {
    if (!ret) return E_POINTER;
    UiaRange* o = ours(other);
    if (!o) return E_INVALIDARG;
    *ret = FALSE;
    if (o->owner != owner) return S_OK;
    if (!clamp_pair(o)) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = o->start == start && o->end == end ? TRUE : FALSE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE CompareEndpoints(TextPatternRangeEndpoint ep, ITextRangeProvider* other,
                                             TextPatternRangeEndpoint other_ep, int* ret) override {
    if (!ret) return E_POINTER;
    UiaRange* o = ours(other);
    if (!o || o->owner != owner) return E_INVALIDARG;
    if (!clamp_pair(o)) return UIA_E_ELEMENTNOTAVAILABLE;
    i64 a = ep == TextPatternRangeEndpoint_Start ? start : end;
    i64 b = other_ep == TextPatternRangeEndpoint_Start ? o->start : o->end;
    *ret = a < b ? -1 : a > b ? 1 : 0;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE ExpandToEnclosingUnit(TextUnit unit) override {
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    clamp_ends();
    u32 a, b;
    unit_at(unit, start, &a, &b);
    if (unit == TextUnit_Format || unit == TextUnit_Page || unit == TextUnit_Document) a = 0, b = (u32)value().len();
    start = a;
    end = max(b, a);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE FindAttribute(TEXTATTRIBUTEID, VARIANT, BOOL, ITextRangeProvider** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;  // one format: no attribute boundaries to find
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE FindText(BSTR text, BOOL backward, BOOL ignore_case, ITextRangeProvider** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    if (access_states(owner->doc(), owner->el()) & AxProtected) return S_OK;  // no probing a password
    clamp_ends();
    String needle;
    uia_utf8(text, text ? (int)g_uia.string_len(text) : 0, &needle);
    Str v = sub(value(), start, end - start), n = needle.str();
    if (!n.len() || n.len() > v.len()) return S_OK;
    auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c; };
    auto at = [&](usize i) {
      for (usize k = 0; k < n.len(); k++) {
        char a = v[i + k], b = n[k];
        if (ignore_case ? lower(a) != lower(b) : a != b) return false;
      }
      return true;
    };
    usize last = v.len() - n.len();
    for (usize k = 0; k <= last; k++) {
      usize i = backward ? last - k : k;
      if (at(i)) {
        *ret = uia_range(owner, start + (u32)i, start + (u32)(i + n.len()));
        return S_OK;
      }
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetAttributeValue(TEXTATTRIBUTEID attr, VARIANT* ret) override {
    if (!ret) return E_POINTER;
    ret->vt = VT_EMPTY;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    switch (attr) {
      case UIA_IsReadOnlyAttributeId: var_bool(ret, !(access_states(owner->doc(), owner->el()) & AxEditable)); return S_OK;
      case UIA_IsHiddenAttributeId: var_bool(ret, false); return S_OK;
      default: {
        IUnknown* ns = nullptr;
        if (SUCCEEDED(g_uia.not_supported(&ns)) && ns) {
          ret->vt = VT_UNKNOWN;
          ret->punkVal = ns;
        }
        return S_OK;
      }
    }
  }
  HRESULT STDMETHODCALLTYPE GetBoundingRectangles(SAFEARRAY** ret) override;
  HRESULT STDMETHODCALLTYPE GetEnclosingElement(IRawElementProviderSimple** ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    *ret = static_cast<IRawElementProviderSimple*>(owner);
    owner->AddRef();
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetText(int max_length, BSTR* ret) override {
    if (!ret) return E_POINTER;
    *ret = nullptr;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    clamp_ends();
    Str t = sub(value(), start, end - start);
    String masked;
    if (access_states(owner->doc(), owner->el()) & AxProtected) {
      for (u32 i = 0; i < t.len();) {
        u32 cp;
        i += utf8_decode(t.ptr + i, t.len() - i, &cp);
        masked.append("\xE2\x80\xA2");
      }
      t = masked.str();
    }
    ArenaScope scope(scratch());
    int n = 0;
    wchar_t* w = uia_wide(t, &n);
    if (max_length >= 0 && n > max_length) n = max_length;
    *ret = g_uia.alloc_string(w, (UINT)n);
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Move(TextUnit unit, int count, int* ret) override {
    if (!ret) return E_POINTER;
    *ret = 0;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    clamp_ends();
    if (count == 0) return S_OK;
    bool degenerate = start == end;
    if (!degenerate) {
      u32 a, b;
      unit_at(unit, start, &a, &b);
      start = a;
    }
    u32 i = start;
    *ret = move_by(unit, count, &i);
    start = end = i;
    if (!degenerate) {
      u32 a, b;
      unit_at(unit, start, &a, &b);
      end = b > start ? b : start;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE MoveEndpointByUnit(TextPatternRangeEndpoint ep, TextUnit unit, int count, int* ret) override {
    if (!ret) return E_POINTER;
    *ret = 0;
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    clamp_ends();
    u32 i = ep == TextPatternRangeEndpoint_Start ? start : end;
    *ret = move_by(unit, count, &i);
    if (ep == TextPatternRangeEndpoint_Start) {
      start = i;
      if (end < start) end = start;
    } else {
      end = i;
      if (start > end) start = end;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE MoveEndpointByRange(TextPatternRangeEndpoint ep, ITextRangeProvider* other,
                                                TextPatternRangeEndpoint other_ep) override {
    UiaRange* o = ours(other);
    if (!o || o->owner != owner) return E_INVALIDARG;
    if (!clamp_pair(o)) return UIA_E_ELEMENTNOTAVAILABLE;
    u32 i = other_ep == TextPatternRangeEndpoint_Start ? o->start : o->end;
    if (ep == TextPatternRangeEndpoint_Start) {
      start = i;
      if (end < start) end = start;
    } else {
      end = i;
      if (start > end) start = end;
    }
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE Select() override {
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    clamp_ends();
    text_field_select(owner->bridge->tree->text_input, owner->el(), start, end);
    owner->after_action();
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE AddToSelection() override { return UIA_E_INVALIDOPERATION; }
  HRESULT STDMETHODCALLTYPE RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
  HRESULT STDMETHODCALLTYPE ScrollIntoView(BOOL align_to_top) override {
    if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    clamp_ends();
    TextInput* ti = owner->bridge->tree->text_input;
    TextReveal r = ti ? text_field_reveal(ti, owner->el(), start, end, align_to_top) : TextReveal::NoLayout;
    // Cancelled: a Scroll handler removed the field or its element, nothing more is scrolled.
    if (r == TextReveal::NoLayout) access_scroll_into_view(owner->el());
    owner->after_action();
    if (r == TextReveal::Cancelled && !owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
    return S_OK;
  }
  HRESULT STDMETHODCALLTYPE GetChildren(SAFEARRAY** ret) override {
    if (!ret) return E_POINTER;
    *ret = g_uia.array_create(VT_UNKNOWN, 0, 0);
    return *ret ? S_OK : E_OUTOFMEMORY;
  }
};

ITextRangeProvider* uia_range(UiaNode* owner, u32 start, u32 end) {
  if (end < start) swap(start, end);
  return heap_new<UiaRange>(owner, start, end);
}

// Window logical px to a screen rect in device px.
UiaRect uia_screen_rect(UiaBridge* b, Rect r) {
  POINT o = {0, 0};
  ClientToScreen(b->hwnd, &o);
  f32 s = b->doc->scale > 0 ? b->doc->scale : 1;
  UiaRect u;
  u.left = o.x + (double)r.x0 * s;
  u.top = o.y + (double)r.y0 * s;
  u.width = max(0.0, (double)(r.x1 - r.x0) * s);
  u.height = max(0.0, (double)(r.y1 - r.y0) * s);
  return u;
}

HRESULT STDMETHODCALLTYPE UiaRange::GetBoundingRectangles(SAFEARRAY** ret) {
  if (!ret) return E_POINTER;
  *ret = nullptr;
  if (!owner->alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  clamp_ends();
  UiaBridge* b = owner->bridge;
  text_field_range_rects(b->tree->text_input, owner->el(), start, end, &b->rects);
  SAFEARRAY* sa = g_uia.array_create(VT_R8, 0, b->rects.len * 4);
  if (!sa) return E_OUTOFMEMORY;
  for (u32 i = 0; i < b->rects.len; i++) {
    UiaRect u = uia_screen_rect(b, b->rects[i]);
    double v[4] = {u.left, u.top, u.width, u.height};
    for (LONG k = 0; k < 4; k++) {
      LONG at = (LONG)i * 4 + k;
      g_uia.array_put(sa, &at, &v[k]);
    }
  }
  *ret = sa;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE UiaNode::get_BoundingRectangle(UiaRect* ret) {
  if (!ret) return E_POINTER;
  *ret = {};
  if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  Rect r = access_bounds(doc(), el());
  if (r.x1 > r.x0 || r.y1 > r.y0) *ret = uia_screen_rect(bridge, r);
  return S_OK;
}

// Providers of elements (the ones that are nodes) as an array of IUnknown.
SAFEARRAY* uia_array(UiaBridge* b, Slice<Element* const> els) {
  u32 n = 0;
  for (Element* e : els) n += access_node_make(b->tree, e) != nullptr;
  SAFEARRAY* sa = g_uia.array_create(VT_UNKNOWN, 0, n);
  if (!sa) return nullptr;
  LONG i = 0;
  for (Element* e : els) {
    IRawElementProviderFragment* f = uia_fragment(b, e);
    if (!f) continue;
    g_uia.array_put(sa, &i, static_cast<IRawElementProviderSimple*>((UiaNode*)f));
    f->Release();
    i++;
  }
  return sa;
}

HRESULT STDMETHODCALLTYPE UiaNode::GetSelection(SAFEARRAY** ret) {
  if (!ret) return E_POINTER;
  *ret = nullptr;
  if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  Array<Element*>& list = bridge->list;
  list.clear();
  const Document* d = doc();
  // The selected items below the container, in tree order.
  Element* root = el();
  for (Element* e = access_first_child(d, root); e;) {
    Role r = access_role(e);
    u32 st = access_states(d, e);
    bool sel = (r == Role::Radio || r == Role::MenuItemRadio) ? (st & AxChecked) != 0 : (st & AxSelected) != 0;
    if (sel && uia_selection_item(r, st)) list.push(e);
    Element* next = uia_container_role(r) ? nullptr : access_first_child(d, e);
    if (!next) {
      for (Element* p = e; p && p != root && !next; p = access_parent(d, p)) next = access_next_sibling(d, p);
    }
    e = next;
  }
  *ret = uia_array(bridge, list.slice());
  return *ret ? S_OK : E_OUTOFMEMORY;
}

HRESULT STDMETHODCALLTYPE UiaNode::Scroll(ScrollAmount h, ScrollAmount v) {
  if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  Element* e = el();
  if (!uia_scrolls(e)) return UIA_E_INVALIDOPERATION;
  ElementBox box = element_box(e, doc());
  V2 view = {box.padding.x1 - box.padding.x0, box.padding.y1 - box.padding.y0};
  auto step = [](ScrollAmount a, f32 page) -> f32 {
    switch (a) {
      case ScrollAmount_LargeDecrement: return -page * 0.9f;
      case ScrollAmount_SmallDecrement: return -40;
      case ScrollAmount_LargeIncrement: return page * 0.9f;
      case ScrollAmount_SmallIncrement: return 40;
      default: return 0;
    }
  };
  scroll_to(e, {e->scroll().x + step(h, view.x), e->scroll().y + step(v, view.y)});
  after_action();
  return S_OK;
}

HRESULT STDMETHODCALLTYPE UiaNode::SetScrollPercent(double h, double v) {
  if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  Element* e = el();
  if (!uia_scrolls(e)) return UIA_E_INVALIDOPERATION;
  V2 m = scroll_max(e);
  V2 to = e->scroll();
  if (h != UIA_ScrollPatternNoScroll) {
    if (!(h >= 0 && h <= 100)) return E_INVALIDARG;
    to.x = (f32)(h / 100 * m.x);
  }
  if (v != UIA_ScrollPatternNoScroll) {
    if (!(v >= 0 && v <= 100)) return E_INVALIDARG;
    to.y = (f32)(v / 100 * m.y);
  }
  scroll_to(e, to);
  after_action();
  return S_OK;
}

HRESULT STDMETHODCALLTYPE UiaNode::GetPatternProvider(PATTERNID pattern, IUnknown** ret) {
  if (!ret) return E_POINTER;
  *ret = nullptr;
  if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  Element* e = el();
  if (!e->parent) return S_OK;  // the root: the window's patterns
  Role r = access_role(e);
  u32 st = access_states(doc(), e);
  IUnknown* p = nullptr;
  switch (pattern) {
    case UIA_InvokePatternId:
      if (uia_invokes(r, st)) p = static_cast<IInvokeProvider*>(this);
      break;
    case UIA_TogglePatternId:
      if (uia_toggles(r, st)) p = static_cast<IToggleProvider*>(this);
      break;
    case UIA_ExpandCollapsePatternId:
      if ((st & AxExpandable) || r == Role::Combobox) p = static_cast<IExpandCollapseProvider*>(this);
      break;
    case UIA_SelectionPatternId:
      if (uia_container_role(r) && r != Role::Menu && r != Role::MenuBar) p = static_cast<ISelectionProvider*>(this);
      break;
    case UIA_SelectionItemPatternId:
      if (uia_selection_item(r, st)) p = static_cast<ISelectionItemProvider*>(this);
      break;
    case UIA_ValuePatternId:
      if (uia_text_control(e) || r == Role::Combobox) p = static_cast<IValueProvider*>(this);
      break;
    case UIA_RangeValuePatternId:
      if (uia_range_value(e, r)) p = static_cast<IRangeValueProvider*>(this);
      break;
    case UIA_ScrollPatternId:
      if (uia_scrolls(e)) p = static_cast<IScrollProvider*>(this);
      break;
    case UIA_ScrollItemPatternId: p = static_cast<IScrollItemProvider*>(this); break;
    case UIA_TextPatternId:
      if (uia_text_control(e)) {
        *ret = heap_new<UiaText>(this);
        return S_OK;
      }
      break;
    default: break;
  }
  if (p) {
    p->AddRef();
    *ret = p;
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE UiaNode::GetPropertyValue(PROPERTYID prop, VARIANT* ret) {
  if (!ret) return E_POINTER;
  ret->vt = VT_EMPTY;
  if (!alive()) return UIA_E_ELEMENTNOTAVAILABLE;
  Element* e = el();
  Document* d = doc();
  if (!e->parent) {
    // The root: the window (its host provider) gives the name, type and the rest.
    switch (prop) {
      case UIA_FrameworkIdPropertyId: var_bstr(ret, "inkwell"); break;
      case UIA_ProviderDescriptionPropertyId: var_bstr(ret, "inkwell UI"); break;
      default: break;
    }
    return S_OK;
  }
  String& s = bridge->scratch;
  Role r = access_role(e);
  switch (prop) {
    case UIA_ControlTypePropertyId: var_i4(ret, uia_control_type(r, 0, e)); break;
    case UIA_LocalizedControlTypePropertyId: {
      Str rd = uia_attr(e, "aria-roledescription");
      Str t = rd.len() ? rd : uia_localized_type(r);
      if (t.len()) var_bstr(ret, t);
      break;
    }
    case UIA_NamePropertyId:
      access_name(d, e, &s);
      // Live regions read their content when they have no name of their own.
      if (!s.len() && access_props(d, e).live != LiveSetting::Off) access_content(d, e, &s);
      var_bstr(ret, s.str());
      break;
    case UIA_HelpTextPropertyId: {
      AccessProps p = access_props(d, e);
      access_description(d, e, &s);
      if (!s.len() && p.placeholder.len()) s.append(p.placeholder);
      if (s.len()) var_bstr(ret, s.str());
      break;
    }
    case UIA_FullDescriptionPropertyId:
      access_description(d, e, &s);
      if (s.len()) var_bstr(ret, s.str());
      break;
    case UIA_AutomationIdPropertyId: {
      Str id = uia_attr(e, "id");
      if (!id.len()) id = uia_attr(e, "data-testid");
      if (id.len()) var_bstr(ret, id);
      break;
    }
    case UIA_AcceleratorKeyPropertyId: {
      Str k = uia_attr(e, "aria-keyshortcuts");
      if (k.len()) var_bstr(ret, k);
      break;
    }
    case UIA_HasKeyboardFocusPropertyId: var_bool(ret, access_focus(d) == e); break;
    case UIA_IsKeyboardFocusablePropertyId: var_bool(ret, (access_states(d, e) & AxFocusable) != 0); break;
    case UIA_IsEnabledPropertyId: var_bool(ret, !(access_states(d, e) & AxDisabled)); break;
    case UIA_IsControlElementPropertyId:
    case UIA_IsContentElementPropertyId: var_bool(ret, true); break;
    case UIA_IsPasswordPropertyId: var_bool(ret, (access_states(d, e) & AxProtected) != 0); break;
    case UIA_IsOffscreenPropertyId: var_bool(ret, access_offscreen(d, e)); break;
    case UIA_IsRequiredForFormPropertyId: var_bool(ret, (access_states(d, e) & AxRequired) != 0); break;
    case UIA_IsDataValidForFormPropertyId: var_bool(ret, !(access_states(d, e) & AxInvalid)); break;
    case UIA_OrientationPropertyId: {
      u32 st = access_states(d, e);
      var_i4(ret, st & AxHorizontal ? OrientationType_Horizontal : st & AxVertical ? OrientationType_Vertical : OrientationType_None);
      break;
    }
    case UIA_FrameworkIdPropertyId: var_bstr(ret, "inkwell"); break;
    case UIA_ProcessIdPropertyId: var_i4(ret, (i32)GetCurrentProcessId()); break;
    case UIA_AriaRolePropertyId: {
      Str n = role_name(r);
      if (n.len()) var_bstr(ret, n);
      break;
    }
    case UIA_LiveSettingPropertyId: {
      AccessProps p = access_props(d, e);
      if (p.live != LiveSetting::Off) var_i4(ret, p.live == LiveSetting::Assertive ? Assertive : Polite);
      break;
    }
    case UIA_LevelPropertyId: {
      u8 lv = access_props(d, e).level;
      if (lv && r != Role::Heading) var_i4(ret, lv);
      break;
    }
    case UIA_HeadingLevelPropertyId: {
      u8 lv = r == Role::Heading ? access_props(d, e).level : 0;
      var_i4(ret, lv ? HeadingLevel1 + (min<u8>(lv, 9) - 1) : HeadingLevel_None);
      break;
    }
    case UIA_PositionInSetPropertyId: {
      u32 n = access_props(d, e).posinset;
      if (n) var_i4(ret, (i32)n);
      break;
    }
    case UIA_SizeOfSetPropertyId: {
      u32 n = access_props(d, e).setsize;
      if (n) var_i4(ret, (i32)n);
      break;
    }
    case UIA_IsDialogPropertyId: var_bool(ret, r == Role::Dialog || r == Role::AlertDialog); break;
    case UIA_LandmarkTypePropertyId:
      if (LONG l = uia_landmark(r)) var_i4(ret, l);
      break;
    case UIA_LocalizedLandmarkTypePropertyId:
      if (uia_landmark(r) == UIA_CustomLandmarkTypeId) var_bstr(ret, uia_localized_type(r));
      break;
    case UIA_LabeledByPropertyId: {
      access_id_list(d, e, "aria-labelledby", &bridge->list);
      if (bridge->list.len)
        if (IRawElementProviderFragment* f = uia_fragment(bridge, bridge->list[0])) {
          ret->vt = VT_UNKNOWN;
          ret->punkVal = static_cast<IRawElementProviderSimple*>((UiaNode*)f);
        }
      break;
    }
    case UIA_ControllerForPropertyId:
    case UIA_DescribedByPropertyId: {
      access_id_list(d, e, prop == UIA_ControllerForPropertyId ? Str("aria-controls") : Str("aria-describedby"), &bridge->list);
      if (bridge->list.len)
        if (SAFEARRAY* sa = uia_array(bridge, bridge->list.slice())) {
          ret->vt = VT_UNKNOWN | VT_ARRAY;
          ret->parray = sa;
        }
      break;
    }
    default: break;
  }
  return S_OK;
}

UiaNode* uia_provider(UiaBridge* b, AccessNode* n) {
  if (!n) return nullptr;
  if (!n->platform) {
    UiaNode* p = heap_new<UiaNode>();
    p->bridge = b;
    p->node = n;
    p->id = n->id;
    n->platform = p;  // the node's reference
  }
  return (UiaNode*)n->platform;
}

// The provider of an element that is a node, with a reference for the caller (null: not a node).
IRawElementProviderFragment* uia_fragment(UiaBridge* b, Element* el) {
  AccessNode* n = access_node_make(b->tree, el);
  if (!n) return nullptr;
  UiaNode* p = uia_provider(b, n);
  p->AddRef();
  return static_cast<IRawElementProviderFragment*>(p);
}

// The node goes: its provider stops answering, UI Automation forgets it, the node's reference goes.
void uia_release(AccessNode* n) {
  UiaNode* p = (UiaNode*)n->platform;
  if (!p) return;
  n->platform = nullptr;
  p->node = nullptr;
  p->bridge = nullptr;
  if (g_uia.disconnect) g_uia.disconnect(static_cast<IRawElementProviderSimple*>(p));
  p->Release();
}

void uia_raise_property(IRawElementProviderSimple* s, PROPERTYID id, VARIANT now) {
  VARIANT old;
  old.vt = VT_EMPTY;
  g_uia.raise_property(s, id, old, now);
  var_clear(&now);
}

// access_frame's events, as UI Automation's.
void uia_raise(UiaBridge* b, AccessTree* t) {
  String& s = b->scratch;
  b->raising++;
  for (const AccessEvent& e : t->events) {
    if (b->closed || t->disable_after) break;
    AccessNode* n = e.node;
    if (!n || (!n->el && e.type != AccessEventType::MenuClosed)) continue;
    // A menu that closed by going away raises from its retained node: a client listening for
    // closes need not have asked for the menu before. The provider made for it then answers
    // nothing (no element) and goes with the node after delivery (ax_free_dead).
    UiaNode* p = uia_provider(b, n);
    if (!p) continue;
    // Keep p alive across reentrant access_disable (which disconnects and Releases n->platform).
    p->AddRef();
    struct ReleaseGuard {
      UiaNode* p;
      ~ReleaseGuard() { p->Release(); }
    } hold{p};
    auto alive = [&] { return !b->closed && !t->disable_after && p->bridge != nullptr; };
    IRawElementProviderSimple* ps = p;
    Element* el = n->el;
    VARIANT v;
    v.vt = VT_EMPTY;
    switch (e.type) {
      case AccessEventType::Focus: g_uia.raise_event(ps, UIA_AutomationFocusChangedEventId); break;
      case AccessEventType::Name:
        access_name(b->doc, el, &s);
        var_bstr(&v, s.str());
        uia_raise_property(ps, UIA_NamePropertyId, v);
        break;
      case AccessEventType::Description:
        access_description(b->doc, el, &s);
        var_bstr(&v, s.str());
        uia_raise_property(ps, UIA_FullDescriptionPropertyId, v);
        break;
      case AccessEventType::Value:
        access_value(b->doc, el, &s);
        var_bstr(&v, s.str());
        uia_raise_property(ps, UIA_ValueValuePropertyId, v);
        break;
      case AccessEventType::Range:
        var_r8(&v, access_props(b->doc, el).range.now);
        uia_raise_property(ps, UIA_RangeValueValuePropertyId, v);
        break;
      case AccessEventType::Toggle:
        var_i4(&v, uia_toggle_state(e.new_states));
        uia_raise_property(ps, UIA_ToggleToggleStatePropertyId, v);
        break;
      case AccessEventType::Expand:
        var_i4(&v, uia_expand_state(e.new_states));
        uia_raise_property(ps, UIA_ExpandCollapseExpandCollapseStatePropertyId, v);
        break;
      case AccessEventType::Selected: {
        bool radio = n->role == Role::Radio || n->role == Role::MenuItemRadio;
        bool on = (e.new_states & (radio ? AxChecked : AxSelected)) != 0;
        var_bool(&v, on);
        uia_raise_property(ps, UIA_SelectionItemIsSelectedPropertyId, v);
        if (on && alive()) g_uia.raise_event(ps, UIA_SelectionItem_ElementSelectedEventId);
        break;
      }
      case AccessEventType::Enabled:
        var_bool(&v, !(e.new_states & AxDisabled));
        uia_raise_property(ps, UIA_IsEnabledPropertyId, v);
        break;
      case AccessEventType::States: {
        u32 diff = e.old_states ^ e.new_states;
        if (diff & AxReadOnly) {
          var_bool(&v, (e.new_states & AxReadOnly) != 0);
          uia_raise_property(ps, UIA_ValueIsReadOnlyPropertyId, v);
        }
        if ((diff & AxRequired) && alive()) {
          var_bool(&v, (e.new_states & AxRequired) != 0);
          uia_raise_property(ps, UIA_IsRequiredForFormPropertyId, v);
        }
        if ((diff & AxInvalid) && alive()) {
          var_bool(&v, !(e.new_states & AxInvalid));
          uia_raise_property(ps, UIA_IsDataValidForFormPropertyId, v);
        }
        if ((diff & AxFocusable) && alive()) {
          var_bool(&v, (e.new_states & AxFocusable) != 0);
          uia_raise_property(ps, UIA_IsKeyboardFocusablePropertyId, v);
        }
        break;
      }
      case AccessEventType::Children: {
        int rid[2] = {UiaAppendRuntimeId, (int)p->id};
        if (el && !el->parent) g_uia.raise_structure(ps, StructureChangeType_ChildrenInvalidated, nullptr, 0);  // the root: the window's id
        else g_uia.raise_structure(ps, StructureChangeType_ChildrenInvalidated, rid, 2);
        break;
      }
      case AccessEventType::Live: g_uia.raise_event(ps, UIA_LiveRegionChangedEventId); break;
      case AccessEventType::Alert: g_uia.raise_event(ps, UIA_SystemAlertEventId); break;
      case AccessEventType::TextSelection: g_uia.raise_event(ps, UIA_Text_TextSelectionChangedEventId); break;
      case AccessEventType::TextChanged: g_uia.raise_event(ps, UIA_Text_TextChangedEventId); break;
      case AccessEventType::MenuOpened: g_uia.raise_event(ps, UIA_MenuOpenedEventId); break;
      case AccessEventType::MenuClosed: g_uia.raise_event(ps, UIA_MenuClosedEventId); break;
      default: break;
    }
  }
  if (t->disable_after && b->tree == t) b->tree = nullptr;
  if (--b->raising == 0 && b->closed) heap_delete(b);
}

UiaBridge* uia_bridge(AppWindow* app) {
  if (app->access) return (UiaBridge*)app->access;
  if (!app->window || !app->rt.doc.root || !uia_load()) return nullptr;
  platform::ole_init();  // UI Automation calls the providers in the UI thread's apartment
  UiaBridge* b = heap_new<UiaBridge>();
  b->app = app;
  b->hwnd = (HWND)platform::window_native(app->window);
  b->doc = &app->rt.doc;
  b->tree = access_enable(b->doc, &app->rt.text_input);
  b->tree->on_events = [b](AccessTree* t) { uia_raise(b, t); };
  b->tree->release_platform = [](AccessNode* n) { uia_release(n); };
  b->tree->listening = [b] { return uia_hears(b); };
  app->access = b;
  return b;
}

bool uia_get_object(AppWindow* app, usize wp, isize lp, isize* result) {
  LONG id = (LONG)lp;
  if (!app->access && id != (LONG)UiaRootObjectId && id != (LONG)OBJID_CLIENT) return false;
  UiaBridge* b = uia_bridge(app);
  if (!b || !b->tree || b->doc->access != b->tree) return false;
  if (!b->raising) access_sync(b->doc);
  AccessNode* root = access_node_make(b->tree, b->doc->root);
  UiaNode* p = uia_provider(b, root);
  if (!p) return false;
  *result = (isize)g_uia.return_provider(b->hwnd, (WPARAM)wp, (LPARAM)lp, static_cast<IRawElementProviderSimple*>(p));
  return true;
}

}  // namespace uia_detail

void access_window_open(AppWindow* app) {
  if (!app->window) return;
  platform::window_set_access_handler(app->window, [app](usize wp, isize lp, isize* result) {
    return uia_detail::uia_get_object(app, wp, lp, result);
  });
}

void access_window_close(AppWindow* app) {
  if (app->window) platform::window_set_access_handler(app->window, nullptr);
  uia_detail::UiaBridge* b = (uia_detail::UiaBridge*)app->access;
  if (!b) return;
  access_disable(&app->rt.doc);  // every provider disconnected (after the delivery, inside uia_raise)
  uia_detail::g_uia.return_provider(b->hwnd, 0, 0, nullptr);
  app->access = nullptr;
  if (b->raising) b->closed = true;  // uia_raise frees it when it returns
  else heap_delete(b);
}

}  // namespace iw::ui
