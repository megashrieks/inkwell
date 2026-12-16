#include "test.h"
#include "ui/atspi_service.h"
#include "ui/testing.h"

namespace iw::ui::test_atspi {
using atspi::Object;
using testing::Screen;

static Node* controls() {
  return div("", div("", el(Tag::Button, "", "Save")), el(Tag::Button, "", "Discard")->aria("hidden", "true"),
                el(Tag::Button, "", "visible text")->aria("label", "Cancel"));
}

TEST(ui_atspi_navigation_names_and_retired_paths) {
  Screen s;
  s.mount(controls);
  Document unmounted;
  atspi::Service service;
  auto* empty = service.model.attach(&unmounted, nullptr);
  auto* view = service.model.attach(&s.doc, &s.rt.text_input);
  auto* root = service.child(nullptr, 0);
  REQUIRE(root);
  EXPECT_EQ(service.index_in_parent(root), 0);
  EXPECT(!service.child(nullptr, 1));
  auto* first = service.child(root, 0);
  auto* second = service.child(root, 1);
  REQUIRE(first && second);
  EXPECT_EQ(service.child(root, 2), nullptr);
  EXPECT_EQ(service.child(root, -1), nullptr);
  EXPECT_EQ(service.index_in_parent(second), 1);
  EXPECT_EQ(service.model.resolve(second->path.str()), second);
  EXPECT_EQ(atspi::wire_role(access_role(first->node->el), 0).number, 43);
  String name;
  access_name(&s.doc, second->node->el, &name);
  EXPECT_EQ(name.str(), "Cancel");
  String old = first->path.clone(), old_root = root->path.clone();
  s.ui.unmount();
  EXPECT(!service.model.resolve(old.str()));
  s.mount(controls);
  root = service.child(nullptr, 0);
  REQUIRE(root);
  first = service.child(root, 0);
  REQUIRE(first);
  EXPECT(first->path.str() != old.str());
  service.model.detach(view);
  EXPECT(!service.model.resolve(old_root.str()));
  EXPECT_EQ(service.model.objects.len, 0);
  auto* next = service.model.attach(&s.doc, &s.rt.text_input);
  EXPECT(service.child(nullptr, 0)->path.str() != old_root.str());
  service.model.detach(next);
  service.model.detach(empty);
}

TEST(ui_atspi_focus_subscription_and_idle) {
  Screen s;
  s.mount(controls);
  atspi::Service service;
  auto* v = service.model.attach(&s.doc, &s.rt.text_input);
  service.model.activate(v, true);
  auto* save = s.get_by_role(Role::Button, "Save");
  auto* cancel = s.get_by_role(Role::Button, "Cancel");
  REQUIRE(save && cancel);
  for (int i = 0; i < 32; ++i) access_frame(&s.doc);
  EXPECT_EQ(s.doc.access, nullptr);
  EXPECT_EQ(service.model.objects.len, 0);
  s.focus(save);
  String signals;
  service.model.signal = [&service, &signals](const char* path, bool focused) {
    Object* o = service.model.resolve(cstr(path));
    REQUIRE(o);
    String name;
    access_name(o->view->doc, o->node->el, &name);
    signals.append(name.str());
    signals.append(focused ? '+' : '-');
    signals.append(';');
  };
  service.model.listen(true);
  s.focus(save);
  EXPECT_EQ(signals.str(), "");
  s.focus(cancel);
  v->finish_input();
  EXPECT_EQ(signals.str(), "Save-;Cancel+;");
  s.focus(cancel);
  v->finish_input();
  EXPECT_EQ(signals.str(), "Save-;Cancel+;");
  s.blur();
  v->finish_input();
  v->finish_frame();
  EXPECT_EQ(signals.str(), "Save-;Cancel+;Cancel-;");
  service.model.listen(false);
  s.focus(save);
  access_frame(&s.doc);
  EXPECT_EQ(signals.str(), "Save-;Cancel+;Cancel-;");
  auto work = s.doc.access->stats.work, allocs = heap_alloc_count();
  for (int i = 0; i < 32; ++i) access_frame(&s.doc);
  EXPECT_EQ(heap_alloc_count(), allocs);
  EXPECT_EQ(s.doc.access->stats.work, work);
  service.model.detach(v);
}

TEST(ui_atspi_only_active_window_reports_remembered_focus) {
  Screen a, b;
  a.mount(controls);
  b.mount(controls);
  atspi::Service service;
  auto& model = service.model;
  auto* av = model.attach(&a.doc, &a.rt.text_input);
  auto* bv = model.attach(&b.doc, &b.rt.text_input);
  auto* an = service.child(av->root(), 0);
  auto* bn = service.child(bv->root(), 1);
  REQUIRE(an && bn);
  a.focus(an->node->el);
  b.focus(bn->node->el);
  model.activate(av, true);
  model.listen(true);
  String log;
  model.signal = [&log, an](const char* path, bool on) {
    log.append(cstr(path) == an->path.str() ? 'A' : 'B');
    log.append(on ? '+' : '-');
  };
  constexpr u32 focus = 1u << 12;
  EXPECT(service.state_words(an).low & focus);
  EXPECT(!(service.state_words(bn).low & focus));
  model.activate(bv, true);
  model.activate(av, false);
  model.activate(bv, true);
  EXPECT(!(service.state_words(an).low & focus));
  EXPECT(service.state_words(bn).low & focus);
  model.activate(bv, false);
  model.activate(av, true);
  EXPECT_EQ(log.str(), "A-B+B-A+");
  model.detach(av);
  model.detach(bv);
  EXPECT_EQ(log.str(), "A-B+B-A+");
}

TEST(ui_atspi_tree_retirement_rebinds_object_namespace) {
  Screen s;
  s.mount(controls);
  atspi::Service service;
  auto* v = service.model.attach(&s.doc, &s.rt.text_input);
  auto* root = v->root();
  REQUIRE(root);
  String old = root->path.clone();
  access_disable(&s.doc);
  EXPECT_EQ(service.model.objects.len, 0);
  EXPECT(!service.model.resolve(old.str()));
  access_enable(&s.doc, &s.rt.text_input); // owner may create the next tree before the next request
  EXPECT(!v->bound());
  auto* next = v->root();
  REQUIRE(next);
  EXPECT(next->path.str() != old.str());
  EXPECT(!service.model.resolve(old.str()));
  service.model.detach(v);
}

TEST(ui_atspi_subscribed_removal_and_listener_drop) {
  Screen s;
  s.mount(controls);
  atspi::Service service;
  auto& m = service.model;
  auto* v = m.attach(&s.doc, &s.rt.text_input);
  m.activate(v, true);
  m.listen(true);
  auto* o = service.child(v->root(), 0);
  REQUIRE(o);
  String path = o->path.clone(), log;
  m.signal = [&log, &path](const char* p, bool on) {
    EXPECT_EQ(cstr(p), path.str());
    log.append(on ? '+' : '-');
  };
  s.focus(o->node->el);
  v->finish_input();
  EXPECT_EQ(log.str(), "+");
  s.ui.unmount();
  access_frame(&s.doc);
  v->finish_frame();
  EXPECT_EQ(log.str(), "+-");
  EXPECT(!m.resolve(path.str()));
  s.mount(controls);
  o = service.child(v->root(), 0);
  REQUIRE(o);
  path = o->path.clone();
  s.focus(o->node->el);
  v->finish_input();
  access_frame(&s.doc);
  mark_dirty(o->node->el, access_mark(&s.doc, o->node->el, DirtyAccess));
  u64 work = s.doc.access->stats.work, syncs = s.doc.access->stats.syncs;
  m.listen(false);
  EXPECT_EQ(s.doc.access->stats.work, work);
  EXPECT_EQ(s.doc.access->stats.syncs, syncs);
  m.listen(true);
  service.reset();
  m.detach(v);
  EXPECT_EQ(log.str(), "+-+");
}

TEST(ui_atspi_subscribed_tree_rebind_announces_distinct_focus_once) {
  Screen s;
  s.mount(controls);
  s.focus(s.get_by_role(Role::Button, "Save"));
  atspi::Service service;
  auto& m = service.model;
  auto* view = m.attach(&s.doc, &s.rt.text_input);
  m.activate(view, true);
  String changes, lost, gained;
  m.signal = [&changes, &lost, &gained](const char* path, bool on) {
    changes.append(on ? '+' : '-');
    (on ? gained : lost).append(cstr(path));
  };
  m.listen(true);
  auto* original = service.child(view->root(), 0);
  REQUIRE(original);
  String old = original->path.clone();
  EXPECT(changes.str().empty());
  access_disable(&s.doc);
  EXPECT_EQ(changes.str(), "-");
  EXPECT_EQ(lost.str(), old.str());
  access_enable(&s.doc, &s.rt.text_input);
  auto* next = service.child(view->root(), 0);
  REQUIRE(next);
  EXPECT(!m.resolve(old.str()) && next->path.str() != old.str());
  EXPECT(service.state_words(next).low & (1u << 12));
  view->finish_frame();
  view->finish_input();
  view->root();
  EXPECT_EQ(changes.str(), "-+");
  EXPECT_EQ(gained.str(), next->path.str());
  m.detach(view);
}

TEST(ui_atspi_root_skips_foreign_observer) {
  Screen foreign, visible;
  foreign.mount(controls);
  visible.mount(controls);
  auto* observer = access_enable(&foreign.doc, nullptr);
  observer->listening = [] { return AccessHears::All; };
  atspi::Service service;
  auto* hidden = service.model.attach(&foreign.doc, &foreign.rt.text_input);
  auto* shown = service.model.attach(&visible.doc, &visible.rt.text_input);
  auto* expected = shown->root();
  REQUIRE(expected);
  EXPECT_EQ(service.child(nullptr, 0), expected);
  EXPECT(!service.child(nullptr, 1));
  EXPECT_EQ(service.child_count(nullptr), 1);
  u32 listed = 0;
  service.each_child(nullptr, [&](Object* child) {
    EXPECT_EQ(child, expected);
    ++listed;
  });
  EXPECT_EQ(listed, 1);
  EXPECT_EQ(service.index_in_parent(expected), 0);
  EXPECT(!hidden->root());
  EXPECT_EQ(observer->text_input, nullptr);
  service.model.detach(hidden);
  EXPECT(foreign.doc.access == observer && observer->listening() == AccessHears::All);
  service.model.detach(shown);
  access_disable(&foreign.doc);
}

static Node* state_controls() {
  return div(
      "", el(Tag::Button, "", "On")->aria("pressed", "true"), el(Tag::Button, "", "Off")->aria("pressed", "false"),
      el(Tag::Div, "")->attr("role", "checkbox")->aria("checked", "mixed"),
      el(Tag::Div, "")->attr("role", "checkbox")->aria("checked", "false"),
      el(Tag::Button, "", "Open")->aria("expanded", "true"), el(Tag::Button, "", "Closed")->aria("expanded", "false"));
}
TEST(ui_atspi_control_value_state_words) {
  Screen s;
  s.mount(state_controls);
  atspi::Service service;
  auto* v = service.model.attach(&s.doc, &s.rt.text_input);
  auto* root = v->root();
  REQUIRE(root);
  atspi::Service::States bits[6];
  for (int i = 0; i < 6; ++i) {
    auto* o = service.child(root, i);
    REQUIRE(o);
    bits[i] = service.state_words(o);
  }
  EXPECT(bits[0].low & (1u << 20));
  EXPECT(!(bits[1].low & (1u << 20)));
  EXPECT(bits[2].high & 1);
  EXPECT(!(bits[3].high & 1));
  EXPECT((bits[2].high & bits[3].high) & (1u << 9));
  EXPECT((bits[4].low & bits[5].low) & (1u << 9));
  EXPECT_EQ(bits[4].low & ((1u << 10) | (1u << 5)), 1u << 10);
  EXPECT_EQ(bits[5].low & ((1u << 10) | (1u << 5)), 1u << 5);
  service.model.detach(v);
}
TEST(ui_atspi_dialog_roles_and_application_title) {
  Screen s;
  s.mount(+[]() {
    return div("", div("")->attr("role", "alertdialog"), div("")->attr("role", "alert"),
                  div("")->attr("role", "dialog"));
  });
  atspi::Service service;
  Document other;
  auto* a = service.model.attach(&s.doc, &s.rt.text_input);
  auto* b = service.model.attach(&other, nullptr);
  a->set_title("Gallery");
  b->set_title("Playground");
  EXPECT_EQ(cstr(service.application_name()), "Gallery");
  u32 want[] = {2, 101, 16};
  auto* root = a->root();
  for (int i = 0; i < 3; ++i) {
    auto* node = service.child(root, i);
    REQUIRE(node);
    EXPECT_EQ(atspi::wire_role(access_role(node->node->el), 0).number, want[i]);
  }
  service.model.detach(a);
  EXPECT_EQ(cstr(service.application_name()), "Playground");
  service.model.detach(b);
}
// Only the message fields used by owner discovery. Use the production dispatcher and capture
// queued Embed destinations; no D-Bus library, socket, or desktop is involved.
namespace registry_fixture {
using namespace atspi;
struct Packet {
  int type = 4;
  const char* sender = bus_name;
  const char* path = bus_path;
  const char* interface = bus_name;
  const char* member = "NameOwnerChanged";
  const char* signature = "sss";
  const char* args[3] = {registry, "", ":1.20"};
  u32 reply = 0;
  DBusMessage* message() { return reinterpret_cast<DBusMessage*>(this); }
  static Packet& from(DBusMessage* m) { return *reinterpret_cast<Packet*>(m); }
};
struct RegistryBus {
  DBusApi api{};
  AccessBus bus{};
  Service service;
  String embeds;
  RegistryBus() {
    api.get_type = [](DBusMessage* m) { return Packet::from(m).type; };
    api.get_sender = [](DBusMessage* m) { return Packet::from(m).sender; };
    api.get_path = [](DBusMessage* m) { return Packet::from(m).path; };
    api.get_signature = [](DBusMessage* m) { return Packet::from(m).signature; };
    api.get_reply_serial = [](DBusMessage* m) { return Packet::from(m).reply; };
    api.is_signal = [](DBusMessage* m, const char* iface, const char* member) -> u32 {
      return cstr(Packet::from(m).interface) == cstr(iface) && cstr(Packet::from(m).member) == cstr(member);
    };
    api.iter_init = [](DBusMessage* m, Iter* i) -> u32 {
      const char** p = Packet::from(m).args;
      memcpy(i, &p, sizeof p);
      return 1;
    };
    api.iter_next = [](Iter* i) -> u32 {
      const char** p;
      memcpy(&p, i, sizeof p);
      ++p;
      memcpy(i, &p, sizeof p);
      return 1;
    };
    api.iter_get_basic = [](Iter* i, void* out) {
      const char** p;
      memcpy(&p, i, sizeof p);
      *static_cast<const char**>(out) = *p;
    };
    api.new_method_call = [](const char* to, const char* path, const char* iface, const char* member) {
      EXPECT_EQ(cstr(path), cstr(root_path));
      EXPECT_EQ(cstr(iface), "org.a11y.atspi.Socket");
      EXPECT_EQ(cstr(member), "Embed");
      static Packet outgoing;
      outgoing.args[0] = to;
      return outgoing.message();
    };
    api.bus_get_unique_name = [](platform::DBusConnection*) { return ":1.1"; };
    api.iter_init_append = [](DBusMessage*, Iter*) {};
    api.iter_open_container = [](Iter*, int, const char*, Iter*) -> u32 { return 1; };
    api.iter_close_container = [](Iter*, Iter*) -> u32 { return 1; };
    api.iter_append_basic = [](Iter*, int, const void*) -> u32 { return 1; };
    api.send = [](platform::DBusConnection* c, DBusMessage* m, u32* serial) -> u32 {
      auto& log = reinterpret_cast<RegistryBus*>(c)->embeds;
      log.append(cstr(Packet::from(m).args[0]));
      log.append(';');
      if (serial) *serial = (u32)log.len();
      return 1;
    };
    api.unref = [](DBusMessage*) {};
    bus = {&api, reinterpret_cast<platform::DBusConnection*>(this), -1, nullptr, nullptr};
    service.bus = &bus;
  }
};
} // namespace registry_fixture

TEST(ui_atspi_title_rename_updates_name_not_toolkit) {
  atspi::Service service;
  Document one, two;
  auto* a = service.model.attach(&one, nullptr);
  auto* b = service.model.attach(&two, nullptr);
  b->set_title("Playground");
  struct Capture {
    static void put(atspi::Iter* i, String* value) { memcpy(i, &value, sizeof value); }
    static String* get(atspi::Iter* i) {
      String* value;
      memcpy(&value, i, sizeof value);
      return value;
    }
  };
  atspi::DBusApi api{};
  api.iter_open_container = [](atspi::Iter* i, int, const char*, atspi::Iter* inner) -> u32 {
    Capture::put(inner, Capture::get(i));
    return 1;
  };
  api.iter_close_container = [](atspi::Iter*, atspi::Iter*) -> u32 { return 1; };
  api.iter_append_basic = [](atspi::Iter* i, int type, const void* p) -> u32 {
    EXPECT_EQ(type, (int)'s');
    Capture::get(i)->append(cstr(*static_cast<const char* const*>(p)));
    return 1;
  };
  auto property = [&](const char* key) {
    String result;
    atspi::Writer writer{&api};
    atspi::Iter i;
    Capture::put(&i, &result);
    service.value(writer, i, nullptr, {key, "s"});
    return result;
  };
  EXPECT_EQ(property("Name").str(), "Playground");
  EXPECT_EQ(property("ToolkitName").str(), "inkwell");
  a->set_title("Gallery");
  EXPECT_EQ(property("Name").str(), "Gallery");
  a->set_title("Renamed");
  EXPECT_EQ(property("Name").str(), "Renamed");
  a->set_title("");
  EXPECT_EQ(property("Name").str(), "Playground");
  EXPECT_EQ(property("ToolkitName").str(), "inkwell");
  service.model.detach(a);
  service.model.detach(b);
}

TEST(ui_atspi_registry_owner_signal_dispatch) {
  registry_fixture::RegistryBus f;
  auto& s = f.service;
  using registry_fixture::Packet;
  s.owner_serial = 17;
  Packet absent{.type = 3, .reply = 17};
  s.message(absent.message());
  REQUIRE_EQ(s.owner_serial, 0);
  Packet invalid[] = {{.sender = ":1.55"}, {.path = "/wrong"},  {.interface = "org.example.Other"},
                      {.member = "Other"}, {.signature = "ss"}, {.args = {"org.example.Other", "", ":1.20"}}};
  for (auto& m : invalid) s.message(m.message());
  EXPECT(s.owner.str().empty() && f.embeds.str().empty());
  Packet acquired;
  s.message(acquired.message());
  EXPECT_EQ(s.owner.str(), ":1.20");
  EXPECT_EQ(f.embeds.str(), ":1.20;");
  s.model.listen(true);
  s.events_serial = 77;
  Packet lost{.args = {atspi::registry, ":1.20", ""}};
  s.message(lost.message());
  EXPECT(s.owner.str().empty());
  EXPECT(!s.model.listening);
  EXPECT_EQ(s.events_serial, 0);
  EXPECT_EQ(s.embed_serial, 0);
  Packet replacement{.args = {atspi::registry, "", ":1.21"}};
  s.message(replacement.message());
  s.message(replacement.message());
  EXPECT_EQ(s.owner.str(), ":1.21");
  EXPECT_EQ(f.embeds.str(), ":1.20;:1.21;");
}

TEST(ui_atspi_detach_during_focus_signal_no_uaf) {
  Screen s;
  s.mount(controls);
  atspi::Service service;
  auto* v = service.model.attach(&s.doc, &s.rt.text_input);
  service.model.activate(v, true);
  auto* save = s.get_by_role(Role::Button, "Save");
  auto* cancel = s.get_by_role(Role::Button, "Cancel");
  REQUIRE(save && cancel);
  s.focus(save);
  service.model.listen(true);
  u32 calls = 0;
  service.model.signal = [&service, &v, &calls](const char*, bool focused) {
    calls++;
    if (!focused && v) {
      auto* dying = v;
      v = nullptr;
      service.model.detach(dying);
    }
  };
  s.focus(cancel);
  v->finish_input();
  EXPECT_EQ(calls, 1u);
  EXPECT(!v);
  EXPECT(!s.doc.access);
  EXPECT_EQ(service.model.objects.len, 0u);
}

TEST(ui_atspi_detach_during_disable_multiple_objects_no_uaf) {
  Screen s;
  s.mount(controls);
  atspi::Service service;
  auto* v = service.model.attach(&s.doc, &s.rt.text_input);
  service.model.activate(v, true);
  auto* save = s.get_by_role(Role::Button, "Save");
  auto* cancel = s.get_by_role(Role::Button, "Cancel");
  REQUIRE(save && cancel);
  s.focus(save);
  service.model.listen(true);
  // Expose multiple nodes so access_disable releases other objects after focused triggers detach.
  REQUIRE(v->root());
  REQUIRE(v->expose(cancel));
  REQUIRE(service.model.objects.len >= 3u);
  u32 calls = 0;
  service.model.signal = [&service, &v, &calls](const char*, bool focused) {
    calls++;
    if (!focused && v) {
      auto* dying = v;
      v = nullptr;
      service.model.detach(dying);
    }
  };
  access_disable(&s.doc);
  EXPECT_EQ(calls, 1u);
  EXPECT(!v);
  EXPECT(!s.doc.access);
  EXPECT_EQ(service.model.objects.len, 0u);
}

static StateHandle<bool> g_atspi_hide_focused;
static Node* hideable_focus() {
  StateHandle<bool> hide = use_state(false);
  g_atspi_hide_focused = hide;
  return div("", hide.get() ? nullptr : el(Tag::Button, "", "Gone"), el(Tag::Button, "", "Keep"));
}

TEST(ui_atspi_detach_during_dead_node_release_no_uaf) {
  Screen s;
  s.mount(hideable_focus);
  atspi::Service service;
  auto* v = service.model.attach(&s.doc, &s.rt.text_input);
  service.model.activate(v, true);
  auto* gone = s.get_by_role(Role::Button, "Gone");
  auto* keep = s.get_by_role(Role::Button, "Keep");
  REQUIRE(gone && keep);
  s.focus(gone);
  service.model.listen(true);
  REQUIRE(v->root());
  REQUIRE(v->expose(keep));
  u32 calls = 0;
  service.model.signal = [&service, &v, &calls](const char*, bool focused) {
    calls++;
    if (!focused && v) {
      auto* dying = v;
      v = nullptr;
      service.model.detach(dying);
    }
  };
  // Switch listening to All so access_frame runs ax_update -> ax_deliver -> ax_end_frame ->
  // ax_free_dead on the retired focused node, whose release_platform detaches v (access_disable).
  auto* tree = s.doc.access;
  REQUIRE(tree);
  tree->listening = [] { return AccessHears::All; };
  g_atspi_hide_focused.set(true);
  s.rt.frame(nullptr);
  EXPECT_EQ(calls, 1u);
  EXPECT(!v);
  EXPECT(!s.doc.access);
  EXPECT_EQ(service.model.objects.len, 0u);
}

TEST(ui_atspi_disable_unmount_and_destroy_runtime_no_uaf) {
  // Unmount inside AT-SPI blur signal during access_disable while dormant marks and dirty root exist.
  {
    Screen s;
    s.mount(controls);
    atspi::Service service;
    auto* v = service.model.attach(&s.doc, &s.rt.text_input);
    service.model.activate(v, true);
    auto* save = s.get_by_role(Role::Button, "Save");
    auto* cancel = s.get_by_role(Role::Button, "Cancel");
    REQUIRE(save && cancel);
    s.focus(save);
    service.model.listen(true);
    REQUIRE(v->root());
    REQUIRE(v->expose(cancel));
    access_mark_dormant(s.doc.access, cancel, DirtyAccess);
    mark_dirty(cancel, DirtyAccess);
    u32 calls = 0;
    service.model.signal = [&s, &calls](const char*, bool focused) {
      calls++;
      if (!focused && s.doc.root) s.rt.ui.unmount();
    };
    access_disable(&s.doc);
    EXPECT_EQ(calls, 1u);
    EXPECT(!s.doc.root);
    EXPECT(!s.doc.access);
    EXPECT_EQ(service.model.objects.len, 0u);
    service.model.detach(v);
  }
  // Destroy Runtime inside AT-SPI blur signal during access_disable.
  {
    Runtime* rt = heap_new<Runtime>();
    rt->resize({320, 200}, 1);
    rt->mount(controls);
    rt->frame(nullptr);
    Element* save = nullptr;
    Element* cancel = nullptr;
    for (Element* e = rt->doc.root; e;) {
      if (access_role(e) == Role::Button) {
        String name;
        access_name(&rt->doc, e, &name);
        if (name.str() == "Save") save = e;
        else if (name.str() == "Cancel") cancel = e;
      }
      if (e->first) e = e->first;
      else {
        while (e && !e->next) e = e->parent;
        if (e) e = e->next;
      }
    }
    REQUIRE(save && cancel);
    atspi::Service service;
    auto* v = service.model.attach(&rt->doc, &rt->text_input);
    service.model.activate(v, true);
    focus(&rt->doc, save, true);
    service.model.listen(true);
    REQUIRE(v->root());
    REQUIRE(v->expose(cancel));
    access_mark_dormant(rt->doc.access, cancel, DirtyAccess);
    mark_dirty(cancel, DirtyAccess);
    struct Ctx {
      atspi::Service* service;
      atspi::View* v;
      Runtime* rt;
      u32 calls = 0;
    } ctx{&service, v, rt};
    service.model.signal = [&ctx](const char*, bool focused) {
      ctx.calls++;
      if (!focused && ctx.rt) {
        auto* dying_v = ctx.v;
        auto* dying_rt = ctx.rt;
        ctx.v = nullptr;
        ctx.rt = nullptr;
        if (dying_v) ctx.service->model.detach(dying_v);
        heap_delete(dying_rt);
      }
    };
    access_disable(&rt->doc);
    EXPECT_EQ(ctx.calls, 1u);
    EXPECT(!ctx.v);
    EXPECT(!ctx.rt);
    EXPECT_EQ(service.model.objects.len, 0u);
  }
}

static StateHandle<bool> g_atspi_hide_multi;
static Node* hideable_multi_focus() {
  StateHandle<bool> hide = use_state(false);
  g_atspi_hide_multi = hide;
  return div("", hide.get() ? nullptr : el(Tag::Button, "", "Gone0"),
                hide.get() ? nullptr : el(Tag::Button, "", "Gone1"), hide.get() ? nullptr : el(Tag::Button, "", "Gone2"),
                el(Tag::Button, "", "Keep"));
}

TEST(ui_atspi_destroy_model_during_dead_nodes_release_no_uaf) {
  Screen s;
  s.mount(hideable_multi_focus);
  auto* service = heap_new<atspi::Service>();
  auto* v = service->model.attach(&s.doc, &s.rt.text_input);
  service->model.activate(v, true);
  auto* g0 = s.get_by_role(Role::Button, "Gone0");
  auto* g1 = s.get_by_role(Role::Button, "Gone1");
  auto* g2 = s.get_by_role(Role::Button, "Gone2");
  auto* keep = s.get_by_role(Role::Button, "Keep");
  REQUIRE(g0 && g1 && g2 && keep);
  s.focus(g1);
  service->model.listen(true);
  REQUIRE(v->root());
  REQUIRE(v->expose(g0));
  REQUIRE(v->expose(g1));
  REQUIRE(v->expose(g2));
  REQUIRE(v->expose(keep));
  REQUIRE(service->model.objects.len >= 5u);
  struct Ctx {
    atspi::Service* service;
    atspi::View* v;
    u32 calls = 0;
  } ctx{service, v};
  service->model.signal = [&ctx](const char*, bool focused) {
    ctx.calls++;
    if (!focused && ctx.service) {
      auto* dying_s = ctx.service;
      auto* dying_v = ctx.v;
      ctx.service = nullptr;
      ctx.v = nullptr;
      if (dying_v) dying_s->model.detach(dying_v);
      heap_delete(dying_s);
    }
  };
  auto* tree = s.doc.access;
  REQUIRE(tree);
  tree->listening = [] { return AccessHears::All; };
  g_atspi_hide_multi.set(true);
  s.rt.frame(nullptr);
  EXPECT_EQ(ctx.calls, 1u);
  EXPECT(!ctx.v);
  EXPECT(!ctx.service);
  EXPECT(!s.doc.access);
}
}  // namespace iw::ui::test_atspi
