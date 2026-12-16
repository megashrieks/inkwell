#pragma once
// The sidebar, in sections: Pinned (the places: Home, Desktop, Documents...), Recent (the folders
// the tab went through), Locations (drives with their used space), Tags and Folders (a tree whose folders
// are listed each time they are expanded; the section starts collapsed). The tree shows every drive and
// 2,000 folders below them at most: a drive with 2,500 subfolders shows 2,000, then "500 more folders".
#include "chrome.h"

namespace files {

constexpr Str kSideItem =
    "flex h-7 w-full min-w-0 shrink-0 cursor-default items-center gap-2.5 rounded-md px-2 text-left text-sm "
    "text-sidebar-foreground outline-none transition-colors hover:bg-primary/5 hover:text-primary-text "
    "focus-visible:ring-[3px] focus-visible:ring-ring/50 data-[active]:bg-primary/10 data-[active]:font-medium "
    "data-[active]:text-sidebar-foreground [&_svg]:size-4 [&_svg]:shrink-0 [&_svg]:text-muted-foreground "
    "hover:[&_svg]:text-primary-text data-[active]:[&_svg]:text-primary-text";
constexpr Str kSideHeading = "flex h-7 items-center px-2 text-xs font-semibold text-muted-foreground";

inline Node* side_section(Str title, Str label, Node* body) {
  return div("flex flex-col gap-0.5", div(kSideHeading, title), body)->role("group")->aria("label", label);
}

inline Node* Places() {
  Model* m = use_model(ChangedPlaces | ChangedNav | ChangedTabs);
  if (!m->places.len) return nullptr;
  FolderView* v = active_view(m);
  Str here = v ? v->path.str() : Str();
  return side_section("Pinned", "Places",
                      map(m->places, [&](const Place& p) {
                        Str path = p.path.str();
                        Model* mm = m;
                        Node* n = el(Tag::Button, kSideItem, icon("", place_icon(p.kind)),
                                        txt("truncate", p.name.str()))
                                      ->tab_index(-1)
                                      ->key(path)
                                      ->on_click([mm, path] {
                                        String target(path);
                                        navigate(mm, target.str());
                                        focus_list(mm);
                                      })
                                      ->on_pointer_up([mm, path](Event& e) {
                                        if (e.button == platform::MouseButton::Middle) tab_open(mm, String(path).str(), false);
                                      });
                        if (same_path(path, here)) n->data("active", Str());
                        return n;
                      }));
}

// The folders the active tab came through, newest first, each once (not the one shown).
inline Node* Recent() {
  Model* m = use_model(ChangedNav | ChangedTabs);
  Tab* t = active_tab(m);
  if (!t || !t->back.len) return nullptr;
  Str here = tab_path(t);
  constexpr u32 kMax = 4;
  Str paths[kMax];
  u32 n = 0;
  for (u32 i = t->back.len; i-- > 0 && n < kMax;) {
    Str p = t->back[i].path.str();
    bool seen = same_path(p, here);
    for (u32 k = 0; k < n && !seen; k++) seen = same_path(paths[k], p);
    if (!seen && p.len()) paths[n++] = str(p);
  }
  if (!n) return nullptr;
  Node** items = alloc<Node*>(n);
  for (u32 i = 0; i < n; i++) {
    Str path = paths[i];
    Str name = fs::path_name(path);
    items[i] = el(Tag::Button, kSideItem, icon("", icons::Clock), txt("truncate", name.len() ? name : path))
                   ->tab_index(-1)
                   ->key(path)
                   ->attr("title", path)
                   ->on_click([m, path] {
                     String target(path);
                     navigate(m, target.str());
                     focus_list(m);
                   });
  }
  return side_section("Recent", "Recent", div("flex flex-col gap-0.5", Slice<Node*>(items, n)));
}

inline Node* Drives() {
  Model* m = use_model(ChangedVolumes | ChangedNav | ChangedTabs);
  if (!m->volumes.len) return nullptr;
  FolderView* v = active_view(m);
  Str here = v ? v->path.str() : Str();
  return side_section("Locations", "Drives", map(m->volumes, [&](const VolumeInfo& vol) {
        ArenaScope scope(scratch());
        Str path = vol.path.str();
        Str label = vol.label.len() ? fmt("%.*s (%.*s)", (int)vol.label.len(), vol.label.c_str(),
                                              (int)min<usize>(path.len(), 2), path.ptr)
                                     : path;
        f64 used = vol.total ? 1.0 - (f64)vol.free / (f64)vol.total : 0.0;
        Str free = format_size(scratch(), vol.free);
        Model* mm = m;
        Node* fill = div("h-full w-(--used) bg-primary data-[full]:bg-destructive")
                         ->var("--used", fmt("%.1f%%", used * 100.0));
        if (used > 0.9) fill->data("full", Str());
        Node* bar = vol.total ? div("flex items-center gap-2 pr-1 pl-8",
                                       div("h-1 min-w-0 flex-1 overflow-hidden bg-muted", fill)
                                           ->role("meter")
                                           ->aria("label", "Used space")
                                           ->aria("valuenow", fmt("%d", (int)(used * 100.0))),
                                       txt("shrink-0 text-xs text-muted-foreground tabular-nums",
                                               fmt("%.*s free", (int)free.len(), free.ptr)))
                              : nullptr;
        Node* item = el(Tag::Button, kSideItem, icon("", volume_icon(vol)), txt("truncate", label))
                         ->tab_index(-1)
                         ->on_click([mm, path] {
                           String target(path);
                           navigate(mm, target.str());
                           focus_list(mm);
                         });
        if (same_path(path, here)) item->data("active", Str());
        return div("flex flex-col gap-0.5 pb-1.5", item, bar)->key(path);
      }));
}

// A line of the tree: a folder's row, or the row that stands for the subfolders the budget left out.
struct TreeLine {
  u32 node = 0;
  u32 more = 0;  // 0: node's row; else how many of node's subfolders are left out (shown after the others)
};

// The tree's lines, depth first: the node, then the subfolders of an expanded one while the budget
// lasts, each taking one row of it. Where it runs out, one line counts the subfolders left out: with
// 2,000 rows left, a folder with 2,500 subfolders shows 2,000 of them, then "500 more folders".
inline void tree_visible(const Model* m, u32 node, Array<TreeLine>* out, u32* budget) {
  out->push({node, 0});
  const TreeNode& t = m->tree[node];
  if (!t.expanded) return;
  u32 i = 0;
  for (; i < t.children.len && *budget; i++) {
    (*budget)--;
    tree_visible(m, t.children[i], out, budget);
  }
  if (i < t.children.len) out->push({node, t.children.len - i});
}

#ifdef IW_FILES_COUNT_CELLS
// The tree's rows rendered so far: the tests count what a navigation renders again.
inline u64 g_tree_row_renders = 0;
#endif

// A folder's row. Its props are scalars, so a render of the tree renders again only the rows that
// changed: going from one folder to another renders their two rows, not the 2,000 others.
struct TreeRowProps {
  Model* m = nullptr;
  u32 node = 0;
  u32 serial = 0;  // the folder the node holds (TreeNode::serial)
  u32 depth = 0;
  bool expanded = false;
  bool leaf = false;    // listed, with no subfolders: no chevron
  bool active = false;  // the active tab's folder
  u8 unused = 0;
  bool operator==(const TreeRowProps&) const = default;
};

inline Node* TreeRow(const TreeRowProps& p) {
  Model* m = p.m;
  if (p.node >= m->tree.len) return nullptr;
#ifdef IW_FILES_COUNT_CELLS
  g_tree_row_renders++;
#endif
  const TreeNode& t = m->tree[p.node];
  // A click may come after a listing dropped this folder, before the next render: its node is then
  // free, or another folder's (b deleted and c made: c in b's node). tree_toggle checks the serial.
  u32 id = p.node, serial = p.serial;
  Node* chevron = el(Tag::Span,
                        "inline-flex size-4 shrink-0 items-center justify-center rounded-sm text-muted-foreground "
                        "hover:bg-foreground/10 data-[leaf]:invisible [&_svg]:size-3.5 [&_svg]:transition-transform "
                        "data-[expanded]:[&_svg]:rotate-90",
                        icon("", icons::ChevronRight))
                      ->aria("label", p.expanded ? Str("Collapse") : Str("Expand"))
                      ->on_click([m, id, serial](Event& e) {
                        e.stop_propagation();
                        tree_toggle(m, id, serial);
                      });
  if (p.expanded) chevron->data("expanded", Str());
  if (p.leaf) chevron->data("leaf", Str());
  Str path = str(t.path.str());  // the click comes later: the row's copy, kept until it renders again
  Node* row = el(Tag::Button, kSideItem, chevron, icon("", p.expanded ? icons::FolderOpen : icons::Folder),
                    txt("truncate", t.name.str()))
                  ->tab_index(-1)
                  ->role("treeitem")
                  ->on_click([m, path] {
                    String target(path);
                    navigate(m, target.str());
                    focus_list(m);
                  })
                  ->on_double_click([m, id, serial] { tree_toggle(m, id, serial); });
  if (!p.leaf) row->aria("expanded", p.expanded ? Str("true") : Str("false"));
  if (p.active) row->data("active", Str());
  // Nested folders hang from a guide line.
  return p.depth ? div("ml-(--depth) border-l border-sidebar-border pl-1.5", row)
                       ->var("--depth", fmt("%upx", 8 + (p.depth - 1) * 14))
                 : div("", row);
}

inline Node* FolderTree() {
  Model* m = use_model(ChangedTree | ChangedNav | ChangedTabs);
  StateHandle<bool> open = use_state(false);
  if (!m->tree.len) return nullptr;
  Node* heading = el(Tag::Button,
                        "flex h-7 w-full items-center gap-1 px-2 text-left text-xs font-semibold text-muted-foreground "
                        "outline-none transition-colors hover:text-foreground focus-visible:ring-[3px] "
                        "focus-visible:ring-ring/50 [&_svg]:size-3.5 [&_svg]:transition-transform "
                        "data-[expanded]:[&_svg]:rotate-90",
                        txt("flex-1", "Folders"), icon("", icons::ChevronRight))
                      ->aria("expanded", open.get() ? Str("true") : Str("false"))
                      ->tab_index(-1)
                      ->on_click([open] { open.set(!open.get()); });
  if (open.get()) heading->data("expanded", Str());
  if (!open.get()) return div("flex flex-col gap-0.5", heading)->role("group")->aria("label", "Folders");
  FolderView* v = active_view(m);
  Str here = v ? v->path.str() : Str();
  // Every root shows; the folders below them share 2,000 rows. A root with 2,500 subfolders shows
  // 2,000, then "500 more folders" (it opens the root, whose list shows them all), then the next root.
  constexpr u32 kTreeBudget = 2000;
  u32 budget = kTreeBudget;
  Array<TreeLine> lines;  // a render's worth: freed at the end of it
  for (u32 i = 0; i < m->tree.len; i++)
    if (m->tree[i].parent < 0) tree_visible(m, i, &lines, &budget);
  Node** rows = alloc<Node*>(max<u32>(lines.len, 1));
  for (u32 i = 0; i < lines.len; i++) {
    const TreeLine& l = lines[i];
    const TreeNode& t = m->tree[l.node];
    if (!l.more) {
      rows[i] = component(TreeRow, TreeRowProps{.m = m,
                                           .node = l.node,
                                           .serial = t.serial,
                                           .depth = t.depth,
                                           .expanded = t.expanded,
                                           .leaf = t.loaded && !t.children.len,
                                           .active = same_path(t.path.str(), here)})
                    ->key((u64)t.serial);
      continue;
    }
    Model* mm = m;
    Str path = str(t.path.str());
    Node* row = el(Tag::Button, kSideItem, icon("", icons::Ellipsis),
                      txt("truncate", fmt("%u more folder%s", l.more, l.more == 1 ? "" : "s")))
                    ->tab_index(-1)
                    ->role("treeitem")
                    ->on_click([mm, path] {
                      String target(path);
                      navigate(mm, target.str());
                      focus_list(mm);
                    });
    rows[i] = div("ml-(--depth) border-l border-sidebar-border pl-1.5", row)
                  ->var("--depth", fmt("%upx", 8 + t.depth * 14))  // under the folder's subfolders
                  ->key(((u64)1 << 32) | t.serial);
  }
  return div("flex flex-col gap-0.5", heading,
                div("flex flex-col", Slice<Node*>(rows, lines.len))->role("tree")->aria("label", "Folders"))
      ->role("group")
      ->aria("label", "Folders");
}

inline Node* TagSection() {
  Model* m = use_model(ChangedEdit | ChangedNav | ChangedTabs);
  Node** buttons = alloc<Node*>(IW_COUNT(kTagNames));
  FolderView* v = active_view(m);
  for (u32 t = 0; t < IW_COUNT(kTagNames); t++) {
    bool active = v && v->filter_applied.str() == kTagFilters[t];
    buttons[t] = el(Tag::Button, kSideItem, kTagNames[t])
                     ->aria("label", fmt("Filter by %.*s tag", (int)kTagNames[t].len(), kTagNames[t].ptr))
                     ->aria("pressed", active ? Str("true") : Str("false"))
                     ->on_click([m, tag = t] {
                       FolderView* v = active_view(m);
                       set_filter(m, v && v->filter_applied.str() == kTagFilters[tag] ? Str() : kTagFilters[tag]);
                     });
    if (active) buttons[t]->data("active", Str());
  }
  return side_section("Tags", "Tags", div("flex flex-col", Slice<Node*>(buttons, IW_COUNT(kTagNames))));
}

inline Node* Sidebar() {
  Model* m = use_model(ChangedSettings);
  return el(Tag::Aside,
               "flex w-36 shrink-0 flex-col gap-4 overflow-x-hidden overflow-y-auto border-r border-sidebar-border "
               "bg-sidebar px-2 py-3 text-sidebar-foreground sm:w-40 md:w-(--sidebar-w) md:px-3",
               component(Places), component(Recent), component(Drives), component(TagSection), component(FolderTree))
      ->var("--sidebar-w", fmt("%dpx", (int)m->settings.sidebar))
      ->aria("label", "Sidebar");
}

}  // namespace files
