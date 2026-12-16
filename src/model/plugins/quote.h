#pragma once
// Blockquotes and horizontal rules, state-level parts (port of inkwell-ts plugins/quote-divider).
// "> " starts a quote and Mod-Shift-b toggles one; "---", "*** " or "___ " at the start of a
// paragraph puts a rule before it, the caret staying in the paragraph.
#include "model/inputrules.h"

namespace iw::model {

struct QuoteDividerOptions {
  bool blockquote = true;
  bool horizontal_rule = true;
};
PluginRef blockquote_plugin();
PluginRef horizontal_rule_plugin();
// Both, as one plugin.
PluginRef quote_divider_plugin(const QuoteDividerOptions& options = {});

namespace cmd {
bool toggle_blockquote_inner(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool insert_horizontal_rule(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

bool is_blockquote_pair(const Node* before, const Node* after);
inline constexpr Command kToggleBlockquoteInner = {.run = cmd::toggle_blockquote_inner};
inline constexpr AutoJoin kToggleBlockquoteJoin = {&kToggleBlockquoteInner, is_blockquote_pair};
// Wraps the selected blocks in a blockquote, or lifts them out of the quote they are in. Adjacent
// quotes join.
constexpr Command toggle_blockquote() { return auto_join(&kToggleBlockquoteJoin); }
// Inserts a horizontal rule. In a textblock it goes before it (caret at the start), after it (at
// the end) or between its halves; the caret always ends up in the textblock after the rule.
constexpr Command insert_horizontal_rule() { return Command{.run = cmd::insert_horizontal_rule}; }

}  // namespace iw::model
