// bench_cascade_theme_toggle: the cascade alone when the theme switches (the class `dark` on the
// root): every element reads theme tokens, so everything restyles; after the first switch both
// themes' styles are cached, so this is the cost of a full restyle through cache hits.
#include "harness.h"
#include "scenes.h"

using namespace iw;
using namespace iw::bench;

static void theme_case(Bench& b, SceneKind kind) {
  Scene* s = heap_new<Scene>(kind);
  s->settle();
  bool dark = false;
  b.metric("elements", s->elements());
  b.run([&] {
    dark = !dark;
    iw::ui::detail::replace_root_element_classes(s->rt.ui, dark ? kSceneDark : kSceneLight);
    ResolveStats st;
    resolve_styles(&s->rt.doc, {}, &st);
    clear_dirty(s->rt.doc.root);
    b.count("visited", st.visited);
    b.count("resolved", st.resolved);
    b.count("computed", st.computed);
    b.count("restyled", st.changed);
  });
  heap_delete(s);
}

BENCH(cascade_theme_gallery) { theme_case(b, SceneKind::Gallery); }
BENCH(cascade_theme_list_10k) { theme_case(b, SceneKind::List); }
BENCH(cascade_theme_text) { theme_case(b, SceneKind::Text); }

// A named theme (Theme::set_row): new palette rows give every element new token defaults, as the
// class `dark` does above. The rows go in as set_row writes them for a theme with both modes; the
// scene's root classes stay. Blue light and Green light alternate, and the root's background
// checks each switch.
struct RowSwitch {
  Scene* s = heap_new<Scene>(SceneKind::Gallery);
  ResolveStats st;
  bool green = false;
  RowSwitch() { s->settle(); }
  ~RowSwitch() { heap_delete(s); }
  void next() {
    green = !green;
    const ThemeRow* t = theme_find(green ? Str("green") : Str("blue"));
    s->rt.doc.palette[0] = t->light;
    s->rt.doc.palette[1] = t->dark;
    resolve_styles(&s->rt.doc, {}, &st);
    clear_dirty(s->rt.doc.root);
  }
  void observe(Bench& b) {
    const ThemeRow* t = theme_find(green ? Str("green") : Str("blue"));
    b.require_work(s->rt.doc.root->style->background == rgb(theme_palette(t->light)[0]),
                   "the root should take the theme's background");
    b.count("visited", st.visited);
    b.count("resolved", st.resolved);
    b.count("computed", st.computed);
    b.count("restyled", st.changed);
  }
};

// Warm: both themes shown before timing, so every switch finds its results.
BENCH(cascade_theme_row_warm_gallery) {
  RowSwitch r;
  r.next();
  r.next();
  b.metric("elements", r.s->elements());
  b.run(steps([] {}, [&] { r.next(); }, [&] { r.observe(b); }));
}

// First visit: before each switch, 3 sweeps (not timed) empty the result cache and free every
// style no element holds, so the theme switched to has nothing cached.
BENCH(cascade_theme_row_first_visit_gallery) {
  RowSwitch r;
  b.metric("elements", r.s->elements());
  b.run(steps([] { for (u32 i = 0; i < 3; i++) style_sweep(); }, [&] { r.next(); }, [&] { r.observe(b); }));
}
// Implementation files last (unity build).
#include "unity_ui.inc"
