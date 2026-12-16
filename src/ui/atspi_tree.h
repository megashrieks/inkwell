#pragma once
// Private AT-SPI object identities. The window thread owns the model; exported paths live until
// the shared tree retires their node. Navigation and names always come from that tree.
#include "ui/a11y.h"

namespace iw::ui::atspi {

inline constexpr char root_path[] = "/org/a11y/atspi/accessible/root";
inline constexpr char null_path[] = "/org/a11y/atspi/null";

struct WireRole {
  u32 number;
  const char* name;
};
inline WireRole wire_role(Role role, u32 states) {
  // AT-SPI role numbers are wire ABI, not the ordinal of the shared ARIA role.
  if (role == Role::Textbox && (states & AxProtected)) return {40, "password text"};
  if (role == Role::Button && (states & AxPressable)) return {62, "toggle button"};
  switch (role) {
    case Role::Alert: return {101, "notification"};
    case Role::AlertDialog: return {2, "alert"};
    case Role::Dialog: return {16, "dialog"};
    case Role::Application: return {75, "application"};
    case Role::Article: return {109, "article"};
    case Role::Blockquote: return {105, "block quote"};
    case Role::Button: return {43, "push button"};
    case Role::Caption: return {81, "caption"};
    case Role::Cell:
    case Role::GridCell: return {56, "table cell"};
    case Role::Checkbox: return {7, "check box"};
    case Role::ColumnHeader: return {57, "table column header"};
    case Role::Combobox: return {11, "combo box"};
    case Role::Definition: return {108, "definition"};
    case Role::Document: return {82, "document frame"};
    case Role::Form: return {87, "form"};
    case Role::Grid:
    case Role::Table: return {55, "table"};
    case Role::Heading: return {83, "heading"};
    case Role::Img: return {27, "image"};
    case Role::Link: return {88, "link"};
    case Role::List:
    case Role::Feed: return {31, "list"};
    case Role::ListBox: return {98, "list box"};
    case Role::ListItem:
    case Role::Option: return {32, "list item"};
    case Role::Log: return {111, "log"};
    case Role::Marquee: return {112, "marquee"};
    case Role::Math: return {113, "math"};
    case Role::Menu: return {33, "menu"};
    case Role::MenuBar: return {34, "menu bar"};
    case Role::MenuItem: return {35, "menu item"};
    case Role::MenuItemCheckbox: return {8, "check menu item"};
    case Role::MenuItemRadio: return {45, "radio menu item"};
    case Role::Meter: return {103, "level bar"};
    case Role::Paragraph: return {73, "paragraph"};
    case Role::ProgressBar: return {42, "progress bar"};
    case Role::Radio: return {44, "radio button"};
    case Role::Row: return {90, "table row"};
    case Role::RowHeader: return {58, "table row header"};
    case Role::ScrollBar: return {48, "scroll bar"};
    case Role::SearchBox:
    case Role::Textbox: return {79, "entry"};
    case Role::Separator: return {50, "separator"};
    case Role::Slider: return {51, "slider"};
    case Role::SpinButton: return {52, "spin button"};
    case Role::Status: return {54, "status bar"};
    case Role::Switch: return {130, "switch"};
    case Role::Tab: return {37, "page tab"};
    case Role::TabList: return {38, "page tab list"};
    case Role::TabPanel: return {39, "panel"};
    case Role::Term: return {122, "description term"};
    case Role::Text:
    case Role::Code: return {116, "static"};
    case Role::Timer: return {115, "timer"};
    case Role::Toolbar: return {63, "tool bar"};
    case Role::Tooltip: return {64, "tool tip"};
    case Role::Tree: return {65, "tree"};
    case Role::TreeGrid: return {66, "tree table"};
    case Role::TreeItem: return {91, "tree item"};
    case Role::Banner:
    case Role::Main:
    case Role::Complementary:
    case Role::Navigation:
    case Role::ContentInfo:
    case Role::Region:
    case Role::Search: return {110, "landmark"};
    default: return {99, "grouping"};
  }
}

struct View;
struct Object {
  String path;
  View* view;
  AccessNode* node;
};

struct Model {
  Array<View*> windows;
  HashMap<Str, Object*> objects;
  u64 serial = 0;
  bool listening = false;
  View* active = nullptr;
  Fn<void(const char* path, bool focused)> signal;
  View* attach(Document* doc, TextInput* ti);
  void detach(View* view);
  Object* resolve(Str path);
  void listen(bool on);
  void activate(View* view, bool on);
};

struct View {
  Model* model;
  Document* doc;
  TextInput* ti;
  u64 serial;
  Object* focused = nullptr;
  String title;
  u32 notifying = 0;
  u32 exposed = 0;
  bool detached = false;

  struct Hold {
    View* v;
    explicit Hold(View* v) : v(v) {
      if (v) v->notifying++;
    }
    ~Hold() {
      if (v && --v->notifying == 0 && v->detached && !v->exposed) heap_delete(v);
    }
  };

  void set_title(Str next) {
    title.clear();
    title.append(next);
  }
  bool hears() const { return !detached && model->listening && model->active == this; }
  auto release_hook() {
    return Fn<void(AccessNode*)>([this](AccessNode* n) {
      Hold hold(this);
      auto* o = (Object*)n->platform;
      model->objects.remove(o->path.str());
      n->platform = nullptr;
      exposed--;
      if (focused == o) set_focus(nullptr);
      heap_delete(o);
    });
  }
  AccessTree* bound() {
    // The document may replace the tree at the same address. Fn supports bytewise identity
    // (including its captures): check the current owner's release binding, not a saved tree pointer.
    auto* t = doc->access;
    if (!t) return nullptr;
    auto ours = release_hook();
    return memcmp(&t->release_platform, &ours, sizeof ours) == 0 ? t : nullptr;
  }
  bool available() {
    auto* t = doc->access;
    return !t || bound() || (!t->release_platform && !t->on_events && !t->listening);
  }
  bool exports_root() { return doc->root && available(); }
  void disconnect() {
    focused = nullptr;  // Service teardown is silent, including releases from access_disable.
    if (bound()) access_disable(doc);
  }

  Object* expose(AccessNode* n) {
    if (detached || !n || !n->el) return nullptr;
    if (n->platform) return (Object*)n->platform;
    Object* o = heap_new<Object>();
    o->view = this;
    o->node = n;
    o->path.appendf("/org/a11y/atspi/accessible/w%llu/n%u", (unsigned long long)serial, n->id);
    model->objects.get_or_add(o->path.str()) = o;
    n->platform = o;
    exposed++;
    return o;
  }
  Object* expose(Element* el) { return expose(access_node_make(bound(), el)); }
  void set_focus(Object* next) {
    if (detached || focused == next) return;
    Hold hold(this);
    Object* previous = focused;
    focused = next;
    if (previous && model->signal) model->signal(previous->path.c_str(), false);
    if (!detached && focused && focused == next && model->signal) model->signal(focused->path.c_str(), true);
  }
  enum class FocusBinding { Notify, Baseline };
  bool enable(FocusBinding mode = FocusBinding::Notify) {
    if (detached) return false;
    Hold hold(this);
    if (bound()) {
      access_sync(doc);
      return !detached;
    }
    if (!available()) return false;
    auto* tree = access_enable(doc, ti);
    serial = ++model->serial;
    tree->listening = [this] { return hears() ? AccessHears::Focus : AccessHears::Nothing; };
    tree->release_platform = release_hook();
    tree->on_events = [this](AccessTree* t) {
      if (detached || t->disable_after || !hears()) return;
      Hold event_hold(this);
      for (const AccessEvent& e : t->events) {
        if (detached || t->disable_after || !hears()) break;
        if (e.type == AccessEventType::Focus) set_focus(expose(e.node));
      }
    };
    // The old tree released the old focus path. Its replacement can already have the same DOM
    // focus, so waiting for another tree event would never announce the new path.
    if (hears() && mode == FocusBinding::Notify) set_focus(expose(access_focus(doc)));
    return !detached;
  }
  Object* root() {
    if (detached || !doc->root) return nullptr;
    Hold hold(this);
    return enable() && !detached ? expose(doc->root) : nullptr;
  }
  void finish_frame() {
    // The shared Focus batch names the element gaining focus. A blur to nowhere has no node
    // to put in that batch. Check only a previously announced focus, on an existing UI frame.
    if (!detached && focused && (!bound() || !bound()->focus)) set_focus(nullptr);
  }
  void finish_input() {
    // Focus can change without invalidating paint. Deliver through the shared event batch
    // in the existing input turn; do not request a visual frame just to announce it.
    Hold hold(this);
    if (detached || !hears() || (!bound() && !enable())) return;
    if (!detached && access_focus(doc) != (focused ? focused->node->el : nullptr)) access_frame(doc);
    if (!detached) finish_frame();
  }
};

inline View* Model::attach(Document* doc, TextInput* ti) {
  auto* v = heap_new<View>();
  v->model = this;
  v->doc = doc;
  v->ti = ti;
  windows.push(v);
  return v;
}
inline void Model::detach(View* v) {
  for (u32 i = 0; i < windows.len; ++i)
    if (windows[i] == v) {
      windows.remove(i);
      break;
    }
  if (active == v) active = nullptr;
  View::Hold hold(v);
  v->detached = true;
  v->disconnect();
}
inline Object* Model::resolve(Str path) {
  auto** at = objects.find(path);
  if (!at) return nullptr;
  access_sync((*at)->view->doc);
  at = objects.find(path);
  return at && (*at)->node->el ? *at : nullptr;
}
inline void Model::listen(bool on) {
  if (listening == on) return;
  listening = on;
  if (!active) return;
  if (!on) {
    active->focused = nullptr;
    return;
  }
  if (active->bound()) access_listen(active->doc, AccessHears::Nothing);
  if (active->enable(View::FocusBinding::Baseline)) active->focused = active->expose(access_focus(active->doc));
}
inline void Model::activate(View* view, bool on) {
  if ((!on && active != view) || (on && active == view)) return;
  View::Hold target(view);
  if (active) active->set_focus(nullptr);
  if (on && view && view->detached) return;
  active = on ? view : nullptr;
  if (active && listening) {
    if (active->bound()) access_listen(active->doc, AccessHears::Nothing);
    if (active->enable(View::FocusBinding::Baseline) && active == view && (!view || !view->detached))
      active->set_focus(active->expose(access_focus(active->doc)));
  }
}

}  // namespace iw::ui::atspi
