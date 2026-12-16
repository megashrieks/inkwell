#pragma once
// Text input: editing in Input and TextArea elements as the default actions of the events they
// get, the way browsers do it, how they show (value, placeholder, selection, caret, input method
// preedit), and the platform plumbing (input methods, clipboard). The runtime owns one TextInput
// per document (Runtime::text_input) and calls the hooks below; AppWindow wires the platform
// services (TextInputHost), the testing toolkit installs recording ones.
//
// Each control has a TextField (Element::text_field): its value with selection and undo history
// (ui/text_edit.h, the reusable editable-text core) and what it shows laid out as a text block
// (text/text_block.h: a TextLayout per paragraph, so an edit re-shapes the paragraph it touches).
// The element's text stays the value: edits write it with Ui::set_element_text, so controlled
// inputs work like React's (the owner renders again; the field notices through
// UiOptions::text_changed: the value from before the last edit put back rejected it, and the edit
// rolls back with its history and selection; any other value, like an edit the owner transformed,
// clears the history and keeps the caret where the edit left it).
//
// Data flow of a keystroke: platform event -> events_handle (DOM dispatch: KeyDown and Text
// handlers may prevent_default) -> text_input_event (the default action: the edit, the paragraph
// re-shaped, the element's text written, Input dispatched, the changed lines and the caret
// damaged) -> frame (no style or layout work unless the control sizes to its content or its text
// height changed; paint redraws the damage only).
//
// Behavior, per the platform's conventions (macOS: Option for words, Cmd for lines, the document
// and shortcuts, the Emacs keys of Cocoa text views; elsewhere Ctrl):
// - Pointer: a press places the caret (Shift extends the selection), a double click selects a word
//   (on Windows with the spaces after it), a triple click the paragraph (inputs: everything);
//   dragging extends by the unit of the press (the pointer is captured: events capture it on press)
//   and scrolls the control while the pointer is past its edge. Linux: a pointer selection goes to
//   the PRIMARY selection, a middle click pastes it.
// - Keys: arrows by grapheme cluster (collapsing a selection to its edge), words, line start and
//   end, up and down keeping the goal column, page up and down (text areas), paragraphs (macOS
//   Option+Up/Down), the start and end of the text; Shift extends. Backspace deletes a code point
//   (an accent, part of an Indic cluster) but emoji sequences, flags and keycaps whole, like the
//   platforms (text::backspace_prev); Delete a cluster; word and line deletes. Select all, cut, copy,
//   paste (plain text), undo and redo (typing coalesced). Enter inserts a line break in a text area;
//   in an input it commits the value (Change) and submits the form (implicit submission: the form's
//   default button is clicked, else Submit is dispatched on the form unless it has several text
//   fields). Escape clears a search input; Up and Down step a number input.
// - Input methods: a composition shows inline at the caret with clause underlines (thick for the
//   target clause) replacing the selection; the candidate window is placed at the caret
//   (TextInputHost::ime_rect); input methods are on only while an editable text control (not a
//   password) or an element with use_ime has focus. A press anywhere or the focus leaving the
//   control commits the composition as typed text.
// - Values: inputs hold one line (line breaks are dropped from inserted text), text areas keep line
//   feeds (CR LF and CR become LF). maxlength counts UTF-16 code units like HTML; readonly allows
//   selecting and copying only; disabled controls take no input. Passwords show a bullet per
//   cluster, cannot be copied or cut, and word moves cross the whole value. Number inputs take
//   digits, signs, exponents and separators only.
// - Showing: the selection in the ::selection colors (TextStyle::selection_bg, alpha 0: the
//   platform's; gray while the window is inactive; hidden while the control is not focused), the
//   caret in caret-color (alpha 0: the text color), blinking while focused (and stopping after a
//   while without input, so an idle window stays idle), the placeholder while the value is empty.
//   Inputs scroll horizontally to keep the caret in view; text areas wrap and scroll vertically
//   with Element::scroll (the wheel and the overlay scrollbars work), and with field-sizing: content
//   grow with their text (layout asks text_input_measure).
//
// Rendering cost: an edit re-shapes the words around it (text_layout_splice) and damages the lines
// that changed (from the line above the edit to the first line that starts where it did before;
// down to the bottom when the text height changed) and the old and new caret; a blink damages the
// caret only, and drawing emits only what touches the damage. Moving the caret and blinking
// allocate nothing; typing reuses the buffers it grew.
//
// Seams: TextInputOptions::caret_opacity and caret_next are where keyframed blinking plugs in (the
// animation module's caret-blink); use_ime gives input methods to a custom editable element (the
// editor's view), and paint_caret, paint_selection, paint_composition_underline and Composition are
// generic for drawing it; text_field_state and TextInput::changed are what an accessibility layer
// reads.
#include "text/text_block.h"
#include "ui/events.h"
#include "ui/layout.h"
#include "ui/text_edit.h"
#include "ui/tree.h"

namespace iw::ui {

struct Ui;

// ---------------------------------------------------------------------------------------------
// Generic pieces (the editor's view reuses them)

// An input method composition in progress: the preedit shown at `at` (a value offset), not part of
// the value until committed.
struct Composition {
  bool active = false;
  u32 at = 0;      // where the preedit shows in the value
  u32 replaced = 0;  // bytes visually replaced by preedit; the value changes only on commit
  String text;     // the preedit (may be empty while composing)
  u32 caret = 0;   // the input method's caret, a byte offset into text
  Array<platform::ImeSegment> clauses;  // styles of its parts (byte offsets into text)
};
// Takes a CompositionUpdate's text, caret and clauses (copied: the event lends them).
void composition_update(Composition* c, const platform::Event& e);

// The caret as a filled rect over the caret line `caret` (logical px, zero width): `width` logical
// px wide (at least one device px), its left edge on the line, snapped to device pixels. dl is in
// device px (scale: device px per logical px).
void paint_caret(gpu::DrawList* dl, Rect caret, f32 scale, f32 width, Color c);
// Selection highlight rects (logical px) as device px rects, snapped so that adjacent lines meet.
void paint_selection(gpu::DrawList* dl, Slice<const Rect> rects, f32 scale, Color c);
// The underline of one preedit clause on one line (`line`: the clause's highlight rect there,
// logical px; `baseline`: that line's baseline): thin for typed and converted clauses, thick for
// the target clause, inset a little on both sides so neighboring clauses stay apart.
void paint_composition_underline(gpu::DrawList* dl, Rect line, f32 baseline, f32 scale, platform::ImeStyle style, Color c);

// The platform's selection colors (TextStyle::selection_bg and selection_fg with alpha 0): the
// highlight while the window is active, a gray while it is not. The text keeps its color where the
// platform does (macOS, and inactive highlights).
Color platform_selection_background(bool active);
Color platform_selection_foreground(Color text, bool active);

// ---------------------------------------------------------------------------------------------
// Input methods for custom editable elements
//
// use_ime gives a focusable element that is not an Input or TextArea (an editor's view, a cell
// editor, a terminal) the compositions a text area gets: while it has the focus, input methods are
// on, the candidate window follows the caret it reports, and each composition goes to its callbacks,
// synchronously, inside the platform event that caused them. Elements without it pay nothing: no
// Element field, no per-frame work. However many elements have it, events and frames find the
// focused one's without a search; a focus change searches once.
//
// Besides the input method ending it, a composition ends when:
// - the focus moves (Tab, a press elsewhere, Ui::focus): Blur and FocusOut first, then the commit,
//   then Focus and FocusIn on the new element (fields do the same; a view that needs the commit
//   earlier calls ime.commit() in its Blur handler);
// - a press lands: the PointerDown dispatch first, then the commit, unless the press was inside the
//   element and prevented (a view that moves its caret on press calls ime.commit() there first);
// - disabled turns on: cancelled, and input methods turn off;
// - the element goes while its component stays: cancelled at the next frame (or before the next
//   composition starts); the component unmounting: no callbacks, the platform drops it;
// - ime.commit() or ime.cancel(): at once; the platform's own end of it is ignored.
// The committed text arrives once. With on_composition_commit set, the Text events that carry it
// after the end are consumed (matched code point by code point: the first that differs, or any other
// event, stops that); without it they reach on_text like typed text (ime.commit() dispatches them).
//
// Misuses, counted in detail::g_ime_misuses (debug builds log the first with the use_ime call site
// and the element): an element that cannot take the focus (give it ->tab_index(0)), an Input or
// TextArea (they compose on their own; the use_ime is ignored), a ref set by hand (Ref::set: input
// methods follow the ref a node binds, ->ref(el)), a second use_ime on one element (the first keeps
// it; reported once the element has had the focus), no on_composition_change (the preedit never
// shows).
//
// A one-line entry drawn by hand: the typed text, then the preedit underlined and split at its caret,
// so the caret rect is a child's edge (both children are box-local).
//
//   struct EntryState {
//     String text, preedit;  // committed; shown after it while composing
//     u32 caret = 0;         // the input method's caret in preedit
//   };
//   Node* Entry() {
//     auto s = use_state(EntryState{});
//     Ref<Element*> box = use_ref<Element*>(nullptr), typed = use_ref<Element*>(nullptr),
//                   head = use_ref<Element*>(nullptr);
//     use_ime(box, {
//         .caret_rect = [s, typed, head] {
//           Element* e = s.get().caret ? head.get() : typed.get();
//           return e ? Rect{e->rect.x1, e->rect.y0, e->rect.x1, e->rect.y1} : Rect{};
//         },
//         .on_composition_change = [s](const Preedit& p) {
//           s.update([&](EntryState& v) { v.preedit.clear(); v.preedit.append(p.text); v.caret = p.caret; });
//         },
//         .on_composition_commit = [s](Str t) { s.update([&](EntryState& v) { v.text.append(t); }); },
//     });
//     const EntryState& v = s.get();
//     return div("flex items-center h-8 px-2 border rounded", txt("", v.text.str())->ref(typed),
//                   txt("underline", sub(v.preedit.str(), 0, v.caret))->ref(head),
//                   txt("underline", sub(v.preedit.str(), v.caret)))
//         ->ref(box)->tab_index(0)
//         ->on_text([s](Event& e) { s.update([&](EntryState& v) { v.text.append(e.text); }); });
//   }

namespace detail {
struct ImeState;
extern u32 g_ime_misuses;
extern u64 g_ime_seam_steps;  // use_ime list nodes visited, in every document (tests bound the walks)
}  // namespace detail

// The preedit an input method shows, lent to on_composition_change for the call only.
struct Preedit {
  Str text;                                   // the whole preedit, UTF-8; empty: it went away
  u32 caret = 0;                              // the input method's caret, a byte offset into text
  Slice<const platform::ImeSegment> clauses;  // clause styles, byte offsets into text, in order
};

// Read at each event (the latest render's options). Each composition: on_composition_start,
// on_composition_change any number of times, then exactly one of on_composition_commit or
// on_composition_cancel; just before that last one, on_composition_change reports an empty preedit
// (unless it already was empty). Keys the input method takes send no KeyDown and no Text; keys it
// passes on arrive as KeyDown while Ime::composing(). Text typed outside a composition arrives as
// Text, so handle on_text too. Callbacks may set state, move the focus, end the composition or
// unmount the component.
struct ImeOptions {
  bool disabled = false;  // input methods off; a composition in progress is cancelled
  // The caret in element-local logical px: from the border box's top-left, before the element's
  // own scroll (the space of its children's Element::rect). Zero width, one line high. While
  // composing, the preedit's caret. Pulled after layout each frame while the element owns the
  // input method; the platform hears only changes. Null, or no height: the element's left edge.
  Fn<Rect()> caret_rect;
  Fn<void()> on_composition_start;
  Fn<void(const Preedit&)> on_composition_change;
  // The committed text, never empty. The Text events that carry it are consumed. Null: they
  // reach on_text like typed text.
  Fn<void(Str text)> on_composition_commit;
  Fn<void()> on_composition_cancel;
};

// What use_ime returns: 8 bytes, trivially copyable (capture it in callbacks).
struct Ime {
  Ref<detail::ImeState> state;
  bool composing() const;  // between on_composition_start and the commit or cancel
  void commit() const;     // ends the composition with its text, now (an empty preedit cancels)
  void cancel() const;     // ends it without its text, now
};
// Binds input methods, while it has the focus, to the element whose node binds el (->ref(el); it may
// bind later, or move to another element).
Ime use_ime(Ref<Element*> el, const ImeOptions& o, Site site = Site());

// Copies a lent preedit into a Composition (its at and replaced stay; buffers are reused).
void composition_update(Composition* c, const Preedit& p);

// ---------------------------------------------------------------------------------------------
// Text fields

enum class InputType : u8 { Text, Password, Email, Number, Search, Tel, Url };

// What a field's text block shows.
enum class FieldShows : u8 {
  Value,        // the value itself (block offsets are value offsets)
  Placeholder,  // the placeholder: the value is empty
  Masked,       // a bullet per grapheme cluster of the value (passwords)
  Preedit,      // the value with the composition at Composition::at
};

// Per element state of an Input or TextArea, owned by the module (Element::text_field).
struct TextField {
  Element* el = nullptr;
  TextEdit edit;            // the value (the element's text), selection and history
  // Optional field decoration. Filter the insertion, not the entire result: selected text and
  // undo history survive a rejected paste. The returned view may use the supplied scratch arena.
  Fn<Str(const TextEdit&, Str, Arena&)> filter_insert;
  // A decorated input can normalize a collapsed caret into an overwrite range immediately.
  // old is supplied only on navigation within the same value, never across an edit.
  // filter_insert and normalize_selection are pure: they read the edit and return, and change
  // neither the document nor the field.
  Fn<TextSelection(const TextEdit&, const TextSelection* old)> normalize_selection;
  // May do anything (release the field, remove its element, destroy the runtime): the module
  // touches nothing of what went after it.
  Fn<void()> on_selection_change;
  text::TextBlock block;    // what it shows (FieldShows)
  String display;           // the shown text when it is not the value (bullets, value with preedit)
  Array<u32> mask;          // Masked: value offsets of the cluster boundaries (clusters + 1)
  Composition ime;
  FieldShows shows = FieldShows::Value;
  InputType type = InputType::Text;
  bool multiline = false;   // a TextArea
  bool read_only = false;
  bool grows = false;       // field-sizing: content (the text size changes the layout)
  bool stale = true;        // the tree replaced the element's text: synchronize before use
  bool built = false;       // the block holds what `shows` says, with params
  bool reveal = false;      // scroll the caret into view at the next frame
  bool marked = false;      // `mark` and `last_edit` describe the last edit (until the next frame)
  f32 scroll_x = 0;         // inputs: horizontal scroll of the text, logical px
  f32 goal_x = -1;          // vertical moves aim at this x (block px; -1: the caret's)
  u32 maxlength = 0xFFFFFFFF;
  u64 committed = 0;        // hash of the value when focused or at the last Change
  u64 blink_from = 0;       // the caret blink phase starts here (the runtime clock)
  Rect caret_shown;         // where the caret was drawn last (window logical px; empty: hidden)
  EditMark mark;            // history state before the last edit (a rejected edit rolls back to it)
  TextChange last_edit;     // the last edit, and the bytes it removed: the value before it was the
  String last_removed;      // value with last_edit undone (a render putting that back rejected it)
};

struct TextInputOptions {
  f64 caret_blink_ms = 0;       // half a blink period (shown, then hidden); 0: the platform's; < 0: no blinking
  f64 caret_blink_stop_ms = 0;  // the caret stops blinking (stays shown) after this long without
                                // input; 0: the platform's
  f32 caret_width = 1;          // logical px, at least one device px
  u32 undo_records = 1000;      // per field
  // The caret's opacity `t` ns into its blink phase (1 shown, 0 hidden), and the next t at which it
  // changes (0: never again). Null: the platform's on and off blinking (caret_blink_ms). The seam
  // for keyframed blinking (the animation module's caret-blink): frames are requested at caret_next.
  Fn<f32(u64 t)> caret_opacity;
  Fn<u64(u64 t)> caret_next;
};

// Platform services. Null members: none (headless runtimes; AppWindow wires the window's, the
// testing toolkit records them and keeps a private clipboard).
struct TextInputHost {
  Fn<void(Rect)> ime_rect;     // platform::window_set_ime_rect: the caret, window logical px
  Fn<void(bool)> ime_enabled;  // platform::window_set_ime_enabled
  Fn<void(bool)> ime_finish;   // platform::window_ime_finish (commit)
  // Plain text to the clipboard (or the PRIMARY selection), and back (allocated from the arena).
  Fn<bool(Str, platform::Selection)> clipboard_write;
  Fn<bool(Arena&, Str*, platform::Selection)> clipboard_read;
  // Single file: finish on the UI thread with a borrowed full path, or {} on cancel/error.
  // A Screen has no native chooser: e.g. host.choose_file = [](Fn<void(Str)> done) { done("/synthetic/note.txt"); };
  Fn<void(Fn<void(Str)> done)> choose_file;
};

// The module's state for one document (the runtime owns one).
struct TextInput {
  Document* doc = nullptr;
  Ui* ui = nullptr;
  text::FontCollection* fonts = nullptr;
  text::GlyphAtlas* atlas = nullptr;
  TextInputOptions options;
  TextInputHost host;
  Fn<u64()> now;                // the runtime clock (null: time_ns)
  // Called when a field's value, selection or composition changed (the accessibility layer).
  Fn<void(Element*)> changed;
  Element* focus = nullptr;     // the focused text control (its caret shows)
  Element* ime_owner = nullptr; // follows DOM focus even before editing defaults or the first preedit
  detail::ImeState* ime_seams = nullptr;       // use_ime seams linked to their elements (a list)
  detail::ImeState* ime_seams_tail = nullptr;  // its last
  detail::ImeState* ime_seam = nullptr;        // the owner's seam (null: a field or nothing owns input methods)
  Ref<Element*> ime_ref;                       // the last ref the seams were looked up for (index 0: none)...
  detail::ImeState* ime_ref_seam = nullptr;    // ...and the first seam linked to it (null: none)
  String ime_commit;            // a seam's committed text: the Text events that carry it are consumed
  u32 ime_commit_at = 0;        // the bytes of ime_commit consumed so far
  detail::ImeState* ime_seam_lost = nullptr;  // a seam whose element went while composing: cancelled at the next frame
  struct FieldWatch* field_watches = nullptr;  // the watches on the stack (around user code)
  bool window_active = true;    // the window has keyboard focus
  Element* drag = nullptr;      // a pointer selection in progress
  u8 drag_unit = 0;             // 0: clusters, 1: words, 2: paragraphs (the press's click count)
  u32 drag_from = 0, drag_to = 0;  // the word or paragraph the drag started on
  V2 drag_pos;                  // the last pointer position of the drag (window logical px)
  u64 scroll_at = 0;            // auto-scroll: the next step while the pointer is past the edge
  u64 blink_at = 0;             // the caret's next blink change (0: none)
  bool ime_on = true;           // what the platform was last told (it starts on)
  Rect ime_rect;                // last published at focus/caret changes and after layout or scrolling
  bool pending = false;         // damage or a reveal waits for a frame
  bool busy = false;            // handling an event (platform calls may send events back)
  bool writing = false;         // writing an element's text (the tree's notice is the module's own)
  Element* marked = nullptr;    // the field whose last edit a render may still reject (TextField::mark)
  Array<Rect> rects;            // scratch
};

// What is left after user code ran (a callback, a dispatched event): the field, nothing of the
// field (it or its element went; the TextInput stays), or nothing at all (the runtime went).
enum class Kept : u8 { Field, NoField, Nothing };

// A stack guard around user code: text_input_release clears `field` when the watched field goes,
// text_input_shutdown clears `ti` (the TextInput may be freed; the watch then touches nothing).
// f may be null (a watch on the TextInput alone).
struct FieldWatch {
  TextInput* ti;
  TextField* field;
  FieldWatch* prev;
  FieldWatch(TextInput* t, TextField* f) : ti(t), field(f), prev(t->field_watches) { ti->field_watches = this; }
  ~FieldWatch() {
    if (ti) ti->field_watches = prev;
  }
  FieldWatch(const FieldWatch&) = delete;
  FieldWatch& operator=(const FieldWatch&) = delete;
  Kept kept() const { return !ti ? Kept::Nothing : field ? Kept::Field : Kept::NoField; }
};
void text_input_init(TextInput* ti, Document* doc, Ui* ui, text::FontCollection* fonts, text::GlyphAtlas* atlas);
// Frees what the fields still hold (the runtime calls it after unmounting).
void text_input_shutdown(TextInput* ti);

// ---- Runtime hooks
// The default action of a platform event after events_handle dispatched it (r: what it reported).
// Returns whether anything changed (a frame is needed).
bool text_input_event(TextInput* ti, const platform::Event& e, const EventResult& r);
// Before events_handle: consumes a Text event that carries a use_ime commit already delivered to
// on_composition_commit (true: drop it). Any other event ends the consumption.
bool text_input_consume(TextInput* ti, const platform::Event& e);
// The tree replaced a text control's text (UiOptions::text_changed): a render's value() or
// default_value(), or set_element_text from elsewhere.
void text_input_text_changed(TextInput* ti, Element* el);
// After layout, before paint: focus changes made outside input (Ui::focus, removed elements), the
// caret scrolled into view, the input method's caret rect, the blink, auto-scrolling.
void text_input_frame(TextInput* ti);
// Work waits for a frame now (damage, a reveal, a due blink or auto-scroll step).
bool text_input_pending(const TextInput* ti);
// When a frame is needed next for the caret's blink or auto-scrolling (the runtime clock); 0: never.
u64 text_input_wake_at(const TextInput* ti);
// Layout's measurement of a text control (LayoutContext::measure_text): the max-content width of
// what it shows (inputs sizing to their content), the height of its text wrapped at a width (text
// areas: their scrollable height, and their height with field-sizing: content).
MeasuredText text_input_measure(TextInput* ti, Element* el, f32 width);
// Paints a text control's content (PaintContext::draw_text): selection, text, preedit underlines,
// caret, clipped to the control (inputs: their content box across, text areas: the padding box).
void text_input_draw(TextInput* ti, const ContentPaint& cp);
// Frees what the module keeps for an element (the destroy hook).
void text_input_release(TextInput* ti, Element* el);

// ---- Fields: apps, tests and the accessibility layer
// The field of an Input or TextArea, created and synchronized on demand (null for other elements).
TextField* text_field(TextInput* ti, Element* el);
// Selects [anchor, focus] (value byte offsets, clamped and snapped to clusters). No-op for file
// inputs. False when there is no field, or the selection's callbacks took it (or the runtime):
// then el and ti may be gone too.
bool text_field_select(TextInput* ti, Element* el, u32 anchor, u32 focus);
// Replaces the selection with text as if the user pasted it (filtered like a paste), dispatching
// Input. False when the control takes no text input (readonly, disabled, file, not a control).
bool text_field_insert(TextInput* ti, Element* el, Str text);
// The caret's rect in window logical px (empty without a layout).
Rect text_field_caret_rect(TextInput* ti, Element* el);
// The caret shows now: the control has focus in an active window, the selection is collapsed, and
// the blink is in its visible phase.
bool text_field_caret_visible(TextInput* ti, Element* el);

// What an accessibility layer reads.
struct TextFieldState {
  Str value;
  u32 selection_start = 0, selection_end = 0;
  bool backward = false;  // the focus is the start
  bool composing = false;
  u32 composition_at = 0;
  Str composition;
  Rect caret;             // window logical px
};
TextFieldState text_field_state(TextInput* ti, Element* el);
// Text ranges for an accessibility layer (value byte offsets; window logical px). The rects of
// [from, to), one per line, clipped to what the control shows (an empty range: its caret line, zero
// width); out is cleared first, and stays empty without a layout.
void text_field_range_rects(TextInput* ti, Element* el, u32 from, u32 to, Array<Rect>* out);
// The value offset nearest to a window point.
u32 text_field_offset_at(TextInput* ti, Element* el, V2 pos);
// The visual line around a value offset: its first and end offsets (text areas wrap; an input is one
// line).
void text_field_line(TextInput* ti, Element* el, u32 offset, u32* start, u32* end);
// The enclosing interval of visible value offsets (there can be gaps on clipped visual lines).
// The whole value without a layout.
void text_field_visible(TextInput* ti, Element* el, u32* from, u32* to);
// Scrolls the control's text so [from, to) shows: its start at the top (inputs: the leading edge)
// with align_to_top, else its end at the bottom (the trailing edge), as far as the text and the
// scroll containers around it scroll. The Scroll handlers it runs may remove the field or its
// element: it stops there.
enum class TextReveal : u8 {
  Shown,      // scrolled as asked
  NoLayout,   // not a text control, or no layout to place the range by: nothing scrolled
  Cancelled,  // a Scroll handler removed the field or its element: the rest is not scrolled
};
TextReveal text_field_reveal(TextInput* ti, Element* el, u32 from, u32 to, bool align_to_top);

// The platform's caret blink: shown for half a period, hidden for the next half, from the start
// of the phase (the latest caret move or edit); shown for good after `stop` ms.
f32 caret_opacity_default(const TextInputOptions& o, u64 t);
u64 caret_next_default(const TextInputOptions& o, u64 t);

}  // namespace iw::ui
