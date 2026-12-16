#pragma once
// Toggle blocks and callouts, state-level parts (port of inkwell-ts plugins/toggle-callout).
//
// A toggle holds a summary line and a body of blocks; while closed, the selection never rests in
// its body (an appended transaction moves an end that lands there to the summary end, or past the
// toggle when moving forward). Keys: Enter in the summary opens the toggle and continues in a new
// first body paragraph (an empty toggle turns back into a paragraph), Backspace at the summary start
// unwraps it, Mod-Enter in the summary opens or closes it; while closed, Backspace after the toggle
// and Delete at the summary end work on the summary line, never on the hidden body. ">> " at the
// start of a paragraph makes a toggle.
//
// A callout wraps blocks, with a variant (info, warning, success, error, note) and an optional icon
// (an emoji). ":::info " (or an alias such as tip or danger) and the GitHub alert syntax "> [!NOTE] "
// make one. The chevron and icon buttons are view code (they run toggle_open and cycle_callout).
#include "model/inputrules.h"

namespace iw::model {

struct ToggleOptions {
  bool input_rules = true;  // ">> "
};
struct CalloutOptions {
  bool input_rules = true;              // ":::info ", "> [!note] "
  const char* default_variant = "info";  // variant of callouts created without one (a static string)
};
struct ToggleCalloutOptions {
  bool toggle = true;
  ToggleOptions toggle_options;
  bool callout = true;
  CalloutOptions callout_options;
};
PluginRef toggle_plugin(const ToggleOptions& options = {});
PluginRef callout_plugin(const CalloutOptions& options = {});
// Both, as one plugin.
PluginRef toggle_callout_plugin(const ToggleCalloutOptions& options = {});

// Depth of the outermost closed toggle whose body contains pos, or -1 when pos is visible.
i32 hidden_toggle_depth(const ResolvedPos& pos);
// The selection with any end inside a closed toggle body moved out (forward when the head moved
// forward from prev_head), or a null selection when it is visible.
Selection visible_selection(const EditorState& state, i32 prev_head);

namespace cmd {
bool toggle_open(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool insert_toggle(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool unwrap_toggle(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool enter_in_summary(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool backspace_in_summary(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool backspace_after_closed_toggle(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool delete_at_closed_summary_end(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_from_summary(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool set_callout(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool unset_callout(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool cycle_callout(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

// Opens or closes the toggle at pos (-1: the innermost toggle around the selection head).
constexpr Command toggle_open(i32 pos = -1) { return Command{.run = cmd::toggle_open, .a = pos}; }
// Turns the textblock at the selection into a toggle whose summary is its content (caret kept), or
// inserts an empty toggle. New toggles get an empty body paragraph.
constexpr Command insert_toggle(bool open = true) { return Command{.run = cmd::insert_toggle, .a = open}; }
// Replaces the toggle at pos (-1: around the head) with a paragraph holding its summary, followed
// by its body blocks.
constexpr Command unwrap_toggle(i32 pos = -1) { return Command{.run = cmd::unwrap_toggle, .a = pos}; }
// Enter in a toggle summary: opens the toggle and continues in a new first body paragraph (the text
// after the caret moves along); in an empty toggle, unwraps it.
constexpr Command enter_in_summary() { return Command{.run = cmd::enter_in_summary}; }
// Backspace at the start of a summary unwraps the toggle.
constexpr Command backspace_in_summary() { return Command{.run = cmd::backspace_in_summary}; }
// Backspace at the start of a textblock right after a closed toggle joins it to the summary.
constexpr Command backspace_after_closed_toggle() { return Command{.run = cmd::backspace_after_closed_toggle}; }
// Delete at the end of a closed toggle's summary joins the next visible textblock (or selects the
// next selectable node), never the hidden body.
constexpr Command delete_at_closed_summary_end() { return Command{.run = cmd::delete_at_closed_summary_end}; }
// Mod-Enter in a summary opens or closes its toggle.
constexpr Command toggle_from_summary() { return Command{.run = cmd::toggle_from_summary}; }

// The canonical callout variant for a name or alias (GitHub alert names included), or empty.
Str callout_variant(Str name);
// Wraps the selected blocks in a callout, or changes the variant of the callout around the
// selection. icon: null keeps it, "" removes it, else an emoji (static strings).
constexpr Command set_callout(const char* variant = "info", const char* icon = nullptr) {
  return Command{.run = cmd::set_callout, .p = variant, .q = icon};
}
// Removes the callout around the selection, keeping its content.
constexpr Command unset_callout() { return Command{.run = cmd::unset_callout}; }
// Cycles the variant of the callout at pos (backwards with dir -1).
constexpr Command cycle_callout(i32 pos, i32 dir = 1) { return Command{.run = cmd::cycle_callout, .a = pos, .b = dir}; }

}  // namespace iw::model
