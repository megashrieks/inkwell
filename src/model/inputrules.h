#pragma once
// Input rules: patterns matched against the text before the cursor as the user types, which then
// transform the document ("# " makes a heading, "**bold**" makes bold text). A rule sees the text
// before the cursor with the typed text appended; inline nodes count as one kObjectChar byte per
// position, so match offsets map directly to document positions. Patterns are JavaScript-style
// regular expressions (see regex.h) that end with '$'.
#include "model/commands.h"
#include "model/regex.h"

namespace iw::model {

struct InputRule;
using InputRuleRef = Ref<const InputRule>;

// Fills out with the transaction for a match covering document positions [start, end) (end is
// where the typed text goes; text is the matched string, m the match in it). False skips the rule.
using InputRuleHandler = bool (*)(const InputRule* rule, const EditorState& state, Str text, const RegexMatch& m, i32 start,
                                  i32 end, Transaction* out);
// Attributes from a match (the heading level from the number of hashes). Null: the defaults.
using RuleAttrsFn = AttrsRef (*)(const InputRule* rule, const NodeType* type, Str text, const RegexMatch& m);
// Wrapping rules: whether to join with the node of the same type before (continue the list above).
using RuleJoinFn = bool (*)(const InputRule* rule, Str text, const RegexMatch& m, const Node* before);

enum class InCode : u8 {
  No,    // never inside code blocks (default)
  Also,  // inside code blocks too
  Only,  // only inside code blocks
};

struct InputRuleOptions {
  bool undoable = true;      // Backspace right after the rule fired (undo_input_rule) reverts it
  InCode in_code = InCode::No;
  bool in_code_mark = true;  // applies inside code marks
};

struct InputRule {
  mutable u32 rc = 1;
  Regex* re = nullptr;
  InputRuleHandler handler = nullptr;
  String replacement;  // string rules
  String type_name;    // node or mark type of the built-in rule kinds
  RuleAttrsFn attrs = nullptr;
  RuleJoinFn join = nullptr;
  InputRuleOptions options;
  const void* data = nullptr;  // for custom handlers and attrs functions
};
void retain(const InputRule* r);
void release(const InputRule* r);

// A rule replacing the matched text with replacement. When the pattern has a capture group, only
// the group's text is replaced (the rest of the match is kept). Patterns are code: invalid ones panic.
InputRuleRef input_rule(Str pattern, Str replacement, Str flags = Str(), const InputRuleOptions& options = {});
InputRuleRef input_rule(Str pattern, InputRuleHandler handler, const void* data = nullptr, Str flags = Str(),
                        const InputRuleOptions& options = {});
// Wraps the textblock in a node of type when the pattern is typed at its start ("> " makes a
// blockquote, "1. " an ordered list); join decides whether to continue a node of the same type above.
InputRuleRef wrapping_input_rule(Str pattern, Str type, RuleAttrsFn attrs = nullptr, RuleJoinFn join = nullptr,
                                 const void* data = nullptr);
// Changes the textblock's type when the pattern is typed at its start ("## " makes a heading).
InputRuleRef textblock_type_input_rule(Str pattern, Str type, RuleAttrsFn attrs = nullptr, const void* data = nullptr);
// Applies a mark to the text between delimiters ("**bold**", "`code`"). The last capture group is
// the text that gets the mark; the rest of the match is removed. Does not apply inside code marks.
InputRuleRef mark_input_rule(Str pattern, Str mark, RuleAttrsFn attrs = nullptr, Str flags = Str(), const void* data = nullptr);

struct InputRulesOptions {
  Slice<const InputRuleRef> rules;  // tried in order; the first match wins
  i32 priority = 100;
  // Also run the rules other plugins contribute through props.input_rules (after rules).
  bool collect = false;
};
// A plugin that applies input rules to typed text (through handle_text_input).
PluginRef input_rules_plugin(const InputRulesOptions& options);

// Input rules a plugin contributes through props.input_rules and owns (part of its data).
struct OwnedRules {
  Array<InputRuleRef> refs;
  Array<const InputRule*> ptrs;
  // Takes the rules and points spec.props.input_rules at them.
  void contribute(PluginSpec& spec, Slice<const InputRuleRef> rules);
};
// Makes spec contribute rules it owns as its data (spec.data and spec.destroy_data must be unused).
void contribute_input_rules(PluginSpec& spec, Slice<const InputRuleRef> rules);

namespace cmd {
bool undo_input_rule(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}
// Reverts the input rule that just fired, leaving the typed text (bind it to Backspace above the base keymap).
constexpr Command undo_input_rule() { return Command{.run = cmd::undo_input_rule}; }

}  // namespace iw::model
