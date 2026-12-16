#pragma once

#include "editor/block_viewport.h"
#include "model/model.h"
#include "text/color_run.h"

namespace iw::editor::detail {

// A place in the projected plain text: the top-level block at child index
// `block` and a UTF-8 byte offset into its text_content(). Indices name
// occurrences, so when blocks 1 and 2 are one shared node, {1, 0} and {2, 0}
// are different places.
struct BlockPoint {
  u32 block = 0;
  u32 byte = 0;
  bool operator==(const BlockPoint&) const = default;
};

// Paints the projected text in [from, to) with light and dark (see
// text::ColorRun). Over "first paragraph" then "shared marker",
// {0, 6}..{1, 6} inks "paragraph" and "shared". An endpoint inside a character
// moves inward and one past a block's text stops at its end: over "a", an e
// acute in bytes 1 and 2, then "b", {0, 2}..{0, 9} inks the "b" only. A range
// whose `to` is not after `from` inks nothing, so {} is no range.
struct ForegroundRange {
  BlockPoint from, to;
  Color light, dark;
  bool operator==(const ForegroundRange&) const = default;
};

// The run `ink` paints over the text of block `index`. False when it covers
// no whole character there: over that "a", e acute, "b", {0, 1}..{0, 2} holds
// half of the e acute.
inline bool foreground_run(const ForegroundRange& ink, u32 index, Str text, text::ColorRun& run) {
  if (index < ink.from.block || index > ink.to.block) return false;
  const u32 len = (u32)text.len();
  u32 from = index == ink.from.block ? min(ink.from.byte, len) : 0;
  u32 to = index == ink.to.block ? min(ink.to.byte, len) : len;
  // A continuation byte (10xxxxxx) starts no character.
  while (from < to && ((u8)text[from] & 0xC0) == 0x80) ++from;
  while (to > from && to < len && ((u8)text[to] & 0xC0) == 0x80) --to;
  if (from >= to) return false;
  run = {.from = from, .to = to, .light = ink.light, .dark = ink.dark};
  return true;
}

struct BlockSnapshot {
  // Nodes borrow their schema; destroy the document first.
  model::SchemaRef schema;
  model::NodeRef doc;
};

// The range a pane's rows paint and the list revision that last changed it.
struct PaneForeground {
  ForegroundRange range;
  u64 revision = 0;
};

struct BlockPaneProps {
  ui::Ref<BlockSnapshot> source;
  Str classes;
  ForegroundRange foreground;
};

inline ui::Node* snapshot_block_pane(const BlockPaneProps& p) {
  auto snapshot = ui::use_ref(p.source.get());
  auto foreground = ui::use_ref(PaneForeground{});
  if (foreground.get().range != p.foreground) {
    // Renders the mounted rows again, overscan included, under their keys: the
    // list keeps its scroll offset and measured heights, and only those rows
    // project text. Unmounted blocks ink as they mount.
    foreground.get().range = p.foreground;
    ++foreground.get().revision;
  }
  return block_viewport(ui::use_virtual_list(), (u32)snapshot.get().doc->child_count(),
                        // Occurrences, not node addresses: a persistent document can
                        // contain the very same immutable node at two different indices.
                        [](u32 index) -> u64 { return index; },
                        [snapshot, foreground](u32 index) {
                          const BlockSnapshot keep = snapshot.get();
                          const model::Node* block = keep.doc->child((i32)index);
                          String text = block->text_content();
                          text::ColorRun run = {};
                          const usize runs = foreground_run(foreground.get().range, index, text.str(), run) ? 1 : 0;
                          return ui::div("min-h-6", ui::txt("whitespace-pre-wrap", ui::str(text.str()), {&run, runs}));
                        }, foreground.get().revision, p.classes);
}

// Read-only plain-text node views. Replacing the document mounts a new pane
// with its own height map; state changes sharing the root keep the viewport,
// and so does a new foreground range.
inline ui::Node* model_block_viewport(const model::NodeRef& root, Str classes,
                                      const ForegroundRange& foreground = {}, ui::Site site = ui::Site()) {
  ui::HookScope scope(site);
  auto source = ui::use_ref(BlockSnapshot{});
  if (source.get().doc != root) {
    source.get().doc = root;
    source.get().schema = model::SchemaRef(root ? root->type->schema : nullptr);
  }
  if (!root) return ui::div(classes);
  return ui::component(snapshot_block_pane, BlockPaneProps{source, classes, foreground})->key((usize)root.get());
}

}  // namespace iw::editor::detail
