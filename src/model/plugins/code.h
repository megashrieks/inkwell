#pragma once
// Code blocks, state-level parts (port of inkwell-ts plugins/code-block): the code_block node with
// a language attribute, markdown fences ("```lang" and a space, or Enter on a "```lang" paragraph)
// and the editing keys inside code: Enter keeps the indentation (one level more after an opening
// bracket, or after ':' in Python), Tab and Shift-Tab indent and dedent the selected lines, Enter on
// two empty lines at the end (or Mod-Enter) leaves the block, Mod-a selects its content, Backspace
// in an empty block makes it a paragraph. Syntax highlighting (decorations) and the header with the
// language picker are view code.
#include "model/inputrules.h"

namespace iw::model {

struct CodeBlockOptions {
  i32 indent = 2;                     // indentation unit in spaces (1 to 16)
  const char* indent_text = nullptr;  // or this unit, such as "\t" (a static string)
  const char* default_language = nullptr;  // language of new code blocks (static); null: plain text
  bool exit_on_triple_enter = true;
};
// Keys (priority 110): Enter, Shift-Enter, Mod-Enter, Tab, Shift-Tab, Backspace, Mod-a, ArrowDown
// (at the end of a last code block: a paragraph below) and Mod-Alt-c (toggle).
PluginRef code_block_plugin(const CodeBlockOptions& options = {});

// The canonical language id for a name or alias, case-insensitive ("js" and "JSX" are
// "javascript", "txt" is "plain"); unknown names map to themselves, lowercased; empty is "plain".
// "tsx" stays "tsx": it lexes with tags (syntax::Lang::Tsx) and "typescript" does not.
String normalize_language(Str name);
// The language attribute value for a name: null for empty and plain text, else the canonical id.
Value language_attr(Str language);
// Whether the selection is inside one code block.
bool in_code(const EditorState& state);

namespace cmd {
bool set_code_block(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_code_block(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool set_code_language(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool code_newline(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool exit_on_triple_enter(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool indent_code(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool dedent_code(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool clear_empty_code(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool select_code_content(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool exit_code_at_end(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool fence_on_enter(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool code_enter(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

// Command parameters (language names, indentation units) are static strings.

// Turns the selected textblocks into a code block; several sibling textblocks become one block,
// one line each.
constexpr Command set_code_block(const char* language = nullptr) { return Command{.run = cmd::set_code_block, .p = language}; }
// Turns a code block back into paragraphs (one per line, the caret on the same line and column),
// or makes one.
constexpr Command toggle_code_block(const char* language = nullptr) { return Command{.run = cmd::toggle_code_block, .p = language}; }
constexpr Command set_code_language(const char* language) { return Command{.run = cmd::set_code_language, .p = language}; }
// The same with any language name (a picker).
bool set_code_language(const EditorState& state, const DispatchFn* dispatch, Str language);
// A newline keeping the line's indentation (one unit more after an opening bracket, and the
// closing bracket on its own line when it follows the caret).
constexpr Command code_newline(const char* unit = "  ") { return Command{.run = cmd::code_newline, .p = unit}; }
// Enter on two empty lines at the end of a code block: drops them and continues in a paragraph below.
constexpr Command exit_on_triple_enter() { return Command{.run = cmd::exit_on_triple_enter}; }
// Tab: indents every selected line, or inserts one unit at a caret.
constexpr Command indent_code(const char* unit = "  ") { return Command{.run = cmd::indent_code, .p = unit}; }
// Shift-Tab: removes one unit (or a tab) from the start of every selected line.
constexpr Command dedent_code(const char* unit = "  ") { return Command{.run = cmd::dedent_code, .p = unit}; }
// Backspace at the start of an empty code block makes it a paragraph.
constexpr Command clear_empty_code() { return Command{.run = cmd::clear_empty_code}; }
// Mod-a in a code block selects its content first.
constexpr Command select_code_content() { return Command{.run = cmd::select_code_content}; }
// ArrowDown at the end of the document's last block when it is code: a paragraph below.
constexpr Command exit_code_at_end() { return Command{.run = cmd::exit_code_at_end}; }
// Enter on a paragraph that is exactly "```" or "```lang" makes it a code block.
constexpr Command fence_on_enter() { return Command{.run = cmd::fence_on_enter}; }
// The plugin's Enter: fence_on_enter, then exit_on_triple_enter (when enabled), then code_newline.
constexpr Command code_enter(const char* unit = "  ", bool exit_on_triple = true) {
  return Command{.run = cmd::code_enter, .a = exit_on_triple, .p = unit};
}

}  // namespace iw::model
