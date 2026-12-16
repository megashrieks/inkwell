// Checked by clang -verify: the call forms #231 removed stop compiling, with errors that name the fix.
// After `ui` come the props, then the children; giving `value` controls a component.
#include "ui/components/label.h"
#include "ui/components/layout.h"
#include "ui/components/radio_group.h"
#include "ui/components/tabs.h"
#include "ui/runtime.h"
#include "ui/testing.h"

namespace iw::ui::components {
const String make();

// A body that returns a library call returns LibraryNode, not Node*: component() and mount name the fix,
// in the template forms too.
auto ReturnsLibrary() { return Tabs({}); }
struct PageProps {
  Str tab;
};
auto Page(const PageProps& p) { return Tabs({.default_value = p.tab}); }

void MountMisuse(Runtime& rt, testing::Screen& s) {
  // expected-error@+1 {{a component that returns a library call returns Node*}}
  rt.mount(+[](const TabsProps& p) { return Tabs(p); }, {});
  // expected-error@+1 {{a component that returns a library call returns Node*}}
  s.mount<ReturnsLibrary>();
}

Node* CallFormMisuse(const String& name) {
  // expected-error@+1 {{a component that returns a library call returns Node*}}
  (void)component(ReturnsLibrary);
  // expected-error@+1 {{a component that returns a library call returns Node*}}
  (void)component<Page>({.tab = "general"});
  // expected-error@+1 {{no matching function for call to 'Label'}}
  (void)Label("Email");
  // expected-error@+1 {{no matching function for call to 'Separator'}}
  (void)Separator(true);
  // expected-error@+1 {{field designator 'controlled' does not refer to any field in type}}
  (void)RadioGroupProps{.value = "b", .controlled = true};
  // expected-error@+1 {{call to deleted function 'component': call library components directly: X({...}, children...)}}
  (void)component(Tabs, {.default_value = "account"});
  // expected-error@+1 {{call to deleted function 'component': call library components directly: X({...}, children...)}}
  (void)component<Tabs>({});
  // A library call gives the component it mounts, not an element to modify.
  // expected-error@+1 {{no member named 'test_id' in 'iw::ui::LibraryNode<&iw::ui::components::detail::Tabs>'}}
  (void)Tabs({})->test_id("x");
  // A named String is copied during the call; a temporary one is refused in every form, since the
  // aggregate form would dangle before any call.
  // expected-error@+1 {{a temporary String cannot be a controlled value: name it first (String v = ...; .value = v) or pass str(s.str())}}
  (void)RadioGroup({.value = String(Str("b"))});
  // expected-error@+1 {{a temporary String cannot be a controlled value: name it first (String v = ...; .value = v) or pass str(s.str())}}
  (void)RadioGroupProps{.value = String(Str("b"))};
  // expected-error@+1 {{a temporary String cannot be a controlled value: name it first (String v = ...; .value = v) or pass str(s.str())}}
  (void)RadioGroup({.value = make()});
  return RadioGroup({.value = name});
}
}  // namespace iw::ui::components
