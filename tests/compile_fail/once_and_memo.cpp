// Checked by clang -verify: use_memo rejects Node* / const Node* with a message pointing to
// once, and once rejects capturing lambdas. Valid use_memo and captureless once compile.
#include "ui/tree.h"

namespace iw::ui {

Node* StaticHelper() { return txt("text-sm", "static"); }

Node* Valid() {
  i32 dep = 1;
  i32 doubled = use_memo([&] { return dep * 2; }, dep);
  Str label = use_memo([&] { return fmt("val %d", doubled); }, doubled);
  return div("flex", txt("text-sm", label),
             once([] { return txt("text-sm", "once"); }),
             once(StaticHelper));
}

Node* MemoNodeRejected() {
  // expected-error@ui/tree.h:* {{use_memo cannot cache nodes (nodes live for one render): use once for static subtrees}}
  return use_memo([&] { return txt("text-sm", "nope"); });
}

const Node* MemoConstNodeRejected() {
  i32 dep = 1;
  // expected-error@ui/tree.h:* {{use_memo cannot cache nodes (nodes live for one render): use once for static subtrees}}
  return use_memo([&] { return (const Node*)txt("text-sm", "nope"); }, dep);
}

Node* OnceCaptureByRefRejected() {
  i32 dep = 1;
  // expected-error@+1 {{once takes a captureless lambda}}
  return once([&] { return txt("text-sm", fmt("%d", dep)); });
}

Node* OnceCaptureByValueRejected() {
  i32 dep = 1;
  // expected-error@+1 {{once takes a captureless lambda}}
  return once([dep] { return txt("text-sm", fmt("%d", dep)); });
}

}  // namespace iw::ui
