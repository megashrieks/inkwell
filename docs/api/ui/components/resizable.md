# `ui/components/resizable.h`

Proportional multi-panel split container with draggable and keyboard-accessible dividers.

`ResizablePanelGroup` divides available space among two or more `ResizablePanel` panes according to relative weights. Dragging or nudging a divider redistributes space strictly between its two immediate neighbors, while the remaining panels keep their relative shares when the parent resizes. Panel slots are positional, so keep panel order stable; nest a second `ResizablePanelGroup` with the opposite `orientation` to split along the perpendicular axis.

Call `ResizablePanelGroup` directly without `component` (its default `Site` parameter scopes each call site's weight state). Because the root uses `size-full`, give the group (via `classes`) or its parent a definite width and height. The example below also uses `div`, `txt`, and `Orientation` (`ui/components/roving_focus.h`).

```cpp
struct ResizablePanel {
  Str label;
  Node* content;
  f32 default_weight = 1;  // positive relative weight, e.g. 2:1; invalid values use 1
};
```

Descriptor for one pane passed in the `panels` array of `ResizablePanelGroup`:

- `label`: accessible `aria-label` assigned to the divider immediately following this panel (`panels[i].label` names divider `i`, which controls `panels[i]`). The final panel has no following divider.
- `content`: `Node*` rendered inside the pane (`nullptr` is allowed for an empty pane).
- `default_weight`: positive relative starting weight (`1` by default; for example `2` and `1` allocate a two-thirds / one-third split). Non-finite or `<= 0` values fall back to `1`, and initial weights are normalized on mount.

```cpp
struct ResizableGroupProps {
  Orientation orientation = Orientation::Horizontal;
  Str classes;
};
```

Configuration for `ResizablePanelGroup`:

- `orientation`: `Orientation` (`Orientation::Horizontal` by default). Only `Orientation::Vertical` stacks panels vertically (`flex size-full flex-col`, `data-orientation="vertical"`); `Horizontal` and `Unset` lay panels out in a row (`flex size-full`, `data-orientation="horizontal"`).
- `classes`: utility classes merged after the default root classes (`flex size-full` or `flex size-full flex-col`). Use this or a parent container to set an explicit height and width.

```cpp
template<usize N> Node* ResizablePanelGroup(const ResizableGroupProps& props,
                                            const ResizablePanel (&panels)[N], Site site = Site());
```

Plain template builder (`static_assert(N >= 2)`, call directly without `component`; `Site` defaults to the call site so sibling groups keep independent hook state).

- **Root**: emits `<div data-slot="resizable-panel-group" data-orientation="horizontal"|"vertical">`.
- **Panels**: each pane is `<div data-slot="resizable-panel" id="...">` (`grow-0 shrink basis-(--panel-size) min-h-0 min-w-0 overflow-hidden`) driven by a live `--panel-size` percentage (`100 * w / sum`). Its `content` sits inside `<div class="contents">` while `w > 0`; when collapsed to weight `0`, the inner wrapper switches to `hidden` and the panel sets `aria-hidden="true"` so the subtree stays mounted without participating in layout or Tab order.
- **Dividers**: inserts `N - 1` handles between adjacent panels, each `<div data-slot="resizable-handle" role="separator" tabindex="0">` (`w-2 cursor-col-resize` horizontally, `h-2 cursor-row-resize` vertically, with a centered `1px` hairline). Each divider sets `aria-orientation` perpendicular to the group (`"vertical"` for a horizontal group, `"horizontal"` for a vertical group), `aria-controls` pointing to the preceding panel's `id`, `aria-label` from `panels[i].label`, `aria-valuemin="0"`, `aria-valuemax="100"`, and `aria-valuenow` as the rounded integer percent of its two-panel pair (`0` when the pair sum is `0`). Sets `aria-readonly="true"` while the pair has no space (`total <= 0`) or while this divider or an adjacent divider is held by an active drag.
- **Pointer and keyboard**: dragging projects pointer movement onto the group's local axis (honoring `dir="rtl"` and reversed flex directions) and `Escape` cancels an active drag back to its press-time pair weights; changing `orientation` releases active drags. On a focused divider, unmodified visual-axis arrow keys move the split by `5%` of the pair total, `Home` collapses the preceding panel, `End` collapses the following panel, and `EventType::SetRange` sets an exact percentage for assistive technologies.

Example (`type_ResizablePanelGroup.inc`):

```cpp
#include "ui/components/resizable.h"

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

Node* example() {
  auto pane = [&](Str title, Str detail) {
    return div("flex size-full flex-col justify-center gap-1 bg-card p-4",
        txt("text-sm font-medium text-card-foreground", title),
        txt("text-xs text-muted-foreground", detail));
  };
  ResizablePanel right[] = {
      {"Preview", pane("Preview", "Live canvas"), 3},
      {"Output", pane("Output", "0 errors"), 2},
  };
  ResizablePanel outer[] = {
      {"Editor", pane("Editor", "src/main.cpp"), 2},
      {"Inspector", ResizablePanelGroup({.orientation = Orientation::Vertical}, right), 1},
  };
  return ResizablePanelGroup({.classes = "h-44 w-96 overflow-hidden rounded-lg border border-border"}, outer);
}
```

Builds a horizontal `ResizablePanelGroup` (`2:1` weights) whose right pane nests a vertical `ResizablePanelGroup` (`3:2` weights) to show both vertical and horizontal dividers inside a bordered `h-44` container.
