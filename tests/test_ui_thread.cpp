// Isolated UI thread tests: a private font collection, no rendering backend or platform pump.
#include "test.h"
#include "text/fonts.h"
#include "ui/runtime.h"

#include <stdlib.h>

namespace iw::ui::test_thread {

static StateHandle<i32> state;
static Reducer<i32, i32> counter;
static u32 reductions;
static i32 add(const i32& current, const i32& action) {
  ++reductions;
  return current + action;
}
static Node* root() {
  state = use_state(1);
  counter = use_reducer(add, 10);
  return div("");
}

struct ProbeFonts {
  text::FontCollection* collection = text::fonts_create();
  ~ProbeFonts() { text::fonts_destroy(collection); }
};
struct Scene {
  ProbeFonts fonts;
  Runtime rt{RuntimeOptions{.fonts = fonts.collection}};
  explicit Scene(Node* (*app)() = root) {
    rt.resize({32, 32}, 1);
    rt.mount(app);
    rt.frame(nullptr);
  }
};

struct TextureSpy : gpu::Backend {
  gpu::Texture destroyed = 0;
  u32 calls = 0;
  gpu::Stats counters;
  Str name() override { return "texture spy"; }
  Str device() override { return "headless"; }
  Slice<const gpu::Timing> init_timings() override { return {}; }
  gpu::Texture texture_create(i32, i32, gpu::TexFormat) override { return 0; }
  void texture_update(gpu::Texture, RectI, const void*, i32) override {}
  void texture_destroy(gpu::Texture t) override { destroyed = t; ++calls; }
  void resize(V2i) override {}
  void render(const gpu::DrawList&) override {}
  bool read_pixels(RectI, u8*) override { return false; }
  const gpu::Stats& stats() override { return counters; }
  void set_vsync(bool) override {}
  void finish() override {}
};

ISOLATED_TEST(ui_thread_owner_can_render_and_mutate) {
  Thread* owner = thread_start([] {
    Scene scene;
    state.set(4);
    state.update([](i32& n) { n += 3; });
    scene.rt.ui.render();
    Element* el = scene.rt.doc.root->first;
    scene.rt.ui.set_element_text(el, "owner");
    EXPECT_EQ(state.get(), 7);
    EXPECT_EQ(el->text, "owner");
  }, "test UI owner");
  thread_join(owner);
}

ISOLATED_TEST(ui_thread_review_custom_host_dispatches_to_owner) {
  thread_join(thread_start([] {
    Scene scene;
    Fn<void()> posted;
    // A one-message custom host queue. The join publishes the message to the owner.
    thread_join(thread_start([&posted, h = counter] { posted = [h] { h.dispatch(5); }; }, "message producer"));
    REQUIRE(posted);
    posted();
    EXPECT_EQ(counter.get(), 15);
    EXPECT_EQ(reductions, 1u);
  }, "custom UI owner"));
}

ISOLATED_TEST(ui_thread_review_owner_can_invalidate_and_detach) {
  Scene scene;
  TextureSpy spy;
  scene.rt.atlas.texture = 17;
  scene.rt.backend_changed();
  EXPECT_EQ(scene.rt.atlas.texture, 0u);
  scene.rt.atlas.texture = 23;
  scene.rt.detach_backend(&spy);
  EXPECT_EQ(spy.calls, 1u);
  EXPECT_EQ(spy.destroyed, 23u);
  EXPECT_EQ(scene.rt.atlas.texture, 0u);
}

ISOLATED_TEST(ui_thread_review_owner_and_standalone_dom_can_scroll) {
  Scene scene;
  scene.rt.doc.root->set_scroll({0, 3});
  EXPECT_EQ(scene.rt.doc.root->scroll().y, 3);
  thread_join(thread_start([] {
    Element standalone;
    standalone.set_scroll({0, 7});
    EXPECT_EQ(standalone.scroll().y, 7);
  }, "standalone DOM owner"));
}

static Node* scroll_view() {
  return div("h-4 w-4 overflow-auto", div("h-1 w-1"));
}

ISOLATED_TEST(ui_thread_scroll_wrappers_allow_owner_and_standalone) {
  u32 clocks = 0;
  Scene scene(scroll_view);
  scene.rt.ui.options.now = [&] { ++clocks; return u64(42); };
  Element* target = scene.rt.doc.root->first->first;
  REQUIRE(target && target->owner);
  EXPECT(!scroll_to(target, {0, 9}));  // not a scroll container
  EXPECT_EQ(clocks, 1u);
  EXPECT(!scroll_into_view(target));  // already inside the scrollable parent
  EXPECT_EQ(clocks, 1u);
  thread_join(thread_start([] {
    Element standalone;
    EXPECT(!scroll_to(&standalone, {0, 9}));
    EXPECT(!scroll_into_view(&standalone));
  }, "standalone scroll wrappers"));
}

#if IW_DEBUG
static const char* expected;
static Fn<bool()> unchanged;
static void check_panic(const char* msg) {
  _Exit(strstr(msg, expected) && (!unchanged || unchanged()) ? 0 : 3);
}
static void reject(const char* operation, Fn<void()> call, Fn<bool()> intact = {}) {
  String message;
  message.appendf("ui: %s called off the UI thread; use platform::post", operation);
  expected = message.c_str();
  unchanged = intact;
  set_panic_hook(check_panic);
  thread_join(thread_start(call, "test UI caller"));
  test::fail(__FILE__, __LINE__, "missing diagnostic: %s", expected);
  unchanged = nullptr;
  set_panic_hook(nullptr);
}

ISOLATED_TEST(ui_thread_rejects_state_set) {
  Scene scene;
  reject("StateHandle::set", [] { state.set(5); });
}
ISOLATED_TEST(ui_thread_rejects_state_update) {
  Scene scene;
  reject("StateHandle::update", [] { state.update([](i32&) { _Exit(4); }); });
}
ISOLATED_TEST(ui_thread_rejects_render) {
  Scene scene;
  reject("Ui::render", [&] { scene.rt.ui.render(); });
}
ISOLATED_TEST(ui_thread_rejects_frame) {
  Scene scene;
  reject("Runtime::frame", [&] { scene.rt.frame(nullptr); });
}
ISOLATED_TEST(ui_thread_rejects_element_edit) {
  Scene scene;
  reject("Ui::set_element_text", [&] { scene.rt.ui.set_element_text(scene.rt.doc.root->first, "worker"); });
}
static detail::PaintRef thread_thumb;
static Node* bound_thumb() {
  thread_thumb = use_ref();
  return div("")->ref(thread_thumb);
}
ISOLATED_TEST(ui_thread_rejects_live_translate) {
  Scene scene(bound_thumb);
  Element* el = scene.rt.doc.root->first;
  thread_thumb->set_translate(3, 0);
  REQUIRE_EQ(el->offset().x, 3.f);
  reject("PaintRef::set_translate", [] { thread_thumb->set_translate(9, 0); },
         [el] { return el->offset().x == 3.f; });
}

ISOLATED_TEST(ui_thread_review_rejects_dispatch_before_reducer) {
  Scene scene;
  reject("Reducer::dispatch", [] { counter.dispatch(5); }, [] { return reductions == 0; });
}
ISOLATED_TEST(ui_thread_review_rejects_backend_change_before_invalidation) {
  Scene scene;
  scene.rt.atlas.texture = 17;
  reject("Runtime::backend_changed", [&] { scene.rt.backend_changed(); }, [&] { return scene.rt.atlas.texture == 17; });
}
ISOLATED_TEST(ui_thread_review_rejects_detach_before_callback) {
  Scene scene;
  TextureSpy spy;
  scene.rt.atlas.texture = 23;
  reject("Runtime::detach_backend", [&] { scene.rt.detach_backend(&spy); },
         [&] { return spy.calls == 0 && scene.rt.atlas.texture == 23; });
}
ISOLATED_TEST(ui_thread_review_rejects_scroll_before_mutation) {
  Scene scene;
  Element* el = scene.rt.doc.root;
  ElementCold* cold = el->cold;
  V2 before = el->scroll();
  reject("Element::set_scroll", [el] { el->set_scroll({0, 9}); },
         [&] { return el->cold == cold && el->scroll() == before; });
}
ISOLATED_TEST(ui_thread_scroll_wrappers_reject_before_clock) {
  u32 clocks = 0;
  Scene scene(scroll_view);
  scene.rt.ui.options.now = [&] { ++clocks; return u64(42); };
  Element* target = scene.rt.doc.root->first->first;
  REQUIRE(target && target->owner);
  reject("scroll_to", [target] { scroll_to(target, {0, 9}); }, [&] { return clocks == 0; });
  EXPECT_EQ(clocks, 0u);
}
ISOLATED_TEST(ui_thread_scroll_wrappers_reject_already_visible_target) {
  u32 clocks = 0;
  Scene scene(scroll_view);
  scene.rt.ui.options.now = [&] { ++clocks; return u64(42); };
  Element* target = scene.rt.doc.root->first->first;
  REQUIRE(target && target->owner);
  REQUIRE(!scroll_into_view(target));  // legal no-op on the owner
  REQUIRE_EQ(clocks, 0u);
  reject("scroll_into_view", [target] { scroll_into_view(target); }, [&] { return clocks == 0; });
}
ISOLATED_TEST(ui_thread_review_rejects_portal_container_scroll) {
  Document doc;
  Ui ui;
  ui.mount(&doc, []() -> Node* { return portal(div("")); });
  ui.render();
  Element* container = ui.overlay_root()->first;
  REQUIRE(container && container->first);
  ElementCold* cold = container->cold;
  reject("Element::set_scroll", [container] { container->set_scroll({0, 9}); },
         [container, cold] { return container->cold == cold && container->scroll().y == 0; });
}
ISOLATED_TEST(ui_thread_review_main_cannot_replace_exited_owner) {
  thread_join(thread_start([] { Ui owner; }, "first UI owner"));
  expected = "use platform::post only when the platform main thread owns the UI; otherwise dispatch to the owning thread";
  set_panic_hook(check_panic);
  Ui second;
  test::fail(__FILE__, __LINE__, "the process main thread replaced the first UI owner");
}
ISOLATED_TEST(ui_thread_rejects_render_builder_off_thread) {
  Scene scene;
  reject("div", [] { (void)div(""); });
}
#endif

}  // namespace iw::ui::test_thread
