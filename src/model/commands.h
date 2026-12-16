#pragma once
// Commands. They respect inkwell's node flags: content never moves into or
// out of atomic nodes, isolating nodes are never crossed, and a change the schema guard would
// reject makes the command fail, so a chain falls through to the next command (Backspace selects an
// undeletable block instead of deleting it).
//
// Multi-cursor: a command flagged multi handles every part of a multi selection itself. Any other
// command is run once per part by run_command, each run against the document left by the previous
// parts, and the changes are combined into a single transaction.
//
// Command values are constexpr, so keymaps can be static tables.
#include "model/caret.h"
#include "model/state.h"

namespace iw::model {

// Word movement style of the platform: Windows stops before the next word, others after the current one.
constexpr WordStyle kDefaultWordStyle =
#if IW_OS_WINDOWS
    WordStyle::Start;
#else
    WordStyle::End;
#endif

// Runs a command. Commands that are not multi run once per part of a multi selection (see above).
bool run_command(const Command& cmd, const EditorState& state, const DispatchFn* dispatch = nullptr, ViewLike* view = nullptr);

// Finishes a command that changes the document: build(tr) fills the transaction (false: the command
// does not apply). The transaction is only built when it will be dispatched or when the schema guard
// has to see it, and one the guard rejects makes the command fail. Dispatched transactions scroll
// the selection into view.
template<typename F> bool commit(const EditorState& state, const DispatchFn* dispatch, F&& build) {
  bool guard = state.config->has_guard();
  if (!dispatch && !guard) return true;
  Transaction tr = state.tr();
  if (!build(tr)) return false;
  if (guard && tr.steps.len && !state.config->guard(tr)) return false;
  if (dispatch) {
    tr.scroll_into_view();
    (*dispatch)(tr);
  }
  return true;
}
// Like commit, for a transaction the command built up front (when building it decides whether the
// command applies): checks the schema guard, then dispatches it scrolled into view.
inline bool commit_built(const EditorState& state, const DispatchFn* dispatch, Transaction& tr) {
  if (state.config->has_guard() && tr.steps.len && !state.config->guard(tr)) return false;
  if (dispatch) {
    tr.scroll_into_view();
    (*dispatch)(tr);
  }
  return true;
}

struct ToggleMarkOptions {
  bool remove_when_present = true;  // with the mark partially present: remove it (or add where missing)
  bool enter_inline_atoms = false;  // also mark the content inside atomic inline nodes
  bool include_whitespace = false;  // mark leading and trailing whitespace of the selection too
};

// Joinability test for auto_join (two adjacent nodes of the same type).
using JoinPred = bool (*)(const Node* before, const Node* after);
struct AutoJoin {
  const Command* command;
  JoinPred joinable;
};

namespace cmd {
bool chain(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool delete_selection(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool delete_char(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool delete_to_line_boundary(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool join_backward(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool join_forward(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool join_textblock_backward(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool join_textblock_forward(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_node_backward(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_node_forward(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool join_up(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool join_down(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool lift(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool wrap_in(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool set_block_type(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool wrap_in_named(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool set_block_type_named(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_mark_named(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool newline_in_code(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool exit_code(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool create_paragraph_near(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool lift_empty_block(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool split_block(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool split_block_keep_marks(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_parent_node(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_all(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_textblock_side(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool collapse_selection(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_mark(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool auto_join(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool move_caret(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool arrow(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool move_vertically(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool move_line_boundary(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool move_doc_boundary(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool add_cursor_vertical(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

// Tries commands in order until one applies; multi when all of them are. The list must outlive the command.
constexpr Command chain_commands(const Command* list, i32 count) {
  bool all_multi = count > 0;
  for (i32 i = 0; i < count; i++) all_multi = all_multi && list[i].multi;
  return Command{.run = cmd::chain, .a = count, .p = list, .multi = all_multi};
}
template<usize N> constexpr Command chain_commands(const Command (&list)[N]) { return chain_commands(list, (i32)N); }

// Deletes the selection (every part of a multi selection) if it is not empty.
constexpr Command delete_selection() { return Command{.run = cmd::delete_selection, .multi = true}; }
// Deletes one grapheme cluster or word before (dir -1) or after (dir 1) a cursor. An atomic inline
// node is deleted whole; reaching an inline node with editable content or an undeletable node
// selects it instead.
constexpr Command delete_char(i32 dir, StepUnit unit = StepUnit::Char, WordStyle style = kDefaultWordStyle) {
  return Command{.run = cmd::delete_char, .a = dir, .b = (i32)unit, .c = (i32)style};
}
// Deletes from a cursor to the start (dir -1) or end of its visual line (or textblock without layout).
constexpr Command delete_to_line_boundary(i32 dir, bool visual = true) {
  return Command{.run = cmd::delete_to_line_boundary, .a = dir, .b = visual};
}
// At the start of a textblock: join it with the block before, or lift it out of its parent.
constexpr Command join_backward() { return Command{.run = cmd::join_backward}; }
// At the end of a textblock: join the block after into it.
constexpr Command join_forward() { return Command{.run = cmd::join_forward}; }
// Joins the textblock at the cursor with the textblock before (after) it, however nested.
constexpr Command join_textblock_backward() { return Command{.run = cmd::join_textblock_backward}; }
constexpr Command join_textblock_forward() { return Command{.run = cmd::join_textblock_forward}; }
// At the start (end) of a textblock or in a gap, selects the selectable node before (after) it.
constexpr Command select_node_backward() { return Command{.run = cmd::select_node_backward}; }
constexpr Command select_node_forward() { return Command{.run = cmd::select_node_forward}; }
// Joins the selected block (or the closest joinable ancestor) with the block above (below).
constexpr Command join_up() { return Command{.run = cmd::join_up, .multi = true}; }
constexpr Command join_down() { return Command{.run = cmd::join_down, .multi = true}; }
// Lifts the selected blocks out of their parent (every part of a multi selection).
constexpr Command lift() { return Command{.run = cmd::lift, .multi = true}; }
// Wraps the selected blocks in a node of type (attrs must outlive the command).
constexpr Command wrap_in(const NodeType* type, const Attrs* attrs = nullptr) {
  return Command{.run = cmd::wrap_in, .p = type, .q = attrs, .multi = true};
}
// Turns the selected textblocks into type. Content of atomic nodes is left alone.
constexpr Command set_block_type(const NodeType* type, const Attrs* attrs = nullptr) {
  return Command{.run = cmd::set_block_type, .p = type, .q = attrs, .multi = true};
}
// wrap_in and set_block_type with the type given by name (default attrs), looked up in the state's
// schema when the command runs: for the static keymaps of plugins, written before their schema
// exists. They do not apply when the schema has no such type.
constexpr Command wrap_in(const char* type) { return Command{.run = cmd::wrap_in_named, .p = type, .multi = true}; }
constexpr Command set_block_type(const char* type) { return Command{.run = cmd::set_block_type_named, .p = type, .multi = true}; }
// The first textblock type without required attributes that a content match accepts.
const NodeType* default_block_at(const ContentMatch* match);
// In a code block, inserts a newline.
constexpr Command newline_in_code() { return Command{.run = cmd::newline_in_code}; }
// In a code block, creates a default block after it and moves the cursor there.
constexpr Command exit_code() { return Command{.run = cmd::exit_code}; }
// With a block selected (or a gap cursor), creates an empty paragraph before or after it.
constexpr Command create_paragraph_near() { return Command{.run = cmd::create_paragraph_near}; }
// In an empty nested block, splits its parent or lifts the block out.
constexpr Command lift_empty_block() { return Command{.run = cmd::lift_empty_block}; }
// Splits the parent block of the selection (Enter). At the end of a block the new block gets the
// default type (a heading continues as a paragraph). split_block_as lets a function pick the new
// block's type.
using SplitFn = bool (*)(const Node* node, bool at_end, const ResolvedPos& from, Wrapper* out);
struct SplitSpec {
  SplitFn fn;
};
constexpr Command split_block() { return Command{.run = cmd::split_block}; }
constexpr Command split_block_as(const SplitSpec* spec) { return Command{.run = cmd::split_block, .p = spec}; }
// Like split_block, but the new block keeps the marks active at the cursor.
constexpr Command split_block_keep_marks() { return Command{.run = cmd::split_block_keep_marks}; }
constexpr Command select_parent_node() { return Command{.run = cmd::select_parent_node}; }
constexpr Command select_all() { return Command{.run = cmd::select_all, .multi = true}; }
// Moves the cursor to the start (end) of its textblock.
constexpr Command select_textblock_start() { return Command{.run = cmd::select_textblock_side, .a = -1}; }
constexpr Command select_textblock_end() { return Command{.run = cmd::select_textblock_side, .a = 1}; }
// Leaves multi-cursor mode, keeping the primary selection (Escape).
constexpr Command collapse_selection() { return Command{.run = cmd::collapse_selection, .multi = true}; }
// Toggles a mark on the selection (every part). With only cursors, toggles the stored marks.
constexpr Command toggle_mark(const MarkType* type, const Attrs* attrs = nullptr, ToggleMarkOptions options = {}) {
  return Command{.run = cmd::toggle_mark,
                 .a = options.remove_when_present,
                 .b = options.enter_inline_atoms,
                 .c = options.include_whitespace,
                 .p = type,
                 .q = attrs,
                 .multi = true};
}
// toggle_mark with the mark type given by name (default attrs), looked up when the command runs.
constexpr Command toggle_mark(const char* type, ToggleMarkOptions options = {}) {
  return Command{.run = cmd::toggle_mark_named,
                 .a = options.remove_when_present,
                 .b = options.enter_inline_atoms,
                 .c = options.include_whitespace,
                 .p = type,
                 .multi = true};
}
// After command runs, joins adjacent joinable nodes of the same type in the changed ranges (two
// adjacent bullet lists become one).
constexpr Command auto_join(const AutoJoin* spec) { return Command{.run = cmd::auto_join, .p = spec, .multi = spec->command->multi}; }
// Moves the caret in logical direction dir by character or word (caret_move hooks may redirect it).
constexpr Command move_caret(i32 dir, StepUnit unit = StepUnit::Char, bool extend = false, WordStyle style = kDefaultWordStyle) {
  return Command{.run = cmd::move_caret, .a = dir, .b = (i32)unit | (extend ? 0x100 : 0), .c = (i32)style, .multi = true};
}
// ArrowLeft (side -1) / ArrowRight (side 1): move_caret with the direction flipped in right-to-left text.
constexpr Command arrow(i32 side, StepUnit unit = StepUnit::Char, bool extend = false, WordStyle style = kDefaultWordStyle) {
  return Command{.run = cmd::arrow, .a = side, .b = (i32)unit | (extend ? 0x100 : 0), .c = (i32)style, .multi = true};
}
// One line up or down without layout: same offset in the previous or next textblock.
Selection vertical_step(const Selection& sel, i32 dir, bool extend);
// ArrowUp/ArrowDown: uses the view's line layout when there is one.
constexpr Command move_vertically(i32 dir, bool extend = false) { return Command{.run = cmd::move_vertically, .a = dir, .b = extend, .multi = true}; }
// Home/End: to the start or end of the visual line (or the textblock without layout).
constexpr Command move_line_boundary(i32 dir, bool extend = false) {
  return Command{.run = cmd::move_line_boundary, .a = dir, .b = extend, .multi = true};
}
// To the start or end of the document. Leaves multi-cursor mode.
constexpr Command move_doc_boundary(i32 dir, bool extend = false) {
  return Command{.run = cmd::move_doc_boundary, .a = dir, .b = extend, .multi = true};
}
// Adds a cursor one line above (dir -1) or below the primary cursor and makes it primary.
constexpr Command add_cursor_vertical(i32 dir) { return Command{.run = cmd::add_cursor_vertical, .a = dir, .multi = true}; }

}  // namespace iw::model
