#pragma once
// Plugin hooks of the editor view (editor_view.h): the look of the caret, the selection and the
// frame of a selected node, presses on a plugin's own nodes, and color runs on the text of the
// textblocks it renders. A plugin lists them in PluginSpec::extensions under kEditorMarksKey (an
// EditorMarksLook), kEditorPointerKey (an EditorPointer) and kEditorDecorationsKey (an
// EditorDecorations), as format contributions do; they must outlive the plugin's configurations.
//
//   // A find plugin shows a range in a block holding a match in its own color.
//   static Str find_selection(const model::EditorState& s, const model::Node* block) {
//     return has_match(s, block) ? Str("bg-(--iw-find)") : Str();
//   }
//   static const editor::EditorMarksLook kFindLook = {.selection_classes = find_selection};
//   static const model::PluginExtension kFindHooks[] = {{&editor::kEditorMarksKey, &kFindLook}};
//   model::PluginRef find = model::plugin_create({.name = "find", .extensions = {kFindHooks, 1}});
//
//   // A checkbox, an inline atom of a task plugin, toggles on a press, and the caret stays.
//   static bool check_press(model::ViewLike* view, const editor::EditorPress& press) {
//     if (press.node_pos < 0 || press.node->type->name != "check") return false;
//     model::Transaction tr = view->state->tr();
//     tr.set_node_attribute(press.node_pos, "checked", !press.node->attr("checked").bool_or(false));
//     view->dispatch(view, tr);
//     return true;
//   }
//   static const editor::EditorPointer kCheckPointer = {.pointer_down = check_press};
//   static const model::PluginExtension kTaskHooks[] = {{&editor::kEditorPointerKey, &kCheckPointer}};
//
//   // Each "TODO" in a textblock in red, in both themes. It keeps no cache, so it needs no drop.
//   static Slice<const text::ColorRun> todo_runs(const editor::EditorDecorate& d) {
//     d.out->clear();
//     d.block->for_each([&](const model::Node* child, i32 offset, i32) {
//       if (!child->is_text()) return;
//       const Str t = child->text();
//       for (u32 i = 0; i + 4 <= t.len(); ++i)
//         if (starts_with(sub(t, i), "TODO"))
//           d.out->push({.from = (u32)offset + i, .to = (u32)offset + i + 4, .light = rgb(0xB91C1C), .dark = rgb(0xF87171)});
//     });
//     return d.out->slice();
//   }
//   static const editor::EditorDecorations kTodo = {.runs = todo_runs};
//   static const model::PluginExtension kTodoHooks[] = {{&editor::kEditorDecorationsKey, &kTodo}};
//
// Looks. Each time the view places the marks (after every change of the state), it asks the hooks
// for each mark in priority order (PluginSpec::priority): the first non-empty answer replaces the
// mark's default classes, and an empty answer passes to the next hook. A hook answers from the
// state and the node it gets alone, as the view asks again only when the state changes. It returns
// a class literal, as all class text is: a value known only at run time goes through a custom
// property that the literal reads and the page sets on an ancestor. A per-user selection color is
// "bg-(--iw-peer)" with --iw-peer set on an ancestor, not a formatted "bg-[#e11d48]". A mark keeps
// its component while its answer stays: with a caret colored after position 10, a move from 10 to
// 11 renders the caret's textblock again, and a move from 11 to 12 only moves the caret.
//
// Presses. A press of any button goes to the pointer_down hooks in priority order before the view
// moves the caret: the first returning true takes it, and the view then moves no caret and starts
// no drag. Only a press of the primary button that no hook takes moves the caret. A press waiting
// for the layout (right after an edit) reaches the hooks when it replays. A hook may dispatch
// through the view: the transaction carries the press's time, and a read-only view drops it when
// it changes the document, as it drops a key's. A press stops at the first hook that changed the
// document, whatever it returned: the later hooks never get it, and the view moves no caret (its
// positions are stale).
//
// Decorations. Each time the view renders a textblock, it asks the runs hooks for the block's runs
// in priority order, once each (EditorStats::decoration_calls). Runs are in the block's content
// offsets, where a text byte, a hard break and a chip count 1 each, as positions do: "fix TODO"
// gets [4, 8), and "@Dana TODO" with a mention chip [2, 6). The view renders a block again only
// when it changed, so runs that read the block alone need nothing more: typing in one code block
// of a document asks the hooks once, for that block. Runs that read more, such as a word kept in a
// plugin's state, use changed: after each change of the state, it lists the blocks whose runs
// differ although the blocks did not change, and only their owners render again.
// For each piece of text, field by field, the first source that sets a field wins: the view's own
// mark style (a link's color, em's slant), then mark_style for the marks the view does not style,
// then the hooks' runs in priority order. Fields left at zero keep the element's: a run setting
// only a color over an em word keeps the slant and takes the color. A chip and the preedit keep
// their own look, inside a run too. A hook may keep a cache per owner of a textblock in
// *EditorDecorate::cache, and drop frees it: when the owner unmounts (its row is deleted or
// scrolls out), when the view stops showing the editor, and when the hooks change (set_state with
// other plugins, or a read-only view leaving out an edit-only plugin's hook), which also renders
// every mounted owner again.
//
// The view collects the hooks when its configuration changes (use_editor, set_state with other
// plugins) and when it turns read-only or editable: a read-only view leaves out the hooks of
// edit-only plugins (PluginSpec::edit_only). A plugin listing an EditorMarksLook without hooks, an
// EditorPointer without pointer_down or an EditorDecorations without runs or mark_style is a
// misuse, reported when the view collects them. So are a runs hook leaving a cache without a drop,
// reported after its first call, and in debug builds runs that are out of order, empty or past the
// block, reported once and skipped: the view renders that block as if the hook gave no runs.
#include "base/math.h"
#include "model/state.h"
#include "platform/platform.h"
#include "text/color_run.h"

namespace iw::editor {

// Classes replacing the defaults of the marks a state shows. A null hook or an empty answer keeps
// them.
struct EditorMarksLook {
  // The caret's fill (and a gap cursor's bar), "bg-foreground" by default: "bg-primary/60" for an
  // overwrite mode.
  Str (*caret_classes)(const model::EditorState& state) = nullptr;
  // A range's color in block, "bg-(--iw-sel)" by default: on the rects of a textblock it covers in
  // part and on the chips there, which keep their ring, and on the overlay of a block it covers
  // whole. That block's chips take no classes but let the overlay show through, so an answer of
  // "text-primary" colors the text of the "@Dana" chip while the range covers part of its
  // paragraph, but not after Select All, which covers the paragraph whole.
  Str (*selection_classes)(const model::EditorState& state, const model::Node* block) = nullptr;
  // The ring of a selected node, inside its chip or over its block, "ring-2 ring-inset ring-ring" by
  // default: "ring-2 ring-inset ring-destructive" for a broken image.
  Str (*frame_classes)(const model::EditorState& state, const model::Node* node) = nullptr;
};

// Where a press is: with "Ask @Dana about it" as a document's first block, a press on the chip has
// pos 5 or 6, node_pos 5 and the mention as node; a press on "about" has node_pos -1 and the
// paragraph as node.
struct EditorPress {
  i32 pos = 0;                        // the stop under the pointer: where a primary press puts the caret
  i32 node_pos = -1;                  // the position before the chip or leaf block under the pointer, else -1
  const model::Node* node = nullptr;  // that node, else the textblock holding pos
  V2 local{};                         // the point in node's box, logical px
  u8 clicks = 1;                      // 2 for a double click, 3 for a triple click
  // The button pressed: Left for the primary, which alone moves the caret, or another one (Right,
  // Middle, X1, X2), which reaches only the hooks.
  platform::MouseButton button = platform::MouseButton::Left;
  u8 mods = 0;  // platform::ModShift, ModCtrl, ModAlt and ModSuper
};

// Presses on a plugin's own nodes (Presses, above), listed under kEditorPointerKey. A null
// pointer_down is a misuse.
struct EditorPointer {
  // True takes the press: the view then moves no caret and starts no drag.
  bool (*pointer_down)(model::ViewLike* view, const EditorPress& press) = nullptr;
};

// What the view tells a decoration hook about one textblock it renders.
struct EditorDecorate {
  const model::EditorState* state = nullptr;  // the state being shown
  const model::Node* block = nullptr;         // the textblock being rendered
  // What this block's owner rendered last, null at its first render: the block before an edit, or
  // block itself when the owner renders again for another reason. Alive for the call only, so a
  // hook keeps no reference to it.
  const model::Node* before = nullptr;
  void** cache = nullptr;                // this hook's word for this owner: null at first, freed with drop
  Array<text::ColorRun>* out = nullptr;  // a scratch of this hook that the view keeps (its capacity stays)
  void* data = nullptr;                  // EditorDecorations::data
};

// Color runs a plugin adds to the textblocks the view renders (Decorations, above), listed under
// kEditorDecorationsKey. One without runs and mark_style is a misuse.
struct EditorDecorations {
  // The runs of d.block in its content offsets: sorted, disjoint and nonempty, valid until this
  // hook's next call. Filling d.out and returning its slice allocates nothing once warm.
  Slice<const text::ColorRun> (*runs)(const EditorDecorate& d) = nullptr;
  // Frees a cache that runs left in *d.cache. Required when runs keeps one.
  void (*drop)(void* cache) = nullptr;
  // For runs that read more than their block: after a change of the state, a position in each
  // block whose runs differ although the block did not change, as a cursor in it would have (1 for
  // the first paragraph). A plugin coloring the word kept in its state lists the blocks holding
  // the old word and the new one.
  void (*changed)(const model::EditorState& before, const model::EditorState& after, Array<i32>* positions,
                  void* data) = nullptr;
  // The style of a mark that the view does not style itself: true when it set a field of *run
  // (from and to are left out). A text_color mark with the attribute color "#B91C1C" sets
  // run->light and run->dark.
  bool (*mark_style)(const model::Mark* mark, text::ColorRun* run, void* data) = nullptr;
  void* data = nullptr;  // the plugin's instance data, passed back to the hooks
};

// The keys of the extensions, compared by address.
struct EditorHookKey {
  const char* name;  // a label for a debugger; no code reads it (the address is the key)
};
inline constexpr EditorHookKey kEditorMarksKey{"editor-marks"};
inline constexpr EditorHookKey kEditorPointerKey{"editor-pointer"};
inline constexpr EditorHookKey kEditorDecorationsKey{"editor-decorations"};

}  // namespace iw::editor
