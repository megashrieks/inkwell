// Included in the layout engine after the block sizing and measurement helpers.
struct TableRowBox {
  Element* box;
  Element* group;
  Kids kids;
  u32 end = 0;
  f32 height = 0, baseline = kNoBaseline;
  u32 background_end = 0;
};
struct TableCellBox {
  Element* box;
  u32 r, c, rows, cols;
  Result natural;
  Kids content;  // A run of non-cell boxes belonging to one anonymous cell.
  f32 required = 0;
};
static VerticalAlign table_cell_align(const TableCellBox& cell) {
  VerticalAlign align = cell.content.n ? VerticalAlign::Baseline : ls(cell.box).vertical_align;
  switch (align) {
  case VerticalAlign::Top:
  case VerticalAlign::Middle:
  case VerticalAlign::Bottom:
    return align;
  default:
    return VerticalAlign::Baseline;
  }
}
struct TableTrack {
  Element* column = nullptr;
  Element* group = nullptr;
  f32 lo = 0, hi = 0, width = 0, pct = 0;
  bool specified = false;
};
// Keep the dense fast path of the shared map. Starting from a previous grid's
// large allocation, remember keys (not slots, which robin-hood inserts can move)
// until scanning the allocation is proportional to the current winners again.
struct TableEdges : HashMap<u64, TableEdge> {
  using Map = HashMap<u64, TableEdge>;
  Array<u64> sparse_keys;
  bool sparse() const { return len < cap / 4; }
  TableEdge& get_or_add(u64 key) {
    bool added;
    TableEdge& edge = Map::get_or_add(key, &added);
    if (added && sparse()) sparse_keys.push(key);
    return edge;
  }
  template<class F> void each(F emit) {
#ifdef IW_TEST_TABLE_EDGE_SCAN
    IW_TEST_TABLE_EDGE_SCAN(sparse() ? len : cap);
#endif
    if (!sparse()) return Map::each(emit);
    if (len == 1) return emit(sparse_keys[0], *find(sparse_keys[0]));
    // Values sit in one allocation in slot order, so their addresses give the map's
    // original paint order, including translucent joins.
    struct Slot { uintptr_t at; u64 key; };
    Slot* slots = arena_array<Slot>(*g.arena, len);
    for (u32 i = 0; i < len; ++i) slots[i] = {(uintptr_t)find(sparse_keys[i]), sparse_keys[i]};
    auto sift = [&](u32 i, u32 n) {
      Slot value = slots[i];
      while (i < n / 2) {
        u32 child = 2 * i + 1;
        if (child + 1 < n && slots[child + 1].at > slots[child].at) ++child;
        if (slots[child].at <= value.at) break;
        slots[i] = slots[child];
        i = child;
      }
      slots[i] = value;
    };
    for (u32 i = len / 2; i; --i) sift(i - 1, len);
    for (u32 n = len; n > 1;) {
      --n;
      Slot largest = slots[0];
      slots[0] = slots[n];
      slots[n] = largest;
      sift(0, n);
    }
    for (u32 i = 0; i < len; ++i) emit(slots[i].key, *(TableEdge*)slots[i].at);
  }
  void clear() {
    if (!len) return;
#ifdef IW_TEST_TABLE_EDGE_CLEAR
    IW_TEST_TABLE_EDGE_CLEAR(sparse() ? len : cap);
#endif
    if (sparse()) {
      for (u64 key : sparse_keys) remove(key);
    } else Map::clear();
    sparse_keys.clear();
  }
};
struct TableGrid {
  struct EmptyGroup {
    Element* box;
    u32 row;
  };
  Array<TableRowBox> rows;
  Array<EmptyGroup> empty_groups;
  Array<TableCellBox> cells;
  Array<TableTrack> tracks;
  Array<Element*> captions;
  TableEdges edges;
  Array<u32> occupied;
  f32 sx = 0, sy = 0;
  bool rtl = false;
};

// Each active model owns its buffers on the stack. A nested measurement can grow the
// spare-slot array without invalidating the outer model or its track/cell references.
static Array<TableGrid> table_spares;
static u32 table_depth;
struct TableWorkspace {
  u32 depth = table_depth++;
  TableGrid grid;
  TableWorkspace() {
    if (depth == table_spares.len) table_spares.resize(depth + 1);
    grid = move(table_spares[depth]);
  }
  ~TableWorkspace() {
    grid.rows.clear();
    grid.empty_groups.clear();
    grid.cells.clear();
    grid.tracks.clear();
    grid.captions.clear();
    grid.occupied.clear();
    grid.edges.clear();
    grid.sx = grid.sy = 0;
    table_spares[depth] = move(grid);
    table_depth--;
  }
};

static void table_collect(TableGrid& t, Element* e, bool place, const Kids* run) {
  Kids kids = run ? *run : collect(e, place);
  auto grid_child = [&](Element* child) {
    if (!is_oof(ls(child))) return true;
    if (place) set_static(child, 0, 0);
    return false;
  };
  auto row = [&](Element* r, Element* group) {
    cache_for(r);
    t.rows.push({r, group, collect(r, place)});
  };
  auto anonymous_row = [&](Kids set, u32& i, Element* parent_group) {
    u32 start = i;
    while (i + 1 < set.n) {
      Display next = ls(set.v[i + 1]).display;
      if (next == Display::TableRow || (!parent_group && table_internal(next) && next != Display::TableCell)) break;
      i++;
    }
    t.rows.push({nullptr, parent_group, {set.v + start, i - start + 1}});
  };
  Element *head = nullptr, *foot = nullptr;
  for (u32 i = 0; i < kids.n; i++) {
    Element* c = kids.v[i];
    if (is_oof(ls(c))) continue;
    if (!head && ls(c).display == Display::TableHeaderGroup) head = c;
    if (!foot && ls(c).display == Display::TableFooterGroup) foot = c;
  }
  auto group = [&](Element* gbox) {
    cache_for(gbox);
    u32 start = t.rows.len;
    Kids rs = collect(gbox, place);
    for (u32 i = 0; i < rs.n; i++) {
      if (!grid_child(rs.v[i])) continue;
      if (ls(rs.v[i]).display == Display::TableRow)
        row(rs.v[i], gbox);
      else
        anonymous_row(rs, i, gbox);
    }
    if (place && t.rows.len == start) t.empty_groups.push({gbox, start});
  };
  if (head) group(head);
  auto column = [&](Element* col, Element* cg) {
    u32 span = detail::table_attr_span((col ? col : cg)->attrs(), "span");
    for (u32 j = 0; j < span; j++) t.tracks.push({col, cg});
  };
  for (u32 i = 0; i < kids.n; i++) {
    Element* c = kids.v[i];
    Display d = ls(c).display;
    if (!grid_child(c)) continue;
    if (c == head || c == foot) continue;
    if (is_row_group(d))
      group(c);
    else if (d == Display::TableRow)
      row(c, nullptr);
    else if (d == Display::TableCell || !table_internal(d))
      anonymous_row(kids, i, nullptr);
    else if (d == Display::TableCaption)
      t.captions.push(c);
    else if (d == Display::TableColumn)
      column(c, nullptr);
    else if (d == Display::TableColumnGroup) {
      cache_for(c);
      Kids cols = collect(c, place);
      u32 start = t.tracks.len;
      for (u32 j = 0; j < cols.n; j++)
        if (grid_child(cols.v[j]) && ls(cols.v[j]).display == Display::TableColumn) column(cols.v[j], c);
      if (t.tracks.len == start) column(nullptr, c);
    }
  }
  if (foot) group(foot);
  auto& occupied = t.occupied;
  bool implicit_span = false;
  for (u32 i = t.rows.len; i-- > 0;)
    t.rows[i].end = i + 1 < t.rows.len && t.rows[i + 1].group == t.rows[i].group ? t.rows[i + 1].end : i + 1;
  for (u32 i = 0; i < t.rows.len; i++) {
    TableRowBox& r = t.rows[i];
    u32 col = 0;
    for (u32 j = 0; j < r.kids.n; j++) {
      Element* cell = r.kids.v[j];
      if (!grid_child(cell)) continue;
      while (col < occupied.len && occupied[col] > i) col++;
      Kids content;
      if (ls(cell).display != Display::TableCell) {
        u32 start = j;
        while (j + 1 < r.kids.n && ls(r.kids.v[j + 1]).display != Display::TableCell) j++;
        content = {r.kids.v + start, j - start + 1};
      }
      u32 nc = content.n ? 1 : detail::table_attr_span(cell->attrs(), "colspan");
      implicit_span |= nc > 1 && col + nc > t.tracks.len;
      u32 rs = content.n ? 1 : detail::table_attr_span(cell->attrs(), "rowspan");
      u32 nr = rs == 0 ? r.end - i : min(r.end - i, rs);
      if (col + nc > occupied.len) occupied.resize(col + nc);
      for (u32 c = col; c < col + nc; c++) occupied[c] = i + nr;
      t.cells.push({content.n ? box_parent(cell) : cell, i, col, nr, nc, {}, content});
      col += nc;
    }
  }
  if (implicit_span) {
    // Reuse occupancy as a map from logical right edges to compact track numbers.
    // Without a declared column or a cell boundary, a grid line cannot split two tracks.
    memset(occupied.data, 0, occupied.len * sizeof(u32));
    for (auto& cell : t.cells) {
      if (cell.c) occupied[cell.c - 1] = 1;
      occupied[cell.c + cell.cols - 1] = 1;
    }
    u32 count = 0;
    for (u32 j = 0; j < occupied.len; j++) {
      if (j < t.tracks.len || occupied[j]) count++;
      occupied[j] = count;
    }
    for (auto& cell : t.cells) {
      u32 start = cell.c ? occupied[cell.c - 1] : 0;
      cell.cols = occupied[cell.c + cell.cols - 1] - start;
      cell.c = start;
    }
    t.tracks.resize(count);
  } else if (occupied.len > t.tracks.len) {
    t.tracks.resize(occupied.len);
  }
}

// Each line stores only segments with a border, not a dense row-count by column-count matrix.
static u64 edge_id(u32 r, u32 c, bool vertical) { return ((u64)r << 33) | ((u64)c << 1) | vertical; }
template <class F> static void perimeter(u32 r, u32 c, u32 nr, u32 nc, bool rtl, F f, bool first_row_sides = false) {
  for (u32 j = c; j < c + nc; j++) {
    f(edge_id(r, j, false), SideTop);
    f(edge_id(r + nr, j, false), SideBottom);
  }
  const u32 side_rows = first_row_sides ? min(nr, 1u) : nr;
  for (u32 i = r; i < r + side_rows; i++) {
    f(edge_id(i, c, true), rtl ? SideRight : SideLeft);
    f(edge_id(i, c + nc, true), rtl ? SideLeft : SideRight);
  }
}
static int table_strength(LineStyle s) {
  return s == LineStyle::Hidden   ? 5
         : s == LineStyle::Double ? 4
         : s == LineStyle::Solid  ? 3
         : s == LineStyle::Dashed ? 2
         : s == LineStyle::Dotted ? 1
                                  : 0;
}
static void table_box_borders(Element* box, const f32* widths) {
  LayoutCache* c = cache_for(box);
  if (widths) {
    auto& borders = box->ensure_table_layout()->collapsed_widths;
    if ((c->flags & CCollapsed) && !memcmp(borders, widths, sizeof borders)) return;
    memcpy(borders, widths, sizeof borders);
    c->flags |= CCollapsed;
    c->fixed_w = c->fixed_h = -1;
  } else {
    if (!(c->flags & CCollapsed)) return;
    c->flags &= (u16) ~CCollapsed;
    refresh_style(c, box);
  }
  cache_clear(c);
}
static void table_model(TableGrid& t, Element* e, bool place, const Kids* run, Box& run_box) {
  IW_TEST_TABLE_LAYOUT_PATH();
  g.st.table_models++;
  table_collect(t, e, place, run);
  t.rtl = e->style_scope ? e->style_scope->rtl : detail::is_rtl(e);
  const TextStyle& ts = style_of(e).text;
  if (!ts.border_collapse) {
    t.sx = ts.border_spacing_x;
    t.sy = ts.border_spacing_y;
    if (!run) table_box_borders(e, nullptr);
    for (auto& cell : t.cells) if (!cell.content.n) table_box_borders(cell.box, nullptr);
    return;
  }
  auto offer = [&](Element* box, u32 r, u32 c, u32 nr, u32 nc, const TableCellBox* const* spans = nullptr) {
    const Style& s = style_of(box);
    if (!(s.layout.border[0] || s.layout.border[1] || s.layout.border[2] || s.layout.border[3]) &&
        s.border_style != LineStyle::Hidden)
      return;
    perimeter(r, c, nr, nc, t.rtl, [&](u64 id, Side side) {
      f32 w = s.layout.border[side];
      int rank = table_strength(s.border_style);
      if (!w && rank != 5) return;
      if (spans && (side == SideTop || side == SideBottom)) {
        const TableCellBox* span = spans[(u32)(id >> 1)];
        u32 line = (u32)(id >> 33);
        if (span && span->r < line && line < span->r + span->rows) return;
      }
      TableEdge& prev = t.edges.get_or_add(id);
      int old = prev.owner ? table_strength(style_of(prev.owner).border_style) : -1;
      if (old != 5 && (rank == 5 || w > prev.width || (w == prev.width && rank > old)))
        prev = {rank == 5 ? 0 : w, box, (u8)side};
    });
  };
  u32 next = t.cells.len;
  for (u32 j = 0; j < t.cells.len; j++) {
    auto& cell = t.cells[j];
    if (!cell.content.n) offer(cell.box, cell.r, cell.c, cell.rows, cell.cols);
    if (cell.rows > 1 && next == t.cells.len) next = j;
  }
  // Rows offer only visible segments. Track the latest spanning cell per column, not per grid slot.
  const TableCellBox** spans = nullptr;
  if (next < t.cells.len) {
    spans = arena_array<const TableCellBox*>(*g.arena, t.tracks.len);
    memset(spans, 0, t.tracks.len * sizeof(*spans));
  }
  for (u32 i = 0; i < t.rows.len; i++) {
    while (next < t.cells.len && t.cells[next].r == i) {
      const auto& cell = t.cells[next++];
      if (cell.rows > 1)
        for (u32 j = cell.c; j < cell.c + cell.cols; j++) spans[j] = &cell;
    }
    if (t.rows[i].box) offer(t.rows[i].box, i, 0, 1, t.tracks.len, spans);
  }
  for (u32 i = 0; i < t.rows.len; i = t.rows[i].end)
    if (t.rows[i].group) offer(t.rows[i].group, i, 0, t.rows[i].end - i, t.tracks.len);
  for (u32 j = 0; j < t.tracks.len; j++)
    if (t.tracks[j].column) offer(t.tracks[j].column, 0, j, t.rows.len, 1);
  for (u32 j = 0; j < t.tracks.len;) {
    Element* cg = t.tracks[j].group;
    u32 end = j + 1;
    while (end < t.tracks.len && t.tracks[end].group == cg) end++;
    if (cg) offer(cg, 0, j, t.rows.len, end - j);
    j = end;
  }
  if (!run) offer(e, 0, 0, t.rows.len, t.tracks.len);
  auto install = [&](Element* box, u32 r, u32 c, u32 nr, u32 nc) {
    f32 widths[4] = {};
    if (t.edges.len)
      perimeter(r, c, nr, nc, t.rtl, [&](u64 id, Side side) {
        if (auto* p = t.edges.find(id)) widths[side] = max(widths[side], p->width * 0.5f);
      }, !box || box == e);  // Only the first row sets the table's left and right insets.
    if (box) table_box_borders(box, widths);
    else memcpy(run_box.b, widths, sizeof widths);
  };
  install(run ? nullptr : e, 0, 0, t.rows.len, t.tracks.len);
  for (auto& cell : t.cells) if (!cell.content.n) install(cell.box, cell.r, cell.c, cell.rows, cell.cols);
}

static MinMax table_tracks(TableGrid& t, bool fixed, f32 available) {
  f32 gaps = t.tracks.len ? (t.tracks.len + 1) * t.sx : 0;
  const f32 width_basis = available >= 0 ? max(0.f, available - gaps) : available;
  auto track_pct = [](Length l) { return l.kind == LenKind::Fixed && !l.px ? max(0.f, l.pct) : 0.f; };
  for (auto& col : t.tracks) {
    Element* source = col.column;
    if (!source || ls(source).width.kind == LenKind::Auto) source = col.group;
    if (!source) continue;
    Length width = ls(source).width;
    col.pct = track_pct(width);
    f32 w = fixed_size(width, col.pct ? 0 : width_basis, BoxSizing::BorderBox, 0);
    if (w >= 0) {
      col.specified = true;
      col.lo = col.hi = w;
    }
  }
  for (int pass = 0; pass < 2; pass++)
    for (auto& cell : t.cells) {
      if ((cell.cols > 1) != (pass == 1) || (fixed && cell.r)) continue;
      static const LayoutStyle anonymous{};
      const LayoutStyle& s = cell.content.n ? anonymous : ls(cell.box);
      Box b = cell.content.n ? Box{} : box_of(cell.box, available);
      f32 pct = track_pct(s.width);
      f32 width = fixed_size(s.width, pct ? 0 : width_basis, s.box_sizing, b.pbx());
      if (fixed && width < 0) continue;
      MinMax m;
      if (fixed)
        m = {width, width};
      else if (cell.content.n) m = flow_widths(cell.box, &cell.content);
      else {
        MinMax content = content_widths(cell.box);
        m.min = max(clamp_width(cell.box, s, available, b.pbx(), content.min + b.pbx()), width);
        m.max = max(m.min, clamp_width(cell.box, s, available, b.pbx(), content.max + b.pbx()));
      }
      f32 lo = (cell.cols - 1) * t.sx, hi = lo, covered_pct = 0;
      u32 n = 0;
      for (u32 j = cell.c; j < cell.c + cell.cols; j++) {
        lo += t.tracks[j].lo;
        hi += t.tracks[j].hi;
        covered_pct += t.tracks[j].pct;
        if (!fixed || !t.tracks[j].specified) n++;
      }
      if (!n) continue;
      for (u32 j = cell.c; j < cell.c + cell.cols; j++) {
        auto& col = t.tracks[j];
        if (fixed && col.specified) continue;
        col.lo += max(0.f, m.min - lo) / n;
        col.hi = max(col.lo, col.hi + max(0.f, m.max - hi) / n);
        col.pct += max(0.f, pct - covered_pct) / n;
        col.specified |= width >= 0;
      }
    }
  MinMax result{gaps, gaps};
  f32 pct = 0, non_pct = 0, basis = 0;
  for (auto& col : t.tracks) {
    result.min += col.lo;
    result.max += col.hi;
    if (col.pct) {
      pct += col.pct;
      basis = max(basis, col.hi * 100 / col.pct);
    } else {
      non_pct += col.hi;
    }
  }
  if (available < 0 && pct) {
    // At max-content each percentage track must fit its content, and the remaining
    // fraction must fit all the non-percentage tracks.
    if (non_pct) basis = max(basis, pct < 100 ? non_pct * 100 / (100 - pct) : kInf);
    result.max = max(result.max, gaps + basis);
  }
  return result;
}
static MinMax table_widths(Element* e, const Kids* run) {
  ArenaScope scope(*g.arena);
  TableWorkspace scratch;
  TableGrid& t = scratch.grid;
  Element* previous_host = g.sizing_table_host;
  if (run) g.sizing_table_host = e;
  Box run_box;
  table_model(t, e, false, run, run_box);
  MinMax m = table_tracks(t, !run && ls(e).table_fixed && px(ls(e).width), -1);
  for (Element* cap : t.captions) m.min = max(m.min, contribution(cap, true, -1));
  m.max = max(m.min, m.max);
  if (run) {
    m.min += run_box.pbx();
    m.max += run_box.pbx();
    g.sizing_table_host = previous_host;
  }
  return m;
}

static Result table_layout_run(Element* e, const LayoutStyle& s, const Key& k, const Kids* run, V2 origin = {}) {
  ArenaScope scope(*g.arena);
  TableWorkspace scratch;
  TableGrid& t = scratch.grid;
  Box b;
  table_model(t, e, true, run, b);
  if (!run) b = box_of(e, k.pw);
  bool fixed = s.table_fixed && fixed_size(s.width, k.pw, s.box_sizing, b.pbx()) >= 0;
  Key shrink = k;
  shrink.flags &= ~KFill;
  f32 w = used_width(e, s, shrink, b);
  auto sizes = table_tracks(t, fixed, w - b.pbx());
  w = max(w, sizes.min + b.pbx());
  f32 track_space = w - b.pbx() - (t.tracks.len ? (t.tracks.len + 1) * t.sx : 0);
  f32 room = max(0.f, w - b.pbx() - sizes.min), wanted = 0;
  for (auto& col : t.tracks) {
    col.width = max(0.f, track_space * (col.pct / 100) - col.lo);
    wanted += col.width;
  }
  // Satisfy percentage targets from the space left after pixel minima and gaps.
  // If the targets overcommit that space, shrink their increments proportionally.
  f32 scale = wanted > room ? room / wanted : 1.f;
  for (auto& col : t.tracks) {
    f32 growth = col.width * scale;
    col.lo += growth;
    sizes.min += growth;
    sizes.max += max(0.f, col.lo - col.hi);
    col.hi = max(col.lo, col.hi);
  }
  f32 extra = max(0.f, w - b.pbx() - sizes.max);
  f32 ratio = sizes.max > sizes.min ? clamp((w - b.pbx() - sizes.min) / (sizes.max - sizes.min), 0.f, 1.f) : 0;
  u32 flex = 0;
  f32 weight = 0;
  for (auto& col : t.tracks)
    if (!col.specified) {
      flex++;
      weight += col.hi;
    }
  if (!flex)
    for (auto& col : t.tracks) weight += col.hi;
  f32* x = arena_array<f32>(*g.arena, t.tracks.len + 1);
  x[0] = b.pbl() + (t.tracks.len ? t.sx : 0);
  for (u32 j = 0; j < t.tracks.len; j++) {
    auto& col = t.tracks[j];
    col.width = col.lo + (col.hi - col.lo) * ratio;
    if (!flex || !col.specified)
      col.width += extra * (weight > 0 ? col.hi / weight : 1.f / (flex ? flex : t.tracks.len));
    x[j + 1] = x[j] + col.width + t.sx;
  }
  auto cell_key = [&](TableCellBox& c) {
    f32 cw = x[c.c + c.cols] - x[c.c] - t.sx;
    return Key{.kw = cw, .aw = cw, .pw = w - b.pbx(), .flags = KIndependent};
  };
  // x stays in logical track order for sizing. In RTL the tracks after the span sit to its left.
  auto track_left = [&](u32 begin, u32 end) {
    return t.rtl ? x[0] + (x[t.tracks.len] - x[end]) : x[begin];
  };
  for (auto& r : t.rows)
    if (r.box) r.height = max(0.f, fixed_size(ls(r.box).height, k.ph, BoxSizing::BorderBox, 0));
  auto content_bottom = [&](const TableCellBox& cell) {
    return cell.natural.h - (cell.content.n ? 0.f : box_of(cell.box, w - b.pbx()).pbb());
  };
  auto baseline = [&](const TableCellBox& cell) {
    return has_bl(cell.natural.first) ? cell.natural.first : content_bottom(cell);
  };
  for (auto& cell : t.cells) {
    Key ck = cell_key(cell);
    if (cell.content.n) {
      cell.natural = anonymous_cell_flow(cell.box, ck, cell.content);
      cell.required = cell.natural.h;
    } else {
      Key auto_height = ck;
      auto_height.flags |= KAutoHeight;
      cell.natural = measure(cell.box, auto_height);
      Box cb = box_of(cell.box, ck.pw);
      cell.required = max(cell.natural.h, final_height(ls(cell.box), ck, cb, ck.kw, cell.natural.h - cb.pby()));
    }
    auto& r = t.rows[cell.r];
    if (cell.rows == 1) r.height = max(r.height, cell.required);
    if (table_cell_align(cell) == VerticalAlign::Baseline) r.baseline = max(r.baseline, baseline(cell));
  }
  for (auto& cell : t.cells) {
    f32 h = cell.natural.h, total = (cell.rows - 1) * t.sy;
    if (table_cell_align(cell) == VerticalAlign::Baseline) h += t.rows[cell.r].baseline - baseline(cell);
    h = max(h, cell.required);
    for (u32 r = cell.r; r < cell.r + cell.rows; r++) total += t.rows[r].height;
    if (total < h)
      for (u32 r = cell.r; r < cell.r + cell.rows; r++) t.rows[r].height += (h - total) / cell.rows;
  }
  auto captions = [&](bool below, f32& pos) {
    for (Element* cap : t.captions)
      if (style_of(cap).text.caption_bottom == below) {
        Box cb = box_of(cap, w);
        Result cr = perform(cap, {.aw = w, .pw = w, .flags = KIndependent | KFill});
        pos += cb.m[SideTop];
        set_rect(cap, rect_xywh(block_x(ls(cap), cr.w, w, t.rtl), pos, cr.w, cr.h));
        pos += cr.h + cb.m[SideBottom];
      }
  };
  f32 grid_top = 0;
  captions(false, grid_top);
  f32* y = arena_array<f32>(*g.arena, t.rows.len + 1);
  y[0] = grid_top + b.pbt() + (t.rows.len ? t.sy : 0);
  f32 natural = b.pby() + (t.rows.len ? (t.rows.len + 1) * t.sy : 0);
  for (auto& r : t.rows) natural += r.height;
  f32 add = t.rows.len ? max(0.f, definite_height(s, k, b, w) - natural) / t.rows.len : 0;
  for (u32 i = 0; i < t.rows.len; i++) y[i + 1] = y[i] + t.rows[i].height + add + t.sy;
  f32 fallback = 0;
  TableBorders* borders = run ? nullptr : e->table_borders();
  bool index_bg = !run && (t.cells.len >= 64 || t.rows.len >= 64);
  if (!run && !index_bg)
    for (const auto& row : t.rows)
      if (row.kids.n >= 64) { index_bg = true; break; }
  if (index_bg && !borders) e->ensure_table_layout()->borders = borders = heap_new<TableBorders>();
  if (borders) {
    borders->backgrounds.clear();
    borders->bounds.clear();
    if (borders->row_ranges.cap / 8 > t.rows.len) borders->row_ranges.release();
    else if (borders->row_ranges.len) borders->row_ranges.clear();
    borders->has_columns = false;
    borders->has_column_span = false;
  }
  for (auto& cell : t.cells) {
    Key ck = cell_key(cell);
    ck.kh = y[cell.r + cell.rows] - y[cell.r] - t.sy;
    ck.flags |= KCellBlock;
    f32 offset = 0;
    f32 spare = max(0.f, ck.kh - cell.natural.h);
    switch (table_cell_align(cell)) {
    case VerticalAlign::Bottom:
      offset = spare;
      break;
    case VerticalAlign::Middle:
      offset = spare * 0.5f;
      break;
    case VerticalAlign::Baseline:
      offset = t.rows[cell.r].baseline - baseline(cell);
      break;
    default:
      break;
    }
    auto& row = t.rows[cell.r];
    if (cell.r == 0 && !has_bl(row.baseline)) fallback = max(fallback, offset + content_bottom(cell));
    f32 ox = row.box || row.group ? x[0] : 0;
    u32 group_start = cell.r;
    if (!row.box && row.group)
      while (group_start && t.rows[group_start - 1].group == row.group) group_start--;
    f32 oy = row.box ? y[cell.r] : row.group ? y[group_start] : 0;
    f32 left = track_left(cell.c, cell.c + cell.cols) - ox;
    if (cell.content.n) {
      anonymous_cell_flow(cell.box, ck, cell.content, {left, y[cell.r] - oy + offset});
    } else {
      LayoutCache* c = cache_for(cell.box);
      auto* data = cell.box->table_layout();
      if ((data ? data->cell_offset : 0) != offset) {
        cell.box->ensure_table_layout()->cell_offset = offset;
        c->flags &= (u16)~CFinal;
      }
      perform(cell.box, ck);
      set_rect(cell.box, rect_xywh(left, y[cell.r] - oy, ck.kw, ck.kh));
    }
    auto& col = t.tracks[cell.c];
    Element* track = !run ? (col.column ? col.column : col.group) : nullptr;
    if (track || index_bg) {
      if (!borders) e->ensure_table_layout()->borders = borders = heap_new<TableBorders>();
      auto& cells = borders->backgrounds;
      if (track || !cell.content.n)
        cells.push({rect_xywh(left + ox, y[cell.r], ck.kw, ck.kh), rect_xywh(left, y[cell.r] - oy, ck.kw, ck.kh),
                    track, row.box, cell.content.n != 0});
      if (index_bg && cell.content.n && row.box) {
        for (u32 j = 0; j < cell.content.n; ++j) {
          Element* child = cell.content.v[j];
          if (!is_oof(ls(child))) cells.push({translate(child->rect, {ox, oy}), child->rect, nullptr, row.box});
        }
      }
      row.background_end = cells.len;
      borders->has_columns |= track != nullptr;
      borders->has_column_span |= track && cell.cols > 1;
    }
  }
  if (index_bg) {
    u32 start = 0, group_start = 0;
    for (u32 i = 0; i < t.rows.len; ++i) {
      const auto& row = t.rows[i];
      u32 end = max(start, row.background_end);
      if (row.box) borders->row_ranges.set(row.box, {start, end});
      if (i + 1 == row.end) {
        if (row.group) borders->row_ranges.set(row.group, {group_start, end});
        group_start = end;
      }
      start = end;
    }
  }
  if (index_bg && borders->backgrounds.len) {
    constexpr u32 leaf = TableBorders::background_leaf;
    u32 count = borders->backgrounds.len, n = 1;
    while (n < (count - 1) / leaf + 1) n *= 2;
    auto& bounds = borders->bounds;
    bounds.resize(2 * n);
    for (u32 i = 0; i < count; ++i)
      bounds[n + i / leaf] = unite(bounds[n + i / leaf], borders->backgrounds[i].box);
    for (u32 i = n; --i;) bounds[i] = unite(bounds[2 * i], bounds[2 * i + 1]);
  }
  auto assign = [&](Element* box, Rect rect) {
    set_rect(box, rect);
    auto* c = cache_for(box);
    c->final.key = {.kw = rect.w(), .kh = rect.h(), .pw = w, .flags = KIndependent};
    finish(box, c, {rect.w(), rect.h(), kNoBaseline, kNoBaseline}, g.seq, {});
  };
  f32 rw = t.tracks.len ? x[t.tracks.len] - x[0] - t.sx : 0;
  for (auto& group : t.empty_groups) assign(group.box, rect_xywh(x[0], y[group.row], rw, 0));
  for (u32 i = 0; i < t.rows.len;) {
    const auto& group = t.rows[i];
    for (u32 r = i; r < group.end; r++)
      if (t.rows[r].box)
        assign(t.rows[r].box,
               rect_xywh(group.group ? 0 : x[0], group.group ? y[r] - y[i] : y[r], rw, y[r + 1] - y[r] - t.sy));
    if (group.group) assign(group.group, rect_xywh(x[0], y[i], rw, y[group.end] - y[i] - t.sy));
    i = group.end;
  }
  for (u32 j = 0; j < t.tracks.len;) {
    Element* cg = t.tracks[j].group;
    u32 end = j + 1;
    while (end < t.tracks.len && t.tracks[end].group == cg) end++;
    f32 h = t.rows.len ? y[t.rows.len] - y[0] - t.sy : 0;
    if (cg) assign(cg, rect_xywh(track_left(j, end), y[0], x[end] - x[j] - t.sx, h));
    while (j < end) {
      Element* col = t.tracks[j].column;
      u32 last = j + 1;
      while (last < end && t.tracks[last].column == col) last++;
      if (col) assign(col, rect_xywh(track_left(j, last) - (cg ? cg->rect.x0 : 0), cg ? 0 : y[0], x[last] - x[j] - t.sx, h));
      j = last;
    }
  }
  f32 grid_bottom = max(y[t.rows.len] + b.pbb(), grid_top + definite_height(s, k, b, w));
  f32 bottom = grid_bottom;
  captions(true, bottom);
  if (run && t.edges.len) {
    auto& runs = e->ensure_table_layout()->runs;
    if (!runs) runs = heap_new<TableBoxLayout::Runs>();
    if (runs->active == runs->grids.len) runs->grids.emplace();
    auto& grid = runs->grids[runs->active++];
    grid.origin = origin;
    grid.last = run->v[run->n - 1];
    grid.path_begin = runs->path.len;
    // Index the sibling anchor once at each contents depth, not once per paint level.
    for (Element* p = grid.last->parent; p != e; p = p->parent) {
#ifdef IW_TEST_RUN_ROUTE_BUILD_STEP
      IW_TEST_RUN_ROUTE_BUILD_STEP();
#endif
      runs->path.push(p);
    }
    grid.path_end = runs->path.len;
    grid.shared_depth = grid.path_end - grid.path_begin;
    Element* first_parent = run->v[0]->parent;
    if (grid.shared_depth && first_parent != grid.last->parent) {
      // Only a wrapper containing the entire run may take its edges into a layer.
      u32 depth = 0;
      for (Element* p = first_parent; p != e; p = p->parent) ++depth;
      while (depth > grid.shared_depth) { first_parent = first_parent->parent; --depth; }
      while (depth && first_parent != runs->path[grid.path_end - depth]) {
        first_parent = first_parent->parent;
        --depth;
      }
      grid.shared_depth = depth;
    }
    borders = &grid;
  }
  if (!run && !borders && (t.edges.len || grid_top != 0 || bottom != grid_bottom))
    e->ensure_table_layout()->borders = borders = heap_new<TableBorders>();
  if (borders) {
    f32 caption_bottom = max(0.f, bottom) - grid_bottom;
    if (borders->caption_top != grid_top || borders->caption_bottom != caption_bottom ||
        borders->segments.len || t.edges.len)
      mark_dirty(e, DirtyPaint | detail::kPaintInk);
    borders->caption_top = grid_top;
    borders->caption_bottom = caption_bottom;
    borders->segments.clear();
    borders->segment_ink = {};
    borders->overflow_owners.clear();
    if (borders->tiles.cap / 8 > t.edges.len) borders->tiles.release();
    else if (borders->tiles.len) borders->tiles.clear();
    borders->tile_x.clear();
    borders->tile_y.clear();
    borders->reach = 0;
  }
  if (t.edges.len) {
    constexpr u32 tile = TableBorders::tile_size;
    bool indexed = t.edges.len > 2 * tile * tile;
    if (indexed) {
      for (u32 c = 0; c <= t.tracks.len; c += tile) {
        u32 line = t.rtl ? t.tracks.len - c : c;
        borders->tile_x.push(track_left(line, line));
      }
      for (u32 r = 0; r <= t.rows.len; r += tile) borders->tile_y.push(y[r]);
    }
    t.edges.each([&](u64 id, const TableEdge& edge) {
      if (!edge.width) return;
      u32 r = (u32)(id >> 33), c = (u32)(id >> 1);
      Rect rect = id & 1 ? rect_xywh(track_left(c, c) - edge.width * 0.5f, y[r], edge.width, y[r + 1] - y[r])
                         : rect_xywh(track_left(c, c + 1), y[r] - edge.width * 0.5f, x[c + 1] - x[c], edge.width);
      // Give the whole corner to the stronger edge, without double-painting translucent ink.
      // Equal widths and styles join on the horizontal edge.
      auto cap = [&](u64 adjacent, bool horizontal) {
        const TableEdge* cross = t.edges.find(adjacent);
        if (!cross || !cross->width) return 0.f;
        bool wins = edge.width > cross->width;
        if (edge.width == cross->width) {
          int a = table_strength(style_of(edge.owner).border_style);
          int b = table_strength(style_of(cross->owner).border_style);
          wins = a > b || (a == b && horizontal);
        }
        return (wins ? 0.5f : -0.5f) * cross->width;
      };
      if (id & 1) {
        if (t.tracks.len && (c == 0 || c == t.tracks.len)) {
          u32 col = c ? c - 1 : 0;
          if (r == 0) rect.y0 -= cap(edge_id(0, col, false), false);
          if (r + 1 == t.rows.len) rect.y1 += cap(edge_id(r + 1, col, false), false);
        }
      } else if (t.rows.len && (r == 0 || r == t.rows.len)) {
        u32 row = r ? r - 1 : 0;
        if (c == 0) {
          f32 d = cap(edge_id(row, 0, true), true);
          if (t.rtl) rect.x1 += d;
          else rect.x0 -= d;
        }
        if (c + 1 == t.tracks.len) {
          f32 d = cap(edge_id(row, c + 1, true), true);
          if (t.rtl) rect.x0 -= d;
          else rect.x1 += d;
        }
      }
      borders->segments.push({rect, edge});
      borders->segment_ink = unite(borders->segment_ink, rect);
      if (!rect.empty() && (run || rect.x0 < 0 || rect.x1 > w || rect.y0 < grid_top || rect.y1 > grid_bottom)) {
        Rect& owned = borders->overflow_owners.get_or_add(edge.owner);
        owned = unite(owned, rect);
      }
      if (indexed) {
        u32 physical_col = t.rtl ? t.tracks.len - c - ((id & 1) ? 0 : 1) : c;
        auto& bin = borders->tiles.get_or_add(TableBorders::tile_key(physical_col / tile, r / tile));
        u32 index = borders->segments.len;
        if (bin.last) borders->segments[bin.last - 1].next = index;
        else bin.first = index;
        bin.last = index;
        borders->reach = max(borders->reach, edge.width * 0.5f);
      }
    });
  }
  if (run && borders) {
    auto& runs = *e->table_layout()->runs;
    const auto& grid = runs.grids[runs.active - 1];
    Rect ink = translate(grid.segment_ink, origin);
    for (u32 j = grid.path_end - grid.shared_depth; j < grid.path_end; ++j) {
      Element* wrapper = runs.path[j];
      auto& s = runs.scopes.get_or_add(wrapper);
      if (!s.end) {
        s.first = runs.active - 1;
        s.depth = grid.path_end - j;
        wrapper->wraps_grid_run = true;
        mark_dirty(wrapper, DirtyPaint | detail::kPaintInk);
      }
      s.end = runs.active;
      s.ink = unite(s.ink, ink);
    }
  }
  f32 first = t.rows.len ? y[0] + (has_bl(t.rows[0].baseline) ? t.rows[0].baseline : fallback) : kNoBaseline;
  Result result{w, max(0.f, bottom), first, kNoBaseline};
  result.last = result.first;
  own_margins(result, b);
  return result;
}

static Result table_layout(Element* e, const LayoutStyle& s, const Key& k) {
  Result r = table_layout_run(e, s, k, nullptr);
  r.flags |= RGrid;
  return r;
}

static Result anonymous_table(Element* parent, Kids kids, f32 available, V2 origin) {
  parent->anonymous_grid = true;
  f32 width = fit(table_widths(parent, &kids), available);
  Result result = table_layout_run(parent, {}, {.kw = width, .aw = available, .pw = available}, &kids, origin);
  for (u32 i = 0; i < kids.n; i++) set_rect(kids.v[i], translate(kids.v[i]->rect, origin));
  return result;
}
