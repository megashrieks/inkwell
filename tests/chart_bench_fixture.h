#pragma once
#include "ui/testing.h"
#include "ui/components/charts.h"

namespace iw::test_chart_bench {
using namespace ui;
using components::CartesianKind;

struct Samples {
  f32 values[1000];
  constexpr Samples() : values{} {
    for (u32 i = 0; i < 1000; ++i) values[i] = 10 + (i / 32 % 2 ? 31 - i % 32 : i % 32);
  }
};
inline constexpr Samples samples;
inline constexpr V2 viewport{640, 256};

inline Node* chart(const CartesianKind& kind) {
  components::ChartSeries series{"Sales", {samples.values, kind == CartesianKind::Line ? 1000u : 50u}, "#185dc7"};
  return components::CartesianChart({.series = {&series, 1}, .kind = kind, .classes = "w-full h-[256px]"},
                                    components::chart_tooltip());
}

inline Rect hit_box(testing::Screen& screen, Element* el) {
  if (auto* a = find_attr(el, "data-slot"); a && a->value == "chart-hit") return screen.box(el);
  for (auto* c = el->first; c; c = c->next)
    if (Rect box = hit_box(screen, c); !box.empty()) return box;
  return {};
}

inline V2 point(Rect box, CartesianKind kind, bool second) {
  f32 t = kind == CartesianKind::Line ? (second ? 700 : 200) / 999.f : (second ? 35.5f : 10.5f) / 50;
  return {box.x0 + t * box.w(), box.y0 + box.h() / 2};
}

inline bool tooltip_matches(testing::Screen& s, CartesianKind kind, bool second) {
  auto* tip = s.query_by_role(testing::Role::Tooltip);
  Str value = kind == CartesianKind::Line ? (second ? Str("13") : Str("18")) : (second ? Str("38") : Str("20"));
  return tip && s.within(tip).query_by_text(value);
}

struct DrawCounts {
  u32 quads = 0, series = 0;
  void add(const gpu::DrawList& dl) {
    quads += dl.quads.len;
    // Only the series mask is a glyph of this ink. The cursor and indicator are boxes.
    for (const auto& q : dl.quads)
      if (q.kind == gpu::QuadGlyph && q.color == rgb(0x185dc7)) ++series;
  }
};
}  // namespace iw::test_chart_bench
