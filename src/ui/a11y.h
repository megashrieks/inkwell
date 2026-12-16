#pragma once
// Accessibility: the UI as assistive technologies see it (screen readers, voice control, UI
// Automation clients), built from the element tree (ui/dom.h) the way browsers build theirs from the
// DOM (WAI-ARIA 1.2, html-aam, accname 1.2):
//
// - Roles: the role attribute (its first known token; none and presentation make an element
//   generic), else the implicit role of the tag and its attributes (button, a href: link, input
//   types, h1-h6: heading, ul/ol/li, nav, main, header, footer, aside, section with a name: region,
//   form, dialog, img, hr, tables, fieldset: group, p: paragraph...).
// - Accessible names: aria-labelledby (the referenced elements' text, hidden ones included),
//   aria-label, label elements (label for=id, an enclosing label) of inputs, text areas and buttons,
//   alt, the content of roles named from content (buttons, links, headings, tabs, options, menu
//   items, cells...: text, the names of named descendants, the values of embedded controls), title,
//   placeholder. Descriptions: aria-describedby, aria-description, title when it is not the name.
// - States: focusable, focused, disabled (disabled and aria-disabled, on the element or an
//   ancestor), checked and mixed (aria-checked, native checkboxes), pressed (aria-pressed: toggle
//   buttons), expanded (aria-expanded), selected (aria-selected), invalid, required, read-only,
//   busy, modal, multi-line, multi-selectable, protected (passwords), has-popup.
// - Values and ranges: text controls' values (passwords masked), comboboxes' displayed values,
//   aria-valuenow / -valuemin / -valuemax / -valuetext (sliders, progress bars, spin buttons,
//   scroll bars, meters), heading levels, aria-level / -posinset / -setsize, aria-orientation,
//   aria-current.
// - Relations: aria-controls, aria-owns (the owned elements become the owner's last children),
//   aria-activedescendant (the effective focus of a focused composite widget), aria-labelledby,
//   aria-describedby.
// - Live regions: aria-live (polite, assertive), and the implicit ones of status, alert (assertive)
//   and log; changes inside one are announced on its root, a new alert as a system alert.
// - Hidden subtrees leave the tree: aria-hidden="true", hidden, inert, display: none, visibility:
//   hidden (its visible descendants stay), decorative icons (without aria-label or role="img"),
//   img alt="", and the content behind an open modal layer (Document::modal, like aria-modal).
//   Content clipped away (sr-only) stays: it is there for screen readers.
// - Shape: an element is a node when it has a role, can take focus, has a name of its own
//   (aria-label, aria-labelledby), is a live region, a text control, a scroll container or text
//   (static text, Role::Text); generic wrappers are flattened (their nodes become the children of the
//   nearest node above). The descendants of roles with presentational children (button, checkbox,
//   switch, radio, tab, option, slider, img, separator, progressbar...) are not nodes: their text is
//   the parent's name. The document root is the tree's root.
//
// Queries compute from the elements on demand (names, states, values, bounds, navigation), so an
// answer always matches the elements, between frames too (text typed, focus moved). Nodes exist for
// two things only: identity (a stable id, the platform's object for the node) and what was last
// reported, so access_frame can tell what changed and queue events: focus, name, description,
// value, range, toggle (checked, pressed), expand, selected, enabled, other states, children
// (structure), live region and alert announcements, text selection and text changes, menus opened
// and closed. Platform bridges turn the events into the platform's (on_events).
//
// Cost: nothing exists until an assistive technology asks (access_enable; Document::access is null
// and the frame pipeline checks one pointer). Enabling builds the nodes once (a walk of the
// document). Then the tree module marks DirtyAccess on elements whose classes, attributes or text
// change and DirtyAccessKids on those whose children change, the cascade reports display and
// visibility changes, the text input module reports value and selection changes; access_frame
// visits only those paths (like style, layout and paint do), compares what can have changed and
// queues events. Hover, scrolling, animations and caret blinks cost nothing. Steady state allocates
// nothing (nodes come from a free list, the event queue and the scratch buffers keep their
// capacity).
//
// Platform bridges, one per OS, all over this API (nodes, navigation, properties, actions, events):
//   Windows: UI Automation (ui/a11y_win32.cpp): the window answers WM_GETOBJECT with a fragment root
//     provider; each node gets an IRawElementProviderFragment with the patterns its role and states
//     call for (Invoke, Toggle, ExpandCollapse, Selection, SelectionItem, Value, RangeValue, Scroll,
//     ScrollItem, Text); events go out through UiaRaise*Event while a client subscribes to them.
//   macOS (NSAccessibility, not written yet): an NSAccessibilityElement per node (role, subrole and
//     role description from Role, accessibilityLabel from the name, accessibilityValue from the
//     value or checked state, children from the navigation functions, frames from access_bounds in
//     screen points); events become NSAccessibilityPostNotification: focused UI element changed,
//     title / value / selected children changed, layout changed (children), announcement requested
//     (live regions), selected text changed. The content view's accessibilityChildren is the root's.
//   Linux (AT-SPI over D-Bus): an explicit AT_SPI_BUS_ADDRESS registers asynchronously and
//     re-embeds on registry replacement. The application name falls back to the first nonempty
//     current window title. Accessible paths use tree-lifetime + node IDs; windows whose tree
//     is already served by another observer are omitted. Names, roles and states come
//     from this tree; only the active window reports keyboard focus. No tree until a query or
//     an active focus subscription. No session-bus discovery, Action, Value, Text or Selection.
//
// One thread (the UI thread). Platform bridges call in on it (UI Automation marshals its calls to
// the window's thread).
#include "ui/dom.h"

namespace iw::ui {

struct TextInput;

// WAI-ARIA roles (and Text: a static text leaf). None is generic: no role.
enum class Role : u8 {
  None,
  Alert, AlertDialog, Application, Article, Banner, Blockquote, Button, Caption, Cell, Checkbox, Code,
  ColumnHeader, Combobox, Complementary, ContentInfo, Definition, Dialog, Document, Feed, Figure, Form, Grid,
  GridCell, Group, Heading, Img, Link, List, ListBox, ListItem, Log, Main, Marquee, Math, Menu, MenuBar,
  MenuItem, MenuItemCheckbox, MenuItemRadio, Meter, Navigation, Note, Option, Paragraph, ProgressBar, Radio,
  RadioGroup, Region, Row, RowGroup, RowHeader, ScrollBar, Search, SearchBox, Separator, Slider, SpinButton,
  Status, Switch, Tab, TabList, TabPanel, Table, Term, Text, Textbox, Timer, Toolbar, Tooltip, Tree, TreeGrid,
  TreeItem,
  Count,
};

// The ARIA role of el: its role attribute (the first token this module knows; "none" and
// "presentation" give None), else the implicit role of its tag and attributes. Text elements are
// Text. Input type=password has no role (like html-aam; the tree still exposes it as a text control:
// access_role).
Role role_of(const Element* el);
// "button", "checkbox"...; "" for None, "text" for Text.
Str role_name(Role r);
// The role the tree exposes: role_of, except text controls are Textbox (or SearchBox) whatever their
// type (passwords too: protected), and a focusable or named generic element is a Group.
Role access_role(const Element* el);
// The role's name comes from its content (buttons, links, headings...), and its children are
// presentational (their text is the name; they are not nodes).
bool role_named_from_content(Role r);
bool role_children_presentational(Role r);

// State bits (access_states).
enum AccessStateBits : u32 {
  AxFocusable = 1u << 0,
  AxFocused = 1u << 1,          // the effective focus (the focused element, or its active descendant)
  AxDisabled = 1u << 2,
  AxCheckable = 1u << 3,        // has a checked state (checkbox, switch, radio, aria-checked)
  AxChecked = 1u << 4,
  AxMixed = 1u << 5,            // aria-checked or aria-pressed "mixed", indeterminate checkboxes
  AxPressable = 1u << 6,        // a toggle button (aria-pressed)
  AxPressed = 1u << 7,
  AxExpandable = 1u << 8,       // aria-expanded present
  AxExpanded = 1u << 9,
  AxSelectable = 1u << 10,      // aria-selected present, or an option, tab or tree item
  AxSelected = 1u << 11,
  AxInvalid = 1u << 12,
  AxRequired = 1u << 13,
  AxReadOnly = 1u << 14,
  AxBusy = 1u << 15,
  AxModal = 1u << 16,           // aria-modal="true"
  AxMultiline = 1u << 17,       // text areas, aria-multiline
  AxMultiselectable = 1u << 18,
  AxProtected = 1u << 19,       // a password
  AxHasPopup = 1u << 20,        // aria-haspopup (not "false")
  AxEditable = 1u << 21,        // a text control that takes input (not read-only or disabled)
  AxHorizontal = 1u << 22,      // aria-orientation="horizontal" (or the role's default)
  AxVertical = 1u << 23,
};

enum class LiveSetting : u8 { Off, Polite, Assertive };

struct AccessRange {
  bool has = false;   // the role has a range (slider, scroll bar, progress bar, spin button, meter...)
  bool indeterminate = false;  // a progress bar without a value
  f64 now = 0, min = 0, max = 100;
  // What one arrow key changes: the step attribute (an input range's; the Slider component sets
  // it), 0 when unknown. Example: step="5" on a slider at 50 makes a request for 60 two presses.
  f64 step = 0;
};

// What a node reports, computed from its element now (access_props).
struct AccessProps {
  Role role = Role::None;
  u32 states = 0;
  u8 level = 0;          // heading level (1-6, aria-level), tree item level (aria-level); 0: none
  u32 posinset = 0, setsize = 0;  // aria-posinset, aria-setsize; 0: none
  LiveSetting live = LiveSetting::Off;  // the element's own live setting (a live region root)
  AccessRange range;
  Str current;           // aria-current ("page", "step", "true"...; empty: none)
  Str haspopup;          // aria-haspopup ("menu", "listbox", "dialog", "true"...)
  Str roledescription;   // aria-roledescription
  Str keyshortcuts;      // aria-keyshortcuts
  Str placeholder;       // placeholder, aria-placeholder
  Str id;                // the id attribute
};

// ---- Pure computations (any element, with or without a tree; the testing toolkit uses them).
// doc: focus, the modal layer and the id index of its tree (null: the element's own document root
// is searched for ids, nothing is focused or inert).

// Hidden: el or an ancestor hides its subtree (aria-hidden="true", hidden, inert, display: none, a
// decorative icon), el is visibility: hidden, or it is inert behind the document's modal layer.
bool access_hidden(const Document* doc, const Element* el);
// el is a node of the accessible tree: not hidden, not inside an element with presentational
// children, and accessible (see the top). The document root always is.
bool access_included(const Document* doc, const Element* el);
// The accessible name (accname 1.2), whitespace collapsed and trimmed, into out (cleared first).
void access_name(const Document* doc, const Element* el, String* out);
// The accessible description (aria-describedby, aria-description, title when not the name).
void access_description(const Document* doc, const Element* el, String* out);
// The value: a text control's (passwords: a bullet per character), a combobox's displayed text,
// aria-valuetext, else empty.
void access_value(const Document* doc, const Element* el, String* out);
// What el's content reads as (its name if it were named from content): live regions announce it.
void access_content(const Document* doc, const Element* el, String* out);
u32 access_states(const Document* doc, const Element* el);
AccessProps access_props(const Document* doc, const Element* el);
// The live setting in effect for el: the nearest live region root's (aria-live, status, alert,
// log), or Off. root (optional): that root.
LiveSetting access_live(const Element* el, const Element** root = nullptr);
// The element an id names in el's document (the tree's id index when doc has a tree), or null.
Element* access_by_id(const Document* doc, const Element* el, Str id);
// The elements an id-list attribute names (aria-controls, aria-owns, aria-labelledby,
// aria-describedby), in order, into out (cleared first).
void access_id_list(const Document* doc, const Element* el, Str attr, Array<Element*>* out);
// The effective focus: the focused element, or the element its aria-activedescendant names; the
// nearest node at or above it. Null when nothing is focused.
Element* access_focus(const Document* doc);

// ---- Navigation in the accessible tree (elements that are nodes, access_included). Children are
// the nodes below an element with only generic wrappers between, in tree order, then the elements
// it owns (aria-owns), in ID order. Only included nodes that expose children can claim other
// included nodes. Owned elements are not also children at their original position. Null when
// there is none.
Element* access_parent(const Document* doc, const Element* el);
Element* access_first_child(const Document* doc, const Element* el);
Element* access_last_child(const Document* doc, const Element* el);
Element* access_next_sibling(const Document* doc, const Element* el);
Element* access_prev_sibling(const Document* doc, const Element* el);
u32 access_child_count(const Document* doc, const Element* el);
// The node at or above el (the nearest included ancestor-or-self), or null when el is hidden.
Element* access_node_at(const Document* doc, Element* el);
// The deepest node at a window point (logical px): what hit testing finds there, or the node above
// it. Null outside the root.
Element* access_hit(Document* doc, V2 pos);
// Window logical px: the border box with scrolling and transforms applied (ElementBox::border), the
// union of the children's for boxless elements (display: contents). Empty when not laid out.
Rect access_bounds(const Document* doc, const Element* el);
// The box is outside the viewport or clipped away by the scroll containers around it.
bool access_offscreen(const Document* doc, const Element* el);

// ---- Actions (what assistive technologies ask for). They dispatch what a user's action would, so
// handlers run as for real input; a frame is needed after them (the caller requests it).
// Click (Invoke, Toggle, Select, Expand, Collapse): a keyboard click (ui/events.h click). False when
// el is disabled or hidden.
bool access_activate(Document* doc, Element* el);
// Moves the focus to el (shown, like keyboard navigation).
bool access_set_focus(Document* doc, Element* el);
// Text controls: replaces the value as if the user selected everything and pasted text (Input is
// dispatched). False when read-only, disabled or not a text control.
bool access_set_value(Document* doc, TextInput* ti, Element* el, Str text);
// Range widgets a user moves (sliders, spin buttons, scroll bars, focusable separators; not
// progress bars or meters): v within the limits. Unless v is a limit, a distance that is no
// number of steps of `step` (> 0; NaN or infinity) is refused before the focus moves or any event
// is dispatched. It gets the focus, then a SetRange event (ui/dom.h): a control that takes it
// (prevent_default) gets v once, exactly, at any distance. A separator with a target SetRange
// handler that does not take v refuses the write without keys. Otherwise the keys a user presses step
// toward v (one Home or End key for a limit, else arrows, as many as the distance in steps); over
// kAccessMaxSteps keys is refused. False when refused, or when a handler removed el or moved the
// focus (the keys would go elsewhere).
constexpr i64 kAccessMaxSteps = 1000;
bool access_set_range(Document* doc, Element* el, f64 v, f64 step);
// Scrolls the scroll containers around el so it shows (ui/events.h scroll_into_view).
bool access_scroll_into_view(Element* el);

// ---------------------------------------------------------------------------------------------
// The tree: nodes and events

struct AccessNode {
  Element* el = nullptr;  // null once the element is gone (the platform's object may still hold the node)
  u32 id = 0;             // unique for the tree's life (UI Automation runtime ids)
  // What was last reported.
  Role role = Role::None;
  u8 flags = 0;           // AccessNodeFlags
  LiveSetting live = LiveSetting::Off;
  u32 queued = 0;         // event types queued for it this frame (1 << AccessEventType): one each
  u32 states = 0;
  u64 name = 0, description = 0, value = 0;  // hashes
  f64 range = 0;
  u32 sel_start = 0, sel_end = 0;  // text controls' selection
  void* platform = nullptr;  // the bridge's object (holds a reference: released through release_platform)
  AccessNode* next_free = nullptr;
};
constexpr u32 kAccessNodeBlock = 256;  // nodes per allocation

// What the platform's clients subscribed to (AccessTree::listening), from least to most work.
enum class AccessHears : u8 {
  Nothing,  // the tree sleeps
  Focus,    // focus changes only: frames look at the effective focus, nothing else
  All,      // frames walk the dirty paths and report every change
};

enum AccessNodeFlags : u8 {
  AccessNodeRecheck = 1u << 0,  // queued for a name and description check this frame
  AccessNodeRefs = 1u << 1,     // uses aria-labelledby or aria-describedby (rechecked when anything changed)
  AccessNodeKids = 1u << 2,     // queued: its children changed this frame
  AccessNodeLive = 1u << 3,     // queued: content changed in the live region it roots
  AccessNodeSeen = 1u << 4,     // reached by a rebuild
  AccessNodeDead = 1u << 5,     // its element is gone or no longer a node (freed after the events)
  AccessNodeFresh = 1u << 6,    // appeared this frame: clients learn of it from its parent's Children event
};

enum class AccessEventType : u8 {
  Focus,        // the node is the new effective focus
  Name, Description, Value, Range,
  Toggle,       // checked, mixed or pressed changed (not a radio's)
  Expand,       // expanded changed
  Selected,     // selected changed, or a radio's checked
  Enabled,      // disabled changed
  States,       // other states changed (old, new)
  Children,     // the node's children changed (structure)
  Live,         // content changed inside the live region rooted at the node
  Alert,        // an alert appeared
  TextSelection,  // a text control's selection moved
  TextChanged,    // a text control's value changed
  MenuOpened,     // a menu (menu, menubar's submenu, listbox popup) appeared
  MenuClosed,     // ... went away (raised before its node goes)
  Count,
};
Str access_event_name(AccessEventType t);

struct AccessEvent {
  AccessEventType type = AccessEventType::Focus;
  AccessNode* node = nullptr;  // null when the node went away before the events were delivered
  u32 old_states = 0, new_states = 0;  // States, Toggle, Expand, Selected, Enabled
};

// Bits on Element::access (the tree's bookkeeping on the element).
enum AccessBits : u8 {
  AccessIncluded = 1u << 0,  // has a node (in the tree's map)
  AccessHides = 1u << 1,     // hid its subtree at the last update
  AccessDormant = 1u << 2,   // has a mark waiting in AccessTree::dormant
};
static_assert(AccessDormant < (1u << 3), "Element::access is a 3-bit field");

struct AccessStats {
  u32 nodes = 0;
  u32 visited = 0;   // elements the last update walked
  u32 checked = 0;   // nodes compared
  u32 events = 0;    // events the last access_frame queued
  u32 resyncs = 0;   // full rebuilds (enable, modal changes)
  u64 work = 0;      // since the tree was created: elements walked + nodes compared, every update
  u64 skipped = 0;   // frames access_frame skipped because nobody listened
  u64 syncs = 0;     // access_sync calls that brought a skipped tree up to date (a client asked)
  u64 synced = 0;    // of work: what those did (requests and idle focus changes, not frames)
  f64 ms = 0;        // the last update
};

struct AccessTree {
  Document* doc = nullptr;
  TextInput* text_input = nullptr;  // text controls' values and selections (null: the element text only)
  HashMap<const Element*, AccessNode*> nodes;
  HashMap<u64, Element*> ids;  // id attribute hash -> element (the last indexed one)
  HashMap<const Element*, u64> id_keys;  // indexed element -> its key in ids (removed on each change)
  Array<AccessEvent> events;   // queued, delivered by on_events at the end of access_frame
  // The platform bridge: delivers the queued events (then they are dropped); null: dropped. It may
  // call out (a client in the process acts, or pumps messages that run a frame): while it runs,
  // events stays put, what is queued meanwhile is delivered after it, an access_frame inside it
  // waits for the next one, no node is freed, and access_disable waits until it returns.
  Fn<void(AccessTree*)> on_events;
  // The bridge's object of a node going away: release it (and disconnect it from its clients).
  Fn<void(AccessNode*)> release_platform;
  // What is listened to (the bridge: the subscriptions to this window's events); null: All. A
  // subscription stands until it is removed, whether or not its client calls in. Below All,
  // access_frame does not walk: elements keep their dirty bits (marking them is all a change
  // costs), access_sync brings the nodes up to date, without events, when a client asks for
  // something, and with Focus a focus change is still reported. When it rises, the bridge calls
  // access_listen first (what changed before is not news).
  Fn<AccessHears()> listening;
  AccessNode* focus = nullptr;  // the effective focus last reported
  Element* focus_el = nullptr;  // the effective focus the nodes last took (compared, not read)
  Element* modal = nullptr;     // Document::modal at the last update (a change rebuilds)
  u32 next_id = 1;
  AccessStats stats;
  // aria-owns: the elements with the attribute, and what they own (rebuilt when they change): one
  // ordered, unique and acyclic list, owner by owner, each in aria-owns order; owned maps an owned
  // element to its entry, owner_first an owner to its first. An element is owned once (the first
  // claim), never by itself, an ancestor or anything it owns (directly or not).
  struct Owned {
    Element* owner;
    Element* el;  // null once destroyed (until the next rebuild)
  };
  Array<Element*> owners;
  Array<Owned> owned_order;
  HashMap<const Element*, u32> owned;
  HashMap<const Element*, u32> owner_first;
  // Internal.
  AccessNode* free_nodes = nullptr;
  Array<AccessNode*> blocks;    // node storage (blocks of kAccessNodeBlock)
  Array<AccessNode*> dead;      // nodes gone this frame, freed once the events naming them are out
  Array<AccessNode*> rechecks;  // name and description checks queued by the walk
  Array<AccessNode*> ref_users; // nodes using aria-labelledby or aria-describedby
  Array<AccessNode*> kids;      // nodes whose children changed this frame
  Array<AccessNode*> lives;     // live regions whose content changed this frame
  Array<AccessNode*> fresh;     // nodes that appeared this frame (AccessNodeFresh)
  Array<AccessEvent> later;     // queued while on_events runs: delivered after it
  u32 delivering = 0;           // on_events is running
  bool disable_after = false;   // access_disable was called while delivering
  String scratch;
  bool changed = false;         // something was dirty this frame (labelledby users rechecked)
  bool owners_dirty = false;    // rebuild `owned`
  bool resync = true;           // rebuild every node at the next access_frame
  bool built = false;           // the first build happened (later rebuilds report the change)
  bool quiet = false;           // nobody listens this frame: nothing is queued
  bool asleep = false;          // the last access_frame did not walk: access_sync updates
  // Marks made while asleep (element -> DirtyAccess, DirtyAccessKids), kept off the elements: the
  // render's dirty lists only carry what rendering needs (a sleeping tree costs no render work).
  // Waking puts them on the elements; falling asleep moves the elements' marks here.
  HashMap<const Element*, u16> dormant;
};

// Creates the document's tree (Document::access), or returns the existing one. The nodes are built
// at the next access_frame (or now, with build).
AccessTree* access_enable(Document* doc, TextInput* ti, bool build = true);
// Drops the tree: every node's platform object is released first. Called from inside on_events, it
// happens when on_events returns.
void access_disable(Document* doc);
// The node of an element that is one (null: not a node, or not built yet).
AccessNode* access_node(const AccessTree* t, const Element* el);
// The node of an element, created now when it is a node without one (a bridge asked first).
AccessNode* access_node_make(AccessTree* t, Element* el);

// ---- Runtime hooks (the frame pipeline calls them while Document::access is set).
// End of a frame: visits the dirty paths, updates the nodes, queues events, calls on_events. Below
// AccessHears::All (AccessTree::listening), it does not walk and the tree falls asleep.
void access_frame(Document* doc);
// A client asks for something (the bridge calls it first): a tree that fell asleep is brought up to
// date now, without events, so the answer is current. Free when awake. A focus change it takes
// while focus is listened to is still reported by the next frame.
//   HRESULT get_Name(BSTR* r) { access_sync(doc); ... }
void access_sync(Document* doc);
// What is listened to rose from was (the bridge, once the subscription is counted): the nodes are
// brought up to date now, without events, so the next frame reports only what changes after.
// Rising from Focus keeps a pending focus change for that frame. Nothing to do on a subscription
// that leaves the level as it was (an earlier listener's changes stay news). While events are
// delivered (a handler subscribed), the events being delivered stay as they are.
void access_listen(Document* doc, AccessHears was);
// The cascade changed el's computed style (ResolveOptions::changed): display and visibility.
void access_style_changed(Document* doc, Element* el, const Style* old);
// A text control's value, selection or composition changed (TextInput::changed).
void access_text_changed(Document* doc, Element* el);
// el is about to be destroyed (Document::on_destroy, children first).
void access_destroyed(Document* doc, Element* el);
// Keeps a mark for a sleeping tree (AccessTree::dormant).
void access_mark_dormant(AccessTree* t, Element* el, u16 bits);
// What to mark on el for a change the tree reports (bits: DirtyAccess, DirtyAccessKids): the bits
// while the tree is awake, nothing without a tree, and nothing while it sleeps (the tree keeps the
// mark itself).
//   mark_dirty(el, DirtyStyle | access_mark(doc, el, DirtyAccess));
IW_INLINE u16 access_mark(Document* doc, Element* el, u16 bits) {
  AccessTree* t = doc ? doc->access : nullptr;
  if (!t) return 0;
  if (!t->asleep) return bits;
  access_mark_dormant(t, el, bits);
  return 0;
}

// The accessible tree as indented text, one node per line: role, "name", states, value, range,
// description. Stable: tests compare it. root: the subtree (null: the document).
//   document
//     button "Save" focusable
//     checkbox "Accept" focusable checkable checked
//     textbox "Email" focusable editable value="a@b.c"
String access_dump(const Document* doc, const Element* root = nullptr);

// ---- Platform bridges: UI Automation on Windows, AT-SPI on Linux; macOS not yet implemented.
struct AppWindow;
// Publishes the window's native accessibility endpoint. The first client query or subscription
// enables its tree; a window without a configured accessibility endpoint needs no bridge.
void access_window_open(AppWindow* app);
// Drops the bridge and the tree: the platform's objects are disconnected from their clients. Before
// the window is destroyed.
void access_window_close(AppWindow* app);

}  // namespace iw::ui
