#pragma once
#include "ui/charts/mask_internal.h"
#include "ui/charts/surface_internal.h"

namespace iw::ui::charts::detail {

// Color probes are normal styled siblings, so theme and arbitrary CSS inks
// resolve through the same cascade as single-series marks. A row is one
// layer of a series (fill, outline or dots), drawn in order.
struct CompositeRow {
  Slice<const f64> values, lower;
  Str color;
  Mark mark = Mark::Line;
  u32 group = 0;
  bool fade = false;
};
struct CompositeInput {
  Shape shape;
  Slice<const CompositeRow> rows;
  Slice<const f64> extents;  // stacked bars: each category's lowest and highest segment end
  u32 generation = 0;
  iw::ui::detail::Region* source = nullptr;
};
struct CompositeLayer {
  Slice<const f64> values, lower;  // the snapshot's samples
  Slice<const f64> show[2];        // the samples drawn: those, or eased toward them
  TweenRun runs[2];
  Color ink;
  Array<u8> alpha;
  RectI crop;
  Mark mark = Mark::Line;
  u32 group = 0;
  bool fade = false;
  bool dirty = true;
};

struct ChartComposite : ChartMaskBinding {
  ChartSurface surface;
  Ui* owner = nullptr;
  Ref<Element*> leaf;
  iw::ui::detail::Region* source = nullptr;
  Shape shape;
  Slice<const f64> extents, shown_extents;
  TweenRun extent_run;
  TweenClock clock;
  f64 low = 0, high = 1, low_from = 0, high_from = 1, progress = 1;
  u32 generation = 0;
  Array<CompositeLayer> layers;
  ChartMask work;
  Array<Color> pixels;
  i32 width = 0, height = 0;
  f32 pen = 0;
  bool changed = true;

  ChartComposite() : ChartMaskBinding{draw} {}
  ChartComposite(ChartComposite&&) = default;
  ~ChartComposite() {
    if (!owner) return;
    if (auto slot = leaf.ptr(); slot && *slot && (*slot)->cold && (*slot)->cold->control == this)
      (*slot)->cold->control = nullptr;
    surface.release();
    iw::ui::detail::retain_region_data(*owner, source, nullptr);
  }
  // Sets the drawn samples t of the way from the tween's start to the snapshot.
  void ease(f64 t) {
    progress = t;
    bool eased = false, jumped = false;
    auto run = [&](TweenRun& r, Slice<const f64> target, bool on_axis) {
      if (t >= 1) return target;
      if (r.shown.len != target.len) r.shown.resize((u32)target.len);
      return r.at(target, t, on_axis ? &eased : nullptr, on_axis ? &jumped : nullptr);
    };
    for (auto& l : layers) {
      l.show[0] = run(l.runs[0], l.values, true);
      l.show[1] = run(l.runs[1], l.lower, true);
    }
    shown_extents = run(extent_run, extents, false);
    ease_domain(low_from, high_from, shape.low, shape.high, t, eased, jumped, &low, &high);
  }
  // Before the old snapshot is released: a new generation eases from what is drawn.
  void commit(const CompositeInput& p, const Element* el, bool bound) {
    const bool geometry = !(shape == p.shape) || !equal_chart_slice(extents, p.extents);
    bool any = geometry || layers.len != p.rows.len;
    for (u32 i = 0; !any && i < layers.len; ++i) {
      const auto& l = layers[i];
      const auto& row = p.rows[i];
      any = l.mark != row.mark || l.group != row.group || l.fade != row.fade ||
            !equal_chart_slice(l.values, row.values) || !equal_chart_slice(l.lower, row.lower);
    }
    if (bound && p.generation != generation && (any || clock.running()) && clock.start(el)) {
      for (auto& l : layers) { l.runs[0].start(l.show[0]); l.runs[1].start(l.show[1]); }
      extent_run.start(shown_extents);
      low_from = low; high_from = high;
    }
    generation = p.generation;
    changed |= geometry || layers.len != p.rows.len;
    layers.resize((u32)p.rows.len);
    for (u32 i = 0; i < layers.len; ++i) {
      auto& l = layers[i];
      const auto& row = p.rows[i];
      l.dirty |= geometry || l.mark != row.mark || l.group != row.group || l.fade != row.fade ||
                 !equal_chart_slice(l.values, row.values) || !equal_chart_slice(l.lower, row.lower);
      changed |= l.dirty;
      l.values = row.values; l.lower = row.lower;
      l.mark = row.mark; l.group = row.group; l.fade = row.fade;
    }
    shape = p.shape;
    extents = p.extents;
    iw::ui::detail::retain_region_data(*owner, source, p.source);
    ease(clock.progress(el));
  }

  static u8 byte(f32 value) { return (u8)(clamp(value, 0.0f, 255.0f) + 0.5f); }

  // Square bars integrate analytically; rounded corners take the path rasterizer.
  bool bars_only() const {
    if (shape.radius > 0) return false;
    for (const auto& l : layers) if (l.mark != Mark::Bar) return false;
    return layers.len > 0;
  }
  void prepare(const CompositeLayer& layer) {
    work.shape = shape; work.shape.mark = layer.mark; work.shape.group = layer.group;
    work.low = low; work.high = high;
    work.show[kValues] = layer.show[0]; work.show[kLower] = layer.show[1];
    work.show[kExtents] = layer.mark == Mark::Bar ? shown_extents : Slice<const f64>{};
  }

  // Group bands are disjoint, even when many occupy the very same texel.
  // Integrate all premultiplied contributions before rounding once.
  void bars() {
#ifdef IW_TEST_CHART_MASK_BUILD
    IW_TEST_CHART_MASK_BUILD();
#endif
    struct Sum { f32 r, g, b, a; };
    bool horiz = shape.horizontal;
    i32 cols = horiz ? height : width, rows = horiz ? width : height;
    ArenaScope scope(scratch());
    Sum* delta = (Sum*)arena_alloc_zero(scratch(), (usize)cols * (rows + 1) * sizeof(Sum), alignof(Sum));
    for (u32 i = 0; i < layers.len; ++i) {
      auto& layer = layers[i];
      Color c = layer.ink;
      prepare(layer);
      work.bar_deltas(cols, rows, [&](i32 j, f32 coverage) {
        f32 a = coverage * c.a / 255;
        auto& d = delta[j];
        d.r += a * c.r; d.g += a * c.g; d.b += a * c.b; d.a += coverage * c.a;
      });
      layer.dirty = false;
    }
    for (i32 c = 0; c < cols; ++c) {
      Sum sum{};
      for (i32 r = 0; r < rows; ++r) {
        auto d = delta[c * (rows + 1) + r];
        sum.r += d.r; sum.g += d.g; sum.b += d.b; sum.a += d.a;
        pixels[(u32)(horiz ? c * width + r : r * width + c)] =
            {byte(sum.r), byte(sum.g), byte(sum.b), byte(sum.a)};
      }
    }
  }

  void paths(bool resized) {
    memset(pixels.data, 0, pixels.len * sizeof(Color));
    for (auto& layer : layers) {
      if (resized || layer.dirty) {
        prepare(layer);
        work.coverage = move(layer.alpha);
        work.build(width, height, pen);
        layer.crop = work.crop; layer.alpha = move(work.coverage); layer.dirty = false;
      }
      Color c = layer.ink;
      RectI crop = layer.crop;
      for (i32 y = crop.y0; y < crop.y1; ++y) {
        // A fading fill: kFadeTop of the ink at the top of its inked box to kFadeBottom at its bottom.
        const u32 ink = layer.fade
            ? (u32)(c.a * (kFadeTop + (kFadeBottom - kFadeTop) * (y - crop.y0 + 0.5f) / crop.h()) + 0.5f) : c.a;
        for (i32 x = crop.x0; x < crop.x1; ++x) {
          u32 a = (layer.alpha[(u32)((y - crop.y0) * crop.w() + x - crop.x0)] * ink + 127) / 255;
          auto& d = pixels[(u32)(y * width + x)];
          auto over = [a](u8 s, u8 d) { return (u8)((s * a + d * (255 - a) + 127) / 255); };
          d = {over(c.r, d.r), over(c.g, d.g), over(c.b, d.b), over(255, d.a)};
        }
      }
    }
  }

  static void draw(ChartMaskBinding* binding, const ContentPaint& cp, text::GlyphAtlas* atlas, Color) {
    auto& m = *static_cast<ChartComposite*>(binding);
    if (m.clock.running()) {
      const f64 t = m.clock.progress(cp.el);
      if (t != m.progress) {
        m.ease(t);
        for (auto& l : m.layers) l.dirty = true;
        m.changed = true;
      }
    }
    if (cp.content.empty()) return;
    f32 fit = min(1.0f, (atlas->plot - 2) / max(cp.content.w(), cp.content.h()));
    i32 w = max(1, (i32)roundf(cp.content.w() * fit)), h = max(1, (i32)roundf(cp.content.h() * fit));
    f32 pen = 2 * cp.scale * fit;
    bool resized = w != m.width || h != m.height || pen != m.pen;
    bool changed = resized || m.changed;
    Element* probe = cp.el->parent->first;
    for (auto& l : m.layers) {
      Color ink = probe->style->text.color;
      changed |= ink != l.ink;
      l.ink = ink; probe = probe->next;
    }
    if (changed) {
      m.width = w; m.height = h; m.pen = pen;
      m.pixels.resize((u32)(w * h));
      if (m.bars_only()) m.bars(); else m.paths(resized);
      m.changed = false;
    }
    if (auto t = m.surface.upload(m.pixels.slice(), w, h, changed))
      cp.dl->image(cp.content, {0, 0, w, h}, t, cp.opacity);
  }
};

// The layer structure, beyond the shape and snapshot (which hold the samples).
inline u64 layout_signature(Slice<const CompositeRow> rows) {
  u64 h = 1469598103934665603ull ^ rows.len;
  for (const auto& r : rows)
    h = (h ^ ((u64)r.mark | (u64)r.fade << 8 | (u64)(r.lower.len != 0) << 9 | (u64)r.group << 10)) * 1099511628211ull;
  return h;
}

inline Node* composite_component(const CompositeInput& p) {
  auto state = use_ref(ChartComposite{});
  auto leaf = use_ref((Element*)nullptr);
  struct Commit { Ref<ChartComposite> state; Ref<Element*> leaf; CompositeInput p; Ui* ui; };
  auto* c = alloc<Commit>(1);
  *c = {state, leaf, p, &current_ui()};
  use_layout_effect(chart_callback([c] {
    auto* el = c->leaf.get();
    if (!el) return;
    auto& m = c->state.get();
    const bool bound = el->cold && el->cold->control == static_cast<ChartMaskBinding*>(&m);
    m.owner = c->ui; m.leaf = c->leaf;
    m.surface.bind(c->ui->document());
    m.commit(c->p, el, bound);
    el->cold_block()->control = static_cast<ChartMaskBinding*>(&m);
    if (m.changed) mark_dirty(el, DirtyPaint);
  }), p.shape, p.source, layout_signature(p.rows));
  return div("absolute inset-0 pointer-events-none", repeat((u32)p.rows.len, [&](u32 i) {
    return div("absolute inset-0 text-(--chart-ink)")->var("--chart-ink", p.rows[i].color)->key(i);
  }), icon(composite_leaf_classes(p.generation), kChartMaskIcon)->ref(leaf))->aria("hidden", "true");
}
}  // namespace iw::ui::charts::detail