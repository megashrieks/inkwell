// Real render and reconciliation, capturing stderr only inside this isolated test process.
#include "test.h"
#include "ui/tree.h"
#include <errno.h>
#include <stdio.h>
#if IW_OS_WINDOWS
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace iw::test_ui_state_diagnostics {
using namespace ui;

template<typename F> static String capture(F run) {
  int ends[2];
#if IW_OS_WINDOWS
  int fd = _fileno(stderr);
  IW_CHECK(_pipe(ends, 8192, _O_BINARY) == 0);
  auto dup_fd = _dup;
  auto redirect = _dup2;
  auto close_fd = _close;
  auto read_fd = _read;
#else
  int fd = fileno(stderr);
  IW_CHECK(pipe(ends) == 0);
  auto dup_fd = dup;
  auto redirect = dup2;
  auto close_fd = close;
  auto read_fd = read;
#endif
  fflush(stderr);
  int saved = dup_fd(fd);
  IW_CHECK(saved >= 0 && redirect(ends[1], fd) >= 0);
  close_fd(ends[1]);
  String log;
  Thread* reader = thread_start([&] {
    char buf[512];
    for (;;) {
      auto n = read_fd(ends[0], buf, sizeof buf);
      if (n < 0 && errno == EINTR) continue;
      IW_CHECK(n >= 0);
      if (!n) break;
      log.append(Str(buf, (usize)n));
    }
  }, "state diagnostic capture");
  IW_CHECK(reader);
  run();
  fflush(stderr);
  IW_CHECK(redirect(saved, fd) >= 0);
  close_fd(saved);
  thread_join(reader);
  close_fd(ends[0]);
  return log;
}

static StateHandle<u32> first;
static StateHandle<bool> slots[4];
struct ListProps { bool keyed, stateful; u32 start; };
struct RowProps { u32 id; };
static Node* Row(const RowProps& p) {
  slots[p.id] = use_state(false);
  return txt("", slots[p.id].get() ? Str("on") : Str("off"));
}
static Node* Stateless(const RowProps&) { return nullptr; }
static Node* Mixed() {
  first = use_state(0u);
  return repeat(3 - first.get(), [&](u32 i) { return component(i == 0 ? Row : Stateless, RowProps{i}); });
}
static Node* List(const ListProps& p) {
  first = use_state(p.start);
  return repeat(3 - first.get(), [&](u32 i) {
    u32 id = first.get() + i;
    Node* row = component(p.stateful ? Row : Stateless, RowProps{id});
    return p.keyed ? row->key(id) : row;
  });
}

static void check_warning(Str log, Str hint, Str who) {
#if IW_DEBUG
  EXPECTF(find(log, hint) >= 0, "observed: %.*s", (int)log.len(), log.ptr ? log.ptr : "");
  EXPECT(find(log, who) >= 0);
  EXPECT(find(log, "test_ui_state_diagnostics.cpp:") >= 0);
  EXPECT(find(log, '\n') >= 0 && (usize)find(log, '\n') == log.len() - 1);
#else
  (void)hint;
  (void)who;
  EXPECT(log.empty());
#endif
}

ISOLATED_TEST(ui_state_diagnostics_list_identity) {
  const ListProps cases[] = {{false, true, 0}, {true, true, 0}, {false, false, 0}, {false, true, 3}};
  for (ListProps p : cases) {
    Document doc;
    Ui ui;
    EXPECT(capture([&] { ui.mount(&doc, List, p); ui.render(); }).str().empty());
    bool grow = p.start == 3;
    if (!grow && p.stateful) { slots[1].set(true); ui.render(); }
    String log = capture([&] {
      first.set(grow ? 0u : 1u);
      ui.render();
      if (!grow && p.stateful) {
        EXPECT(slots[1].get() == p.keyed);
        EXPECT(slots[2].get() != p.keyed);
      }
      first.set(p.start);
      ui.render();
    });
    if (p.keyed || !p.stateful) EXPECT(log.str().empty());
    else {
      check_warning(log.str(), "add ->key(id)", "RowProps");
#if IW_DEBUG
      EXPECT(find(log.str(), "ListProps") >= 0);
#endif
    }
    MemoryStats m = ui.memory();
    EXPECT(m.component_bytes + m.element_bytes + m.region_bytes + m.other_bytes == m.pool_bytes);
    ui.unmount();
    EXPECT(ui.memory().pool_bytes == 0);
  }
  Document doc;
  Ui ui;
  EXPECT(capture([&] {
    ui.mount(&doc, Mixed);
    ui.render();
    first.set(1);
    ui.render();
  }).str().empty());  // Only the stateless type changed count; both types share RowProps.
}

struct WrapperProps {};
struct PageProps { u32 start; };
static Node* Wrapper(const WrapperProps&) { return div("", children()); }
static Node* Page(const PageProps& p) {
  first = use_state(p.start);
  return component(Wrapper, WrapperProps{}, repeat(3 - first.get(), [&](u32 i) {
    return component(Row, RowProps{first.get() + i});
  }));
}

ISOLATED_TEST(ui_state_diagnostics_forwarded_rows_name_creator) {
  const u32 starts[] = {0, 3};
  for (u32 start : starts) {
    Document doc;
    Ui ui;
    EXPECT(capture([&] { ui.mount(&doc, Page, PageProps{start}); ui.render(); }).str().empty());
    String log = capture([&] {
      first.set(start == 0 ? 1u : 0u);
      ui.render();
      first.set(start);
      ui.render();
    });
    check_warning(log.str(), "add ->key(id)", "PageProps");
#if IW_DEBUG
    EXPECT(find(log.str(), "RowProps") >= 0);
    EXPECT(find(log.str(), "WrapperProps") < 0);
#endif
  }
}

struct LoopProps { bool stable; };
static Node* FixedWithHole() {
  first = use_state(1u);
  return div("", component(Row, RowProps{0}), first.get() ? component(Row, RowProps{1}) : nullptr,
                first.get() ? el(Tag::Div) : el(Tag::Button));
}
ISOLATED_TEST(ui_state_diagnostics_fixed_rows_optional_hole) {
  Document doc;
  Ui ui;
  EXPECT(capture([&] {
    ui.mount(&doc, FixedWithHole);
    ui.render();
    slots[0].set(true); ui.render();
    Element* retained = doc.root->first->first;
    first.set(0); ui.render();
    EXPECT(doc.root->first->first == retained && slots[0].get());
    first.set(1); ui.render();
    EXPECT(doc.root->first->first == retained && slots[0].get() && !slots[1].get());
  }).str().empty());
}

struct ShellProps { Slice<Node*> supplied; };
static Node* Shell(const ShellProps& p) {
  return repeat((u32)p.supplied.len + 1, [&](u32 i) {
    return i < p.supplied.len ? p.supplied[i] : component(Row, RowProps{3});
  });
}
struct MixedPageProps {};
static Node* MixedPage(const MixedPageProps&) {
  first = use_state(0u);
  u32 n = 3 - first.get();
  Node** rows = alloc<Node*>(n);
  for (u32 i = 0; i < n; i++) rows[i] = component(Row, RowProps{i + first.get()});
  return component(Shell, ShellProps{{rows, n}});
}
ISOLATED_TEST(ui_state_diagnostics_mixed_creators_name_changed_group) {
  Document doc;
  Ui ui;
  EXPECT(capture([&] { ui.mount(&doc, MixedPage, MixedPageProps{}); ui.render(); }).str().empty());
  String log = capture([&] { first.set(1); ui.render(); });
  check_warning(log.str(), "add ->key(id)", "MixedPageProps");
#if IW_DEBUG
  EXPECT(find(log.str(), "ShellProps") < 0);
#endif
  EXPECT(capture([&] { first.set(0); ui.render(); }).str().empty());
}

struct SingletonProps { u32 form; };
struct SlotPageProps {};
static Node* Footer() { return div(""); }
static Node* AnotherRow(const RowProps& p) { return Row(p); }
static Node* SlotPage(const SlotPageProps&) {
  first = use_state(0u);
  auto row = [&](u32 id) { return component(Row, RowProps{id}); };
  switch (first.get()) {
    case 0: return fragment(row(0), row(1));
    case 1: return fragment(row(0), nullptr, component(Footer));
    case 2: return fragment(component(Footer), row(0));
    case 3: return fragment(component(AnotherRow, RowProps{0}), row(0));
    default: return fragment(row(0)->key(42), row(1));
  }
}
ISOLATED_TEST(ui_state_diagnostics_surviving_slots_not_arity) {
  Document doc;
  Ui ui;
  ui.mount(&doc, SlotPage, SlotPageProps{});
  ui.render();
  slots[0].set(true); ui.render();
  Element* retained = doc.root->first;
  EXPECT(capture([&] {
    first.set(1); ui.render();
    EXPECT(doc.root->first == retained && slots[0].get());
    first.set(0); ui.render();
    EXPECT(doc.root->first == retained && slots[0].get());
  }).str().empty());  // Row,Row -> Row,null,Footer and back.
  String log = capture([&] { first.set(2); ui.render(); });
  check_warning(log.str(), "add ->key(id)", "SlotPageProps");
#if IW_DEBUG
  EXPECT(find(log.str(), "creator hook at") >= 0);
#endif
  EXPECT(capture([&] {
    first.set(3); ui.render();
    first.set(2); ui.render();  // A different stateful row type, same creator.
    ui.unmount();
    ui.mount(&doc, SlotPage, SlotPageProps{}); ui.render();
    first.set(2); ui.render();  // Same creator function, new instance in the same Ui.
  }).str().empty());
  ui.unmount();
  Ui fresh;
  fresh.mount(&doc, SlotPage, SlotPageProps{}); fresh.render();
  log = capture([&] { first.set(4); fresh.render(); });  // Same types and arity; slot 0 gains a key.
  check_warning(log.str(), "add ->key(id)", "SlotPageProps");
}

struct WitnessProps { bool enabled; };
static Node* WitnessRow(const WitnessProps& p) {
  if (p.enabled) use_state(false);
  return nullptr;
}
struct WitnessShellProps { Node* added; };
static Node* WitnessShell(const WitnessShellProps& p) {
  return repeat(p.added ? 2 : 1, [&](u32 i) {
    return i ? p.added : component(WitnessRow, WitnessProps{p.added != nullptr});
  });
}
struct WitnessPageProps {};
static Node* WitnessPage(const WitnessPageProps&) {
  first = use_state(0u, Site{"witness-page.cpp", 73, 1});
  Node* added = first.get() ? component(WitnessRow, WitnessProps{false}) : nullptr;
  return component(WitnessShell, WitnessShellProps{added});
}
ISOLATED_TEST(ui_state_diagnostics_deferred_cross_creator_witness) {
  Document doc;
  Ui ui;
  EXPECT(capture([&] { ui.mount(&doc, WitnessPage, WitnessPageProps{}); ui.render(); }).str().empty());
  String log = capture([&] { first.set(1); ui.render(); });
  check_warning(log.str(), "add ->key(id)", "WitnessPageProps");
#if IW_DEBUG
  EXPECT(find(log.str(), "creator hook at witness-page.cpp:73") >= 0);
  EXPECT(find(log.str(), "WitnessShellProps") < 0);
#endif
  EXPECT(capture([&] { first.set(0); ui.render(); first.set(1); ui.render(); }).str().empty());
}

static Node* Singleton(const SingletonProps& p) {
  first = use_state(0u);
  if (p.form == 0) return repeat(first.get(), [&](u32 id) { return component(Row, RowProps{id}); });
  if (p.form == 1) {
    const u32 id = 0;
    return map(Slice<const u32>{&id, first.get()}, [&](u32 value) { return component(Row, RowProps{value}); });
  }
  Node* optional = first.get() ? component(Row, RowProps{0}) : nullptr;
  return p.form == 2 ? fragment(optional) : div("", optional);
}
ISOLATED_TEST(ui_state_diagnostics_explicit_singleton_vs_optional) {
  for (u32 form = 0; form < 4; form++) {
    Document doc;
    Ui ui;
    EXPECT(capture([&] { ui.mount(&doc, Singleton, SingletonProps{form}); ui.render(); }).str().empty());
    String added = capture([&] { first.set(1); ui.render(); });
    if (form < 2) check_warning(added.str(), "add ->key(id)", "SingletonProps");
    else EXPECT(added.str().empty());
    EXPECT(capture([&] {
      first.set(0); ui.render();
      first.set(1); ui.render();
    }).str().empty());
  }
}

struct ConditionalLoopProps {};
static Node* ConditionalLoop(const ConditionalLoopProps&) {
  first = use_state(0u);
  if (first.get() == 0) use_ref(0);
  for (u32 i = first.get() == 2 ? 1 : 0; i < 3; i++) slots[i] = use_state(false);
  return nullptr;
}
ISOLATED_TEST(ui_state_diagnostics_conditional_then_loop_same_mount) {
  Document doc;
  Ui ui;
  EXPECT(capture([&] {
    ui.mount(&doc, ConditionalLoop, ConditionalLoopProps{});
    ui.render();
    slots[1].set(true); ui.render();
    first.set(1); ui.render();
    first.set(0); ui.render();
    first.set(1); ui.render();
  }).str().empty());
  EXPECT(slots[1].get() && !slots[2].get());
  String shifted = capture([&] { first.set(2); ui.render(); });
  check_warning(shifted.str(), "index 3", "ConditionalLoopProps");
  EXPECT(!slots[1].get() && slots[2].get());
  EXPECT(capture([&] { first.set(1); ui.render(); }).str().empty());
}

static Node* Loop(const LoopProps& p) {
  first = use_state(0u);
  for (u32 i = p.stable ? 0 : first.get(); i < 3; i++) slots[i] = use_state(false);
  return nullptr;
}
struct SiteSwapProps { bool append; };
static Node* SiteSwap(const SiteSwapProps& p) {
  first = use_state(0u);
  auto a = [&] { slots[0] = use_state(false); };
  auto b = [&] { use_ref(false); };
  if (first.get() < 2) { a(); b(); }
  else { b(); a(); }
  if (!first.get()) use_ref(0);
  else use_state(0);
  if (p.append && first.get() == 2) use_id();
  return nullptr;
}
ISOLATED_TEST(ui_state_diagnostics_optional_swap_then_surviving_reorder) {
  for (u32 append = 0; append < 2; append++) {
    Document doc;
    Ui ui;
    EXPECT(capture([&] {
      ui.mount(&doc, SiteSwap, SiteSwapProps{append != 0}); ui.render();
      slots[0].set(true); ui.render();
      first.set(1); ui.render();
    }).str().empty());  // One independent optional ref leaves and a different state site enters.
    String log = capture([&] { first.set(2); ui.render(); });
    check_warning(log.str(), "index 1", "SiteSwapProps");  // A,B -> B,A, with and without C.
    EXPECT(slots[0].get());
    EXPECT(capture([&] { first.set(0); ui.render(); }).str().empty());
  }
}

static Node* DisjointBranches() {
  first = use_state(0u);
  if (first.get()) { use_ref(0); use_state(0); }
  else { use_state(0); use_ref(0); }
  return nullptr;
}
static Node* KindAtSameSite() {
  first = use_state(0u);
  Site site;
  if (first.get()) use_ref(0, site);
  else use_state(0, site);
  return nullptr;
}
ISOLATED_TEST(ui_state_diagnostics_hook_sequence) {
  for (u32 mode = 0; mode < 4; mode++) {
    Document doc;
    Ui ui;
    EXPECT(capture([&] {
      if (mode == 3) ui.mount(&doc, KindAtSameSite);
      else if (mode == 2) ui.mount(&doc, DisjointBranches);
      else ui.mount(&doc, Loop, LoopProps{mode == 1});
      ui.render();
      if (mode < 2) { slots[1].set(true); ui.render(); }
      EXPECT(ui.verify());
    }).str().empty());
    String log = capture([&] {
      first.set(1);
      ui.render();
      if (mode < 2) {
        EXPECT(slots[1].get() == (mode == 1));
        EXPECT(slots[2].get() == (mode == 0));
      }
      first.set(0);
      ui.render();
    });
    if (mode == 0) check_warning(log.str(), "index 3", "LoopProps");
    else if (mode == 3) check_warning(log.str(), "index 1", "NoProps");
    else EXPECT(log.str().empty());
  }
}

// var() without the leading "--" sets a plain attribute: debug builds name the component, the element
// and the call site and suggest the custom property name, once per component; release logs nothing.
static Node* VarNames() {
  Node* first = div("")->var("primary", "#7c3aed");  // statements: argument order is unspecified
  Node* second = div("")->var("ring", "#a78bfa");
  return div("", first, second, div("")->var("--accent", "#f4f4f5"));
}
ISOLATED_TEST(ui_state_diagnostics_var_name_without_dashes) {
  Document doc;
  Ui ui;
  String log = capture([&] {
    ui.mount(&doc, VarNames);
    ui.render();
  });
  Str s = log.str();
#if IW_DEBUG
  EXPECTF(find(s, "component #") >= 0 && find(s, "NoProps) > div: var(\"primary\") at ") >= 0, "observed: %.*s",
          (int)s.len(), s.ptr ? s.ptr : "");
  EXPECT(find(s, "test_ui_state_diagnostics.cpp:") >= 0);
  EXPECT(find(s, "use var(\"--primary\", ...)") >= 0);
  EXPECT(find(s, "ring") < 0);  // once per component
  EXPECT(find(s, "--accent") < 0);
  EXPECT(find(s, '\n') >= 0 && (usize)find(s, '\n') == s.len() - 1);
#else
  EXPECT(s.empty());
#endif
}
}  // namespace iw::test_ui_state_diagnostics
