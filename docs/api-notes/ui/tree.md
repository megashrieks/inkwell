Declarative UI components, call-site-keyed hooks, render-region allocation, top-layer portals, timers, and reconciliation into the persistent `ui/dom.h` element tree.

`ui/tree.h` splits rendering into three layers: throwaway `Node` descriptions bump-allocated in a component's render region, persistent component instances holding hook state and the last props copy, and persistent `Element` nodes in `Document` whose structure, classes, attributes, text, handlers, and derived state bits are reconciled with minimal mutations and targeted dirty flags.

- **Lifecycle and frame loop**: mount a root component (`ComponentFn`, or a typed function whose props type is extracted via `ComponentProps`) with `Ui::mount` (`ui.mount`), advance timers with `Ui::run_timers`, reconcile dirty subtrees with `Ui::render`, run layout effects after style and layout with `Ui::flush_layout_effects`, paint, and run post-paint effects with `Ui::flush_effects`. `Ui::next_timer` reports when the host should wake next; `Ui::unmount` runs effect cleanups children-before-parents and destroys `Document::root`.
- **Builders and modifiers**: during a component render, free functions in `iw::ui` target the active `Ui` implicitly and return `Node*` trees built with `div`, `el`, `txt`, `txt_region_runs`, `icon`, `fragment`, `component`, `provide`, `portal`, `map`, `repeat`, and `once`, plus render-region helpers `fmt`, `str`, `alloc`, `children`, `clone`, `current_ui`, and `document`. String arguments are views read when the render function returns, so copy local `String` values with `str` or `fmt`. Nodes handed from another render are immutable and must be copied with `clone` before chaining modifiers. Calling any render-time builder, helper, or hook outside an active component render (for example in an event handler, effect, timer, or unmount cleanup) panics in both debug and release builds.
- **Hooks**: free hook functions (`use_state`, `use_state_with`, `use_reducer`, `use_ref`, `use_effect`, `use_layout_effect`, `use_memo`, `use_context`, `use_id`, `use_timeout`, and `use_interval`, with unified `use_ref()` also allocating paint-offset handles) are keyed by source `Site` plus loop occurrence count, so conditional calls at distinct sites do not shift other hooks. Custom hooks accept a trailing `Site` and open a `HookScope(site)`. Calling hooks or reading/writing state inside `once` panics in debug builds.
- **Memoization and context**: `component` skips re-rendering a child component when its props compare equal (`operator==` when defined, otherwise padding-cleared byte equality), it receives no children, and no state or context changed. When `operator==` reports equality despite differing bytes, the instance keeps its prior props and pinned render region for at most 8 parent renders before re-rendering. `provide` shares trivially copyable `Context<T>` values across subtrees and portals; `context_at` queries the active provided scope for any rendered `Element`.
- **Threading and debug tools**: the first `Ui` constructed establishes the UI thread for the process; worker threads must marshal state writes back to that thread. In `IW_DEBUG` builds, `ui.set_render_logging`, `ui.render_log`, `ui.format_render_log`, `RenderReason`, `RenderEntry`, `RenderLogOptions`, and `Ui::verify` (or `UiOptions::verify`) trace re-renders and detect impure components.

Public signatures and examples share `u8`, `u32`, `u64`, `i32`, `f32`, `f64`, `usize`, `is_same`, `log_info`, `time_ns`, `IW_COUNT`, `IW_PRINTF`, and `IW_DEBUG` (`base/core.h`), `Str` and `String` (`base/str.h`), `Array` and `Slice` (`base/array.h`), `Fn` (`base/fn.h`), `rgb` (`base/math.h`), `platform::HitArea` (`platform/platform.h`), `text::ColorRun`, `text::RunFamily`, `text::RunPosition`, and `text::kRunBolder` (`text/color_run.h`), `Classes` (`ui/classes.h`), `Document`, `Element`, `Tag`, `Unit`, `Event`, `EventType`, `DirtyLayout`, `DirtyPaint`, `StateDisabled`, and `StateChecked` (`ui/dom.h`), `icons::ChevronDown` (`ui/icons.h`), and library tab primitives `Tabs`, `TabsList`, `TabsTrigger`, and `TabsContent` (`ui/components/tabs.h`). Host timer helpers include `Ui::set_timeout` (`ui.set_timeout`), `Ui::set_interval`, and `Ui::clear_timer` on `Ui`.

## Site

Source call-site location (`file`, `line`, `column`) captured automatically by default compiler builtins (`__builtin_FILE()`, `__builtin_LINE()`, `__builtin_COLUMN()`) to identify hook slots, custom hook scopes, and debug render trace sites.

- `file` is the source filename pointer (`const char*`), `line` is the 1-based line number (`u32`), and `column` is the 1-based column number (`u32`).
- Hook methods and `EffectFn` / `Callback` constructors default-capture `Site` at the caller so distinct source locations get independent hook identities without manual keys.

## type_Site.inc

Reads `value.file` from a `const Site&` parameter, illustrating how `Site` exposes the captured source filename alongside `line` and `column` for custom hooks and diagnostic wrappers. Because `Site`'s default constructor (`Site()`) uses compiler source-location intrinsics at the call site, callers never pass file or line macros manually.

## HookScope

RAII scope guard opened inside custom hook helpers to mix the caller's `Site` into the active hook-key hash so each invocation of a custom hook receives independent hook slots.

- Construct `HookScope scope(site)` at the start of a helper such as `use_count(Site site = Site())`; its destructor restores the enclosing hook scope automatically. Panics outside an active component render.
- Scopes nest arbitrarily, and `HookScope` is non-copyable and non-assignable so scope lifetimes always match lexical stack order.

## type_HookScope.inc

Defines a reusable `use_count` custom hook that accepts a trailing `Site` default argument, opens a `HookScope(site)`, and delegates to `use_state(0)` so multiple call sites never collide.

## StateHandle

Trivially copyable, generation-checked handle to a component's `use_state` storage slot, safe to capture by value in event handlers, effects, and timer callbacks.

- Stores a slot index and generation counter referencing the component's hook storage; non-trivial state types (`String`, `Array`) are owned by the hook and destroyed on unmount.
- Accessing a handle after its owning component unmounts never crashes: `alive()` returns `false`, `get()` returns a default-initialized `const T&`, and `set()` / `update()` ignore the write (logging once in debug builds).

## type_StateHandle.inc alt="A rounded bordered card button labeled Count: 0 in foreground text"

Creates integer state via `use_state(0)` and renders a styled button displaying `Count: 0` with `fmt`, capturing the `StateHandle<int>` by value in `on_click` to increment the counter on click.

## StateHandle::alive

Returns `true` while the owning component instance is still mounted and its hook slot has the matching generation, or `false` once the component has unmounted.

- Use `alive()` before performing expensive work in asynchronous callbacks or timers that only matters if the component is still mounted.
- Calling `alive()` is safe from the UI thread after unmount and does not trigger the dead-handle debug log.

## StateHandle_alive.inc

Calls `self.alive()` on a `const StateHandle<int>&` to check whether the component that owns the state slot is still mounted before acting on an asynchronous callback. When the owning component unmounts, `alive()` returns `false` so stale handles never dereference destroyed hook storage.

## StateHandle::get

Returns a `const T&` to the current stored state value, reflecting any `set()` or `update()` calls made earlier in the same event or effect immediately without waiting for the next render.

- Once the owning component unmounts, returns a shared default-initialized `const T&` so stale callbacks never dereference freed storage.
- In debug builds, calling `get()` inside a `once` callback panics because static subtrees may not read reactive state.

## StateHandle_get.inc

Calls `self.get()` on a `const StateHandle<int>&` to read the current integer state value directly inside a render function, event handler, or effect callback. Always confirm `self.alive()` before reading from a handle that may outlive its component in an asynchronous callback.

## StateHandle::set

Replaces the stored state value with `v` and schedules a re-render of the owning component (calling `UiOptions::request_frame` once until the next render) when `v` differs from the current value.

- Equality uses `operator==` when defined (plus value comparison for `String` and `Array`), unique-representation byte comparison otherwise, or always-different if neither applies; equal values are a no-op.
- Writes apply immediately so subsequent `get()` calls see `v` right away, and multiple writes before the next `Ui::render()` coalesce into one render; must be called on the UI thread and not inside `once`.

## StateHandle_set.inc

Calls `self.set(v)` on a `const StateHandle<int>&` to replace the stored value and queue a re-render whenever the new integer differs from the current state. Equal values skip dirty marking and stale handles on unmounted components are ignored safely.

## StateHandle::update

Invokes `f(T&)` to mutate the stored state value in place, then unconditionally marks the owning component dirty and requests a frame on the UI thread.

- Prefer `update` over `set` when mutating containers such as `Array` or `String` in place to avoid cloning the whole value, or when a type has no equality check.
- If the owning component has already unmounted, `f` is not invoked and the call is ignored (logging once in debug builds); panics in debug if called inside `once`.

## StateHandle_update.inc

Calls `count.update([](int& n) { ++n; })` on a `StateHandle<int>` to increment the stored counter in place and schedule a component re-render without copying the state value. In-place updates always mark the owning component dirty and invoke `UiOptions::request_frame` while the handle remains alive.

## Ref

Trivially copyable, generation-checked handle to mutable per-instance storage created by `use_ref` that persists across renders without scheduling re-renders when written.

- Common uses include holding reconciled `Element*` pointers (via `Node::ref`), mutable scratch buffers, previous render values, or drag/animation bookkeeping across events.
- Like `StateHandle`, the slot is destroyed when the component unmounts, after which `ptr()` returns `nullptr`, `get()` returns a shared default `T&`, and `set()` becomes a no-op.

## type_Ref.inc

Calls `use_ref(0)` inside a component render to allocate a persistent `Ref<int>` slot initialized to `0` whose value survives re-renders without triggering new renders on mutation. Subsequent renders at the same hook position return a handle to the existing slot and discard the initial argument.

## Ref::ptr

Returns a pointer `T*` to the stored ref value while the owning component is mounted, or `nullptr` once the component has unmounted or for a default-constructed `Ref<T>`.

- Prefer `ptr()` over `get()` inside asynchronous callbacks, timers, or event listeners that might outlive the component so you can guard writes with a null check.
- Reading or writing through the returned pointer does not schedule a component render or request a frame.

## Ref_ptr.inc

Checks `count.ptr()` inside `increment_if_mounted`, incrementing the stored integer and returning `true` while the component is mounted, or returning `false` cleanly after unmount. This pattern avoids separate `alive()` and `get()` checks when a captured ref runs from an external timer or background event.

## Ref::get

Returns a mutable reference `T&` to the stored ref value while the owning component is mounted, or a shared fallback default `T&` once the component has unmounted.

- Convenient inside synchronous render functions and mounted handlers where the component is guaranteed to be alive.
- Mutating the returned reference updates the slot immediately without marking the component dirty; use `ptr()` when a callback may run after unmount.

## Ref_get.inc

Calls `self.get()` on a `const Ref<int>&` to obtain a mutable reference to the stored integer inside the ref slot without triggering a re-render. The caller must ensure the owning component is still mounted; use `Ref::ptr()` whenever liveness is uncertain.

## Ref::set

Assigns `move(v)` into the ref slot when the owning component is still mounted, and does nothing if the handle is default-constructed or its component has unmounted.

- Updating a `Ref<T>` never marks the component dirty and never invokes `UiOptions::request_frame`; use `StateHandle<T>` when the visual output depends on the value.
- Safe to call with non-trivial types (`String`, `Array`) whose old value is replaced in place.

## Ref_set.inc

Calls `self.set(v)` on a `const Ref<int>&` to store a new integer in persistent component storage without scheduling a re-render of the owning component. If the component has already unmounted, `set` returns immediately without touching freed memory.

## Context

Typed key for passing values down a component subtree via `provide` and reading them in descendants via `use_context` or `context_at` without threading props through intermediate layers.

- Declare each `Context<T>` with static storage duration (global or `static constexpr`): the context's identity is the memory address `&ctx`, not its type `T`.
- `fallback` holds the default `T` returned by `use_context` whenever no enclosing `provide` supplies a value for that context address (`Context()` value-initializes `fallback`; `explicit Context(T v)` sets it to `v`).

## type_Context.inc

Declares a `static constexpr Context<int> level{1}` with fallback `1` and reads it via `use_context(level)`, returning the nearest provided value or `1` when no provider wraps the component. Each `Context<T>` is identified by its static object address, so declaring it `static constexpr` keeps the identity stable across renders.

## EffectFn

Implicitly constructed wrapper passed to `use_effect` and `use_layout_effect` that captures both the effect callback and the caller's source `Site` for hook keying.

- Accepts any callable returning `void` (no cleanup) or returning a cleanup callable convertible to `Fn<void()>` (run before the next effect execution and on unmount).
- The `fn` member normalizes both forms to `Fn<Fn<void()>()>`, returning a null `Fn<void()>` when the supplied lambda returns `void`.

## type_EffectFn.inc

Constructs an `EffectFn` from a `void`-returning lambda that logs `"Mounted"` via `log_info`, then passes it to `use_effect(mounted)` so it runs once after mount. Because the lambda returns `void` rather than a cleanup callable, `EffectFn` automatically records a null cleanup handle.

## Callback

Implicitly constructed wrapper passed to `use_timeout` and `use_interval` that bundles a `Fn<void()>` timer callback with the caller's source `Site` for hook keying.

- Capturing `Site` inside `Callback` lets variadic `use_timeout(cb, ms, deps...)` accept arbitrary dependency arguments after `ms` without losing call-site hook identity.
- On every render where the timer stays active, `Ui` refreshes the stored callback from `cb.fn` so the firing timer always invokes the latest closure without restarting the countdown.

## type_Callback.inc

Constructs a `Callback` from a lambda logging `"Ready"` and schedules a one-shot 50 ms hook timer with `use_timeout(ready, 50)` that cancels automatically on unmount. Wrapping a callable in `Callback` keeps timer and cleanup registration non-templated behind `Fn<void()>` storage.

## TimerId

Opaque, generation-checked identifier returned by `Ui::set_timeout` and `Ui::set_interval` and passed to `Ui::clear_timer` to cancel a pending timer.

- Default-constructed `TimerId` values have index `0` and never match an active timer, so clearing an unset or already-fired `TimerId` is a safe no-op.
- Generation counters prevent clearing a newly allocated timer that reused a freed slot index after the original timer fired or was cancelled.

## type_TimerId.inc

Calls `self.clear_timer(id)` on a `Ui&` with a `TimerId` handle, cancelling the scheduled timeout or interval if it is still active and ignoring already-fired or stale IDs. Passing a zero `TimerId` or cancelling the same handle twice is always a safe no-op.

## deps

Returns an empty `DepList<>` representing zero dependencies for `use_memo`.

- Passing `deps()` to `use_memo` computes the memoized value once on mount and reuses it on every subsequent render until the component unmounts.
- Do not pass `deps()` to `use_effect` or `use_layout_effect` (those wrap variadic arguments into `DepList<DepList<>>` and re-run on every render); for mount-only effects, simply omit dependency arguments (`use_effect(fn)`).

## deps.inc

Calls `deps()` with no arguments to construct an empty dependency list (`DepList<>`) suitable for generic helpers wrapping `use_memo`. Passing `deps()` to `use_memo` computes the memoized value once on mount, whereas mount-only `use_effect` and `use_layout_effect` calls omit dependency arguments altogether (`use_effect(fn)`).

## deps-1

Packs one or more dependency values into a `DepList<H, T...>` for passing multiple dependencies to `use_memo(fn, deps(a, b, ...))`.

- Dependencies are stored by value inside the hook and compared via `operator==` (with `Str` and string literals copied into owned `String` storage so transient views stay comparable across renders).
- `use_effect`, `use_layout_effect`, and `use_timeout` accept variadic dependencies directly, whereas `use_memo` takes a single dependency or a `deps(...)` pack.

## deps2.inc

Calls `deps(3, true)` to bundle an `int` and a `bool` into a two-element dependency list (`DepList<int, bool>`) that can be passed as the dependency argument to `use_memo`. Both values are compared element-by-element on each render so recomputation runs only when either dependency changes.

## Reducer

Trivially copyable handle returned by `use_reducer`, pairing a `StateHandle<S>` (`state`) with a pure transition function pointer `S (*reduce)(const S&, const A&)`.

- Safe to capture by value in event handlers and callbacks just like `StateHandle<S>`.
- Exposes `get()` to read the current state and `dispatch(action)` to compute `reduce(state.get(), action)` and commit it through `state.set(...)`.

## type_Reducer.inc

Calls `self.get()` on a `const Reducer<int, int>&` to read the reducer's current state value directly without modifying state or triggering a re-render. The returned `const int&` stays valid until the next `dispatch` mutates the slot or the owning component unmounts.

## Reducer::get

Returns a `const S&` reference to the reducer's current state by forwarding to `state.get()`.

- Reflects the result of any `dispatch()` call made earlier in the same event or effect immediately without waiting for a render pass.
- Returns a default-initialized `const S&` once the owning component has unmounted.

## Reducer::dispatch

Computes `reduce(state.get(), action)` and stores the result via `state.set(...)` on the UI thread when `state.alive()` is `true`.

- If the owning component has already unmounted (`!state.alive()`), `reduce` is not called and the dispatch is ignored silently.
- Because `dispatch` commits through `state.set(...)`, returning a state equal to the previous state skips scheduling a re-render.

## Reducer_dispatch.inc

Calls `self.dispatch(action)` on a `const Reducer<int, int>&` to run the reducer transition function against the current state and schedule a re-render if the state changed. When the reducer returns a value equal to the previous state, no dirty mark or frame request is issued.

## Node

Render-region description of one element, component, fragment, context provider, portal, or static `once` subtree, returned by `Ui` builders and reconciled into persistent `Element` instances during `Ui::render()`.

- Valid only for the lifetime of the render region that allocated it (and any pinned dependent regions); never store `Node*` inside `use_state` or `use_ref` (enforced by static assertion).
- Modifiers chain by returning `Node*`. `key(...)` applies to any `Node` kind, whereas element modifiers (`attr`, `data`, `aria`, `var`, `style_num`, `role`, `test_id`, `placeholder`, `window_area`, boolean attributes, `value`, `default_value`, `tab_index`, `focusable`, `on*`, `ref`) require an element node: calling them on a component, fragment, provider, or portal panics in debug builds and logs once then ignores the call in release builds. Modifying a node from another render (such as from `children()`) panics in debug builds; call `clone(n)` first.

## type_Node.inc alt="A rounded primary button labeled Save in high-contrast primary foreground text"

Builds a styled primary `Tag::Button` element with `el` and chains `->aria("label", "Save changes")` to attach an accessible label attribute onto the returned `Node*`. Because every builder returns `Node*`, attributes, keys, and event handlers chain fluently on a single expression.

## Node::key

Assigns a numeric `u64` reconciliation key to this node so siblings match the persistent element or component instance with the same key and type regardless of position changes.

- Works on every `Node` kind (elements, components, fragments, providers, portals, and `once` nodes) within its enclosing sibling list or `map` / `repeat` fragment.
- Keying items in dynamic lists preserves component hook state, focus, and DOM elements when items are inserted, removed, or reordered, avoiding positional state shifts.

## Node_key.inc

Calls `self.key(1)` on a `Node&` to attach the numeric reconciliation key `1` so the reconciler preserves this node's element or component identity across sibling reorders. Keys are scoped to the immediate parent's child list and prevent hook state or DOM elements from shifting to neighboring siblings.

## Node::key-1

Hashes a `Str` key with a fixed seed (`hash_bytes(k.ptr, k.len(), 0x6b6579)`) and assigns the resulting `u64` reconciliation key via `Node::key(u64)`.

- Convenient when list items are naturally identified by stable string IDs such as filenames, tab values, or route segments rather than integer IDs.
- The string view is hashed immediately during render and does not need to outlive the `key` call.

## Node_key2.inc

Calls `self.key("Notes")` on a `Node&` to derive a deterministic 64-bit reconciliation key from the string `"Notes"` so the node keeps its identity across sibling changes. String keys hash with `hash_bytes` into the same `u64` key slot as integer keys and never copy the string into persistent storage.

## Node::attr

Sets an attribute `name` to `value` on an element node, replacing the existing entry in place if `name` was already set on this node during the same render.

- Attribute names beginning with `"--"` act as inline custom properties inherited through the cascade (`ui/cascade.h`); boolean attributes are stored with an empty `Str` value.
- Both `name` and `value` are `Str` views read when the render commits; copy temporary strings with `str` or `fmt`. Requires an element node.

## Node_attr.inc

Calls `self.attr("data-state", "open")` on a `Node&` to attach the `"data-state"` attribute with value `"open"` for styling selectors, accessibility queries, and test assertions. Neither `name` nor `value` is copied by `Node::attr`; literals are safe directly, while transient buffers must be copied with `str` or `fmt`.

## Node::data

Sets a `data-<name>` attribute on an element node by formatting `"data-"` followed by `name` into the current render region and forwarding to `Node::attr`.

- For example, `->data("state", "open")` writes attribute `data-state="open"`, matched by utility selectors such as `data-[state=open]:...`.
- Requires an element node; only the `"data-"`-prefixed name is copied into the render region while `value` is stored as an uncopied `Str` view (copy transient values with `str` or `fmt`).

## Node_data.inc

Calls `self.data("state", "open")` on a `Node&` to attach the `data-state="open"` attribute on an element node without manually prefixing the `"data-"` namespace. Only the `"data-"`-prefixed name is formatted into the render region while `value` stays an uncopied `Str` view until commit, so copy transient values with `str` or `fmt`.

## Node::aria

Sets an `aria-<name>` accessibility attribute on an element node by formatting `"aria-"` followed by `name` into the current render region and forwarding to `Node::attr`.

- Used by `ui/a11y.h` to expose accessible names, descriptions, expanded/selected/pressed states, live regions, and relationships (`aria-controls`, `aria-labelledby`, `aria-describedby`).
- Requires an element node; `value` must remain valid until the render pass commits (use `str` or `fmt` for dynamic strings).

## Node_aria.inc

Calls `self.aria("label", "Save changes")` on a `Node&` to write `aria-label="Save changes"` onto an element node so assistive technology announces a descriptive button name. Prefixing with `"aria-"` happens inside the render region so callers pass only the unprefixed ARIA attribute suffix.

## Node::var

Sets an inline custom property `name` (such as `"--sidebar-width"`) to `value` on an element node by forwarding to `Node::attr(name, value)`.

- Inherited down the element subtree and readable by utility classes such as `w-(--sidebar-width)` or color/spacing `var(...)` references.
- In debug builds, logs a warning once per component if `name` does not start with `"--"`, catching accidental attribute writes where a custom property was intended.

## Node_var.inc

Calls `self.var("--sidebar-width", "16rem")` on a `Node&` to bind the inline custom property `--sidebar-width` to `"16rem"` for cascade inheritance in the element's subtree. During commit, the custom property is written to the element's inline style and triggers style recalculation when its value changes.

## Node::style_num

Binds an element-local numeric layout variable `name` (starting with `"--"`, length greater than 2) to a finite `f32` `value` with `Unit` (currently only `Unit::Percent`) without string formatting or inheritance.

- Read by layout utilities such as `basis-(--panel-a)` on the same element; unlike `Node::var`, numeric bindings are local to the element and avoid allocating or parsing CSS text every drag frame.
- Ignores invalid names (logging in debug builds when `name` does not start with `"--"` or has length 2), non-finite values (`NaN`, infinity), or units other than `Unit::Percent`.

## Node_style_num.inc

Calls `self.style_num("--panel-a", 37.5f, Unit::Percent)` on a `Node&` to bind a local percentage layout value for resizable split panes without formatting text custom properties. The name must begin with `"--"` and use `Unit::Percent` with a finite number; invalid arguments are ignored.

## Node::role

Sets the `role` attribute to `r` on an element node (`->attr("role", r)`), overriding the element's implicit `Tag`-derived accessibility role (`ui/a11y.h`).

- Common values include `"dialog"`, `"menu"`, `"menuitem"`, `"tab"`, `"tabpanel"`, `"status"`, `"alert"`, and `"presentation"`.
- Requires an element node; the view `r` must remain valid until reconciliation finishes.

## Node_role.inc

Calls `self.role("status")` on a `Node&` to assign the explicit `"status"` accessibility role so status updates inside the element are exposed as a live status region. This is a shorthand for `attr("role", "status")` and overrides the tag's implicit accessibility role.

## Node::test_id

Sets the `data-testid` attribute to `v` on an element node (`->attr("data-testid", v)`), enabling deterministic lookups with `Screen::get_by_test_id` and `Screen::query_by_test_id` (`ui/testing.h`).

- Prefer semantic queries (role, label, text) when testing user-facing behavior and use `test_id` for structural containers or disambiguating repeated widgets.
- Requires an element node; `v` must stay alive through the current render commit.

## Node_test_id.inc

Calls `self.test_id("save-button")` on a `Node&` to attach `data-testid="save-button"`, making the reconciled element easy to locate in headless UI tests. Unlike `id`, `data-testid` does not participate in document ID uniqueness or accessibility label references.

## Node::placeholder

Sets the `placeholder` attribute to `v` on an element node (`->attr("placeholder", v)`), displayed inside empty `Tag::Input` and `Tag::TextArea` controls.

- Reconciliation updates `DirtyStyle` when placeholder visibility changes on a text control so placeholder styling (`placeholder:...`) stays synchronized with empty vs non-empty text.
- Requires an element node; copy dynamic placeholder strings into the render region with `str` or `fmt`.

## Node_placeholder.inc

Calls `self.placeholder("Notes")` on a `Node&` to set the `placeholder` attribute shown inside an empty input or textarea before the user enters text. The reconciled attribute updates whenever the rendered string changes and disappears from the element if omitted on a later render.

## Node::window_area

Marks an element node with `data-window-area` corresponding to a `platform::HitArea` (`platform/platform.h`), such as title-bar caption drag regions or custom minimize, maximize, and close buttons.

- Read by `use_window_areas` (`ui/window.h`) in custom-chrome windows to map border-box regions to native window hit-test areas.
- Requires an element node; implemented by setting the `data-window-area` attribute to the hit area's canonical name.

## Node_window_area.inc

Calls `self.window_area(a)` on a `Node&` with a `platform::HitArea` argument to tag a custom title-bar or window-control element for native window hit testing. Passing `platform::HitArea::Caption` marks draggable title-bar regions while `Client` keeps interactive child buttons clickable.

## Node::disabled

Conditionally sets the boolean `disabled` attribute (with an empty value when `on` is `true`, default `true`) on an element node, deriving `StateDisabled` on the reconciled `Element`.

- Passing `false` leaves the attribute absent (it does not remove an earlier `disabled(true)` set on the same node in the same render).
- Setting `StateDisabled` blocks pointer press dispatch, clears active press state, invalidates text input if focus lies inside the disabled subtree, and enables `disabled:` utility styles.

## Node_disabled.inc

Calls `self.disabled()` on a `Node&` (using the default `on = true`) to attach the boolean `disabled` attribute and derive `StateDisabled` on the reconciled element. Passing `false` omits the attribute cleanly so conditional disabling needs no branching around the builder chain.

## Node::checked

Conditionally sets the boolean `checked` attribute (empty value when `on` is `true`, default `true`) on an element node, deriving `StateChecked` on the reconciled `Element`.

- Passing `false` omits the attribute so `checked:` selectors and accessibility checked state reflect the unchecked state.
- Requires an element node; typically paired with checkbox, radio, or switch roles and `aria-checked` when building custom controls.

## Node_checked.inc

Calls `self.checked()` on a `Node&` (using the default `on = true`) to attach the boolean `checked` attribute so `checked:` utilities and derived checked state activate. Passing `false` removes the attribute on reconciliation so toggled controls stay synchronized with component state.

## Node::indeterminate

Conditionally sets the boolean `indeterminate` attribute (empty value when `on` is `true`, default `true`) on an element node, deriving `StateIndeterminate` on the reconciled `Element`.

- Used for tri-state checkboxes whose children are partially selected so `indeterminate:` styles can render a mixed indicator.
- Passing `false` omits the attribute; requires an element node.

## Node_indeterminate.inc

Calls `self.indeterminate()` on a `Node&` (using the default `on = true`) to mark a checkbox element with the boolean `indeterminate` attribute for mixed selection styling. Passing `false` clears the attribute on commit so tri-state parent checkboxes transition back to checked or unchecked.

## Node::read_only

Conditionally sets the boolean `readonly` attribute (empty value when `on` is `true`, default `true`) on an element node, deriving `StateReadOnly` on the reconciled `Element`.

- Note that the method name is `read_only` while the emitted attribute name is `"readonly"`.
- On focused text controls, toggling `StateReadOnly` invalidates text-input editing state so the control still permits selection and copy while rejecting edits.

## Node_read_only.inc

Calls `self.read_only()` on a `Node&` (using the default `on = true`) to attach the boolean `readonly` attribute so text controls permit focus and selection while disallowing edits. Note that the C++ helper uses an underscore while the reconciled DOM attribute name is `readonly`.

## Node::required

Conditionally sets the boolean `required` attribute (empty value when `on` is `true`, default `true`) on an element node, deriving `StateRequired` on the reconciled `Element`.

- Enables `required:` utility styling and informs accessibility and form validation logic that the control must hold a non-empty value before submission.
- Passing `false` omits the attribute; requires an element node.

## Node_required.inc

Calls `self.required()` on a `Node&` (using the default `on = true`) to attach the boolean `required` attribute and derive `StateRequired` on a form input element. Passing `false` omits the attribute so form validation rules can toggle dynamically across renders.

## Node::open

Conditionally sets the boolean `open` attribute (empty value when `on` is `true`, default `true`) on an element node, deriving `StateOpen` on the reconciled `Element`.

- Enables `open:` utility selectors on collapsible sections, disclosures, and dialogs without maintaining a separate `data-state` attribute when native open state suffices.
- Passing `false` omits the attribute; requires an element node.

## Node_open.inc

Calls `self.open()` on a `Node&` (using the default `on = true`) to attach the boolean `open` attribute so `open:` utility styles apply to the reconciled element. Disclosures, menus, and dialogs toggle this flag to drive both accessibility state and CSS transitions.

## Node::value

Sets the controlled text value `v` of a `Tag::Input` or `Tag::TextArea` element node, ensuring reconciliation keeps `Element::text` synchronized with `v` on every render.

- When the user types into a controlled input, `Ui::set_element_text` updates `Element::text` immediately and schedules a re-render of the owning component; if handlers do not store the new text in state, the re-render reverts the element to `v`.
- Overrides any `Node::default_value` call on the same node; without `value()`, reconciliation leaves the input's user-edited text untouched.

## Node_value.inc

Calls `self.value("Notes")` on a `Node&` to bind a controlled text value onto an input or textarea node so every render reconciles the control's text to `"Notes"`. Pair `value` with `on_input` so user edits update component state instead of being overwritten on the next render.

## Node::default_value

Sets the initial text `v` of an uncontrolled `Tag::Input` or `Tag::TextArea` element node, applied once when the underlying `Element` is first created and then left to user edits.

- Subsequent renders with different `default_value` strings do not overwrite what the user has typed unless the element is unmounted and recreated (for example, by changing its `key`).
- Ignored if `Node::value` has already been called on the same node (a controlled value always wins).

## Node_default_value.inc

Calls `self.default_value("Notes")` on a `Node&` to seed a newly created uncontrolled input or textarea element with `"Notes"` while allowing the user to edit it freely afterward. Subsequent renders ignore `default_value` unless the element is unmounted and re-created with a new key.

## Node::tab_index

Sets keyboard tab-order participation on an element node: `i >= 0` makes the element focusable and tabbable (`Element::tab_index = i`, with positive indices visited before `0`), while `i < 0` makes it programmatically focusable but skipped by Tab (`Element::tab_index = -2`).

- When `tab_index` is not called, natively focusable elements (`Tag::Button`, `Tag::Input`, `Tag::TextArea`, and `Tag::A` with an `href` attribute) default to `tab_index = 0`, and other elements default to `-1` (not focusable).
- Calling `tab_index` also makes the element focusable unless `Node::focusable(false)` explicitly disables focusability.

## Node_tab_index.inc

Calls `self.tab_index(1)` on a `Node&` to make the element focusable and place it ahead of default `0`-indexed controls in keyboard Tab traversal order. Negative values make an element programmatically focusable without including it in sequential keyboard Tab navigation.

## Node::focusable

Explicitly sets `Element::focusable` to `on` on an element node without altering `Element::tab_index`.

- Passing `true` on a non-native element makes it programmatically focusable (and click-focusable) while leaving `Element::tab_index == -1` (outside Tab order) unless `Node::tab_index` is also called.
- Passing `false` overrides both native focusability (such as on `Tag::Button`) and any `Node::tab_index` call on the same node.

## Node_focusable.inc

Calls `self.focusable(true)` on a `Node&` so the reconciled element accepts programmatic and pointer focus even when its `Tag` is not natively focusable. Unlike `tab_index`, calling `focusable` leaves the element's `tab_index` value unchanged.

## Node::on

Attaches an event handler `fn` for `EventType` `type` on an element node, running in the bubble phase when `capture` is `false` (default) or the capture phase when `capture` is `true`.

- A null `Fn` adds nothing and returns `this`; multiple `on` calls for the same `EventType` append in registration order and run sequentially during event dispatch (`ui/events.h`).
- Handler lists are replaced on each render so closures always observe the latest render's captured values; requires an element node.

## Node_on.inc

Calls `self.on(EventType::PointerDown, fn)` on a `Node&` to register a bubble-phase `PointerDown` handler directly using the general `EventType` registration API. Use `on` whenever a helper writes generic event wiring or needs a capture-phase listener by passing `true` as the third argument.

## Node::on_click

Convenience wrapper around `Node::on(EventType::Click, ...)` that accepts either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr` (no-op).

- Zero-argument `Fn<void()>` or lambdas are adapted automatically (copying `Fn<void()>` into the render region when needed) so simple handlers do not need an unused `Event&` parameter.
- Runs during the bubble phase when a pointer click or keyboard activation dispatches `EventType::Click` on the element or a descendant.

## Node_on_click.inc

Attaches a `Click` event handler to `control` with `control->on_click(handle)`, returning the modified `Node*` for fluent chaining inside a component render. The handler runs during the bubble phase and is replaced cleanly on each render without leaking previous closures.

## Node::on_context_menu

Convenience wrapper around `Node::on(EventType::ContextMenu, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires on secondary-button click or keyboard context-menu invocation so components can open a custom `ContextMenu` at `e.pos` and call `e.prevent_default()`.
- Runs in the bubble phase; requires an element node.

## Node_on_context_menu.inc

Attaches a `ContextMenu` event handler to `control` with `control->on_context_menu(handle)`, enabling custom context menus to open on secondary click or menu key press. Handlers read pointer coordinates from `Event::pos` to anchor a portal menu near the user's cursor.

## Node::on_double_click

Convenience wrapper around `Node::on(EventType::DoubleClick, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Dispatched when two primary pointer clicks land within the platform double-click time and distance threshold on the target element.
- Runs in the bubble phase; requires an element node.

## Node_on_double_click.inc

Attaches a `DoubleClick` event handler to `control` with `control->on_double_click(handle)` to react to rapid double-clicks on list rows, tree nodes, or editable labels. Returning `Node*` lets callers chain double-click handling directly alongside single-click selection handlers.

## Node::on_pointer_down

Convenience wrapper around `Node::on(EventType::PointerDown, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires immediately when a pointer button presses down over the element, making it ideal for starting drags, pressing menus open, or calling `e.prevent_default()` to suppress focus changes.
- Runs in the bubble phase; requires an element node.

## Node_on_pointer_down.inc

Attaches a `PointerDown` event handler to `control` with `control->on_pointer_down(handle)` to intercept pointer press events before a click completes. Drag handles and splitters commonly inspect `Event::button` and `Event::pos` here to begin tracking pointer movement.

## Node::on_pointer_up

Convenience wrapper around `Node::on(EventType::PointerUp, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires when a pressed pointer button is released over the element (or on the capturing element if pointer capture is active).
- Runs in the bubble phase; requires an element node.

## Node_on_pointer_up.inc

Attaches a `PointerUp` event handler to `control` with `control->on_pointer_up(handle)` to finalize pointer interactions when a mouse button or touch contact lifts. Pair with `on_pointer_down` when a custom control needs separate press and release feedback.

## Node::on_pointer_enter

Convenience wrapper around `Node::on(EventType::PointerEnter, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires when the pointer enters the element's hit-test subtree without bubbling from child transitions (matching `EventType::PointerEnter` semantics in `ui/events.h`).
- Commonly used by hover cards, tooltips, and menu triggers to open delayed hover overlays.

## Node_on_pointer_enter.inc

Attaches a `PointerEnter` event handler to `control` with `control->on_pointer_enter(handle)` to react when the pointer moves onto the control without child-transition noise. Tooltips and hover previews use this event to arm reveal timers only when entering the outer trigger.

## Node::on_pointer_leave

Convenience wrapper around `Node::on(EventType::PointerLeave, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires when the pointer exits the element and all of its descendants without bubbling across internal child boundaries.
- Commonly paired with `Node::on_pointer_enter` to close tooltips or clear hover previews.

## Node_on_pointer_leave.inc

Attaches a `PointerLeave` event handler to `control` with `control->on_pointer_leave(handle)` to react when the pointer exits the element's subtree. Unlike move events, `PointerLeave` fires only once the pointer leaves both the element and all of its descendants.

## Node::on_key_down

Convenience wrapper around `Node::on(EventType::KeyDown, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires while the element (or a descendant, via bubbling) holds keyboard focus whenever a key is pressed or auto-repeats, supplying `e.key`, `e.mods`, and `e.repeat`.
- Call `e.prevent_default()` inside the handler to suppress default activation, scrolling, or text-editing actions.

## Node_on_key_down.inc

Attaches a `KeyDown` event handler to `control` with `control->on_key_down(handle)` to inspect keyboard shortcuts, arrow navigation, or Escape dismissal while the control is focused. Call `e.prevent_default()` inside the handler when suppressing built-in scrolling or form activation.

## Node::on_key_up

Convenience wrapper around `Node::on(EventType::KeyUp, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires in the bubble phase when a held key is released while the element or one of its descendants holds keyboard focus.
- Useful for ending hold-to-preview modes or tracking modifier key releases paired with `Node::on_key_down`.

## Node_on_key_up.inc

Attaches a `KeyUp` event handler to `control` with `control->on_key_up(handle)` to observe key release events bubbling from a focused control. Use `on_key_up` for press-and-hold interactions or release-triggered activation without affecting repeat keystrokes.

## Node::on_text

Convenience wrapper around `Node::on(EventType::Text, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires when translated UTF-8 text input arrives at the focused element (carried in `e.text`), before higher-level control value changes.
- Call `e.prevent_default()` to intercept or filter typed characters on custom focusable widgets.

## Node_on_text.inc

Attaches a `Text` event handler to `control` with `control->on_text(handle)` to process committed UTF-8 character input on a focused custom widget. The committed string arrives in `Event::text`, already translated through the platform keyboard layout and IME.

## Node::on_focus

Convenience wrapper around `Node::on(EventType::Focus, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires when keyboard or pointer focus moves onto the element (see `ui/events.h` for bubbling and `EventType::FocusIn` differences).
- Commonly used to select text on entry, announce status, or open autocomplete popups on focus.

## Node_on_focus.inc

Attaches a `Focus` event handler to `control` with `control->on_focus(handle)` to react when the reconciled element receives keyboard or pointer focus. Because `Focus` does not bubble, this callback runs only when `control` itself becomes the focused element.

## Node::on_blur

Convenience wrapper around `Node::on(EventType::Blur, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires when focus leaves the element for another element or clears from the document.
- Commonly used to commit edited field values, run field-level validation, or dismiss focus-driven popups.

## Node_on_blur.inc

Attaches a `Blur` event handler to `control` with `control->on_blur(handle)` to validate or commit state when focus moves away from the element. Like `Focus`, `Blur` targets only the blurred element itself without bubbling to ancestors.

## Node::on_input

Convenience wrapper around `Node::on(EventType::Input, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- On `Tag::Input` and `Tag::TextArea`, fires on every user edit with `e.text` holding the updated string; controlled inputs capture `StateHandle<String>` and call `val.set(String(e.text))` here.
- Runs in the bubble phase; requires an element node.

## Node_on_input.inc

Attaches an `Input` event handler to `control` with `control->on_input(handle)` so controlled text fields receive every live edit in `Event::text`. Updating component state from `on_input` keeps a controlled `Node::value` binding synchronized on every keystroke.

## Node::on_change

Convenience wrapper around `Node::on(EventType::Change, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- On `Tag::Input` and `Tag::TextArea`, fires when an edited value is committed (such as on blur or pressing Enter in a single-line input) rather than on every keystroke.
- Runs in the bubble phase; requires an element node.

## Node_on_change.inc

Attaches a `Change` event handler to `control` with `control->on_change(handle)` to respond when a user commits an edited value on blur or Enter. Use `on_change` instead of `on_input` when expensive validation or persistence should wait until editing finishes.

## Node::on_submit

Convenience wrapper around `Node::on(EventType::Submit, ...)` accepting either a `void(Event&)` callback, a zero-argument `void()` callback, or `nullptr`.

- Fires on `Tag::Form` elements when the user submits the form by pressing Enter inside an input or activating a submit button inside the form.
- Runs in the bubble phase; requires an element node.

## Node_on_submit.inc

Attaches a `Submit` event handler to `control` with `control->on_submit(handle)` so a `Tag::Form` element validates and processes form submissions. Call `e.prevent_default()` inside the handler to intercept submission and trigger application-defined state updates.

## Node::ref

Binds a `Ref<Element*>` slot to an element node so the reconciler writes the live `Element*` into the ref after the render pass commits and resets it to `nullptr` when the element is destroyed or detached from that ref.

- Available in layout effects (`use_layout_effect`), post-paint effects (`use_effect`), and event handlers once the element commits; during the initial render itself, the ref still holds `nullptr`.
- Rebinding a different ref clears the previous ref automatically before committing the new one; requires an element node.

## Node_ref.inc

Calls `self.ref(r)` on a `Node&` with a `Ref<Element*>` handle so the component receives the reconciled `Element*` pointer after commit for measurement or focus management. When the node unmounts, the reconciler automatically resets the ref slot back to `nullptr`.

## Node::ref-1

Binds a paint-offset handle (`detail::PaintRef`, returned by the zero-argument `use_ref()` overload) to an element node so `handle->set_translate(dx, dy)` can translate the element in absolute logical pixels at paint time without triggering layout.

- Calling `set_translate(dx, dy)` updates the element's live paint translation, marks paint geometry dirty, and invokes `UiOptions::request_frame` once until painted, ignoring non-finite coordinates or unchanged offsets.
- Clears automatically when the bound element unmounts or is replaced; requires an element node.

## paint_ref.inc alt="A rounded primary button-style badge labeled Move in primary foreground text"

Calls the zero-argument `use_ref()` overload to create a paint-offset handle, binds it to a styled `"Move"` box with `->ref(handle)`, and translates the painted box by `(12, 0)` logical pixels on click without triggering relayout.

## UiOptions

Host callback and verification configuration stored in `Ui::options` to integrate `Ui` with a windowing runtime (`ui/runtime.h`) or headless test harness (`ui/testing.h`).

- `request_frame`: called once when state, context, timer registration, or a paint-only ref offset requires a new frame, until the next `Ui::render()` or paint resets the flag.
- `now`: monotonic nanosecond clock (`u64()`) used by timers and `Ui::now()`; falls back to `time_ns()` when null.
- `focus`: host callback invoked by `Ui::focus(Element*)` to move document keyboard focus (`ui/events.h` or `Screen`).
- `text_changed`: invoked after reconciliation or `Ui::set_element_text` replaces text on a `Tag::Input` or `Tag::TextArea` so `ui/text_input.h` synchronizes its editor buffer.
- `verify`: default `false`; when `true`, `Ui::render()` automatically runs `Ui::verify()` after each render pass and logs any impurity report (doubles render cost; intended for tests and debugging).

## type_UiOptions.inc

Reads `value.request_frame` from a `const UiOptions&`, demonstrating how host code inspects or wires the frame-request callback alongside `now`, `focus`, `text_changed`, and `verify`. Any unset callback falls back to built-in defaults such as `time_ns()` for monotonic timestamps.

## RenderStats

Per-pass reconciliation counters populated by `Ui::render()` and read via `Ui::stats()` (reset to zero at the start of every `Ui::render()` call).

- Component counters: `rendered` (component renders executed) and `skipped` (memoized component subtrees skipped without running their render function).
- Element counters: `touched` (elements reconciled), `created` (new elements allocated), `removed` (elements destroyed), `inserted` (elements inserted into a parent, created or moved), `moved` (existing elements reordered within their parent), `changed` (existing elements whose classes, attributes, state, or text changed), and `node_bytes` (render-region bytes allocated during the pass).

## type_RenderStats.inc

Reads `value.rendered` from a `const RenderStats&` returned by `Ui::stats()` to inspect how many component render functions ran during the most recent `Ui::render()` pass. Compare `rendered` against `skipped` (and element counters `touched`, `created`, `removed`, `inserted`, `moved`, `changed`, `node_bytes`) to verify that memoized subtrees avoid redundant work.

## RenderReason

Debug-only (`IW_DEBUG`) enum recording why a component rendered in a `RenderEntry` captured by `Ui::render_log()`.

- `Forced`: initial mount or explicit forced render.
- `State`: a `StateHandle` belonging to the component changed (`RenderEntry::hook` gives the 0-based hook index).
- `Parent`: the parent rendered and this child was not skipped by memoization (for example, because it received children).
- `Props`: props compared unequal (`RenderEntry::prop` and `RenderEntry::first_diff_byte` identify where props differed when available).
- `Context`: a subscribed `Context<T>` provider value changed.

## type_RenderReason.inc

Under `#if IW_DEBUG`, iterates `ui.render_log()` and counts how many `RenderEntry` records had `e.reason == RenderReason::Props`, showing how debug traces isolate props-driven re-renders. Because `render_log()` is a debug-only API, guarding callers with `#if IW_DEBUG` keeps release builds clean.

## RenderEntry

Debug-only (`IW_DEBUG`) record of a single component render attempt stored in `Ui::render_log()`.

- `component` is the component name (`Str`), `instance` is its unique numeric instance ID (`u32`), `reason` is the `RenderReason`, and `pass` is the 1-based layout/render pass within the frame (default `1`).
- `hook`, `prop`, and `first_diff_byte` default to `-1` and hold the triggering hook index, prop index, or first differing byte offset when applicable; `function` is the component function pointer (`AnyFn`) and `site` records the dynamic call site (`Site`).

## type_RenderEntry.inc

Under `#if IW_DEBUG`, inspects a `const RenderEntry&` and returns `e.first_diff_byte` when `e.reason == RenderReason::Props` or `e.hook` otherwise, illustrating how trace tools diagnose re-render triggers. The byte offset pinpoints the exact props field whose bytes changed when a memoized component failed to skip.

## RenderLogOptions

Debug-only (`IW_DEBUG`) options struct passed to `Ui::set_render_logging`.

- `highlight_updates` (default `false`): when `true`, paints a transient green 2 px border flash (180 ms) around visible host elements whose owning component re-rendered, damaging and repainting those rectangles automatically.

## type_RenderLogOptions.inc

Under `#if IW_DEBUG`, calls `ui.set_render_logging(true, RenderLogOptions{.highlight_updates = true})` to enable both structured render logging and visual green update-flash overlays on re-rendered components. `RenderLogOptions` carries only `highlight_updates`, and each green flash stays visible for a fixed `180 ms` to expose unexpected parent-to-child re-render cascades.

## MemoryStats

Snapshot of live object counts and allocated byte totals returned by `Ui::memory()` by walking the active component and element trees.

- Counts: `elements`, `components`, `hooks`, `regions` (live render regions), `interned` (distinct interned class strings), plus per-object capacities `element_size` and `component_size`.
- Pool breakdown: `element_bytes` (elements plus text, attribute, color-run, and handler storage), `component_bytes` (instances, props copies, hook slots, and hook values), `region_bytes` (live render regions), `other_bytes` (fragments, providers, portals, `once` records, interned strings), `pool_bytes` (total pool blocks in use), `pool_reserved` (total pool memory reserved from the heap including free blocks), and `cold_bytes` (heap-allocated `ElementCold` and numeric-binding blocks outside the pool).

## type_MemoryStats.inc

Reads `value.elements` from a `const MemoryStats&` returned by `Ui::memory()` to inspect the live count of reconciled DOM elements alongside component, hook, and byte totals. Comparing snapshots across mount and unmount cycles helps tests verify that dynamic subtrees release all DOM and hook storage.

## Ui

Top-level declarative UI tree controller that owns component instances, hook state, render regions, timers, and the mounted `Document::root` element tree.

- Non-copyable and non-movable; construct one `Ui` per mounted `Document` on the UI thread, configure `Ui::options`, call `mount`, and drive `run_timers()`, `render()`, `flush_layout_effects()`, and `flush_effects()` each frame.
- Its destructor calls `unmount()` automatically and defers freeing internal state if destroyed re-entrantly from inside a callback.

## type_Ui.inc alt="A rounded bordered card row displaying Notes in medium foreground text beside 3 items in muted text"

Builds a styled card row using `div` and two `txt` children (`"Notes"` and `"3 items"`), demonstrating the core declarative builder pattern inside a component render. Every builder returns a render-region `Node*` that the reconciler diffs against the mounted `Document` on commit.

## Ui::mount

Creates `doc->root`, mounts the typed root component `Node* (*root)(const P&)` with a bitwise copy of `props`, and schedules the initial render for the next `Ui::render()` call.

- Requires `P` to be trivially destructible (`static_assert`), `doc` non-null, `doc->root == nullptr`, and this `Ui` not already mounted (asserted with `IW_CHECK`).
- Root `props` are copied as-is without calling `own()`, so any pointers, slices, or `Str` views inside `props` must outlive the mounted root.

## Ui_mount.inc

Mounts a captureless root component taking `const int& page` onto `doc` with initial prop `3` using `ui.mount(doc, ..., 3)`, scheduling the root to render on the next `ui.render()`.

## Ui::mount-1

Creates `doc->root`, mounts a prop-less root component `Node* (*root)()`, and schedules the initial render for the next `Ui::render()` call.

- Equivalent to `Ui::mount` with no props; requires `doc != nullptr`, `doc->root == nullptr`, and no currently mounted root on this `Ui`.
- In debug builds, captures the caller's `Site` automatically for render logging attribution.

## Ui_mount2.inc

Mounts a prop-less captureless lambda root component rendering `"Notes"` onto `doc` via `ui.mount(doc, +[]() { ... })`. The unary `+` converts the captureless lambda to a plain function pointer matching `Node* (*)()` (whereas `ComponentFn<P>` is the props-taking alias `Node* (*)(const P&)`).

## Ui::mount-2

Template-function overload `ui.mount<F>(doc, props)` (such as `ui.mount<Page>(doc)` with a static component `Page`) that deduces the component's props type `ComponentProps<F>` directly from `F`, allowing braced initializer lists and recording `F`'s compile-time name in debug traces.

- Defaults `props` to `{}` when omitted and requires `ComponentProps<F>` to be trivially destructible.
- Deleted with a clear diagnostic if `F` returns a `LibraryNode` (declare wrapper components returning a library component explicitly as `-> Node*`).

## Ui_mount3.inc

Defines a prop-less `Page` component function and mounts it onto `doc` via `ui.mount<Page>(doc)` so debug render logs report the component by its function name `Page`. Prefer the non-type template overload over raw function pointers whenever readable profiling and trace labels matter.

## Ui::unmount

Unmounts the entire component tree (running every active effect cleanup children-before-parents), destroys `overlay_root()` and `doc->root`, clears pending render and effect queues, and detaches `Document`.

- Safe to call when nothing is mounted (no-op); must be called on the UI thread and not re-entrantly while `Ui::render()` is active (`IW_CHECK`).
- Increments the internal generation counter so any in-progress effect batch stops delivering further bodies or cleanups to retired hooks.

## Ui_unmount.inc

Calls `self.unmount()` on a `Ui&` to run all mounted effect cleanups, destroy `Document::root` and any overlay portals, and detach the document cleanly. Calling `unmount()` on an already unmounted `Ui` is a safe no-op, and the destructor invokes it automatically.

## Ui::document

Returns the `Document*` currently mounted on this `Ui`, or `nullptr` before `Ui::mount()` is called or after `Ui::unmount()` completes.

- Useful in custom hooks, event handlers, and runtime integrations that need to inspect `Document::focus`, `Document::viewport`, or `Document::modal` without passing `Document*` separately.

## Ui_document.inc

Calls `self.document()` on a `const Ui&` to retrieve the currently mounted `Document*` pointer (or `nullptr` if no document is mounted). Host loops and custom helpers use this accessor to query viewport state or look up elements without threading `Document*` separately.

## Ui::overlay_root

Returns the top-layer overlay container `Element*`, creating it lazily as the last child of `doc->root` on first use.

- Styled with `"fixed inset-x-0 top-0 h-0 z-[2147483647]"` so it establishes a top-layer stacking context above all page content while covering zero area itself.
- Every `portal` appends its container element to `overlay_root()`, ensuring later portals paint above earlier ones; requires a mounted root on the UI thread.

## Ui_overlay_root.inc

Calls `self.overlay_root()` on a `Ui&` to obtain (or lazily create) the zero-height fixed top-layer container element into which all `portal` subtrees render. Requires a mounted `Document` (`self.document() != nullptr`) on the UI thread; calling `overlay_root()` while unmounted aborts via `IW_CHECK`.

## Ui::render

Renders all dirty components top-down in depth order, reconciles their returned `Node` trees into persistent `Element` mutations with targeted dirty flags, and queues changed layout and post-paint effects.

- Cheap no-op when nothing is dirty (`!needs_render()`), though `RenderStats` still resets to zero at the start of every call; must run on the UI thread and not re-entrantly.
- Loops until no component remains dirty, stopping after 1000 rounds with a log diagnostic if renders continuously schedule further renders; if `UiOptions::verify` is `true`, calls `verify()` afterward.

## Ui_render.inc

Calls `self.render()` (which returns `void`) on a `Ui&` to reconcile all dirty component subtrees, update persistent DOM elements and dirty bits, and queue any layout or post-paint effects. Host frame loops check `needs_render()` before calling `render()`, or inspect `stats().rendered` afterward, to skip layout and paint on idle ticks.

## Ui::flush_layout_effects

Executes all queued `use_layout_effect` cleanups followed by all queued layout-effect bodies (children before parents), intended to run after style and layout and before paint.

- Every cleanup in the batch runs before any new effect body runs; effects queued by a re-render triggered inside a layout effect wait for the next flush call.
- Non-re-entrant (nested flush calls return immediately) and halts delivery if a callback calls `unmount()`.

## Ui_flush_layout_effects.inc

Calls `self.flush_layout_effects()` on a `Ui&` after layout completes so layout effects can read measured element boxes and reposition overlays before painting the frame. All pending cleanups execute before any new effect body, ordered from deepest children up to ancestors.

## Ui::flush_effects

Executes all queued `use_effect` cleanups followed by all queued effect bodies (children before parents), intended to run after paint completes.

- Like `flush_layout_effects()`, snapshots the current queue, runs every cleanup before any body, ignores re-entrant calls, and stops delivering if `unmount()` runs mid-batch.
- If a hook unmounts before its running effect returns a cleanup function while `Ui` remains mounted, that returned cleanup runs immediately so resources never leak.

## Ui_flush_effects.inc

Calls `self.flush_effects()` on a `Ui&` after painting a frame to execute pending post-paint `use_effect` cleanups and effect bodies in child-before-parent order. Any state update made inside an effect marks its component dirty for the next frame rather than blocking the current paint.

## Ui::run_timers

Fires every active timer created by `set_timeout`, `set_interval`, `use_timeout`, or `use_interval` whose due timestamp is less than or equal to `Ui::now()`.

- One-shot timers are removed before their callback runs; repeating intervals reschedule for `due + period`, skipping missed periods to `now + period` if the host fell behind rather than replaying a burst.
- Intended to be called at the start of each frame on the UI thread; safe if a timer callback destroys `Ui` or schedules/clears other timers.

## Ui_run_timers.inc

Calls `self.run_timers()` (which returns `void`) on a `Ui&` at the start of a frame to dispatch all due one-shot and repeating timer callbacks against `Ui::now()`. Host loops check `needs_render()` after `run_timers()` to see whether any fired callback dirtied component state for a render pass.

## Ui::next_timer

Writes the earliest active timer's nanosecond due timestamp (on the `Ui::now()` clock) to `*due` and returns `true`, or returns `false` without modifying `*due` when no active timers exist.

- Lazily discards cancelled or stale heap entries before reporting the next due timestamp so the host event loop can schedule an exact wake-up delay.
- Pass a non-null `u64*` pointer for `due`.

## Ui_next_timer.inc

Calls `self.next_timer(due)` on a `const Ui&` to query whether any timer is pending and obtain its earliest due timestamp in nanoseconds. Host event loops pass the returned deadline to platform wait calls so idle windows sleep accurately until the next timer fires.

## Ui::needs_render

Returns `true` when at least one mounted component is queued as dirty and waiting for `Ui::render()`, or `false` when the component tree is clean.

- Used by frame loops (`ui/runtime.h`, `ui/testing.h`) to decide whether another render pass is required after running timers, events, or layout effects.

## Ui_needs_render.inc

Calls `self.needs_render()` on a `const Ui&` to check whether any component state or context updates have queued dirty components for `Ui::render()`. Polling this flag lets custom hosts coalesce multiple mutations into a single render pass per frame.

## Ui::has_effects

Returns `true` when either the pending layout-effect queue or the pending post-paint effect queue is non-empty, or `false` when both queues are empty.

- Useful in custom frame drivers and headless tests to verify all effects have been flushed before concluding a frame or asserting final state.

## Ui_has_effects.inc

Calls `self.has_effects()` on a `const Ui&` to check whether queued `use_layout_effect` or `use_effect` callbacks are still waiting to be flushed. Test harnesses often loop until both `needs_render()` and `has_effects()` return `false` to confirm a settled UI.

## Ui::now

Returns the current monotonic timestamp in nanoseconds by calling `UiOptions::now()` when configured, or `time_ns()` (`base/core.h`) otherwise.

- Used consistently by all `Ui` timers (`set_timeout`, `set_interval`, `use_timeout`, `use_interval`, `run_timers`) so tests installing a fake clock control timer firing deterministically.

## Ui_now.inc

Calls `self.now()` on a `const Ui&` to read the active monotonic clock in nanoseconds, respecting any custom clock installed in `UiOptions::now`. Using `Ui::now()` rather than calling `time_ns()` directly keeps component timing deterministic under headless test clocks.

## Ui::stats

Returns a `const RenderStats&` reference to the reconciliation counters recorded by the most recent `Ui::render()` call.

- Counters reset at the start of each `Ui::render()` pass, making `stats()` useful for benchmarking memoization hits (`skipped`), element churn (`created`, `removed`), and render-region memory (`node_bytes`).

## Ui_stats.inc

Calls `self.stats()` on a `const Ui&` to retrieve the `RenderStats` summary from the last `Ui::render()` pass. The counters reset at the start of every render pass and report `rendered`, `skipped`, `touched`, `created`, `removed`, `inserted`, `moved`, `changed`, and `node_bytes`.

## Ui::set_render_logging

Debug-only (`IW_DEBUG`) method that enables or disables structured render tracing (`Ui::render_log`) and optional visual update-highlight flashes (`RenderLogOptions::highlight_updates`).

- Must be called on the UI thread outside an active `Ui::render()` pass (`IW_CHECK`).
- Disabling logging or turning off `highlight_updates` immediately clears active highlight rectangles, damages and invalidates their painted areas on `Document`, and calls `UiOptions::request_frame` when a repaint is needed.

## Ui_set_render_logging.inc

Under `#if IW_DEBUG`, calls `ui.set_render_logging(true)` to begin recording per-frame component `RenderEntry` records queryable via `ui.render_log()` and `ui.format_render_log()`. Passing `false` stops recording and clears any active visual update highlights immediately.

## Ui::render_log

Debug-only (`IW_DEBUG`) method returning a `Slice<const RenderEntry>` of all component render attempts published for the last completed frame (or last standalone `Ui::render()` call), excluding memoization skips and `verify()` passes.

- Returns an empty slice when render logging is disabled or before the first logged render publishes.
- The returned slice view is invalidated by the next frame publication, disabling render logging, or `Ui::unmount()`; call `Ui::format_render_log()` if you need an owned summary string.

## Ui_render_log.inc

Under `#if IW_DEBUG`, reads `ui.render_log().len` to count how many component render attempts occurred during the most recently published frame. The returned slice stays valid until the next `Ui::render()` publishes a fresh frame log or the `Ui` is destroyed.

## Ui::format_render_log

Debug-only (`IW_DEBUG`) method that groups identical `RenderEntry` records from `Ui::render_log()` by component function, site, reason, pass, hook, and prop, returning a human-readable newline-separated `String`.

- Formats lines such as `pass 2: Row at app.cpp:42 x5: props changed (first bytes 8..16)`, collapsing repeated list-item renders into compact `xN` counts with byte-offset ranges.
- Returns an empty `String` when `render_log()` is empty.

## Ui_format_render_log.inc

Under `#if IW_DEBUG`, calls `ui.format_render_log()` to produce an owned, grouped multi-line diagnostic `String` summarizing why components re-rendered in the last frame. When render logging is disabled or no renders occurred, the returned string is empty.

## Ui::memory

Walks the live fiber, element, component, hook, and interned-string structures and returns a `MemoryStats` snapshot of object counts and pool/heap byte capacities.

- Counts exact pool block capacities (not just requested sizes) across elements, components, hooks, live render regions, portals, providers, and interned class strings, plus heap `cold_bytes`.
- Runs in `O(live fibers + interned strings)` time and does not mutate the tree.

## Ui_memory.inc

Calls `self.memory()` on a `const Ui&` to capture a `MemoryStats` snapshot of live element, component, hook, render-region, and memory-pool usage. Snapshots are safe to call between frames for telemetry panels or leak-detection assertions in tests.

## Ui::verify

Re-renders every mounted component without side effects and compares the resulting `Node` tree against the current committed DOM to catch impure render functions, state writes during render, or unstable hook dependencies.

- Returns `true` when every component produces an equivalent tree (or when nothing is mounted or a render/verify pass is already active); returns `false` and appends human-readable mismatch details to `report` (when non-null) otherwise.
- During verification, view-compared `Str` props compare by text content so freshly formatted `fmt(...)` labels with identical text are not flagged as mismatches.

## Ui_verify.inc

Calls `self.verify()` on a `Ui&` to re-run all mounted components without side effects and verify that every render function is pure and deterministic. Returns `true` when every component produces an identical node tree and hook layout across both passes.

## Ui::focus

Moves keyboard focus to `el` (or clears focus when `el == nullptr`) by invoking `UiOptions::focus(el)` on the UI thread when configured.

- Does nothing if `UiOptions::focus` is null.
- Inside a render, capture `Ui* u = &current_ui();` so effects or event handlers can move focus via `u->focus(input_ref.get())`.

## Ui_focus.inc

Calls `self.focus(el)` on a `Ui&` to forward a keyboard focus request for `el` through `UiOptions::focus`. When no focus callback is installed on `UiOptions`, the call is a harmless no-op.

## Ui::set_element_text

Replaces the text of a `Ui`-created element `el` (typically driven by `ui/text_input.h` or `ui/testing.h` when user typing edits an `Input` or `TextArea`) and marks `dirty` bits (default `DirtyLayout | DirtyPaint`).

- No-op when `el` is null or the shown text already equals `el->text`; safely handles `text` views aliasing `el`'s own text buffer by copying through scratch memory first.
- If `el` is a controlled input (rendered with `Node::value`), schedules its owning component to re-render so any unaccepted edit is reverted; invokes `UiOptions::text_changed(el)` on text controls.

## Ui_set_element_text.inc

Calls `self.set_element_text(el, "Notes")` on a `Ui&` to update an element's text with the default `DirtyLayout | DirtyPaint` flags, notifying controlled owners and text-input state. Use this helper instead of mutating `Element::text` directly so controlled text controls stay synchronized.

## current_ui

Returns a reference to the `Ui&` currently executing a component render.

- Useful inside component renders when an effect or event handler needs to capture a `Ui*` pointer (for example to call `u->focus(el)`, `u->set_timeout(...)`, or `u->document()` after the render returns).
- Must be called during an active component render; panics in both debug and release builds if invoked outside a render (such as inside an event handler, effect, timer, or unmount cleanup).

## current_ui.inc

Calls `&current_ui()` inside a component render to capture the active `Ui*` pointer for later use in callbacks or host interactions. Outside an active component render, `current_ui()` panics in both debug and release builds.

## document

Shorthand for `current_ui().document()`, returning the `Document*` currently mounted on the active `Ui` during a component render.

- Useful in custom hooks and components that need to read document-level state such as `Document::viewport` or `Document::focus` during render, or capture `Document*` for an effect or event handler.
- Must be called during an active component render; panics in both debug and release builds if called outside a render.

## document.inc

Calls `document()` inside a component render to retrieve the active `Document*` mounted on `current_ui()`. Like other render-time free functions in `iw::ui`, calling `document()` outside an active render panics.

## div

Shorthand for `el(Tag::Div, classes, children...)` that allocates a `Tag::Div` element node in the current render region with utility `Classes` and zero or more children.

- Child arguments accept `Node*` / `const Node*`, `nullptr` (positional hole preserving unkeyed sibling slots), `Str` / string literals / `String` (creating `Tag::Text` children, with empty strings acting as holes and `String` copied into the render region), and `Slice<Node*>` / `Slice<const Node* const>` (wrapped in a fragment).
- Must be called inside a component render function; panics in both debug and release builds if invoked outside an active render.

## div.inc alt="A rounded bordered card container showing Notes and Draft side by side in foreground text"

Calls `div(...)` with flex and card utility classes plus two string-literal children `"Notes"` and `"Draft"`, creating a styled `Tag::Div` container with two text child nodes. String children passed to `div` are automatically wrapped as unstyled `Tag::Text` nodes inside the current render region.

## el

Allocates an element node with the given `Tag` (`ui/dom.h`), `Classes` (`ui/classes.h`), and variadic `children...` in the current render region.

- Follows the same child-conversion rules as `div`: `nullptr` and empty strings leave positional holes so conditional siblings do not shift unkeyed neighbors, while slices and `map`/`repeat` results form scoped fragments.
- Chain any `Node` modifier (`->on_click(...)`, `->aria(...)`, `->disabled(...)`, `->ref(...)`) on the returned `Node*`. Panics outside an active render.

## el.inc alt="A rounded bordered secondary button labeled Save in secondary foreground text"

Calls `el(Tag::Button, ..., "Save")` to create a styled `Tag::Button` element node with secondary button utility classes and the text child `"Save"`. Use `el` whenever semantic tags such as `Tag::Button`, `Tag::Input`, or `Tag::Nav` are needed.

## el-1

Zero-class, zero-child overload `el(Tag)` that allocates an element node for `tag` with empty `Classes` and no children in the current render region.

- Ideal for void or theme-default elements such as `Tag::Hr` (which carries a default `border-t` style from the theme), `Tag::Img` (configured via `->attr("src", ...)`), or unstyled semantic tags configured solely through modifiers.

## el2.inc alt="A rounded bordered card listing Overview above a horizontal rule divider and Details below it"

Uses `el(Tag::Hr)` inside a styled card between `"Overview"` and `"Details"` to insert a zero-class horizontal divider that inherits the theme's default top-border rule. The single-argument `el(Tag)` overload avoids passing an empty class string for elements styled purely by tag defaults.

## txt

Allocates a `Tag::Text` element node with typography `Classes` and `Str text` in the current render region.

- Unlike raw string children passed to `div(...)`, `txt` lets you attach classes, keys, attributes, or event handlers directly to the text element.
- `text` is stored as a view until reconciliation commits, so pass literals, props/state views, `fmt`, or `str` (never a stack-local `String` view that dies when the render returns). Panics outside an active render.

## txt.inc alt="Medium-weight foreground text reading Notes"

Calls `txt("text-sm font-medium text-foreground", "Notes")` to create a `Tag::Text` node styled with small medium-weight foreground typography. `txt` stores `text` as an uncopied `Str` view until commit, so string literals work directly while transient or stack buffers must be copied via `str(...)` or `fmt(...)`.

## txt-1

Allocates a `Tag::Text` element node with inline styled spans (`Slice<const text::ColorRun> runs`, from `text/color_run.h`), copying `runs` into the current render region so stack or scratch arrays are safe.

- Falls back to plain `txt(classes, text)` when `runs` is empty.
- In `IW_DEBUG` builds, validates that runs are sorted, non-overlapping UTF-8 byte ranges inside `text` with valid weights (`0`, `1..1000`, or `text::kRunBolder`), valid `RunPosition`, and `reserved == 0`, logging and falling back to plain text on invalid input.

## txt2.inc alt="Text reading Rename track_id before saving with track_id in monospace font and before one weight step bolder"

Passes a stack array of two `text::ColorRun` spans to `txt(...)`, rendering `"track_id"` in `text::RunFamily::Mono` and `"before"` with `text::kRunBolder` while snapshotting the runs into the render region. Copying the spans at call time means the stack array needs no lifetime beyond the `txt` call.

## txt_region_runs

Allocates `count` `text::ColorRun` entries directly inside the current render region and invokes `fill(Slice<text::ColorRun>)` to populate them in place without an intermediate stack buffer or copy.

- Calls `txt(classes, value)` directly when `count == 0`.
- Runs the same `IW_DEBUG` validation checks on sorted non-overlapping ranges, weights, positions, and reserved bits as `txt(classes, text, runs)`.

## txt_region_runs.inc alt="Bold green text reading Go"

Calls `txt_region_runs(...)` for `"Go"` with `count = 1`, filling the region-owned `ColorRun` directly with `rgb(0x288040)` and `text::kRunBolder` without an intermediate copy. This zero-copy overload is tailored for syntax highlighters and log viewers emitting many runs per line.

## icon

Allocates a `Tag::Icon` element node with `Classes` (such as `"size-4 text-muted-foreground"`) and a numeric `icon_id` from `ui/icons.h` (for example `icons::ChevronDown`).

- `icon_id == 0` (`icons::None`) renders no icon; valid icon IDs draw from the glyph atlas tinted with the element's text color (`text-*`).
- Chain `->aria("hidden", "true")` for decorative icons or `->aria("label", ...)` when an icon stands alone. Panics outside an active render.

## icon.inc alt="A 20 px downward chevron icon in foreground color"

Includes `ui/icons.h` and calls `icon("size-5 text-foreground", icons::ChevronDown)` to render a 20 px downward chevron vector icon using the theme foreground color. Because icons inherit `currentColor`, changing text utility classes immediately recolors the vector glyph in both light and dark themes.

## fragment

Groups zero or more children into a transparent `NodeKind::Fragment` node that contributes its children directly to the enclosing parent element without introducing an extra wrapper `Element` in the DOM.

- Useful when a component needs to return multiple sibling elements or conditionally splice a group of siblings while keeping positional slots intact.
- Supports `->key(...)` for identity among sibling fragments; element-only modifiers are disallowed on fragments. Panics outside an active render.

## fragment.inc alt="Two inline text items side by side: Today in medium foreground text and Tomorrow in muted text"

Groups `"Today"` and `"Tomorrow"` text nodes inside `fragment(...)` and places the fragment inside a flex row so both text elements become direct flex items without an extra wrapper box.

## component

Instantiates a typed component `Node* (*fn)(const P&)` with a bitwise copy of `props` (plus optional `children...` readable inside `fn` via `children()`).

- Requires `P` to be trivially destructible; clears padding bytes before storing so byte-wise memo comparison is deterministic. If `P` defines `void own()`, calls `copy->own()` immediately so borrowed `Str` fields are copied into the render region; debug builds also flag unowned borrowed `Controlled<Str>` props.
- Skips re-rendering the child component when props compare equal, no children were passed, and no state or context changed (re-rendering after at most 8 parent renders when `operator==` matches differing bytes). Panics outside an active render.

## component.inc alt="Medium-weight foreground text reading Count: 7"

Instantiates an inline captureless component taking `const int& n` with prop `7` via `component(...)`, rendering formatted text `"Count: 7"` inside its own component instance. The inline component receives an isolated hook scope and memoizes automatically whenever the passed integer prop is unchanged.

## component-1

Instantiates a prop-less component function `Node* (*fn)()` with optional `children...` accessible inside `fn` via `children()`.

- Because there are no props, a prop-less child component with no children and no state or context changes is skipped automatically by memoization when its parent re-renders.
- Debug builds capture the call site so `Ui::render_log()` attributes dynamic component calls to the caller's line.

## component2.inc alt="Medium-weight foreground text reading Ready"

Instantiates a prop-less captureless component function with `component(+[]() { ... })` that renders `"Ready"` in medium foreground text. Converting the captureless lambda with unary `+` selects the prop-less `Node* (*)()` overload and gives the lambda its own hook lifetime.

## component-2

Template-function overload `component<F>(props, children...)` for components taking props (such as a `Chip` component with `ChipProps`), deducing `ComponentProps<F>` from `F` so callers can pass braced initializers `{...}` without naming the props type.

- Records `F`'s compile-time name in debug render logs and error messages.
- Deleted for `LibraryComponent` values (call library components directly as `Tabs({...})`) and for functions returning `LibraryNode` (declare wrapper components `-> Node*`).

## component3.inc alt="A rounded secondary pill badge labeled item 1"

Defines `ChipProps` and `Chip`, then mounts a keyed pill instance via `component<Chip>({fmt("item %u", 1u)})->key(1)` using braced props deduction and render-region string formatting. Keying the component node ensures `Chip` preserves its hook state if sibling pills are inserted or reordered.

## component-3

Template-function overload `component<F>(children...)` for prop-less components (`Node* (*)()`, such as `Page`), recording `F`'s compile-time function name in debug diagnostics and render logs.

- Like `component(fn, children...)`, memoization skips re-rendering `F` whenever no children are passed and neither state nor subscribed context changed.
- Deleted for `LibraryComponent` values and for wrapper functions that return `LibraryNode` instead of `Node*`.

## component4.inc alt="Medium-weight foreground text reading Notes"

Defines a prop-less `Page` component function and instantiates it with `component<Page>()` so the component receives its own hook scope and named debug attribution. Because `Page` takes no props, parent re-renders skip re-running `Page` unless its own state or consumed contexts change.

## provide

Wraps `children...` in a context provider node supplying `value` for `Context<T>` `ctx` to all descendant `use_context(ctx)` and `context_at(el, ctx)` lookups, including across `portal` boundaries.

- Requires `T` to be trivially copyable and trivially destructible (`static_assert`); copies `value` into the provider and pins the provider's render region so any `Str` or pointer views inside `value` stay valid while consumed.
- When `value` compares unequal to the previously provided value, schedules every subscribed consumer component (even below memoized intermediaries) to re-render with `RenderReason::Context` (such as a descendant `LevelBadge` reading `level`). Panics outside an active render.

## provide.inc alt="A rounded bordered card displaying Level 2 in medium foreground text"

Provides `2` for a file-scope `Context<int> level{1}` around `component<LevelBadge>()`, causing `LevelBadge`'s `use_context(level)` call to display `"Level 2"` instead of the fallback `1`. Nested providers shadow outer values only within their child subtree and automatically unsubscribe descendants on unmount.

## portal

Renders `children...` inside a dedicated container element appended to `Ui::overlay_root()` (the top layer above all normal page content, stacking in portal creation order) while keeping logical component parentage and `Context<T>` inheritance intact.

- Events dispatched on portalled elements bubble through the DOM element tree (portal container, overlay root, document root), while `use_context` and `context_at` follow the component tree across the portal boundary.
- Low-level building block used by `ui/overlay.h` (`Portal`, `Modal`, `AnchoredContent`) for dialogs, popovers, menus, and toasts. Panics outside an active render.

## portal.inc alt="A bordered Document body card at top left with a floating shadowed Notice badge fixed at bottom right" screen size=320x120

Renders a `"Document body"` card in normal flow alongside a `portal(...)` `"Notice"` popover fixed at bottom right in the top layer via `Ui::overlay_root()`. Even though the portal element mounts under `overlay_root()`, component context and parent-to-child reconciliation still follow the logical component tree.

## map

Maps every item in `Slice<T> items` through `f(item)` or `f(item, index)` (where `index` is `u32`), returning a list fragment whose sibling keys are scoped to that list.

- Returning `nullptr` from `f` leaves a positional hole; key each returned node (`->key(id)`) when items can be inserted, removed, or reordered (debug builds warn once if an explicit `map` list changes unkeyed row count).
- Passing an integer count instead of a collection is diagnosed at compile time with an error directing callers to `repeat`. Panics outside an active render.

## map.inc alt="Three rounded bordered pills side by side labeled #101, #102, and #103"

Builds a `Slice<const int>` over `{101, 102, 103}` and maps it with `map(items, ...)` into three keyed card pills (`#101`, `#102`, `#103`) inside an inline flex row. Returning a flat `Node*` fragment allows the mapped pills to become direct flex children of the enclosing `div`.

## map-1

Convenience overload `map(const Array<T>& items, F&& f)` that forwards `Slice<const T>(items.data, items.len)` to `map(Slice<T>, F&&)`.

- Accepts both `f(const T& item)` and `f(const T& item, u32 index)` callables and returns an explicit list fragment with scoped keys.
- Key every returned item (`->key(...)`) when the array length or order changes across renders so element and component hook state stay attached to the right item.

## map2.inc alt="Three rounded bordered pills side by side labeled Row 1, Row 2, and Row 3"

Populates an `Array<int>` with `{1, 2, 3}` and passes it directly to `map(ids, ...)` to render three keyed pills (`Row 1`, `Row 2`, `Row 3`) in an inline flex row.

## repeat

Invokes `f(u32 i)` for `i` in `0 .. n - 1` and returns an explicit list fragment containing the `n` resulting nodes (with `nullptr` results kept as holes).

- Use `repeat(n, fn)` instead of `map` whenever iterating a numeric count rather than a `Slice` or `Array` collection.
- Key each returned node (`->key(...)`) if `n` varies or items can reorder so debug list diagnostics stay clean and child state stays stable. Panics outside an active render.

## repeat.inc alt="Three rounded bordered pills side by side labeled Page 1, Page 2, and Page 3"

Calls `repeat(3, ...)` to render three keyed card pills labeled `"Page 1"`, `"Page 2"`, and `"Page 3"` in an inline flex row using `fmt` and `->key(i + 1)`.

## once

Creates a static subtree node whose captureless function pointer `Node* (*fn)()` runs once on mount and is skipped on all subsequent renders of the enclosing component.

- Returns `nullptr` if `fn` is null; passing a capturing lambda is rejected at compile time because a `once` subtree has no dependencies and cannot update when parent values change.
- Inside `fn`, calling hooks or reading/writing `StateHandle` panics in debug builds, and `children()` panics in debug builds (returning an empty slice in release builds). Panics outside an active render.

## once.inc alt="A rounded muted bordered banner displaying Static banner in foreground text"

Passes a captureless lambda to `once(...)` that builds a styled `"Static banner"` container once on mount and skips rebuilding or reconciling it on future parent renders. Use `once` for large static chrome or decorative subtrees that never depend on reactive props, state, or context.

## fmt

Formats a `printf`-style string directly into the active render region and returns a `Str` view valid until the component's render region is released.

- Avoids heap `String` allocations for transient labels, numbers, and formatted attributes; validated at compile time with `IW_PRINTF(1, 2)`.
- Must be called inside a component render function (panics in both debug and release builds outside a render); returns an empty `Str` if `vsnprintf` reports an encoding error.

## fmt.inc

Calls `fmt("Page %d", 3)` inside a render function to format `"Page 3"` directly into bump-allocated render-region memory without heap-allocating a `String`. The returned `Str` stays valid throughout the current render and commit pass and is reclaimed automatically afterward.

## str

Copies `Str s` byte-for-byte into the current render region and returns a `Str` view valid for the lifetime of that render region (and any pinned dependent regions).

- Returns an empty `Str` immediately without allocating when `s` is empty.
- Essential for copying stack-local `String` values or temporary buffers before passing them as text, attributes, or props that must survive until reconciliation finishes. Panics outside an active render.

## str.inc

Calls `str("Notes")` inside a render function to copy the text bytes into the current render region and return a safe `Str` view valid through the render commit. Use `str` whenever passing text from a short-lived local buffer into component props or deferred node structures.

## alloc

Allocates uninitialized, properly aligned storage for `n` trivially destructible objects of type `T` inside the current render region via bump allocation.

- Enforces `IW_TRIVIAL_DTOR(T)` with a `static_assert` because render regions are bulk-freed without invoking element destructors.
- Must be called inside an active component render function; panics in both debug and release builds if invoked outside a render.

## alloc.inc

Calls `alloc<int>(4)` inside a component render to reserve bump-allocated space for four integers in the render region and writes `12` to `samples[0]`. Region allocations require trivially destructible types and are freed together in O(1) when the render region resets.

## children

Returns a `Slice<const Node* const>` of the child nodes passed to the currently rendering component via `component(fn, props, children...)` or a `LibraryComponent` call.

- Preserves `nullptr` holes where the caller passed null or empty string arguments so unkeyed sibling slots remain aligned.
- Panics in both debug and release builds when called outside a render, and panics in debug builds when called inside `once` (returning an empty slice in release builds). Place directly as a child (`div("...", children())`) or call `clone(child)` before modifying a child.

## children.inc

Calls `children()` inside a component render function to obtain the immutable `Slice<const Node* const>` of child nodes supplied by its parent. Wrapper components forward this slice directly into a container builder such as `div(..., children())`.

## clone

Creates a mutable shallow copy of `const Node* n` owned by the current render region so a component can attach additional modifiers (the `asChild` trigger-merging pattern) without mutating a node created by another render.

- Returns `nullptr` when `n` is null; on element nodes, copies the `attrs` and `handlers` arrays so new modifiers append to the clone only while sharing immutable child pointers, text, and color runs.
- In debug builds, verifies that `n` still belongs to a live render region before cloning. Panics outside an active render.

## clone.inc

Calls `clone(n)` inside a component render to copy a `const Node*` (such as one from `children()`) into the current render region before chaining additional attributes or event handlers. Cloning preserves the original child's props and subtree without mutating nodes owned by the caller's render region.

## use_state

Allocates or retrieves a persistent state hook slot of type `T`, constructing `move(init)` on mount only, and returns its `StateHandle<T>`.

- Supports both trivial and non-trivial types (`String`, `Array`), destroying stored values automatically on component unmount; forbids storing `Node*` (`static_assert`, since nodes live for one render).
- Keyed by source `Site` plus loop occurrence count; `init` is evaluated on every render (use `use_state_with` when constructing the initial value allocates or is expensive). Panics outside an active render.

## use_state.inc

Calls `use_state(5)` inside a component render to create or fetch a persistent `StateHandle<int>` initialized to `5` on the component's first render. Mutating the returned handle with `set` or `update` queues a re-render of only the owning component subtree.

## use_state_with

Lazy-initialization counterpart to `use_state`: invokes `init()` on the component's first render only and returns `StateHandle<Plain<decltype(init())>>`.

- Avoids repeated heap allocations or expensive computations (such as constructing a `String` or populating an `Array`) on subsequent re-renders when the slot already exists.
- Enforces the same `Node*` static assertion, hook-keying rules, out-of-render panic check, and unmount destruction guarantees as `use_state`.

## use_state_with.inc

Calls `use_state_with([] { return String("Draft"); })` so the heap-backed `String("Draft")` is constructed only on mount and reused across subsequent component renders. Lazy initialization avoids allocating temporary strings or containers that would be discarded on every re-render.

## use_reducer

Convenience hook built on `use_state` that stores state of type `S` initialized to `init` and returns a `Reducer<S, A>` bound to the pure transition function `S (*reduce)(const S&, const A&)`.

- Keeps multi-field or action-driven state transitions centralized in a single pure function pointer while still skipping renders when `reduce` returns an equal state value.
- Keyed by `Site` at the call location just like `use_state`. Panics outside an active render.

## use_reducer.inc

Calls `use_reducer` with a captureless addition reducer and initial value `0`, returning a `Reducer<int, int>` whose `dispatch(delta)` adds `delta` to the stored count. Centralizing transitions in a pure reducer function keeps multi-action state updates predictable and easy to test.

## use_ref

Allocates or retrieves a persistent mutable ref slot of type `T` initialized to `move(init)` on mount and returns its `Ref<T>` handle.

- Writes to `Ref<T>` never schedule re-renders, making it suitable for reconciled `Element*` handles (`Node::ref`), previous-value caches, or mutable non-visual state.
- Forbids `Node*` via `static_assert`, destroys non-trivial `T` values automatically when the component unmounts, and panics outside an active render.

## use_ref.inc

Calls `use_ref(0)` inside a component render to allocate or fetch a persistent `Ref<int>` slot initialized to `0` whose mutations do not trigger re-renders. Refs are ideal for caching previous measurements, DOM element pointers, or mutable handles shared with effects.

## use_ref-1

Zero-argument overload `use_ref(Site site = Site())` that allocates a paint-only offset ref (`detail::PaintRef`) backed by a component ref slot and bound to an element via `Node::ref(handle)`.

- Calling `handle->set_translate(dx, dy)` moves the bound element's painted output in absolute logical pixels without running layout, requesting one frame from the `Ui` where the node committed.
- Non-finite `dx`/`dy`, unchanged offsets, unbound handles, or unmounted components are ignored safely; must be called on the UI thread (and `use_ref()` itself panics outside an active render).

## use_effect

Schedules an `EffectFn` to run after paint (`Ui::flush_effects`) on mount and whenever any dependency in `d...` changes compared to the previous render.

- Passing no dependencies runs `effect` once on mount and runs its returned cleanup (if any) on unmount; omitting a previously called `use_effect` on a later render runs its cleanup and resets the hook.
- Captures the render region containing `effect` until its body and cleanup finish, runs cleanups before new bodies in child-before-parent order, reports unexpected dependency changes during `Ui::verify()`, and panics outside an active render.

## use_effect.inc

Creates integer state via `use_state(0)` and passes `count.get()` as a dependency to `use_effect(...)`, logging the count after mount and after each render where `count` changes. Effects execute asynchronously during `Ui::flush_effects()` after painting so side effects never stall frame layout.

## use_layout_effect

Layout-phase counterpart to `use_effect`: runs after style and layout complete and before paint (`Ui::flush_layout_effects`) on mount and whenever any dependency in `d...` changes.

- Intended for measuring reconciled elements (`Element::rect` in `ui/dom.h` or `element_box` in `ui/paint.h`), scrolling into view, or positioning anchored overlays before pixels hit the screen; state updates made here trigger another render and layout pass within the same frame.
- Follows the exact same dependency comparison, cleanup ordering (children before parents, cleanups before bodies), out-of-render panic check, and conditional-drop rules as `use_effect`.

## use_layout_effect.inc

Creates an `Element*` ref via `use_ref<Element*>(nullptr)` and registers a mount-only `use_layout_effect(...)` that checks `field.get()` after commit and layout before the first paint. Running inside `Ui::flush_layout_effects()` guarantees that measured geometry is up to date before pixels hit the screen.

## use_memo

Zero-dependency overload `use_memo(f)` that evaluates `f()` once on mount, stores the resulting `Plain<decltype(f())>` value in the hook slot, and returns a `const` reference to it on every render.

- Supports non-trivial result types (`String`, `Array`, parsed structures) destroyed on unmount, and pins the render region that produced the value so memoized views (such as `fmt` results) stay valid on later renders.
- Forbids caching `Node*` via `static_assert` (use `once` for static subtrees instead) and panics outside an active render.

## use_memo.inc

Calls `use_memo([] { return 12 * 8; })` with no dependencies so the value `96` is computed once when the component mounts and returned by `const` reference on every later render.

## use_memo-1

Dependency-tracked overload `use_memo(f, dep)` that recomputes `f()` on mount and whenever `dep` (either a single value or a multi-value `deps(a, b, ...)` list) compares unequal to the previous render.

- Pins the render region that produced the cached value on cache hits so views pointing into that region stay valid across renders.
- During `Ui::verify()`, flags an impurity mismatch if dependencies changed without an accompanying state or props change. Panics outside an active render.

## use_memo2.inc

Computes `count.get() * 2` inside `use_memo(..., count.get())`, returning a cached `const int&` that only recomputes when the `count` state value changes. The single-dependency overload avoids wrapping a scalar dependency in `deps(...)` while keeping exact equality caching.

## use_context

Subscribes the rendering component to the nearest enclosing `provide(ctx, value, ...)` ancestor and returns a `const T&` to the provided value, or `ctx.fallback` if no provider exists above this component.

- Traverses across `portal` boundaries along the logical component tree and pins the provider's render region so views inside the provided value stay alive during this render.
- When the provider's value later changes, this component is scheduled to re-render with `RenderReason::Context` even if an intermediate ancestor was skipped by memoization. Panics outside an active render.

## use_id

Generates a stable, process-unique identifier string of the form `"iw-<n>"` (starting from `"iw-1"`) on mount and returns the exact same `Str` on every subsequent render until the component unmounts.

- Ideal for pairing form labels (`for` / `aria-labelledby`), descriptions (`aria-describedby`), and tab/panel controls (`aria-controls`) across multiple instances of a reusable component without ID collisions.
- The returned `Str` points into the hook slot's storage and remains valid until the component unmounts. Panics outside an active render.

## use_id.inc

Calls `use_id()` inside a component render to obtain a stable `"iw-<n>"` identifier string suitable for linking `id` and `aria-*` attributes. The generated string remains identical across every re-render of that component instance until it unmounts.

## use_timeout

Schedules a one-shot hook timer invoking the latest `Callback cb` after `ms` milliseconds on mount and restarts it whenever `ms` or any dependency in `d...` changes.

- Passing `ms < 0` cancels any active timer and schedules nothing; `ms == 0` schedules the callback for the current timestamp (firing on the next `Ui::run_timers()`).
- Automatically cancels on unmount or if a render stops calling `use_timeout`; updating `cb` without changing `ms` or dependencies refreshes the closure without restarting the countdown. Panics outside an active render.

## use_timeout.inc

Creates boolean state `ready` (`false`) and calls `use_timeout([ready] { ready.set(true); }, 200)` so `ready` flips to `true` 200 ms after mount unless the component unmounts first. Because the timer is tied to hook lifetime, unmount cancels any pending firing automatically without manual cleanup.

## use_interval

Schedules a repeating hook timer invoking the latest `Callback cb` every `ms` milliseconds, pausing (cancelling the timer) whenever `ms <= 0` and restarting whenever `ms` changes.

- Updating `cb` on re-renders refreshes the closure that fires next without resetting the interval phase.
- Cancelled automatically on unmount or when a render omits the hook call; missed periods while stalled are skipped rather than replayed in a burst. Panics outside an active render.

## use_interval.inc

Creates an integer counter with `use_state(0)` and registers `use_interval(..., 1000)` (taking only `(Callback cb, f64 ms)`, with no dependency list) to increment the counter once every 1000 ms while mounted. The repeating schedule cancels on unmount, hook omission, or `ms <= 0`, and restarts when `ms` changes.

## Ui::set_timeout

Imperatively schedules a one-shot callback `fn` to fire from `Ui::run_timers()` after `ms` milliseconds (clamped to `0` when `ms <= 0`) and returns its `TimerId`.

- Callable at any time on the UI thread (event handlers, effects, or host code), not tied to component hook lifetimes; calls `UiOptions::request_frame` so the host learns the new due time from `Ui::next_timer()`.
- Survives `Ui::unmount()` and remains active until it fires, is cancelled with `Ui::clear_timer(id)`, or `Ui` is destroyed (`~Ui()`).

## Ui_set_timeout.inc

Calls `ui.set_timeout([] { log_info("Ready"); }, 200)` to schedule a one-shot callback 200 ms from `Ui::now()` and returns its `TimerId` for optional cancellation. Unlike `use_timeout`, imperative timers are not scoped to a component hook and survive `Ui::unmount()`, remaining active until fired, cancelled with `Ui::clear_timer(id)`, or `~Ui()`.

## Ui::set_interval

Imperatively schedules a repeating callback `fn` to fire from `Ui::run_timers()` every `ms` milliseconds (minimum period 1 ns when `ms <= 0`) and returns its `TimerId`.

- Unlike `use_interval`, imperative intervals survive `Ui::unmount()` and stay active until explicitly cancelled with `Ui::clear_timer(id)` or until `Ui` is destroyed (`~Ui()`); calls `UiOptions::request_frame` on creation.
- Missed ticks when the host clock jumps forward skip ahead to `now + period` rather than firing multiple back-to-back catch-up callbacks.

## Ui_set_interval.inc

Calls `self.set_interval(fn, 1.0)` on a `Ui&` to register a repeating 1 ms imperative timer and return its `TimerId` handle. Because `Ui::unmount()` leaves imperative timers running, callers must pass the returned `TimerId` to `Ui::clear_timer(id)` to stop the periodic callback before `~Ui()`.

## Ui::clear_timer

Cancels an active timer created by `Ui::set_timeout` or `Ui::set_interval` if `id` matches a live slot's index and generation; otherwise does nothing.

- Safe to call repeatedly, with a default-constructed `TimerId{}`, or after the timer has already fired.
- Advances the slot's generation counter immediately so stale `TimerId` copies cannot cancel future timers that reuse the slot.

## ComponentFn

Function-pointer alias `Node* (*)(const P&)` representing a typed component function taking props `const P&`, useful for tables, registries, or route definitions holding homogeneous components.

- Any free function or captureless lambda (`+[](const P& p) -> Node* { ... }`) with matching signature converts implicitly to `ComponentFn<P>` and can be mounted with `Ui::mount` or instantiated with `component`.

## type_ComponentFn.inc

Stores a captureless lambda formatting an `int` prop into a `constexpr ComponentFn<int> count` variable, showing how components can be held in tables or passed as typed function pointers.

## LibraryNode

Thin wrapper returned by calling a `LibraryComponent<F>` (such as `Tabs(...)` from `ui/components/tabs.h`) that converts implicitly to `Node*` and exposes `->key(u64)` and `->key(Str)` while intentionally rejecting element-only modifiers at compile time.

- Calling element modifiers like `->test_id(...)` or `->attr(...)` directly on a `LibraryNode` fails to compile because the returned node represents a component mount, not its inner root element; wrap it in your own `div(...)` or pass props supported by the component instead.
- `operator->()` returns `const LibraryNode*` so `Tabs(...)->key("settings")` chains naturally like `Node*`.

## type_LibraryNode.inc alt="A padded panel displaying a Settings tab strip with General selected above the panel text Language and region" width=320

Calls `Tabs(...)` from `ui/components/tabs.h` with `TabsList`, `TabsTrigger`, and `TabsContent`, chains `->key("settings")` on the returned `LibraryNode`, converts it to `Node*`, and wraps it in a `div("p-4", tabs)->test_id("settings-panel")` container. Implicit conversion to `Node*` allows library components to mix seamlessly with low-level `iw::ui` builders while keeping fluent chaining.

## LibraryComponent

Callable template object used by `ui/components/*` headers (such as `Tabs`, `TabsList`, `TabsTrigger`, and `TabsContent`) so library components are invoked directly as `X(props, children...)` rather than through `component`.

- Exposes `using Props = ComponentProps<F>` and mounts `F` as its own component instance (preserving hook state and memoization) while returning `LibraryNode<F>` and recording the caller's source line in debug traces.
- Passing a `LibraryComponent` to `component(...)` is deleted with a compile-time message instructing callers to invoke `X({...}, children...)` directly.

## type_LibraryComponent.inc alt="A Settings tab strip with General selected above the tab content Language and region" width=320

Invokes `Tabs`, `TabsList`, `TabsTrigger`, and `TabsContent` directly with designated props structs, chaining `->key("settings")` on the returned `LibraryNode` to key the tab group. Each `LibraryComponent` functor wraps a typed component function so library widgets accept direct call syntax with optional children.

## context_at

Returns a `const T*` pointing to the value provided by the nearest `provide(ctx, ...)` ancestor above `el` in the logical component tree (traversing across portals), or `nullptr` if `el` is null, was not rendered by a component (such as `Document::root` or `overlay_root()`), or has no enclosing provider for `ctx`.

- Designed for code outside component renders (such as document-level event handlers in `ui/overlay.h` checking which dismissable layer an event target belongs to) regardless of effect ordering.
- Runs in `O(component tree depth)` time without allocating or mutating state.

## context_at.inc

Calls `context_at(target, level)` to look up the active `const int*` value provided for `Context<int> level` around a reconciled `const Element* target` outside a component render. Returns `nullptr` when `target` is null, unowned by a mounted tree, or outside any provider for `level`.
