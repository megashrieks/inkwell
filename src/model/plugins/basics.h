#pragma once
// The basic plugins, state-level parts (port of inkwell-ts plugins/blocks, marks, mention, images
// and md-shortcuts): their schema, commands, keymaps and input rules. Views, menus and uploads
// belong to the editor view.
#include "model/inputrules.h"
#include "model/plugins/suggest.h"

namespace iw::model {

// ---------------------------------------------------------------------------------------------
// Blocks: doc, paragraph, heading, text and hard_break. A schema needs exactly one plugin that
// provides doc and text.

struct BlocksOptions {
  Slice<const i32> heading_levels;  // allowed heading levels; empty: 1 to 6
  bool base_keymap = true;          // bundle the platform base keymap (editing and navigation)
};
// Keys: Shift-Enter hard break (or leaves a code block), Mod-Alt-0 paragraph, Mod-Alt-<level>
// toggles a heading. Rule: "## " makes a level 2 heading.
PluginRef blocks_plugin(const BlocksOptions& options = {});

namespace cmd {
bool insert_hard_break_node(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool set_heading(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool toggle_heading(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

inline constexpr Command kHardBreakChain[] = {exit_code(), Command{.run = cmd::insert_hard_break_node}};
// Shift-Enter: leaves a code block, or replaces the selection with a hard break.
constexpr Command insert_hard_break() { return chain_commands(kHardBreakChain); }
constexpr Command set_paragraph() { return set_block_type("paragraph"); }
constexpr Command set_heading(i32 level) { return Command{.run = cmd::set_heading, .a = level, .multi = true}; }
// A heading of this level, or back to a paragraph when the selection starts in one.
constexpr Command toggle_heading(i32 level) { return Command{.run = cmd::toggle_heading, .a = level}; }

// ---------------------------------------------------------------------------------------------
// Marks: strong, em, underline, strike, code, highlight, subscript and superscript, with their
// keys (Mod-b, Mod-i, Mod-u, Mod-Shift-s, Mod-e and Mod-`, Mod-Shift-h, Mod-, and Mod-.) and
// markdown rules (**strong**, __strong__, *em*, _em_, ~~strike~~, `code`, ==highlight==).

struct MarksOptions {
  Slice<const Str> marks;  // marks to include; empty: all
};
PluginRef marks_plugin(const MarksOptions& options = {});

// ---------------------------------------------------------------------------------------------
// Mentions: the inline atomic mention node (id, label, char, kind) and, per trigger ("@" people,
// "#" tags), a suggest plugin tracking the trigger and query typed before the caret. The menu that
// lists the host app's items is view code; choosing one calls choose_mention (or insert_mention).

struct MentionTrigger {
  Str trigger = "@";          // character(s) that start a mention (copied)
  Str kind;                   // the nodes' kind attribute ("user", "tag"); empty: the trigger
  bool allow_spaces = false;  // spaces in the query (full names)
  i32 max_query = 40;
};
struct MentionOptions {
  Slice<const MentionTrigger> triggers;  // none: only the node type
  Str suffix = " ";                      // inserted after a mention (copied)
};
PluginRef mention_plugin(const MentionOptions& options = {});
extern const PluginKey kMentionKey;
// Whether a textblock can hold mentions (inline content, not code, mention allowed).
bool can_hold_mention(const Node* parent);
// Replaces [from, to) (default: the selection) with a mention (attrs: id, label, char, kind) followed by suffix, unless the
// suffix is a space and one already follows. The caret goes after both. False when the position
// cannot hold a mention.
bool insert_mention(const EditorState& state, const DispatchFn* dispatch, Slice<const AttrInit> attrs, i32 from = -1, i32 to = -1,
                    Str suffix = " ");
// The suggest plugin of a mention trigger ("@"), or null (dismiss_suggestion and close_suggestion
// take it; suggest_state(state, plugin)->open() tells whether its menu shows).
const Plugin* mention_suggest_plugin(const EditorState& state, Str trigger);
// Replaces the open match of trigger with a mention of the chosen item (char and kind from the
// trigger) and the plugin's suffix. False when no match of trigger is open.
bool choose_mention(const EditorState& state, const DispatchFn* dispatch, Str trigger, Str id, Str label);

// ---------------------------------------------------------------------------------------------
// Images and attachments: the image (src, alt, title, width, align, id) and attachment (href,
// name, size, mime, id) block atoms, and inserting them: commands, pasted image URLs and
// placeholders for pasted or dropped files. Uploading, node views and reading the clipboard are
// view code: the view's upload store sets src (href) on the placeholders, found by id
// (find_attachments), when an upload finishes.

struct ImagesOptions {
  Str default_align = "center";  // align of new images: "left", "center" or "right"
  // Accepted files: MIME types ("image/png"), wildcards ("image/*") or extensions (".pdf");
  // empty: every file. Copied.
  Slice<const Str> accept;
  i64 max_size = -1;        // largest accepted file in bytes; negative: no limit
  bool attachments = true;  // files that are not images become attachment cards
};
PluginRef images_plugin(const ImagesOptions& options = {});
extern const PluginKey kImagesKey;
// Replaces the selection with an image.
bool insert_image(const EditorState& state, const DispatchFn* dispatch, Slice<const AttrInit> attrs);
// Changes attributes of the selected image or attachment (unknown names are ignored).
bool set_image_attrs(const EditorState& state, const DispatchFn* dispatch, Slice<const AttrInit> attrs);
// Sets the attributes of the node at pos that its type knows and that differ.
void set_known_attrs(Transaction& tr, i32 pos, const Node* node, Slice<const AttrInit> attrs);
// The image and attachment nodes with this id attribute, as positions.
void find_attachments(const Node* doc, Str id, Array<i32>& out);
// Whether text is the URL of an image: http(s) with an image extension (.png, .jpg, .svg...)
// before the end, a query or a fragment, or a base64 data URL of an image.
bool is_image_url(Str text);
// Pasted text that is an image URL (outside code) becomes an image over the selection. html_text:
// the text of the clipboard's HTML, null when there is none (a copied link whose text is something
// else stays a link). Fills out (marked as a paste) and returns true when it applies.
bool image_on_paste(const EditorState& state, Str text, const Str* html_text, Transaction* out);

// A file pasted or dropped into the editor.
struct FileInfo {
  Str name;  // "photo.png"
  Str mime;  // "image/png"; may be empty
  i64 size = 0;
  Str id;  // the id the view's upload store tracks the upload by
};
enum class FileUse : u8 { Image, Attachment, RejectedType, RejectedSize };
// How the images plugin takes a file: an image (image/* types), an attachment card, or rejected
// (a type ImagesOptions::accept does not list, larger than max_size, or attachments are off).
FileUse classify_file(const EditorState& state, const FileInfo& file);
// Placeholders for files while they upload: images (alt from the file name) and attachment cards
// (name, size, mime), each with the file's id. Inserted at pos (moved to where they fit; a single
// one is then selected) or, with pos < 0, over the selection (with a fresh textblock after them
// when they end their parent, so the next paste does not replace them). Rejected files are left
// out; false when none is accepted. ui_event: a static string, "paste" or "drop".
bool insert_files(const EditorState& state, Slice<const FileInfo> files, i32 pos, const char* ui_event, Transaction* out);

// ---------------------------------------------------------------------------------------------
// Markdown shortcuts: runs the input rules every plugin contributes, plus typography; Backspace
// right after a shortcut fired reverts it to the typed text.

struct MarkdownShortcutsOptions {
  bool typography = true;     // "..." to an ellipsis, "->" to an arrow, "(c)" to a copyright sign...
  bool smart_quotes = false;  // curly quotes
  Slice<const InputRuleRef> rules;  // extra rules, tried before the contributed ones
};
PluginRef markdown_shortcuts_plugin(const MarkdownShortcutsOptions& options = {});

}  // namespace iw::model
