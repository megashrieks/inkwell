#pragma once
// Cascade: computes Element::style for the elements whose style can have changed, from the
// native tag reset and the component's base layer (border-border
// outline-ring/50 on every element, bg-background text-foreground on the root), the element's
// compiled classes and the rules its ancestors contribute ([&_svg]:, *:, space-x, divide-y...),
// inheritance, CSS custom properties (the theme tokens: colors from the document's palette rows,
// Document::palette, the dark row below elements with the class `dark`; arbitrary properties, `--x`
// attributes, var() with fallbacks), currentColor, em against the font size and viewport units
// against Document::viewport.
//
// Results are interned except for element-local numeric layout values, which reuse private
// computed snapshots without putting drag samples in the cache. Equal interned styles share one
// Style (ShadowList and TrackList too), so "did the
// style change" is a pointer compare. A changed `layout` (or a text metric: font, size, line
// height, spacing, white space, wrapping; or what changes a text's measured size or a field's:
// line clamp, ellipsis, field sizing) marks DirtyLayout, any other change DirtyPaint.
// Resolution is incremental and cached:
//   - Only elements marked DirtyStyle and the paths to them are visited: clean subtrees and clean
//     siblings are skipped (a hover on one button visits the button, its ancestors and the
//     children that inherit from it). The result of an element is cached by everything that
//     determines it (tag, the inherited values (StyleScope::base), class set, which rules matched,
//     contributed rules, inline custom properties, the values of the custom properties it reads
//     that its ancestors set, its direction, the viewport when it uses viewport units, the palette
//     row its token defaults come from), so a restyle that lands on a known combination is a hash
//     lookup.
//   - Children re-resolve when what they inherit (StyleScope::base: text style, cursor,
//     visibility, pointer events, dark theme, direction) changes, not when only the parent's own
//     visual properties change (a hover background).
//   - Custom properties are looked up where they are used, through the elements above that set
//     some (StyleScope::vars). A new value re-resolves only the elements reading it, directly or
//     through the values of other custom properties or of theme defaults (dragging
//     --sidebar-width restyles the elements reading it, not the app below the SidebarProvider):
//     StyleTrack::vars and vars_below are bloom filters of what an element and its subtree read,
//     so the walk skips the rest. Theme tokens are read by nearly every element: a new value of
//     one set below the root re-resolves the subtree of the element setting it.
//   - Relational rules re-resolve only their dependents. While matching, an element records on
//     the elements its rules test which state bits, classes, attributes or descendants they read
//     (StyleTrack::watch, watch_anc; --x attributes are custom properties, not attributes a
//     selector tests). When a watched element changes:
//       group-*, in-*, [.x_&] and the owner conditions of contributed rules (hover:[&_svg]:...):
//         the ancestor-dependent elements of its subtree re-resolve;
//       peer-*: the following siblings that use peers re-resolve;
//       has-*: the ancestors using it re-resolve (in a second pass when the walk passed them
//         before reaching the change). An element re-resolving for another reason (its own
//         attributes, state or variables) answers its :has() from the results of its previous
//         resolution while nothing below it changed;
//       group-has-*, peer-has-*: a change anywhere in the tested element's subtree re-resolves
//         its dependents, as for group-* and peer-*.
//     A new class string on an element with contributed rules ([&_svg]:, *:, space-x,
//     divide-y...) re-resolves its whole subtree.
//   - Breakpoint, orientation and viewport-unit rules (also through calc(), min(), clamp() and
//     custom property values) re-resolve when Document::viewport changes, motion and pointer rules
//     when MediaPrefs change. Container queries read the container's size from the previous layout
//     (settled content widths). The frame pipeline rechecks dependent descendants of changed
//     containers until widths settle or a feedback state repeats. Standalone callers can use
//     recheck_containers to recheck all container-dependent elements after layout.
//   - New palette rows (Document::palette, which Theme::set_row writes) re-resolve every element,
//     as a root `dark` change does: Blue light to Green light on N elements visits N and changes
//     no layout, and switching back to Blue finds every result in the cache. Rows past the table
//     panic at the next resolution.
//   - A resolution with nothing dirty returns at the root; steady state allocates nothing.
// Contract for the other modules: mark an element DirtyStyle (mark_dirty) when its classes,
// attributes or state change, when it is created, and on its parent when children are inserted
// or removed (structural pseudo-classes, peers and :has() read the child list). An element moved
// to another parent resolves as new: call style_release on it and mark it DirtyStyle (its subtree
// re-resolves with it). Call style_release for each element the tree destroys (memory below).
// Animations (ui/anim.h) put an element's animated style in Element::style and keep the computed
// one in Element::computed_style: the cascade compares, replaces and inherits computed styles
// (computed_style(el)), and reports their changes through ResolveOptions::changed.
//
// Differences from browsers, by design: `dark:` matches the element with the class `dark` too, not
// only its descendants (the component's variant is &:is(.dark *)); utility theme values are inlined
// (overriding --spacing on a subtree changes only explicit var(--spacing) uses); custom property
// values that use var() resolve where they are used; ch, ex and lh units use em approximations.
//
// Not thread-safe: resolve from the UI thread.
#include "ui/classes.h"

namespace iw::ui {

// Media features besides the viewport.
struct MediaPrefs {
  bool reduced_motion = false;  // prefers-reduced-motion: reduce
  bool coarse_pointer = false;  // pointer: coarse (touch screens)
};

struct ResolveOptions {
  MediaPrefs media;
  bool recheck_containers = false;  // container sizes changed in the last layout
  // Called for each element whose computed style changed, once it has the new one
  // (computed_style(el)): old is the previous one, null for an element resolved for the first time,
  // valid during the call. A parent is reported before its children (they may be reported again
  // in the second pass of has-* rules). The animation module starts transitions and animations from
  // it (ui/anim.h); the callback may replace el->style with an animated style.
  Fn<void(Element* el, const Style* old)> changed;
};

struct ResolveStats {
  u32 visited = 0;   // elements the walk reached
  u32 resolved = 0;  // elements whose rules were matched
  u32 computed = 0;  // styles computed (cache misses)
  u32 changed = 0;   // elements whose style changed
  u32 layout_changed = 0;
  u32 hit_changed = 0;  // of those, what hit testing reads changed (layout included)
  u32 place_changed = 0;  // ... where they paint (position, transform, stacking; paint.h: PaintContext::defer)
  u32 passes = 0;    // walks (has-* invalidation of ancestors needs a second one)
  u32 has_scans = 0; // :has() conditions evaluated over a subtree (not answered from an element's cache)
};

// Computes the styles of every element that needs it. Clears DirtyStyle / DirtyStyleBelow.
void resolve_styles(Document* doc, const ResolveOptions& options = {}, ResolveStats* stats = nullptr);

// Styles of ::before, ::after and ::marker (before: and after: utilities default to content: "").
// Generating ::before and ::after boxes is up to the tree / layout integration; list items'
// markers are laid out and painted (ui/layout.h, ui/paint.h).
struct PseudoStyles {
  const Style* before = nullptr;  // null when no before: rule matched
  const Style* after = nullptr;
  Str before_content, after_content;
  // A list item's ::marker: its text style with the user agent's marker rules and the marker:
  // rules of the item or its ancestors (always set for display: list-item). marker_content:
  // content replacing the counter (empty: none). Example: marker:content-['-'] on a ul.
  const Style* marker = nullptr;
  Str marker_content;
};

// A custom property an element sets: inline (`--x` attributes), arbitrary properties
// ([--x:value]) or theme token overrides.
struct ScopeVar {
  u16 id = 0;  // var_id()
  Str value;   // CSS text (interned)
};

// What an element's children inherit (interned: equal scopes share one pointer).
struct StyleScope {
  TextStyle text;
  CursorKind cursor = CursorKind::Auto;
  Visibility visibility = Visibility::Visible;
  PointerEvents pointer_events = PointerEvents::Auto;
  bool dark = false;            // inside an element with the class `dark` (or it)
  bool rtl = false;             // dir="rtl" inherited
  bool fill_current = false;    // fill / stroke are currentColor: children re-resolve them
  bool stroke_current = false;  // against their own color
  bool dark_class = false;      // the element has the class `dark`: the .dark token values start here
  bool clipped_text = false;    // here or inside a background-clip: text owner
  u16 var_count = 0;
  const ScopeVar* vars = nullptr;  // the custom properties the element sets, sorted by id
  // The same scope without vars and dark_class: what the children's results depend on besides the
  // custom properties they read (base->base == base).
  const StyleScope* base = nullptr;
  u64 hash = 0;
};

// Per-element flags in StyleTrack::flags.
enum StyleFlag : u32 {
  StyleFlagDepAncestors = 1u << 0,    // rules test ancestors (group-*, in-*, dark, contributed rules)
  StyleFlagDepSiblings = 1u << 1,     // rules test previous siblings (peer-*)
  StyleFlagDepDescendants = 1u << 2,  // rules test descendants (has-*)
  StyleFlagDepPosition = 1u << 3,     // structural pseudo-classes
  StyleFlagDepViewport = 1u << 4,     // breakpoints, orientation, vw/vh values
  StyleFlagDepMedia = 1u << 5,        // motion, pointer
  StyleFlagDepContainer = 1u << 6,    // container queries
  StyleFlagWatchedByDesc = 1u << 7,   // descendants test this element's state, classes or attributes
  StyleFlagWatchedBySib = 1u << 8,    // following siblings test it (peer)
  StyleFlagWatchedByAnc = 1u << 9,    // ancestors test it (has)
  StyleFlagContainer = 1u << 10,      // a query container (@container)
  StyleFlagContributes = 1u << 11,    // the element's rules style its descendants
  StyleFlagSubtreeAncDeps = 1u << 12, // some descendant has StyleFlagDepAncestors
  StyleFlagSubtreeMedia = 1u << 13,   // some descendant depends on viewport / media / containers
  StyleFlagChildPosition = 1u << 14,  // some child has StyleFlagDepPosition or StyleFlagDepSiblings
  StyleFlagPositionWatched = 1u << 15,  // other elements test this element's position (nth-child...)
  StyleFlagDepParentStyle = 1u << 16,   // reads the parent's style (`inherit` on a non-inherited property)
  StyleFlagChildParentStyle = 1u << 17, // some child has StyleFlagDepParentStyle
  StyleFlagDescendantsChanged = 1u << 18,  // transient: a descendant changed what group-has-* tests
  StyleFlagHasStale = 1u << 19,            // transient: a descendant changed what the element's own :has() tests
  // dir="auto": the cached detail::DirAuto value (both bits: no strong character), 0 until found.
  StyleFlagDirAutoLtr = 1u << 20,
  StyleFlagDirAutoRtl = 1u << 21,
  StyleFlagQueryWidthChanged = 1u << 22,   // transient: recheck container-dependent descendants
  StyleFlagContainerRenamed = 1u << 23,    // transient: an active container's name changed
};
constexpr u32 kStyleFlagDirAutoShift = 20;
constexpr u32 kStyleFlagDirAuto = StyleFlagDirAutoLtr | StyleFlagDirAutoRtl;

// The initial box and text defaults before tag rules, interned.
const Style* default_style();
// Interning for styles other modules derive: what these return is never freed.
const Style* intern_style(const Style& s);
const ShadowList* intern_shadows(const Shadow* layers, u32 count);

struct StyleMemoryStats {
  u32 styles = 0;         // distinct interned styles
  u32 scopes = 0;
  u32 shadow_lists = 0;
  u32 var_lists = 0;      // custom property lists (elements' own, values read from ancestors)
  u32 var_texts = 0;      // distinct custom property values
  u32 pseudo = 0;         // ::before / ::after style pairs
  u32 rule_lists = 0;     // lists of matched contributed rules
  u32 cache_entries = 0;  // resolution cache
  u32 class_sets = 0;     // compiled class strings (classes_stats)
  u32 quarantined = 0;    // freed styles waiting for the next sweep
  u32 sweeps = 0;
  usize bytes = 0;        // memory held by all of the above (tables included)
  usize style_bytes = 0;  // of which interned styles (with their intern table)
  usize class_bytes = 0;  // of which class sets
  usize swept_bytes = 0;  // held after the last sweep (what was in use then; 0: no sweep yet)
  usize sweep_at = 0;     // the next sweep runs when more than this is held
};
StyleMemoryStats style_memory_stats();

// Memory. Interned data lives while something references it: an element (style, style_scope,
// pseudo, class_set) or a resolution cache entry. The two-result memo for recently restyled
// elements borrows these objects until the next sweep. Global restyles invalidate that memo
// by epoch and leave it untouched until a local restyle. For a variable-only root change, a
// stale subtree read bit alone does not invalidate other documents' memos. Batch and theme sharing
// borrow objects only within the current walk. A sweep evicts cache entries not used since the
// previous sweep, then frees what nothing references. By default resolve_styles sweeps first
// when 4 MB are held, then whenever what is held grew by half of what survived the previous sweep
// (at least 256 KB, at most 32 MB): garbage stays a fraction of what is in use, and sweeps cost
// O(1) per byte interned. Sweeps never run inside a resolution: pointers read from elements stay
// valid until the next resolve_styles.
//
// The tree module calls style_release for each element it destroys (Document::on_destroy):
// without it, what destroyed elements referenced is never freed. It clears the element's style
// pointers (resolving it again restyles it as new).
void style_release(Element* el);
// A fixed budget instead of the default policy: resolve_styles sweeps when more than bytes are held
// (styles, scopes, cache, class sets...), then waits for a quarter of the budget more if what is
// in use comes near it. 0: the default policy again.
void style_set_memory_budget(usize bytes);
void style_sweep();
// A style nothing references is freed by the sweep after the one that dropped it: then its address
// can be reused by a new style. Modules keeping Element::style pointers to detect changes (layout
// and paint caches) compare style_generation() too, which changes whenever styles are freed.
u32 style_generation();

// Tests: resolve without the result cache (every style computed), to check that cached results
// equal fresh ones (that the cache key holds everything a style depends on).
void style_cache_bypass(bool on);

}  // namespace iw::ui
