#pragma once
// Links, state-level parts (port of inkwell-ts plugins/links): the link mark with sanitized hrefs,
// link commands, autolinking of typed URLs (after a space, Enter or closing punctuation), the
// [text](url) markdown shortcut, linking a selection by pasting a URL, and the link editor's state
// (the range it edits). The editor and preview popovers and click handling are view code.
#include "model/inputrules.h"

namespace iw::model {

// ---------------------------------------------------------------------------------------------
// URL helpers. Lengths are in code points where inkwell-ts counts UTF-16 units.

// The scheme of a URL, lowercased ("https"); empty for relative URLs. Control characters and
// spaces are ignored, as browsers do.
String url_scheme(Str href);
// The href if it is safe to put in a document (true, trimmed into out), else false. Blocks
// javascript:, vbscript:, file: and data: URLs other than raster images; other schemes must be in
// protocols (http, https, mailto, tel, sms and ftp are always allowed). Relative URLs pass.
bool sanitize_href(Str href, Slice<const Str> protocols, String* out);
// What a user typed into a link field, as an href: "example.com" gets https://, "a@b.co" mailto:.
String normalize_href(Str input);
// The word without the punctuation that ends a sentence rather than the URL ("example.com." or
// "(example.com)").
Str trim_url(Str word);
// The href a URL-like word (already trimmed) should link to: http(s) and ftp URLs with a dotted
// host (or localhost), www. hosts, bare domains with a common TLD, mailto: URLs and email
// addresses. False for anything else.
bool autolink_href(Str word, String* out);
// A URL shortened for display: no scheme, www. or trailing slash, an ellipsis in the middle when
// longer than max.
String display_url(Str href, i32 max = 48);

// ---------------------------------------------------------------------------------------------
// Plugin

struct LinksOptions {
  Slice<const Str> protocols;  // extra URL schemes to allow ("obsidian"); the plugin copies them
  bool autolink = true;        // link URLs as they are typed
  bool link_on_paste = true;   // link_on_paste applies
};
// Keys (priority 150): Mod-k opens the link editor; Enter links the URL before the caret (and goes
// on to split the block).
PluginRef links_plugin(const LinksOptions& options = {});
extern const PluginKey kLinksKey;

// The link editor's state: the range it edits, if open (set through open_link_editor, mapped
// through changes).
struct LinkState : RcObject {
  bool editing = false;
  i32 from = 0, to = 0;
};
// The link state of a state with the links plugin, else null.
const LinkState* link_state(const EditorState& state);

struct LinkRange {
  i32 from = 0, to = 0;
  MarkRef mark;
};
// The whole link (adjacent text with the same link mark) at a position: the node after it, else
// the node before.
bool link_range_at(const EditorState& state, i32 pos, LinkRange* out);
// The link the caret is inside (by the marks typed text would get there).
bool link_at_caret(const EditorState& state, LinkRange* out);
// The first link mark in the selection (or at the caret), or null.
const Mark* active_link(const EditorState& state);

struct LinkAttrs {
  Str href;
  Str title;   // empty: none
  Str target;  // empty: none
};
// Links the selection (or updates the link at the caret). Fails for unsafe hrefs.
bool set_link(const EditorState& state, const DispatchFn* dispatch, const LinkAttrs& attrs);
// Unlinks when the selection has a link, else links it.
bool toggle_link(const EditorState& state, const DispatchFn* dispatch, const LinkAttrs& attrs);
// Pasting text: a URL over selected text (in one textblock) links it; a bare URL at a caret is
// inserted linked. Fills out (marked as a paste) and returns true when it applies.
bool link_on_paste(const EditorState& state, Str text, Transaction* out);
// The link to add for the URL-like word that ends at end (in its textblock): [from, to) and href.
// False when there is none, it is in code, or the user's own link covers it.
bool url_before(const EditorState& state, i32 end, i32* from, i32* to, String* href);

namespace cmd {
bool unset_link(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool open_link_editor(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool close_link_editor(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
bool autolink_before_caret(const Command&, const EditorState&, const DispatchFn*, ViewLike*);
}  // namespace cmd

// Removes links from the selection, or the whole link at the caret.
constexpr Command unset_link() { return Command{.run = cmd::unset_link}; }
// Opens the link editor for the selection, the link at the caret, or the caret.
constexpr Command open_link_editor() { return Command{.run = cmd::open_link_editor}; }
constexpr Command close_link_editor() { return Command{.run = cmd::close_link_editor}; }
// Links the URL-like word before the caret, then fails so the key goes on (Enter splits the block).
constexpr Command autolink_before_caret() { return Command{.run = cmd::autolink_before_caret}; }

}  // namespace iw::model
