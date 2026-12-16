// Misuse probes (runtime). Run as consumer.exe N; each probe runs alone in a debug process.
#include "base/base.h"
#include "ui/components/form.h"
#include "ui/components/input.h"
#include "ui/components/label.h"
#include "ui/components/native_select.h"
#include "ui/components/select.h"
#include "ui/testing.h"
#include <stdlib.h>

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;
using namespace iw::ui::testing;

// 1. class typo
static Node* Typo() { return div("text-forground p-2", "hello"); }

// 2. missing key on stateful rows
struct RowProps {
  u32 id;
};
static Node* StatefulRow(const RowProps& p) {
  auto on = use_state(false);
  return el(Tag::Button, "", fmt("row %u %s", p.id, on.get() ? "on" : "off"))->on_click([on] { on.set(!on.get()); });
}
static Node* Unkeyed() {
  auto first = use_state(0u);
  return div("", el(Tag::Button, "", "Remove first")->on_click([first] { first.set(1); }),
                repeat(3 - first.get(), [&](u32 i) { return component(StatefulRow, RowProps{first.get() + i}); }));
}

// 4. by-reference capture of a render local
static Node* RefCapture() {
  int clicks_at_render = 42;
  return el(Tag::Button, "", "Read")->on_click([&] { log_info("read %d", clicks_at_render); });
}

// 5. String local passed as text
static Node* LocalString() {
  String s(Str("temporary text"));
  return txt("", s.str());
}

// 6. state set during render
static Node* SetInRender() {
  auto n = use_state(0);
  n.set(n.get() + 1);
  return txt("", fmt("%d", n.get()));
}

// 7. hooks in a loop whose count changes
static Node* HookLoop() {
  auto first = use_state(0u);
  u32 n = 3 - first.get();
  Node* items[3] = {};
  for (u32 i = 0; i < n; i++) {
    auto on = use_state(false);
    items[i] = el(Tag::Button, "", fmt("item %u %s", first.get() + i, on.get() ? "on" : "off"))
                   ->on_click([on] { on.set(true); });
  }
  return div("", el(Tag::Button, "", "Remove first")->on_click([first] { first.set(1); }), items[0], items[1],
                items[2]);
}

// 8. state set from another thread
static StateHandle<int> g_handle;
static Node* Threaded() {
  auto n = use_state(0);
  g_handle = n;
  return txt("", fmt("n=%d", n.get()));
}

// 10. value without its change handler
static Node* ValueNoHandler() {
  return div("", Input({.placeholder = "name", .default_value = "fixed"}),
                Checkbox({.checked = true, .label = "Agree"}));
}

// 11. layout feedback loop
static Node* Feedback() {
  auto w = use_state(100.0f);
  Ref<Element*> el = use_ref<Element*>(nullptr);
  use_layout_effect([w, el] {
    if (el.get()) w.set(w.get() + 1);
  }, w.get());
  return div("", div("h-4 w-(--w)", "grow")->var("--w", fmt("%gpx", w.get()))->ref(el));
}

// 13. positional Label string
static Node* PositionalLabel() { return div("", Label("Email"), Input({.id = "email"})); }

// 14. NativeSelect options from a stack array
static Node* StackOptions() {
  NativeSelectOption opts[] = {{"a", "Alpha"}, {"b", "Beta"}};
  return NativeSelect({.options = {opts, 2}, .default_value = "a", .label = "Letter"});
}

// 16. Select options as in select.md (function-local constexpr array)
static Node* DocSelect() {
  constexpr NativeSelectOption editions[] = {{"paper", "Paperback"}, {"cloth", "Hardcover"}};
  return Select({.options = {editions, 2}, .default_value = "paper", .name = "edition", .label = "Book edition"});
}

int main(int argc, char** argv) {
  int probe = argc > 1 ? atoi(argv[1]) : 0;
  Screen sc;
  sc.on_error = [](const char* msg) { log_info("SCREEN ERROR: %s", msg); };
  switch (probe) {
    case 1: sc.mount(Typo); break;
    case 2:
      sc.mount(Unkeyed);
      sc.click(sc.get_by_text("row 1 off"));
      sc.click(sc.get_by_text("Remove first"));
      log_info("after removal: %s", sc.query_by_text("row 1 on") ? "row 1 on (correct)" : "row 1 lost its state");
      break;
    case 4: sc.mount(RefCapture); sc.click(sc.get_by_text("Read")); break;
    case 5: sc.mount(LocalString); log_info("text: %s", sc.query_by_text("temporary text") ? "ok" : "garbled"); break;
    case 6: sc.mount(SetInRender); break;
    case 7:
      sc.mount(HookLoop);
      sc.click(sc.get_by_text("item 0 off"));
      sc.click(sc.get_by_text("Remove first"));
      log_info("after removal: %s", sc.query_by_text("item 1 on") ? "item 1 took item 0's state" : "ok");
      break;
    case 8: {
      sc.mount(Threaded);
      Thread* t = thread_start([] { g_handle.set(5); }, "probe");
      thread_join(t);
      sc.act();
      log_info("after thread: %s", sc.query_by_text("n=5") ? "accepted" : "not applied");
      break;
    }
    case 10: {
      sc.mount(ValueNoHandler);
      Element* in = sc.get_by_placeholder("name");
      sc.type(in, "x");
      Element* cb = sc.get_by_role(Role::Checkbox, "Agree");
      sc.click(cb);
      const Attr* a = find_attr(sc.get_by_role(Role::Checkbox, "Agree"), "aria-checked");
      log_info("input '%.*s', checkbox aria-checked=%.*s", (int)value(in).len(), value(in).ptr, a ? (int)a->value.len() : 0, a ? a->value.ptr : "");
      break;
    }
    case 11: sc.mount(Feedback); sc.act(); break;
    case 13:
      sc.mount(PositionalLabel);
      log_info("label: %s", sc.query_by_label_text("Email") ? "associated" : "not associated");
      log_info("%s", sc.debug().c_str());
      break;
    case 14:
      sc.mount(StackOptions);
      sc.resize({800, 600});
      sc.click(sc.get_by_role(Role::Combobox, "Letter"));
      sc.act();
      sc.key(platform::Key::Down);
      sc.key(platform::Key::Enter);
      log_info("%s", sc.debug().c_str());
      log_info("letter: '%.*s'", (int)value(sc.get_by_role(Role::Combobox, "Letter")).len(), value(sc.get_by_role(Role::Combobox, "Letter")).ptr);
      break;
    case 16:
      sc.mount(DocSelect);
      sc.click(sc.get_by_role(Role::Combobox, "Book edition"));
      sc.click(sc.get_by_role(Role::Option, "Hardcover"));
      log_info("chosen: %s", sc.query_by_text("Hardcover") ? "Hardcover" : "?");
      break;
    default: log_info("unknown probe"); return 2;
  }
  log_info("probe %d done, screen errors %u: %s", probe, sc.errors, sc.last_error.c_str());
  return 0;
}
