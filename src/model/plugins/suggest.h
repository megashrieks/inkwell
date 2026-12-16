#pragma once
// Trigger suggestions, state-level part (port of the plugin state of inkwell-ts @inkwell/ui
// suggest.ts): a trigger ("@", "#", "/") and the query typed after it, right before the caret, kept
// in plugin state so other plugins and the view can read it and so it survives undo. The menu that
// lists and chooses items is view code: it shows the open match of each suggest plugin and, when an
// item is chosen, replaces the match's range [from, to) with it (insert_mention for mentions).
#include "model/commands.h"

namespace iw::model {

// Whether a match may start at [from, to). data: SuggestOptions::data.
using SuggestAllowFn = bool (*)(const EditorState& state, i32 from, i32 to, const void* data);

struct SuggestOptions {
  Str trigger = "@";           // one or more characters (copied)
  Str name = "suggest";        // plugin name (copied)
  bool allow_spaces = false;   // spaces inside the query (full names), never leading or doubled
  bool start_of_line = false;  // only at the start of a textblock; else the character before the
                               // trigger is whitespace or opening punctuation ( [ { " ' (or none)
  i32 max_query = 40;          // longest query in characters (code points)
  SuggestAllowFn allow = nullptr;  // default: not inside code marks
  const void* data = nullptr;
};

// The match of a suggest plugin.
struct SuggestState : RcObject {
  bool active = false;   // a trigger and query end at the caret
  i32 from = 0, to = 0;  // the trigger and the query: what choosing an item replaces
  String query;          // the text after the trigger
  i32 dismissed = -1;    // the menu was dismissed for the match starting here (until the caret leaves it)
  bool open() const { return active && dismissed < 0; }
};

// A plugin keeping the suggestion state of one trigger (in editable views only).
PluginRef suggest_plugin(const SuggestOptions& options);
// The state of a suggest plugin in a state, or null when the plugin is not active.
const SuggestState* suggest_state(const EditorState& state, const Plugin* plugin);
// The match for the state's selection (what the plugin state holds): a single empty selection in
// inline content outside code, the trigger after an allowed character, the query after it.
bool find_suggest_match(const EditorState& state, const SuggestOptions& options, i32* from, String* query);

namespace cmd {
bool suggest_meta(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}
// The menu's Escape: dismisses the open match of plugin until the caret leaves it. False when no
// match is open.
constexpr Command dismiss_suggestion(const Plugin* plugin) { return Command{.run = cmd::suggest_meta, .a = 1, .p = plugin}; }
// Closes the match of plugin (another menu took over); it opens again as the query changes.
constexpr Command close_suggestion(const Plugin* plugin) { return Command{.run = cmd::suggest_meta, .a = 2, .p = plugin}; }

}  // namespace iw::model
