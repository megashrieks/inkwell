#pragma once
#include "platform/x11_dbus.h"
#include "platform/platform_util.h"
#include "ui/atspi_tree.h"

namespace iw::ui::atspi {

using platform::AccessBus;
using platform::DBusApi;
using platform::DBusMessage;
using Iter = platform::DBusMessageIter;
inline constexpr char accessible[] = "org.a11y.atspi.Accessible", application[] = "org.a11y.atspi.Application";
inline constexpr char properties[] = "org.freedesktop.DBus.Properties", registry[] = "org.a11y.atspi.Registry";
inline constexpr char registry_path[] = "/org/a11y/atspi/registry", object_event[] = "org.a11y.atspi.Event.Object";
inline constexpr char bus_name[] = "org.freedesktop.DBus", bus_path[] = "/org/freedesktop/DBus";

// Only hand complete messages to the connection. libdbus copies every basic value on append.
struct Writer {
  DBusApi* d;
  bool ok = true;
  void basic(Iter& i, int type, const void* p) {
    if (ok) ok = d->iter_append_basic(&i, type, p) != 0;
  }
  void string(Iter& i, const char* s) { basic(i, 's', &s); }
  template<class Fill> void container(Iter& i, int type, const char* sig, Fill fill) {
    Iter inner;
    if (!ok || !d->iter_open_container(&i, type, sig, &inner)) {
      ok = false;
      return;
    }
    fill(inner);
    if (ok) ok = d->iter_close_container(&i, &inner) != 0;
  }
  void ref(Iter& i, const char* bus, const char* path) {
    container(i, 'r', nullptr, [&](Iter& pair) {
      string(pair, bus);
      basic(pair, 'o', &path);
    });
  }
};

struct Service {
  Model model;
  AccessBus* bus = nullptr;
  String desktop_bus, desktop_path, owner;
  i32 app_id = -1;
  u32 owner_serial = 0, embed_serial = 0, events_serial = 0;
  bool refresh_again = false;

  DBusApi* api() const { return bus->api; }
  const char* name() const { return api()->bus_get_unique_name(bus->conn); }
  template<class Fill> bool send(DBusMessage* m, Fill fill, u32* serial = nullptr) {
    if (!m) return false;
    Writer w{api()};
    Iter i;
    api()->iter_init_append(m, &i);
    fill(w, i);
    bool ok = w.ok && api()->send(bus->conn, m, serial);
    api()->unref(m);
    return ok;
  }
  void reference(Writer& w, Iter& i, Object* o) { w.ref(i, o ? name() : "", o ? o->path.c_str() : null_path); }
  void failure(DBusMessage* m, const char* error, const char* why) {
    send(api()->new_error(m, error, why), [](Writer&, Iter&) {});
  }
  void focus_signal(const char* path, bool focused) {
    send(api()->new_signal(path, object_event, "StateChanged"), [&](Writer& w, Iter& i) {
      i32 on = focused, zero = 0;
      w.string(i, "focused");
      w.basic(i, 'i', &on);
      w.basic(i, 'i', &zero);
      w.container(i, 'v', "i", [&](Iter& v) { w.basic(v, 'i', &zero); });
      w.container(i, 'a', "{sv}", [](Iter&) {});
    });
  }
  void refresh_listeners() {
    if (events_serial) {
      refresh_again = true;
      return;
    }
    send(
        api()->new_method_call(owner.c_str(), registry_path, registry, "GetRegisteredEvents"), [](Writer&, Iter&) {},
        &events_serial);
  }
  void registry_owner(Str next) {
    if (owner.str() == next) return;
    model.listen(false);
    owner.clear();
    owner.append(next);
    desktop_bus.clear();
    desktop_path.clear();
    app_id = -1;
    embed_serial = events_serial = 0;
    refresh_again = false;
    if (!next.empty())
      send(
          api()->new_method_call(owner.c_str(), root_path, "org.a11y.atspi.Socket", "Embed"),
          [&](Writer& w, Iter& i) { w.ref(i, name(), root_path); }, &embed_serial);
  }
  bool start(AccessBus* b) {
    bus = b;
    model.signal = [this](const char* path, bool focused) { focus_signal(path, focused); };
    // Send, never wait on AddMatch. The same ordered connection takes the owner snapshot next.
    const char* rules[] = {
        "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.a11y.atspi.Registry'",
        "type='signal',sender='org.a11y.atspi.Registry',interface='org.a11y.atspi.Registry',path='/org/a11y/atspi/registry'"};
    for (const char* rule : rules)
      if (!send(api()->new_method_call(bus_name, bus_path, bus_name, "AddMatch"), [&](Writer& w, Iter& i) { w.string(i, rule); }))
        return false;
    if (!send(api()->new_method_call(bus_name, bus_path, bus_name, "StartServiceByName"), [](Writer& w, Iter& i) {
          u32 flags = 0;
          w.string(i, registry);
          w.basic(i, 'u', &flags);
        }))
      return false;
    return send(
        api()->new_method_call(bus_name, bus_path, bus_name, "GetNameOwner"), [](Writer& w, Iter& i) { w.string(i, registry); },
        &owner_serial);
  }
  void reset() {
    bus = nullptr;
    model.signal = nullptr;
    model.listening = false;
    for (View* v : model.windows) v->disconnect();
    desktop_bus.clear();
    desktop_path.clear();
    owner.clear();
    app_id = -1;
    owner_serial = embed_serial = events_serial = 0;
    refresh_again = false;
  }
  const char* read_string(Iter& i) {
    const char* s = nullptr;
    api()->iter_get_basic(&i, &s);
    return s;
  }
  static bool focus_interest(Str event) {
    // Registry versions return either colon-separated lower-case names or capitalized D-Bus names.
    char flat[40];
    usize n = 0;
    for (char c : event) {
      if (c == '-') continue;
      if (n == sizeof flat) return false;
      flat[n++] = c >= 'A' && c <= 'Z' ? (char)(c + 'a' - 'A') : c;
    }
    while (n && flat[n - 1] == ':') --n;
    Str s(flat, n);
    return s.empty() || s == "object" || s == "object:statechanged" || s == "object:statechanged:focused";
  }
  void message(DBusMessage* m) {
    const int type = api()->get_type(m);
    Str sig = cstr(api()->get_signature(m)), sender = cstr(api()->get_sender(m));
    if (type == platform::kDBusSignal && sender == bus_name && cstr(api()->get_path(m)) == bus_path && sig == "sss" &&
        api()->is_signal(m, bus_name, "NameOwnerChanged")) {
      Iter i;
      api()->iter_init(m, &i);
      if (cstr(read_string(i)) == registry) {
        owner_serial = 0;
        api()->iter_next(&i);
        api()->iter_next(&i);
        registry_owner(cstr(read_string(i)));
      }
      return;
    }
    if (type == 2 || type == 3) {
      u32 serial = api()->get_reply_serial(m);
      if (owner_serial && serial == owner_serial && sender == bus_name) {
        owner_serial = 0;
        if (type == 2 && sig == "s") {
          Iter i;
          api()->iter_init(m, &i);
          registry_owner(cstr(read_string(i)));
        }
      } else if (embed_serial && serial == embed_serial && (sender == owner.str() || sender == bus_name)) {
        embed_serial = 0;
        if (sender == owner.str() && type == 2 && sig == "(so)") {
          Iter i, pair;
          api()->iter_init(m, &i);
          api()->iter_recurse(&i, &pair);
          desktop_bus.append(cstr(read_string(pair)));
          api()->iter_next(&pair);
          desktop_path.append(cstr(read_string(pair)));
          refresh_listeners();
        }
      } else if (events_serial && serial == events_serial && (sender == owner.str() || sender == bus_name)) {
        events_serial = 0;
        if (refresh_again) {
          refresh_again = false;
          refresh_listeners();
          return;
        }
        if (type == 2 && sender == owner.str() && sig == "a(ss)") {
          Iter i, list;
          api()->iter_init(m, &i);
          api()->iter_recurse(&i, &list);
          bool listens = false;
          while (api()->iter_get_arg_type(&list) == 'r') {
            Iter pair;
            api()->iter_recurse(&list, &pair);
            api()->iter_next(&pair);
            if (focus_interest(cstr(read_string(pair)))) {
              listens = true;
              break;
            }
            api()->iter_next(&list);
          }
          model.listen(listens);
        }
      }
      return;
    }
    if (type == 4 && owner.len() && sender == owner.str() && cstr(api()->get_path(m)) == registry_path &&
        (api()->is_signal(m, registry, "EventListenerRegistered") ||
         api()->is_signal(m, registry, "EventListenerDeregistered"))) {
      refresh_listeners();
    }
    if (type == 1) request(m, sig);
  }

  template<class Visit> void each_window(Visit visit) {
    i32 index = 0;
    for (View* v : model.windows)
      if (v->exports_root() && !visit(v, index++)) return;
  }
  i32 child_count(Object* o) {
    if (o) return (i32)access_child_count(o->view->doc, o->node->el);
    i32 count = 0;
    each_window([&](View*, i32) {
      ++count;
      return true;
    });
    return count;
  }
  template<class Visit> void each_child(Object* o, Visit visit) {
    if (!o) {
      each_window([&](View* v, i32) {
        if (auto* root = v->root()) visit(root);
        return true;
      });
    } else {
      auto* v = o->view;
      for (Element* e = access_first_child(v->doc, o->node->el); e; e = access_next_sibling(v->doc, e)) visit(v->expose(e));
    }
  }
  Object* child(Object* o, i32 index) {
    if (index < 0) return nullptr;
    if (!o) {
      Object* result = nullptr;
      each_window([&](View* v, i32 i) {
        if (i != index) return true;
        result = v->root();
        return false;
      });
      return result;
    }
    View* v = o->view;
    Element* el = access_first_child(v->doc, o->node->el);
    while (el && index-- > 0) el = access_next_sibling(v->doc, el);
    return v->expose(el);
  }
  void parent(Writer& w, Iter& i, Object* o) {
    if (!o) {
      w.ref(i, desktop_bus.c_str(), desktop_path.len() ? desktop_path.c_str() : null_path);
      return;
    }
    if (o->node->el == o->view->doc->root) {
      w.ref(i, name(), root_path);
      return;
    }
    reference(w, i, o->view->expose(access_parent(o->view->doc, o->node->el)));
  }
  i32 index_in_parent(Object* o) {
    if (!o) return -1;
    auto* v = o->view;
    Element* el = o->node->el;
    if (el == v->doc->root) {
      i32 index = -1;
      each_window([&](View* other, i32 i) {
        if (other != v) return true;
        index = i;
        return false;
      });
      return index;
    }
    i32 n = 0;
    for (auto* p = access_prev_sibling(v->doc, el); p; p = access_prev_sibling(v->doc, p)) ++n;
    return n;
  }

  struct Property {
    const char* key;
    const char* sig;
  };
  static constexpr Property acc_props[] = {{"Name", "s"}, {"Description", "s"}, {"Parent", "(so)"}, {"ChildCount", "i"}};
  static constexpr Property app_props[] = {{"ToolkitName", "s"}, {"Version", "s"}, {"AtspiVersion", "s"}, {"Id", "i"}};
  const char* application_name() const {
    for (View* v : model.windows)
      if (v->title.len()) return v->title.c_str();
    return "";
  }
  void value(Writer& w, Iter& i, Object* o, const Property& prop) {
    w.container(i, 'v', prop.sig, [&](Iter& v) {
      Str key = cstr(prop.key);
      if (key == "Parent") {
        parent(w, v, o);
        return;
      }
      if (key == "ChildCount" || key == "Id") {
        i32 k = key == "ChildCount" ? child_count(o) : app_id;
        w.basic(v, 'i', &k);
        return;
      }
      String result;
      const char* s = "";
      if (key == "Name" || key == "Description") {
        if (o) {
          if (key == "Name") access_name(o->view->doc, o->node->el, &result);
          else access_description(o->view->doc, o->node->el, &result);
          s = result.c_str();
        } else if (key == "Name") s = application_name();
      } else if (key == "ToolkitName") s = "inkwell";
      else if (key == "AtspiVersion") s = "2.1";
      ArenaScope scope(scratch());
      Str valid = platform::util::sanitize_utf8(scratch(), cstr(s));
      // sanitize_utf8 can return the caller's original bytes, or arena-owned repaired bytes.
      const char* safe = valid.empty() ? "" : valid.ptr;
      w.string(v, safe);
    });
  }
  void property(DBusMessage* m, Object* o, Str method, Str sig) {
    bool get = method == "Get" && sig == "ss", all = method == "GetAll" && sig == "s";
    bool set = method == "Set" && sig == "ssv";
    if (!(get || all || set)) {
      invalid(m);
      return;
    }
    Iter args;
    api()->iter_init(m, &args);
    Str iface = cstr(read_string(args));
    bool app = !o && iface == application;
    if (!app && iface != accessible) {
      failure(m, "org.freedesktop.DBus.Error.UnknownInterface", "No such interface");
      return;
    }
    const Property* props = app ? app_props : acc_props;
    u32 count = app ? IW_COUNT(app_props) : IW_COUNT(acc_props);
    if (all) {
      send(api()->new_method_return(m), [&](Writer& w, Iter& i) {
        w.container(i, 'a', "{sv}", [&](Iter& dict) {
          for (u32 j = 0; j < count; ++j)
            w.container(dict, 'e', nullptr, [&](Iter& entry) {
              w.string(entry, props[j].key);
              value(w, entry, o, props[j]);
            });
        });
      });
      return;
    }
    api()->iter_next(&args);
    Str key = cstr(read_string(args));
    for (u32 j = 0; j < count; ++j)
      if (cstr(props[j].key) == key) {
        if (get) send(api()->new_method_return(m), [&](Writer& w, Iter& i) { value(w, i, o, props[j]); });
        else if (app && key == "Id") {
          if (!owner.len() || cstr(api()->get_sender(m)) != owner.str()) {
            failure(m, "org.freedesktop.DBus.Error.AccessDenied", "Only the current registry assigns application IDs");
            return;
          }
          api()->iter_next(&args);
          Iter v;
          api()->iter_recurse(&args, &v);
          if (api()->iter_get_arg_type(&v) != 'i') {
            invalid(m);
            return;
          }
          api()->iter_get_basic(&v, &app_id);
          send(api()->new_method_return(m), [](Writer&, Iter&) {});
        } else failure(m, "org.freedesktop.DBus.Error.PropertyReadOnly", "Read-only property");
        return;
      }
    failure(m, "org.freedesktop.DBus.Error.UnknownProperty", "No such property");
  }
  void invalid(DBusMessage* m) { failure(m, "org.freedesktop.DBus.Error.InvalidArgs", "Wrong method arguments"); }

  struct States {
    u32 low, high;
  };
  static States state_words(Object* o) {
    auto* el = o ? o->node->el : nullptr;
    auto* doc = o ? o->view->doc : nullptr;
    const u32 s = el ? access_states(doc, el) : 0;
    u64 bits = 1ull << 30; // VISIBLE
    if (!el || !access_offscreen(doc, el)) bits |= 1ull << 25; // SHOWING
    if (!(s & AxDisabled)) bits |= (1ull << 8) | (1ull << 24); // ENABLED, SENSITIVE
    if (o && o->view->model->active == o->view && (s & AxFocused)) bits |= 1ull << 12;
    if (s & AxExpandable) bits |= (1ull << 9) | ((s & AxExpanded) ? 1ull << 10 : 1ull << 5);
    static constexpr struct {
      u32 flag, bit;
    } mapping[] = {{AxBusy, 3},       {AxChecked, 4},    {AxEditable, 7},         {AxFocusable, 11}, {AxHorizontal, 14},
                   {AxModal, 16},     {AxMultiline, 17}, {AxMultiselectable, 18}, {AxPressed, 20},   {AxSelectable, 22},
                   {AxSelected, 23},  {AxVertical, 29},  {AxMixed, 32},           {AxRequired, 33},  {AxInvalid, 36},
                   {AxCheckable, 41}, {AxHasPopup, 42},  {AxReadOnly, 43}};
    for (auto entry : mapping)
      if (s & entry.flag) bits |= 1ull << entry.bit;
    return {(u32)bits, (u32)(bits >> 32)};
  }
  void request(DBusMessage* m, Str sig) {
    Str path = cstr(api()->get_path(m)), iface = cstr(api()->get_interface(m)), method = cstr(api()->get_member(m));
    Object* o = path == root_path ? nullptr : model.resolve(path);
    if (!o && path != root_path) {
      failure(m, "org.freedesktop.DBus.Error.UnknownObject", "Object is no longer available");
      return;
    }
    if (iface == properties) {
      property(m, o, method, sig);
      return;
    }
    if (iface == accessible && method == "GetChildAtIndex") {
      if (sig != "i") {
        invalid(m);
        return;
      }
      i32 k;
      Iter args;
      api()->iter_init(m, &args);
      api()->iter_get_basic(&args, &k);
      send(api()->new_method_return(m), [&](Writer& w, Iter& i) { reference(w, i, child(o, k)); });
      return;
    }
    if (iface == application && !o && method == "GetApplicationBusAddress" && sig.empty()) {
      send(api()->new_method_return(m), [](Writer& w, Iter& i) { w.string(i, ""); });
      return;
    }
    if (iface != accessible) {
      failure(m, "org.freedesktop.DBus.Error.UnknownMethod", "Unsupported interface or method");
      return;
    }
    if (!sig.empty()) {
      invalid(m);
      return;
    }
    bool known = true;
    DBusMessage* reply = api()->new_method_return(m);
    if (!reply) return;
    Iter i;
    api()->iter_init_append(reply, &i);
    Writer w{api()};
    Element* el = o ? o->node->el : nullptr;
    Document* doc = o ? o->view->doc : nullptr;
    if (method == "GetRole" || method == "GetRoleName" || method == "GetLocalizedRoleName") {
      auto role = el ? wire_role(access_role(el), access_states(doc, el)) : WireRole{75, "application"};
      if (method == "GetRole") w.basic(i, 'u', &role.number);
      else w.string(i, role.name);
    } else if (method == "GetChildren") {
      w.container(i, 'a', "(so)", [&](Iter& list) { each_child(o, [&](Object* c) { reference(w, list, c); }); });
    } else if (method == "GetIndexInParent") {
      i32 k = index_in_parent(o);
      w.basic(i, 'i', &k);
    } else if (method == "GetApplication") w.ref(i, name(), root_path);
    else if (method == "GetInterfaces") {
      w.container(i, 'a', "s", [&](Iter& list) {
        w.string(list, accessible);
        if (!o) w.string(list, application);
      });
    } else if (method == "GetState") {
      auto state = state_words(o);
      w.container(i, 'a', "u", [&](Iter& list) {
        w.basic(list, 'u', &state.low);
        w.basic(list, 'u', &state.high);
      });
    } else if (method == "GetAttributes") w.container(i, 'a', "{ss}", [](Iter&) {});
    else if (method == "GetRelationSet") w.container(i, 'a', "(ua(so))", [](Iter&) {});
    else known = false;
    if (known && w.ok) api()->send(bus->conn, reply, nullptr);
    api()->unref(reply);
    if (!known) failure(m, "org.freedesktop.DBus.Error.UnknownMethod", "Unsupported Accessible method");
  }
};
}  // namespace iw::ui::atspi
