#pragma once
// Lists, state-level parts (port of inkwell-ts plugins/lists): bullet, ordered and task
// lists (bullet_list, ordered_list and task_list holding list_item or task_item nodes), with
// nesting (Tab, Shift-Tab), Enter and Backspace behavior in items, list toggling and conversion,
// task checking and the markdown shortcuts "- ", "1. " and "[ ] ". Adjacent lists of the same kind
// join, whether made by a shortcut or a command. The checkbox is view code.
#include "model/inputrules.h"

namespace iw::model {

struct ListsOptions {
  bool tasks = true;        // task_list and task_item
  bool input_rules = true;  // markdown shortcuts
};
// Keys: Enter splits an item (lifts an empty one), Backspace at an item's start lifts or joins it,
// Tab and Shift-Tab sink and lift items (swallowed inside lists), Mod-Shift-8/7/9 toggle bullet,
// ordered and task lists, Mod-Enter toggles task items.
PluginRef lists_plugin(const ListsOptions& options = {});

bool is_list(const Node* node);
bool is_list_item(const Node* node);
// The item type a list type holds (task_item for task lists, else list_item); null when the schema lacks it.
const NodeType* item_type_for(const NodeType* list_type);
// Whether the selection head is inside a list item.
bool in_list_item(const EditorState& state);
// Wraps the selected blocks in a list (attrs null: defaults). At the top of a list item, the blocks
// go into a nested list in the item before.
bool wrap_in_list(const EditorState& state, const DispatchFn* dispatch, const NodeType* list_type, const Attrs* attrs = nullptr);

namespace cmd {
bool wrap_in_list(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_list(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool split_list_item(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool lift_list_item(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool sink_list_item(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool lift_empty_list_item(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool backspace_list_item(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_task_checked(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool tab_in_list(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

// wrap_in_list with the list type by name (a static string).
constexpr Command wrap_in_list(const char* list_type) { return Command{.run = cmd::wrap_in_list, .p = list_type}; }
// Toggles a list kind: wraps the selection in a list, converts the list around it to this kind, or
// lifts the items out when already in this kind of list. Adjacent lists join afterwards.
constexpr Command toggle_list(const char* list_type, const Attrs* attrs = nullptr) {
  return Command{.run = cmd::toggle_list, .p = list_type, .q = attrs};
}
constexpr Command toggle_bullet_list() { return toggle_list("bullet_list"); }
constexpr Command toggle_ordered_list() { return toggle_list("ordered_list"); }
constexpr Command toggle_task_list() { return toggle_list("task_list"); }
// Splits the item at the cursor (Enter). Fails in an empty last item of a top-level list, so the
// next command can lift it out. New task items start unchecked.
constexpr Command split_list_item() { return Command{.run = cmd::split_list_item}; }
// Lifts the selected items out of their list (Shift-Tab): into the outer list, or out of lists.
constexpr Command lift_list_item() { return Command{.run = cmd::lift_list_item}; }
// Nests the selected items into the item before them (Tab).
constexpr Command sink_list_item() { return Command{.run = cmd::sink_list_item}; }
// Enter in an empty item: lifts it.
constexpr Command lift_empty_list_item() { return Command{.run = cmd::lift_empty_list_item}; }
// Backspace at the start of an item: the first item of a list is lifted, others join the item before.
constexpr Command backspace_list_item() { return Command{.run = cmd::backspace_list_item}; }
// Toggles the checked state of the task items around every cursor and in every selected range
// (all to the opposite of the first one).
constexpr Command toggle_task_checked() { return Command{.run = cmd::toggle_task_checked, .multi = true}; }
// Tab (dir 1) sinks, Shift-Tab (dir -1) lifts the item; inside a list the key is swallowed either way.
constexpr Command tab_in_list(i32 dir) { return Command{.run = cmd::tab_in_list, .a = dir}; }

}  // namespace iw::model
