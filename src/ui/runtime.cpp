// Runtime: the frame pipeline (ui/runtime.h).
#include "ui/runtime.h"
#include "ui/diagnostics_internal.h"
#include "ui/static_selection_internal.h"
#include "ui/scroll_motion_internal.h"
#include "ui/runtime_frame_batch.h"
#include "ui/row_pool_internal.h"
#include "platform/ime_result_internal.h"
#include "text/label_store.h"
#include "ui/a11y.h"
#include "text/positioned_glyph_cache.h"
#include "ui/icons.h"
#include "ui/charts/paint_binding_internal.h"
#include "ui/images.h"
#include "ui/overlay.h"

namespace iw::ui {

namespace runtime_detail {

constexpr f32 kFitSlack = 1.0f / 128;  // layout's slack for widths that fit the max-content width

// Content box width of an element in logical px, from its layout rect (paint's boxes are snapped
// to device pixels: text must wrap at the width layout measured it at).
f32 content_width(const Element* el) {
  const LayoutStyle& l = el->style->layout;
  f32 basis = el->parent ? el->parent->rect.w() : el->rect.w();
  f32 w = el->rect.w() - l.border[SideLeft] - l.border[SideRight] - resolve(l.padding[SideLeft], basis) -
          resolve(l.padding[SideRight], basis);
  return max(0.0f, w);
}

IW_INLINE Color faded(Color c, f32 opacity) {
  if (opacity < 1) c.a = (u8)((f32)c.a * opacity + 0.5f);
  return c;
}

IW_INLINE bool text_control(const Element* el) { return el->tag == Tag::Input || el->tag == Tag::TextArea; }

// a over the opaque b.
Color chrome_over(Color a, Color b) {
  f32 t = (f32)a.a / 255;
  auto mix = [t](u8 x, u8 y) { return (u8)((f32)x * t + (f32)y * (1 - t) + 0.5f); };
  return {mix(a.r, b.r), mix(a.g, b.g), mix(a.b, b.b), 255};
}

// sRGB relative luminance (WCAG 2).
f32 chrome_luminance(Color c) {
  auto lin = [](u8 v) {
    f32 x = (f32)v / 255;
    return x <= 0.04045f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f);
  };
  return 0.2126f * lin(c.r) + 0.7152f * lin(c.g) + 0.0722f * lin(c.b);
}

}  // namespace runtime_detail

using namespace runtime_detail;

Runtime::Runtime(const RuntimeOptions& o) : options(o) {
  ui.theme_ = &theme;
  doc.runtime = this;
  fonts = o.fonts ? o.fonts : text::fonts_system();
  text::atlas_init(&atlas, o.atlas_size, o.atlas_max);
  text_input_init(&text_input, &doc, &ui, fonts, &atlas);
  Runtime* self = this;
  text_input.now = [self] { return self->now(); };
  // Value, selection and composition changes reach the accessibility tree (while there is one).
  text_input.changed = [self](Element* el) { access_text_changed(&self->doc, el); };
  doc.on_destroy = [self](Element* el) { self->element_destroyed(el); };
  ui.options.request_frame = [self] { self->request_work_frame(); };
  ui.options.text_changed = [self](Element* el) { text_input_text_changed(&self->text_input, el); };
  if (o.now) ui.options.now = o.now;
  Document* d = &doc;
  ui.options.focus = [d](Element* el) { focus(d, el, last_input_keyboard(d)); };
  layout_ctx.measure_text = [self](Element* el, f32 width) { return self->measure_text(el, width); };
  layout_ctx.font_metrics = [self](const TextStyle& ts) { return self->font_metrics(ts); };
  paint_ctx.draw_text = [self](const ContentPaint& cp) { self->draw_text(cp); };
  paint_ctx.draw_icon = [self](const ContentPaint& cp) { self->draw_icon(cp); };
  paint_ctx.draw_image = [self](const ContentPaint& cp) { images_draw(&self->doc, cp); };
  layout_ctx.natural_size = [self](Element* el) { return images_natural_size(&self->doc, el); };
  doc.image_request_frame = &request_frame;
  paint_ctx.text_ink = [self](const Element* el) { return self->text_ink(el); };
  paint_ctx.clear_is_root_background = true;  // frame() clears with the root's opaque background
  window_set_command_handler(&doc, [self](WindowCommand c, V2 at) {
    if (self->on_window_command) self->on_window_command(c, at);
  });
}

Runtime::~Runtime() {
  if (request_batch) request_batch->owner = nullptr;
  access_disable(&doc);  // first: platform objects let go of the elements before they go
  ui.unmount();  // the destroy hook releases what every module keeps on the elements
  anim_shutdown(&doc);
  overlays_shutdown(&doc);
  window_shutdown(&doc);
  text_input_shutdown(&text_input);
  paint_shutdown(&doc);
  events_shutdown(&doc);
  images_shutdown(&doc);
  text::atlas_destroy(&atlas);
  if (label_store) {
    if (label_store->pool.in_use) label_store->detached = true;
    else heap_delete(label_store);
  }
}

u64 Runtime::now() const { return options.now ? options.now() : time_ns(); }

void Runtime::resize(V2 viewport, f32 scale) {
  IW_TREE_UI_THREAD(Runtime::resize);
  FrameRequestBatch batch(*this);
  if (!(scale > 0)) scale = 1;
  if (!(doc.viewport == viewport)) doc.anim_deadline_valid = false;
  f32 old_width = doc.viewport.x;
  doc.viewport = viewport;
  detail::viewport_width_changed(&doc, old_width, viewport.x);
  if (doc.scale != scale) {
    doc.scale = scale;
    // Line boxes and glyph positions round in device px: every text is measured again.
    if (doc.root) layout_invalidate(doc.root);
    struts.clear();
  }
}

EventResult Runtime::input(const platform::Event& e) {
  IW_TREE_UI_THREAD(Runtime::input);
  IW_ZONE("input");
  FrameRequestBatch batch(*this);
  platform::Event ev = e;
  if (!ev.time) ev.time = now();
  // The Text events that carry a composition a use_ime callback committed (ui/text_input.h).
  if (IW_UNLIKELY(text_input.ime_commit.len()) && text_input_consume(&text_input, ev)) {
    EventResult r;
    r.prevented = true;
    r.cursor = cursor;
    return r;
  }
  // Handlers may destroy the runtime (closing its window): the watch says so, and then nothing of
  // `this` is touched again. E.g. an onClick that deletes the runtime returns here before
  // text_input_event reads the freed document.
  FieldWatch alive(&text_input, nullptr);
  auto deliver = [&] {
    u32 presses = static_selection::press_count(&doc);
    EventResult r = events_handle(&doc, ev);
    if (!alive.ti) return r;
    scroll_detail::start_fling(*this);  // a touch pan released with speed glides on
    if (!alive.ti) return r;
    // The default actions of text controls (editing, selection, input methods) follow the dispatch.
    if (text_input_event(&text_input, ev, r)) r.handled = true;
    if (!alive.ti) return r;
    // Selectable static text: drag, multi-click, Shift-click, scoped Select All and Copy.
    if (static_selection::input(*this, ev, r, presses)) r.handled = true;
    if (!alive.ti) return r;
    cursor = r.cursor;
    return r;
  };
  if (ev.kind == platform::EventKind::Text && !platform::ime_detail::matches(e)) {
    platform::ime_detail::Scope scope(ev);
    return deliver();
  }
  return deliver();
}

bool Runtime::pending() {
  IW_TREE_UI_THREAD(Runtime::pending);
  if (ui.needs_render() || ui.has_effects() || repaint_all) return true;
  u16 dirty = doc.root ? doc.root->dirty : 0;
  // A sleeping accessibility tree (nobody listens) keeps its bits until a client asks, and one
  // delivering events (a client acting from inside) until the frame after: no frame for them.
  if (doc.access && (doc.access->asleep || doc.access->delivering))
    dirty &= (u16)~(DirtyAccess | DirtyAccessBelow | DirtyAccessKids);
  if (doc.root && (dirty || !doc.root->style || paint_damage_pending(&doc))) return true;
  if (!(doc.viewport == doc.style_viewport)) return true;
  if (text_input_pending(&text_input)) return true;
  if (static_selection::pending(*this)) return true;
  if (images_pending(&doc)) return true;  // decoded images to show
  u64 due;
  return ui.next_timer(&due) && due <= now();
}

u64 Runtime::wake_at() const {
  IW_TREE_UI_THREAD(Runtime::wake_at);
  u64 at = content_wake_at();
  return trim_at && (!at || trim_at < at) ? trim_at : at;
}

u64 Runtime::content_wake_at() const {
  u64 at = stats.paint.wake_at, due;
  if (ui.next_timer(&due) && (!at || due < at)) at = due;
  if (u64 a = anim_wake_at(); a && (!at || a < at)) at = a;
  u64 caret = text_input_wake_at(&text_input);
  if (caret && (!at || caret < at)) at = caret;
  u64 drag = static_selection::wake_at(*this);
  if (drag && (!at || drag < at)) at = drag;
  u64 retry = atlas_recovery.retry_at;
  if (retry && (!at || retry < at)) at = retry;
  return at;
}

u64 Runtime::animation_deadline() const {
  if (!doc.anim_deadline_valid) {
    // A trim/observer query before the tick can still use the previous paint. After a
    // mutation, do not publish a new snapshot while the pipeline is still changing it.
    if (doc.frame != stats.frame) return anim_next_change(&doc);
    anim_deadline = anim_next_change(&doc);
    doc.anim_deadline_valid = true;
  }
  return anim_deadline;
}

u64 Runtime::anim_wake_at() const {
  IW_TREE_UI_THREAD(Runtime::anim_wake_at);
  if (!visible) return 0;
  u64 a = animation_deadline();
  // Frames follow each other at the display's rate at most (a host pacing them by vsync asks at once).
  return a ? max(a, stats.at + kAnimFrameNs) : 0;
}

bool Runtime::animating() const {
  if (!visible) return false;
  u64 a = animation_deadline();
  return a && a <= stats.at;
}

bool Runtime::anim_active() const { return animation_deadline() != 0; }

void Runtime::set_visible(bool v) {
  // Visibility gates the cached document deadline, not the animations in it.
  visible = v;
  window_set_visible(&doc, v, now());
}

bool Runtime::wants_visibility() const { return anim_active() || window_visibility_watched(&doc); }

void Runtime::backend_changed() {
  IW_TREE_UI_THREAD(Runtime::backend_changed);
  ++backend_generation_;
  text::atlas_drop_texture(&atlas);
  images_backend_changed(&doc);
  // The new canvas has no pixels, but paint bounds and child indexes are not GPU resources.
  // Emit everything with the new textures; update only geometry that really changed.
  repaint_all = true;
  paint_damage(&doc, {0, 0, doc.viewport.x, doc.viewport.y});
}

void Runtime::detach_backend(gpu::Backend* backend) {
  IW_TREE_UI_THREAD(Runtime::detach_backend);
  ++backend_generation_;
  images_backend_changed(&doc, true);
  if (backend) text::atlas_release_textures(&atlas, backend);
  text::atlas_drop_texture(&atlas);
  repaint_all = true;
}

void Runtime::repaint() {
  IW_TREE_UI_THREAD(Runtime::repaint);
  repaint_all = true;
  paint_invalidate(&doc);
}

void Runtime::element_destroyed(Element* el) {
  if (doc.access) access_destroyed(&doc, el);  // reads its attributes and parent
  anim_release(&doc, el);  // first: its computed style goes back to Element::style
  overlays_destroyed(&doc, el);
  events_destroyed(&doc, el);
  paint_release(&doc, el);
  if (ListMarker* m = el->list_marker(); IW_UNLIKELY(m && m->box.text_layout)) {
    text::text_layout_free(m->box.text_layout);
    m->box.text_layout = nullptr;
  }
  layout_release(el);  // frees the list marker too
  text_input_release(&text_input, el);
  images_release(&doc, el);
  if (el->text_layout) {
    if (auto* buffers = transient_detail::buffers_for(doc, el)) buffers->detach_buffers(el->text_layout);
    else if (auto* rows = transient_detail::rows_releasing(&doc, el)) rows->offer_text(el->text_layout);
    text::text_layout_free(el->text_layout);
    el->text_layout = nullptr;
  }
  static_selection::forget(&doc, el);
  style_release(el);  // last: the others may read its style
}

// ---------------------------------------------------------------------------------------------
// Theme

platform::WindowChrome chrome_of(const Style& s) {
  platform::WindowChrome c;
  c.caption = chrome_over(s.background, rgb(0xFFFFFF));  // the canvas behind a translucent root is white
  c.text = chrome_over(s.text.color, c.caption);
  c.border = chrome_over(s.border_color[0], c.caption);
  c.dark = chrome_luminance(c.caption) < 0.179f;  // where white text contrasts better than black
  return c;
}

// Hook storage is stable until the call disappears or the component unmounts. Unlink in O(1)
// in either case; components that never read the theme need no registration or teardown.
struct Theme::Watch {
  Watch** link;
  Watch* next;
  u32 handle;
  ~Watch() {
    *link = next;
    if (next) next->link = link;
  }
};

Theme* use_theme(Site site) {
  Ui& ui = detail::active_ui("use_theme");
#if IW_DEBUG
  if (IW_UNLIKELY(detail::g_in_once)) detail::panic_in_once("hook call", &site);
#endif
  Theme* theme = ui.theme_;
  if (!theme) return nullptr;
  auto* slot = detail::hook_get(ui, site, detail::HookKind::Subscription, detail::type_tag<Theme::Watch>());
  if (!slot->value) {
    auto* w = detail::hook_construct<Theme::Watch>(ui, slot);
    w->link = &theme->watchers_;
    w->next = theme->watchers_;
    if (w->next) w->next->link = &w->next;
    theme->watchers_ = w;
    w->handle = slot->handle;
    if (!theme->rt_.theme_managed) {
      theme->rt_.theme_managed = true;
      theme->rt_.apply_theme();  // first reader: the current render already has a frame
    }
  }
  return theme;
}

void Theme::publish(bool changed, bool needs_frame) {
  if (changed) {
    for (Watch* w = watchers_; w; w = w->next) needs_frame |= detail::queue_handle_change(w->handle);
  }
  if (needs_frame) rt_.request_work_frame();
}

void Runtime::request_work_frame() {
  if (absorb_requests || !request_frame) return;
  if (request_batch) {
    request_batch->action = FrameRequestBatch::Action::Frame;
    return;
  }
  auto request = request_frame;
  request();  // the host may destroy this runtime
}

void Runtime::arm_work_wake() {
  if (absorb_requests || !host_wake_slot) return;
  if (request_batch) {
    if (request_batch->action == FrameRequestBatch::Action::None) request_batch->action = FrameRequestBatch::Action::Wake;
    return;
  }
#ifdef IW_TEST_RUNTIME_WAKE_ARM
  IW_TEST_RUNTIME_WAKE_ARM();
#endif
  *host_wake_slot = wake_at();  // zero cancels just this runtime's request
}

void Runtime::schedule_work() {
  if (pending()) request_work_frame();
  else arm_work_wake();
}

bool Theme::dark(const ThemeRow& row) const {
  switch (row.modes()) {
    case ThemeGroup::DarkOnly: return true;
    case ThemeGroup::LightOnly: return false;
    case ThemeGroup::Both: break;
  }
  return mode_ == ThemeMode::Dark || (mode_ == ThemeMode::System && rt_.system_theme.dark);
}

const ThemeRow& Theme::row() const { return row_ ? *row_ : themes()[0]; }

Str theme_mode_name(ThemeMode mode) {
  switch (mode) {
    case ThemeMode::Light: return "light";
    case ThemeMode::Dark: return "dark";
    case ThemeMode::System: break;
  }
  return "system";
}

bool theme_mode_parse(Str text, ThemeMode* mode) {
  for (u8 i = 0; i <= (u8)ThemeMode::Dark; i++) {
    if (text != theme_mode_name((ThemeMode)i)) continue;
    *mode = (ThemeMode)i;
    return true;
  }
  return false;
}

bool Runtime::apply_theme() {
  if (!doc.root) {
    theme_pending = true;  // not mounted yet: the first frame applies it
    return false;
  }
  theme_pending = false;
  // Both class strings were built by set_root_classes: applying allocates nothing.
  Str cls = theme.classes_.str();
  if (theme.dark()) cls = cls.len() ? theme.dark_classes_.str() : Str("dark");
  if (cls == doc.root->classes) return false;
  // Every color switches at once: the restyle starts no transitions. In a frame (theme_pending) it
  // covers that frame, else the next.
  anim_skip_transitions(&doc);
  detail::replace_root_element_classes(ui, cls);
  return true;
}

void Theme::set_root_classes(Str classes) {
  bool changed = classes != classes_.str();
  if (rt_.theme_managed && !changed) return;
  rt_.theme_managed = true;
  if (changed) {
    classes_.clear();
    classes_.append(classes);
    dark_classes_.clear();
    if (classes.len()) {
      dark_classes_.append("dark ");
      dark_classes_.append(classes);
    }
  }
  publish(changed, rt_.apply_theme());
}

void Theme::set_row(const ThemeRow& row) {
  Slice<const ThemeRow> all = themes();
  uintptr_t at = (uintptr_t)&row, first = (uintptr_t)all.data;
  if (at < first || at >= first + all.len * sizeof(ThemeRow) || (at - first) % sizeof(ThemeRow))
    IW_PANIC("Theme::set_row: the row is not one of themes(); pass one, for example *theme_find(\"blue\")");
  bool changed = &row != &this->row();
  if (rt_.theme_managed && !changed) return;
  rt_.theme_managed = true;
  row_ = &row;
  // One-mode themes: a dark-only theme's row fills both slots, and the `dark` subtrees of a
  // light-only theme (a code sample with the class `dark`) read Inkwell's dark row.
  u16 light = row.light != kNoPalette ? row.light : row.dark;
  u16 dark = row.dark != kNoPalette ? row.dark : all[0].dark;
  Document& doc = rt_.doc;
  bool rows = doc.palette[0] != light || doc.palette[1] != dark;
  doc.palette[0] = light;
  doc.palette[1] = dark;
  bool needs_frame = rt_.apply_theme();
  if (rows && doc.root) {
    anim_skip_transitions(&doc);  // as for a mode switch: the new colors start no transitions
    mark_dirty(doc.root, DirtyStyle);  // the cascade sees the new rows and restyles every element
    needs_frame = true;
  }
  publish(changed, needs_frame);
}

void Theme::set_mode(ThemeMode mode) {
  bool changed = mode != mode_;
  if (rt_.theme_managed && !changed) return;
  rt_.theme_managed = true;
  mode_ = mode;
  publish(changed, rt_.apply_theme());
}

void Runtime::set_system_theme(const platform::SystemTheme& t) {
  bool was = theme.dark(), system_was = system_theme.dark;
  system_theme = t;
  bool motion = options.media.reduced_motion != t.reduced_motion;
  if (motion) {
    options.media.reduced_motion = t.reduced_motion;
    if (doc.root) mark_dirty(doc.root, DirtyStyle);  // the cascade restyles what reads the media
  }
  bool changed = theme_managed && theme.dark() != was;
  bool restyled = changed && apply_theme();
  // In System mode the system turns dark(row) of every theme with both modes, which the readers
  // may show (a picker's swatches), even when dark() stays: Graphite Lime is dark either way.
  bool readers = changed || (theme.mode() == ThemeMode::System && t.dark != system_was);
  theme.publish(readers, restyled || motion);
}

void Runtime::report_chrome() {
  const Element* root = doc.root;
  if (!root || !root->style) return;
  if (root->style == chrome_style && style_generation() == chrome_generation) return;
  chrome_style = root->style;
  chrome_generation = style_generation();
  platform::WindowChrome c = chrome_of(*root->style);
  if (chrome_reported && c == chrome) return;
  chrome = c;
  chrome_reported = true;
  if (on_chrome) {
    if (request_batch) request_batch->notify_frame_hook(on_chrome, c);
    else {
      Fn<void(const platform::WindowChrome&)> fn = on_chrome;
      fn(c);
    }
  }
}

void Runtime::update_chrome() {
  FrameRequestBatch batch(*this);
  FrameRequestBatch* outer = request_batch;
  if (theme_pending) apply_theme();
  Element* root = doc.root;
  if (root && !root->style) {
    ResolveOptions ro;
    ro.media = options.media;
    resolve_styles(&doc, ro);
    report_chrome();
    if (!outer->owner || doc.root != root) return;
    // Resolved outside a frame, the root never appeared to the animation module: a keyframe
    // animation of its own would not start. The first frame resolves such a root again, as new.
    if (root->style && root->style->animation.name != AnimationName::None) {
      style_release(root);
      mark_dirty(root, DirtyStyle);
      chrome_style = nullptr;
    }
    return;
  }
  report_chrome();
}

// ---------------------------------------------------------------------------------------------
// Text and icons

TextLayout* runtime_detail::prepare_text(Runtime& rt, Element* el) {
  TextLayout* t = el->text_layout;
  if (!t) {
    if (!rt.label_store) rt.label_store = heap_new<text::label_internal::LabelStore>();
    t = el->text_layout = IW_NEW(rt.label_store->pool.alloc(sizeof(TextLayout))) TextLayout();
    t->fonts = rt.fonts;
    t->label_store = rt.label_store;
    if (auto* buffers = transient_detail::buffers_for(rt.doc, el)) buffers->restore_buffers(t, el->text);
    else if (auto* rows = transient_detail::row_pool(&rt.doc); rows && transient_detail::recycles(el))
      rows->text.restore(t, el->text);
  }
  text::TextParams p = text::text_params(*el->style, rt.doc.scale);
  TextRuns* r = el->text_runs();
  bool changed = r && r->layout ? text::text_layout_set(t, el->text, p, {r->data(), r->len}) : text::text_layout_set(t, el->text, p);
  if (changed) rt.text_sets++;
  return t;
}

TextLayout* Runtime::text_of(Element* el) {
  TextLayout* t = prepare_text(*this, el);
  text::text_layout(t, content_width(el));
  return t;
}

namespace runtime_detail {

// Runtime::measure_text after prepare_text, for a constant trimmed. The lines are counted, not
// built: "ab cd\nef" is 2 lines at max content (one per forced break) and 3 at min content; one
// count for the three cases (a fitting width, min and max content), so shown_lines inlines once.
// Untrimmed, the height (whole line boxes: 2 lines of line-height 20px are 40px) and the baseline
// come after the last call, so measure_text keeps no value across one; the trims are
// measure_trimmed's, out of line. Max content is tested first: layout_full_list_10k asks for it
// in 20,002 of its 40,004 calls (min content in the others). Each case returns its own result: a
// MeasuredText declared first was zeroed in the caller's memory (16 bytes), then written again.
IW_INLINE MeasuredText measure_lines(TextLayout* t, f32 width, bool trimmed) {
  f32 cw = text::text_max_content(t), at;  // the content box's width, and the width lines are counted at
  if (width == kMaxContent) {
    at = -1;  // unwrapped
  } else if (width >= 0 && cw <= width + kFitSlack) {
    at = max(width, cw);
  } else if (width == kMinContent) {
    cw = at = text::text_min_content(t);
  } else {
    text::text_layout(t, width);  // the widest line of the wrapped text
    u32 n = t->lines.len;
    if (trimmed) return {text::text_size(t), text::text_first_baseline(t), n};
    return {{t->content_width, (f32)n * t->line_height}, t->half_leading + t->ascent, n};
  }
  u32 n = text::detail::shown_lines(t, at);
  // The baseline is the same at every width (the measure_text contract, layout.h): 3 lines at
  // 80 px, 1 at max content.
  if (trimmed) return {{cw, text::detail::trimmed_lines_height(t, n)}, text::text_first_baseline(t), n};
  return {{cw, (f32)n * t->line_height}, t->half_leading + t->ascent, n};
}

IW_NOINLINE MeasuredText measure_trimmed(TextLayout* t, f32 width) { return measure_lines(t, width, true); }

}  // namespace runtime_detail

MeasuredText Runtime::measure_text(Element* el, f32 width) {
  if (text_control(el)) return text_input_measure(&text_input, el, width);
  TextLayout* t = prepare_text(*this, el);
  if (IW_UNLIKELY(t->params.box_trim != TextBoxTrim::None)) return measure_trimmed(t, width);
  return measure_lines(t, width, false);
}

StrutMetrics Runtime::font_metrics(const TextStyle& ts) {
  // Exact key (the cache is cleared when the scale changes).
  u32 size_bits;
  memcpy(&size_bits, &ts.size, 4);
  u64 key = (u64)size_bits << 32 | (u64)ts.weight << 16 | (u64)ts.family << 8 | (u64)ts.italic;
  bool added;
  StrutMetrics& m = struts.get_or_add(key, &added);
  if (added) {
    text::TextParams p;
    p.family = ts.family;
    p.weight = ts.weight;
    p.italic = ts.italic;
    p.size = ts.size;
    p.scale = doc.scale;
    text::TextMetrics tm = text::text_metrics(fonts, p);
    m = {tm.ascent, tm.descent};
  }
  return m;
}

Rect Runtime::text_ink(const Element* cel) {
  Element* el = const_cast<Element*>(cel);  // the text layout is a cache
  // Text controls clip their text to their own box.
  if (text_control(el)) return {0, 0, el->rect.w(), el->rect.h()};
  TextLayout* t = prepare_text(*this, el);
  f32 width = content_width(el);
  const LayoutStyle& l = el->style->layout;
  f32 basis = el->parent ? el->parent->rect.w() : el->rect.w();
  f32 x = l.border[SideLeft] + resolve(l.padding[SideLeft], basis);
  f32 y = l.border[SideTop] + resolve(l.padding[SideTop], basis);
  Rect box = {0, 0, el->rect.w(), el->rect.h()};
  Rect bounds;
  if (!text::label_internal::single_label_ink(t, width, &bounds)) {
    text::text_layout(t, width);
    if (!t->lines.len) return box;
    // The line boxes: a box trim moves the first one above the content box.
    f32 top = t->lines[0].top;
    bounds = {1e30f, top, -1e30f, top + (f32)t->lines.len * t->line_height};
    for (const text::TextLine& line : t->lines) {
#ifdef IW_TEST_INK_LINE
      IW_TEST_INK_LINE();
#endif
      bounds.x0 = min(bounds.x0, line.x);
      bounds.x1 = max(bounds.x1, line.x + line.width);
    }
  }
  // Glyphs overhang their line boxes (accents, descenders under a tight line height, italics).
  f32 over = el->style->text.size * 0.25f;
  Rect ink = {x + bounds.x0 - over, y - over, x + bounds.x1 + over, y + bounds.y1 + over};
  // bounds.y0 is 0 unless a start trim moves the first line box up: -5 for a line box with its
  // baseline 15px down, trimmed to a 10px cap height. With it, the four sums had one form (a
  // position plus a bound), and the vectorizer packed them into one vector: 7 moves between
  // integer and vector registers a call.
  if (IW_UNLIKELY(bounds.y0 != 0)) ink.y0 = y + bounds.y0 - over;
  return unite(box, ink);
}

void Runtime::draw_text(const ContentPaint& cp) {
  Element* el = cp.el;
  if (text_control(el)) {
    text_input_draw(&text_input, cp);
    return;
  }
  if (el->text.empty()) return;
  TextLayout* t = prepare_text(*this, el);
  text::TextLine single;
  f32 width = content_width(el);
  // Forced inline: paint_lines' cold call that passes single puts the inliner's estimate over its
  // limit (285 against 250 in a release build), and out of line every label paint would make one
  // more call (281 B). The lambda returns the lines in place: the attribute needs a statement, and
  // an assignment copied them through a stack temporary (4 more moves per paint).
  auto lines = [&] { [[clang::always_inline]] return text::label_internal::paint_lines(t, width, &single); }();
  text::TextSpan selected;
#if IW_DEBUG
  {
    const static_selection::State* ss = static_selection::peek(&doc);
    bool active = ss && ss->root && (ss->first.text != ss->last.text || ss->first.offset != ss->last.offset);
    IW_ASSERT(doc.has_static_selection == active);
  }
#endif
  bool highlight = IW_UNLIKELY(doc.has_static_selection) && static_selection::paint(*this, cp, &selected);  // under the glyphs
  bool run_lines = false;
  auto draw = [&](const text::TextDraw& d) {
    text::label_internal::draw_lines(t, lines, cp.dl, &atlas, atlas.texture, d, run_lines);
  };
  const Style& s = *el->style;
  text::TextDraw d;
  text::text_draw_style(s, &d);
  if (TextRuns* r = el->text_runs(); r && r->paint) {
    d.color_runs = {r->data(), r->len};
    d.dark_runs = el->style_scope && el->style_scope->dark;
    d.run_opacity = cp.opacity;
    run_lines = r->lines;
  }
  d.color = faded(d.color, cp.opacity);
  d.decoration_color = faded(d.decoration_color, cp.opacity);
  d.scale = cp.scale;
  d.origin = {cp.content.x0 / cp.scale, cp.content.y0 / cp.scale};
  Rect clip = cp.dl->clips[cp.dl->clip].rect;
  d.clip = {clip.x0 / cp.scale, clip.y0 / cp.scale, clip.x1 / cp.scale, clip.y1 / cp.scale};
  if (cp.text_background.a || cp.text_gradient) {
    // background-clip: text: the glyphs filled with the background color, then its gradient, under
    // the text color (often transparent) and decorations.
    text::TextDraw b = d;
    b.decorations = 0;
    b.spans = {};
    b.color_runs = {};  // foreground run colors do not contribute to the background mask
    if (!cp.text_gradient) {
      b.color = faded(cp.text_background, cp.opacity);
      draw(b);
    } else {
      u32 first = cp.dl->quads.len;
      b.color = rgb(0x808080);  // one neutral coverage mask, independent of hidden lower layers
      draw(b);
      cp.dl->fill_glyphs_gradient(first, (u16)(cp.text_gradient - 1));
      if (cp.gradient_count > 1 || cp.text_background.a || cp.opacity < 1) {
        const u16 opacity = (u16)(cp.opacity * 4096.0f + 0.5f);
        for (u32 i = first; i < cp.dl->quads.len; i++) {
          gpu::Quad& q = cp.dl->quads[i];
          if (q.kind != gpu::QuadGlyph) continue;
          q.color = cp.text_background;
          q.softness = cp.gradient_count;
          q.radius[3] = opacity;
        }
      }
    }
    bool decorated = d.decorations && (d.decoration_color.a ? d.decoration_color.a : d.color.a);
    if (!d.color.a && !decorated && !d.color_runs.len && !highlight) return;
  }
  if (highlight && selected.color.a && !(selected.color == d.color)) d.spans = {&selected, 1};
  draw(d);  // an eviction sets atlas.redraw: frame() rebuilds
}

void Runtime::draw_icon(const ContentPaint& cp) {
  const TextStyle& ts = cp.el->style->text;
  Color stroke = faded(ts.stroke, cp.opacity), fill = faded(ts.fill, cp.opacity);
  if (cp.el->icon >= icons::CaptionMinimize) {
    if (cp.el->icon == charts::detail::kChartMaskIcon) {
      auto* mask = cp.el->cold ? static_cast<charts::detail::ChartMaskBinding*>(cp.el->cold->control) : nullptr;
      if (mask) mask->paint_mask(mask, cp, &atlas, faded(ts.color, cp.opacity));
      return;
    }
    if (!icon_is_caption(cp.el->icon)) return;
    Color c = stroke.a ? stroke : fill;
    if (c.a) icon_draw(cp.dl, &atlas, atlas.texture, cp.el->icon, cp.content, c);
    return;
  }
  if (fill.a && stroke.a && fill == stroke) {
    icon_draw(cp.dl, &atlas, atlas.texture, cp.el->icon, cp.content, stroke, ts.stroke_width, IconPaint::StrokeAndFill);
    return;
  }
  if (fill.a) {
    icon_draw(cp.dl, &atlas, atlas.texture, cp.el->icon, cp.content, fill, ts.stroke_width, IconPaint::Fill);
    if (stroke.a) icon_draw(cp.dl, &atlas, atlas.texture, cp.el->icon, cp.content, stroke, ts.stroke_width, IconPaint::Stroke);
  } else if (stroke.a) {
    icon_draw(cp.dl, &atlas, atlas.texture, cp.el->icon, cp.content, stroke, ts.stroke_width);
  }
}

// ---------------------------------------------------------------------------------------------
// Frames

bool Runtime::trim_idle(gpu::Backend* backend) {
  if (!trim_at) return false;
  u64 t = now();
  if (t < trim_at || pending()) return false;
  if (u64 at = content_wake_at(); at && at <= t) return false;
  trim_at = 0;
  if (backend) {
    backend->trim();
    backend->flush();  // a render thread runs it now: an idle window sends nothing else
  }
  trim_positioned_glyphs(atlas);
  return true;
}

void Runtime::frame(gpu::Backend* backend) {
  IW_TREE_UI_THREAD(Runtime::frame);
  IW_ZONE("frame");
  // Posted tasks (the GPU taking over: a new backend) wait for the frame, also when the frame's
  // user code pumps messages (a manual driver, a modal loop).
  platform::PostedHold hold;
  FrameRequestBatch batch(*this);
  FrameRequestBatch* outer = request_batch;  // stack storage; destruction clears its owner
  if (!batch.owner && outer->notifying_frame_hook) return;
#if IW_DEBUG
  ui.begin_render_frame();
#endif
  FrameStats st;
  // Stage times cost a clock read per stage (about 14 a frame, a third of an idle frame): only on
  // request. Untimed, the stage clocks read 0 and every stage time stays 0.
  bool timed = st.timed = options.stage_times;
  auto stage_clock = [timed] { return timed ? time_ns() : 0; };
  u64 t0 = time_ns();
  st.at = options.now ? options.now() : t0;
  st.frame = ++doc.frame;
  u32 rasterized = atlas.rasterized, lookups = atlas.lookups;
  u64 allocs = heap_alloc_count();
  text::TextWork work = text::text_work();
  text_sets = 0;
  bool overlays_moved = false;  // anchored content moved (paint only): the hover follows it

  // Renders, styles and layout until layout effects stop scheduling renders. State set meanwhile
  // renders in this frame: it requests no other one.
  bool was_absorbing = absorb_requests;
  absorb_requests = true;
  u32 motion_generation = backend_generation_;
  if (theme_pending) apply_theme();
  if (on_frame_start && !outer->notify_frame_hook(on_frame_start)) return;
  // Finished image loads and decodes: Img elements to lay out and paint again, status hooks to render.
  images_poll(&doc);
  if (!outer->owner) return;
  ui.run_timers();
  if (!outer->owner) return;
  u64 t = stage_clock();
  if (timed) st.timers_ms = (f64)(t - t0) * 1e-6;
  // Animations take their values at the frame's time first: an exit that ends here unmounts its
  // content in this frame's render, before anything paints it.
  ResolveOptions ro;
  ro.media = options.media;
  scroll_detail::tick_motion(&doc, st.at, ro.media.reduced_motion || options.instant_animations);
  if (!outer->owner) return;  // a Scroll listener closed the runtime
  if (motion_generation != backend_generation_) {
    absorb_requests = was_absorbing;
    return;  // the runtime survived but this frame's backend no longer belongs to it
  }
  anim_tick(&doc, st.at, ro.media.reduced_motion || options.instant_animations);
  if (!outer->owner) return;
  u64 ta = stage_clock();
  st.anim_ms = (f64)(ta - t) * 1e-6;
  t = ta;
  Document* d = &doc;
  ro.changed = [d](Element* el, const Style* old) {
    anim_style_changed(d, el, old);
    if (d->access) access_style_changed(d, el, old);
  };
  layout_ctx.stats = &st.layout;
  for (u32 pass = 0; pass < 8; pass++) {
    st.passes++;
    if (ui.needs_render()) {  // (an idle render pass would reset ui.stats() for nothing)
#if IW_DEBUG
      ui.render_pass((u8)(pass + 1));
#else
      ui.render();
#endif
      if (!outer->owner) return;
      const RenderStats& rs = ui.stats();
      st.render.rendered += rs.rendered;
      st.render.skipped += rs.skipped;
      st.render.touched += rs.touched;
      st.render.created += rs.created;
      st.render.removed += rs.removed;
      st.render.inserted += rs.inserted;
      st.render.moved += rs.moved;
      st.render.changed += rs.changed;
      st.render.node_bytes += rs.node_bytes;
    }
    u64 t1 = stage_clock();
    st.render_ms += (f64)(t1 - t) * 1e-6;
    ResolveStats ss;
    resolve_styles(&doc, ro, &ss);
    u64 t2 = stage_clock();
    st.style_ms += (f64)(t2 - t1) * 1e-6;
    ArenaScope query_scope(scratch());
    auto changes = detail::layout_for_queries(&doc, layout_ctx, true);
    if (!outer->owner) return;
    u64 t3 = stage_clock();
    st.layout_ms += (f64)(t3 - t2) * 1e-6;
    while (!changes.empty()) {
      IW_ZONE("container queries");
      for (auto c : changes) {
        if (!c.el) continue;
        c.el->style_track.flags |= StyleFlagQueryWidthChanged;
        mark_dirty(c.el, DirtyStyleBelow);
      }
      ResolveStats cs;
      resolve_styles(&doc, ro, &cs);
      ss.visited += cs.visited;
      ss.resolved += cs.resolved;
      ss.computed += cs.computed;
      ss.changed += cs.changed;
      ss.layout_changed += cs.layout_changed;
      ss.hit_changed += cs.hit_changed;
      ss.place_changed += cs.place_changed;
      ss.passes += cs.passes;
      u64 t4 = stage_clock();
      st.style_ms += (f64)(t4 - t3) * 1e-6;
      changes = cs.changed ? detail::layout_for_queries(&doc, layout_ctx, false)
                           : Slice<const detail::QueryWidthChange>{};
      if (!outer->owner) return;
      t3 = stage_clock();
      st.layout_ms += (f64)(t3 - t4) * 1e-6;
    }
    st.style.visited += ss.visited;
    st.style.resolved += ss.resolved;
    st.style.computed += ss.computed;
    st.style.changed += ss.changed;
    st.style.layout_changed += ss.layout_changed;
    st.style.hit_changed += ss.hit_changed;
    st.style.place_changed += ss.place_changed;
    st.style.passes += ss.passes;
    // Layout effects that set state render again; those that changed styles or layout directly
    // (anim_finish) get them resolved and laid out before paint.
    constexpr u16 kRestyleRelayout = DirtyStyle | DirtyStyleBelow | DirtyLayout | DirtyLayoutBelow;
    u16 clean = doc.root ? (u16)(~doc.root->dirty & kRestyleRelayout) : 0;
    ui.flush_layout_effects();
    if (!outer->owner) return;
    // Anchored overlays follow their anchors (positions are paint only; what their content shows may
    // render again), and focus scopes move the focus they asked for.
    if (overlays_frame(&doc)) overlays_moved = true;
    if (!outer->owner) return;
    // Text controls after layout and the overlays: focus changes made by renders, effects and focus
    // scopes, the caret into view, the blink. Their events (Change, Input) may set state: it renders
    // in this frame.
    {
      // A Change handler run from here may destroy the runtime: nothing of `this` after that.
      FieldWatch alive(&text_input, nullptr);
      text_input_frame(&text_input);
      if (!alive.ti) return;
    }
    {
      // Selected static text: its ends in order after keyed moves, the drag's edge auto-scroll.
      FieldWatch alive(&text_input, nullptr);
      static_selection::frame(*this);
      if (!alive.ti) return;
    }
    t = stage_clock();
    st.effects_ms += (f64)(t - t3) * 1e-6;
    // Another pass for new renders, and for styles or layout that the effects or the overlays
    // changed without rendering (anim_finish; a focus moved by a focus scope restyles before this
    // frame paints): the bits that were clean before the effects ran.
    if (!ui.needs_render() && !(doc.root && (doc.root->dirty & clean))) break;
  }
  layout_ctx.stats = nullptr;
#if IW_DEBUG
  ui.publish_render_frame();
#endif
  absorb_requests = false;
  // A layout effect let go of the frame's backend (detach_backend: the window closed, the GPU took
  // over): nothing of this frame goes to it. The frame paints as without a backend and the next
  // one paints everything for the next backend.
  bool let_go = backend && motion_generation != backend_generation_;
  if (let_go) {
    backend = nullptr;
    request_work_frame();
  }

  // Paint. The canvas behind the root takes the root's background (CSS propagates it to the
  // canvas), so a theme switch repaints it too.
  Color clear = doc.root && doc.root->style ? doc.root->style->background : Color{};
  if (clear.a < 255) clear = rgb(0xFFFFFF);
  if (!(clear == paint_ctx.clear)) {
    paint_ctx.clear = clear;
    paint_invalidate(&doc);
  }
  paint_ctx.now = st.at;
  paint_ctx.stage_times = timed;
  paint_ctx.move_pixels = backend && backend->moves_pixels();
#if IW_DEBUG
  u64 highlight_due = detail::prepare_render_highlights(ui, st.at, paint_ctx.move_pixels);
#endif
  bool live_moved = doc.live_offset_moved;
  paint_ctx.defer = st.style.place_changed == 0;
  // Textures a render thread could not create after all: the images fail, the atlas's are created
  // again (at once, then after a growing wait: text::AtlasRecovery) and everything drawn with
  // them repaints, as does everything drawn while they were missing once they are back. Polled
  // only while the backend reports one or a wait runs: other frames read two flags, no call.
  bool atlas_ok = backend != nullptr;
  if (backend && (backend->texture_failures_pending() || atlas_recovery.retry_at)) {
#ifdef IW_TEST_TEXTURE_RECOVERY_POLL
    IW_TEST_TEXTURE_RECOVERY_POLL();
#endif
    while (gpu::Texture t = backend->texture_failed()) {
      if (text::atlas_texture_failed(&atlas, &atlas_recovery, backend, t, st.at)) paint_invalidate(&doc);
      else images_texture_failed(&doc, t);
    }
    bool recovered;
    atlas_ok = text::atlas_may_upload(&atlas_recovery, st.at, &recovered);
    if (recovered) paint_invalidate(&doc);
  }
  text::atlas_begin_frame(&atlas);
  if (atlas_ok) text::atlas_upload(&atlas, backend);  // the texture exists before quads name it
  images_upload(&doc, backend);
  if (transient_detail::menu_leased(&doc)) paint_prepare_menu(&doc, ui.live_elements());
  st.paint = paint(&doc, &dl, paint_ctx);
  if (atlas_ok && atlas.redraw && st.paint.damage_rects) {
    // The atlas grew (a new texture) or evicted glyphs this frame used: emit the damage again.
    st.rebuilt = true;
    f32 s = doc.scale;
    for (RectI r : dl.damage) paint_damage(&doc, {(f32)r.x0 / s, (f32)r.y0 / s, (f32)r.x1 / s, (f32)r.y1 / s});
    restart_atlas_pass(atlas);
    text::atlas_upload(&atlas, backend);
    gpu::PixelMove move = dl.move;  // what the canvas shows is still where the first pass moved it
    PaintStats again = paint(&doc, &dl, paint_ctx);
    if (!again.full) dl.move = move;
    again.moved_px = st.paint.moved_px;
    again.updated += st.paint.updated;
    again.update_ms += st.paint.update_ms;
    again.emit_ms += st.paint.emit_ms;
    st.paint = again;
    if (atlas.redraw) log_info("ui: the glyphs of one frame do not fit in the glyph atlas");
  }
  repaint_all = let_go;
#if IW_DEBUG
  if (highlight_due) {
    if (st.paint.damage_rects) detail::draw_render_highlights(ui, dl);
    if (!st.paint.wake_at || highlight_due < st.paint.wake_at) st.paint.wake_at = highlight_due;
  }
#endif
  finish_positioned_frame(atlas);
  if (on_paint && st.paint.damage_rects) {
    u32 generation = backend_generation_;
    if (!outer->notify_frame_hook(on_paint, &dl) || generation != backend_generation_) return;
  }
  u64 tp = stage_clock();
  st.paint_ms = (f64)(tp - t) * 1e-6;
  // From here on the backend may go during the frame: a window message answered while a render thread
  // waits, or an effect, closes the window (its surface). The frame goes on without it.
  u32 generation = backend_generation_;
  if (backend) {
    if (atlas_ok) text::atlas_upload(&atlas, backend);  // the glyphs this paint rasterized
    if (st.paint.damage_rects) {
      IW_ZONE("backend render");
      backend->submit(dl);  // a render thread takes dl's buffers
      if (!outer->owner) return;
      st.rendered = true;
      if (generation != backend_generation_) backend = nullptr;
    }
  }
  images_end_frame(&doc, backend);
  u64 tr = stage_clock();
  st.gpu_ms = (f64)(tr - tp) * 1e-6;

  ui.flush_effects();
  if (!outer->owner) return;
  // The tree, styles or layout changed under a pointer that did not move, or anchored content moved
  // under it: hover and the cursor follow what is under it now (a frame follows when that changes
  // styles). Styles that changed only how things look (a hover color) move nothing under the
  // pointer: the focus fixup and the cursor, no hit test.
  // Scrolls (keys, scroll_into_view, scroll_to) and animated transforms move content under it
  // without a style or layout change.
  bool moved = live_moved || overlays_moved || events_scrolled(&doc) || anim_moved(&doc);
  if (st.render.touched || st.style.changed || st.layout.runs || moved) {
    bool rehit = st.render.touched || st.style.hit_changed || st.layout.runs || moved;
    EventResult r = events_update(&doc, rehit, st.at);
    if (!outer->owner) return;
    cursor = r.cursor;
    if (r.handled) request_work_frame();
  }
  u64 te = time_ns();
  if (timed) st.effects_ms += (f64)(te - tr) * 1e-6;
  // The accessibility tree (only while assistive technologies look): what changed, as events.
  if (doc.access) {
    access_frame(&doc);
    if (!outer->owner) return;
    u64 tx = time_ns();
    if (timed) st.access_ms = (f64)(tx - te) * 1e-6;
    te = tx;
  }
  if (generation != backend_generation_) backend = nullptr;
  st.glyph_rasters = atlas.rasterized - rasterized;
  st.glyph_lookups = atlas.lookups - lookups;
  st.text_sets = text_sets;
  st.anim = anim_stats(&doc);
  text::TextWork done = text::text_work();
  st.text_shapes = (u32)(done.shapes - work.shapes);
  st.text_lines = (u32)(done.lines - work.lines);
  st.allocs = heap_alloc_count() - allocs;
  st.total_ms = (f64)(te - t0) * 1e-6;
  stats = st;
  if (profile_on()) {  // counter tracks under the frames in traces
    profile_counter("frame ms", st.total_ms);
    profile_counter("restyled", st.style.changed);
    profile_counter("layout runs", (f64)st.layout.runs);
    profile_counter("repainted", st.paint.updated);
    profile_counter("quads", st.paint.quads);
    profile_counter("damage kpx", (f64)st.paint.damage_px * 1e-3);
    profile_counter("allocs", (f64)st.allocs);
  }
  // Layout effects may have changed motion after both the animation and cascade snapshot. Their
  // dirty bits may already have been consumed by a layout pass using that snapshot.
  if (doc.root && ro.media.reduced_motion != options.media.reduced_motion) {
    mark_dirty(doc.root, DirtyStyle);
    request_work_frame();
  }
  // Keep the layer targets for quick reuse. An idle deadline is served by trim_idle, without
  // ticking animations or notifying observers. A real frame can also release them if it drew nothing.
  if (!backend || pending() || content_wake_at()) trim_at = 0;
  else if (st.rendered || !trim_at) trim_at = backend->stats().layers ? st.at + kTrimIdleNs : 0;
  else if (st.at >= trim_at) {
    backend->trim();
    trim_positioned_glyphs(atlas);
    trim_at = 0;
  }
  if (backend) backend->flush();  // a render thread gets the texture work after the frame, and trim
  // Last: the frame's pixels are with the backend, so the window chrome changes with them, and so
  // do the regions of a title bar drawn by the UI (after the effects: a bar mounted in this frame
  // registered its areas).
  report_chrome();
  if (!outer->owner) return;
  if (window_regions_update(&doc, st.paint.updated != 0) && on_hit_regions) {
    if (!outer->notify_frame_hook(on_hit_regions, window_regions(&doc))) return;
  }
  if (on_frame_end) outer->notify_frame_hook(on_frame_end);
}

void Runtime::set_window_frame(const platform::WindowFrame& f) { window_set_frame(&doc, f); }

}  // namespace iw::ui
