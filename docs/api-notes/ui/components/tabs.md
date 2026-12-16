Accessible tabbed interface combining a roving-focus tab strip with linked content panels.

Call `Tabs`, `TabsList`, `TabsTrigger`, and `TabsContent` directly with their props and children. `Tabs` provides selection state, orientation, activation mode, and an auto-generated base ID through context; `TabsList` turns its triggers into a single-tab-stop roving focus group (`ui/components/roving_focus.h`); and each `TabsTrigger` / `TabsContent` pair shares hex-encoded IDs so arbitrary `value` strings stay valid HTML `aria-controls` / `aria-labelledby` IDREFs.

Public signatures share core UI types `Node`, `Str`, `Fn`, `u8`, `overlay::Controlled` (`ui/overlay.h`), and `Orientation` (`ui/components/common.h`, included via `ui/components/roving_focus.h`); callers copy the transient `Str` passed to `on_value_change` into a `String` to retain it. The rendered example below also uses `div`.

## TabsListVariant

`u8` enum selecting the visual style of `TabsList` and its triggers:

- `Default`: pill strip (`bg-muted` list with an elevated `bg-background` / `shadow-sm` active trigger).
- `Line`: transparent strip (`gap-1 bg-transparent`, `data-variant="line"`, `rounded-none`) whose active trigger removes the pill background and elevates its label to `text-foreground`. Although `kTabsTrigger` attaches `after:*` classes to draw an active indicator bar (`h-0.5` below horizontal tabs or `w-0.5` beside vertical tabs), layout and paint do not currently generate `::after` boxes (`ui/cascade.h`), so active line-variant tabs currently distinguish themselves by foreground ink contrast alone.
- `Count`: sentinel value equal to the number of variants (not a valid list variant).

## type_TabsListVariant.inc

Selects `TabsListVariant::Line` as a compile-time constant. Pass `TabsListVariant::Default` for a muted pill bar or `TabsListVariant::Line` for a transparent strip with high-contrast active text in `TabsListProps::variant` when mounting `TabsList`.

## TabsProps

Configuration passed to `Tabs(props, ...)`:

- `default_value` (`Str`): initial selected tab value when `value` is unset, captured once on mount.
- `value` (`overlay::Controlled<Str>`, default unset): leave unset for uncontrolled state; assign a string to control the selected tab externally so `Tabs` does not mutate its internal `String` state and only notifies `on_value_change`.
- `orientation` (`Orientation`, default `Orientation::Horizontal`): sets `data-orientation` on `Tabs` and `TabsContent` and `aria-orientation` on `TabsList` (when not `Orientation::Unset`). Horizontal stacks the list above the panel (`flex-col`, `h-9` list, `Left`/`Right` arrows); vertical lays list and panel side by side (`h-fit flex-col` list, `Up`/`Down` arrows).
- `manual` (`bool`, default `false`): automatic activation (`false`) selects a tab immediately when arrow navigation focuses it; manual activation (`true`) moves focus with arrows and waits for `Enter`, `KpEnter`, `Space`, or a pointer press to activate.
- `rtl` (`bool`, default `false`): sets `dir="rtl"` on the `Tabs` root and reverses horizontal `Left`/`Right` roving navigation.
- `classes` (`Str`): extra utility classes merged after `kTabs`.
- `on_value_change` (`Fn<void(Str value)>`): fired only when the selected value actually changes. The `Str` argument is valid during the callback only; copy it into a `String` (for example `[s](Str v) { s.set(String(v)); }`) to retain it.

## TabsListProps

Configuration passed to `TabsList(props, ...)`:

- `variant` (`TabsListVariant`, default `TabsListVariant::Default`): selects the pill or line strip presentation (`data-variant="default"` or `"line"`).
- `classes` (`Str`): extra utility classes merged onto the `role="tablist"` container.
- `label` (`Str`): applied as `aria-label` on the tab list when non-empty.
- `loop` (`bool`, default `true`): wraps arrow-key navigation between the first and last enabled triggers.

## TabsTriggerProps

Configuration passed to `TabsTrigger(props, ...)`:

- `value` (`Str`): key matched against `Tabs`'s active value. An empty `value` never matches as active.
- `disabled` (`bool`, default `false`): adds `data-disabled=""` and HTML `disabled`, omits interaction handlers, and skips the trigger during roving focus.
- `classes` (`Str`): extra utility classes merged after `kTabsTrigger`.

## TabsContentProps

Configuration passed to `TabsContent(props, ...)`:

- `value` (`Str`): key matched against `Tabs`'s active value. An empty `value` never matches; when `value` does not match the active tab, `TabsContent` marks the panel `hidden=""` and skips rendering its children.
- `classes` (`Str`): extra utility classes merged after `kTabsContent` (`flex-1 outline-none`).

## Tabs

Stateful root component (`Tabs(props, ...)`). Renders `<div data-slot="tabs" data-orientation="horizontal|vertical">` (plus `dir="rtl"` when `p.rtl` is `true`), manages internal uncontrolled `String` state when `value` is unset, allocates a unique base ID via `use_id()`, and provides tab context to descendant `TabsList`, `TabsTrigger`, and `TabsContent` components.

## TabsList

Stateful component (`TabsList(props, ...)`) inside `Tabs`. Emits `<div role="tablist" data-slot="tabs-list" data-variant="default|line">` with `aria-orientation` (unless `Orientation::Unset`) and optional `aria-label`, binds `roving_group` over descendant `data-slot="tabs-trigger"` buttons, and provides list context to `TabsTrigger`.

## TabsTrigger

Stateful component (`TabsTrigger(props, ...)`) inside `TabsList`. Renders `<button type="button" role="tab" data-slot="tabs-trigger" data-state="active|inactive" aria-selected="true|false">` with hex-encoded `id` (`<base>-trigger-<hex>`) and `aria-controls` (`<base>-content-<hex>`). Plain left-button presses without `Ctrl` focus and activate the tab (right/middle clicks or `Ctrl`-clicks call `prevent_default()` and do not switch tabs); `Enter`, `KpEnter`, and `Space` activate when focused; and automatic mode (`manual = false`) also activates on focus.

## TabsContent

Stateful component (`TabsContent(props, ...)`) inside `Tabs`. Renders `<div role="tabpanel" data-slot="tabs-content" data-state="active|inactive" data-orientation="..." tabindex="0">` with hex-encoded `id` (`<base>-content-<hex>`) and `aria-labelledby` (`<base>-trigger-<hex>`). Inactive panels carry the presence attribute `hidden=""` and omit their child nodes from the rendered tree until active.

## type_TabsProps.inc alt="Two stacked horizontal tab controls: a default muted pill strip with active Notes, inactive Links, and dimmed disabled Archive tabs above a bordered panel reading Three drafts waiting for review., and a line-variant strip below with active Summary and muted History tabs above a bordered panel reading Line-variant tab strip." width=360

Mounts two uncontrolled `Tabs` groups: a `TabsListVariant::Default` strip with active `Notes`, inactive `Links`, and disabled `Archive` triggers, followed by a `TabsListVariant::Line` strip with active `Summary` and inactive `History` triggers.
