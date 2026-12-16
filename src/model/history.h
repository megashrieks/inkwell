#pragma once
// Undo history.
//
// Each change is stored as its inverted steps. Changes that should not be undone (remote edits,
// programmatic updates with kMetaAddToHistory false) are stored as position maps only, and undo
// maps the inverted steps through them, so undo only ever reverts the local user's own changes.
// Consecutive changes are grouped into one undo event when they are close in time (Transaction::time,
// stamped by the view) and adjacent in the document; an IME composition (kMetaComposition) is
// always one event.
//
// Memory: an undo step costs one 48-byte entry plus its inverted step (which shares the removed
// content with the old document). The undo and redo stacks of successive states share an
// append-only entry buffer and keep their newest entry inline, so typing (which merges each
// keystroke into the newest entry) neither copies the history nor grows it.
#include "model/keymap.h"

namespace iw::model {

struct HistoryOptions {
  u32 depth = 100;            // undo events kept
  u32 new_group_delay = 500;  // ms: changes further apart start a new undo event
};

// The history plugin's key (state field and plugin lookup).
extern const PluginKey kHistoryKey;

// The history plugin with its keymap (Mod-z undo, Mod-Shift-z and Mod-y redo).
PluginRef history_plugin(const HistoryOptions& options = {});

namespace cmd {
bool history(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}
// Undo restores every cursor of a multi selection itself, so these never run once per cursor.
constexpr Command undo() { return Command{.run = cmd::history, .a = 0, .multi = true}; }
constexpr Command redo() { return Command{.run = cmd::history, .a = 1, .multi = true}; }

// Makes the next change start a new undo event.
Transaction& close_history(Transaction& tr);
// Undo (redo) events available.
u32 undo_depth(const EditorState& state);
u32 redo_depth(const EditorState& state);

struct HistoryMemory {
  u64 items = 0;        // entries (steps and maps) in the undo and redo stacks
  u64 item_bytes = 0;   // their storage (buffers count their capacity)
  u64 step_bytes = 0;   // inverted step objects (not the document content they share)
};
// Memory held by the history of a state (benchmarks).
HistoryMemory history_memory(const EditorState& state);

}  // namespace iw::model
