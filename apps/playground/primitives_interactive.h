#pragma once
// Primitives: transitions and animations, overlays (popovers, tooltips, dialogs, menus) and text
// inputs (selection, input methods, the clipboard).
#include "examples.h"
#include "stories.h"

namespace playground {

// ---------------------------------------------------------------------------------------------
// Motion

constexpr Str kDurationNames[] = {"150", "300", "500", "1000"};
constexpr Str kEasingNames[] = {"linear", "in", "out", "in-out"};
constexpr Str kDurations[] = {"duration-150", "duration-300", "duration-500", "duration-1000"};
constexpr Str kEasings[] = {"ease-linear", "ease-in", "ease-out", "ease-in-out"};
constexpr Str kSlider = "size-12 rounded-lg bg-primary shadow-md transition-transform data-[state=on]:translate-x-48";

inline constexpr auto kSliderClasses = class_literals::variants<kSlider, kDurations, kEasings>();

inline Node* TransitionExplorer() {
  StateHandle<bool> on = use_state(false);
  StateHandle<u32> duration = use_state(1u);
  StateHandle<u32> easing = use_state(3u);
  Str cls = kSliderClasses[duration.get()][easing.get()];
  Node* preview = div("flex w-full flex-col items-start gap-4",
                         div("w-full max-w-sm rounded-lg border border-dashed p-2",
                                div(cls)->data("state", on.get() ? Str("on") : Str("off"))->test_id("transition-box")),
                         Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [on] { on.set(!on.get()); }},
                                on.get() ? Str("Move back") : Str("Move"))
                             ->test_id("transition-toggle"));
  Node* controls = fragment(OptionsControl("duration (ms)", kDurationNames, duration),
                               OptionsControl("easing", kEasingNames, easing));
  return story("Transition", preview, controls, cls);
}

inline constexpr ClassExample kKeyframeExamples[] = {
    {"animate-spin", kEffectStage, "size-10 animate-spin rounded-md border-4 border-primary border-t-transparent", ExampleContent::None},
    {"animate-ping", kEffectStage, "size-4 animate-ping rounded-full bg-sky-500", ExampleContent::None},
    {"animate-pulse", kEffectStage, "h-4 w-32 animate-pulse rounded-md bg-muted-foreground/30", ExampleContent::None},
    {"animate-bounce", kEffectStage, "size-8 animate-bounce rounded-full bg-primary", ExampleContent::None},
};

// animation presets enter and exit animations, kept mounted by presence while the exit plays.
constexpr Str kEnterNames[] = {"fade", "zoom", "slide"};
constexpr Str kEnterPanels[] = {
    "rounded-lg border bg-popover p-4 text-sm shadow-md data-[state=open]:animate-in data-[state=closed]:animate-out "
    "data-[state=open]:fade-in-0 data-[state=closed]:fade-out-0 duration-300",
    "rounded-lg border bg-popover p-4 text-sm shadow-md data-[state=open]:animate-in data-[state=closed]:animate-out "
    "data-[state=open]:fade-in-0 data-[state=closed]:fade-out-0 data-[state=open]:zoom-in-90 data-[state=closed]:zoom-out-90 "
    "duration-300",
    "rounded-lg border bg-popover p-4 text-sm shadow-md data-[state=open]:animate-in data-[state=closed]:animate-out "
    "data-[state=open]:fade-in-0 data-[state=closed]:fade-out-0 data-[state=open]:slide-in-from-top-4 "
    "data-[state=closed]:slide-out-to-top-4 duration-300",
};

inline Node* PresenceExplorer() {
  StateHandle<bool> shown = use_state(true);
  StateHandle<u32> kind = use_state(1u);
  PresenceState pr = use_presence(shown.get());
  Node* preview = div("flex h-40 w-full flex-col items-start gap-4",
                         Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [shown] { shown.set(!shown.get()); }},
                                shown.get() ? Str("Hide") : Str("Show"))
                             ->test_id("presence-toggle"),
                         pr.mounted ? div(kEnterPanels[kind.get()], "Kept mounted until its exit animation ends.")
                                          ->ref(pr.ref)
                                          ->data("state", pr.open ? Str("open") : Str("closed"))
                                          ->test_id("presence-panel")
                                    : nullptr);
  return story("Enter and exit", preview, OptionsControl("animation", kEnterNames, kind),
               "PresenceState pr = use_presence(open);  // pr.mounted until the exit animation ends");
}

inline Node* MotionPage() {
  return page(page_header("Transitions and animations",
                          "Transitions start from style changes, keyframes from animation classes; frames run only while something "
                          "moves on screen (an idle page asks for none)."),
              block("Transitions", "Duration and easing of a transform transition.", component(TransitionExplorer)),
              block("Keyframes", "the class compiler's: infinite ones stop asking for frames off screen.", example_grid(kKeyframeExamples, "grid gap-6 sm:grid-cols-2 lg:grid-cols-4")),
              block("Enter and exit", "animation presets classes with presence.", component(PresenceExplorer)),
              block("In the gallery", "", component(gallery::MotionDemo)));
}

// ---------------------------------------------------------------------------------------------
// Overlays

inline Node* OverlaysPage() {
  return page(page_header("Overlays",
                          "Portals into the top layer, anchored content that flips and shifts at the viewport's edges, dismissal "
                          "with Escape or a press outside, modal layers trapping the focus."),
              block("Placement", "AnchoredContent's props, live.", component(PopoverStory)),
              block("Popover, tooltip, dialog, menu", "the component's examples (the gallery's).", component(gallery::OverlayDemo)));
}

// ---------------------------------------------------------------------------------------------
// Text inputs

// What a text control holds, live: value, selection, composition (text_field_state).
struct FieldView {
  u32 start = 0, end = 0;
  bool backward = false;
  bool composing = false;
  u32 length = 0;
  bool focused = false;
  bool operator==(const FieldView&) const = default;
};

inline FieldView field_view(Tools* t, Element* el) {
  FieldView v;
  if (!t || !el) return v;
  TextFieldState s = text_field_state(&t->rt->text_input, el);
  v.start = s.selection_start;
  v.end = s.selection_end;
  v.backward = s.backward;
  v.composing = s.composing;
  v.length = (u32)s.value.len();
  v.focused = t->rt->doc.focus == el;
  return v;
}

inline Node* field_status(Str name, const FieldView& v, Str test_id) {
  return div("flex flex-wrap gap-x-4 gap-y-1 font-mono text-xs text-muted-foreground",
                txt("text-foreground", name), txt("", fmt("%u bytes", v.length)),
                txt("", v.start == v.end ? fmt("caret at %u", v.start)
                                            : fmt("selection %u..%u%s", v.start, v.end, v.backward ? " (backward)" : "")),
                v.composing ? txt("text-primary-text", "composing (input method)") : nullptr,
                v.focused ? txt("text-primary-text", "focused") : nullptr)
      ->test_id(test_id);
}

struct FieldViews {
  FieldView input, area;
  bool operator==(const FieldViews&) const = default;
};

inline Node* TextInputPage() {
  Tools* tools = use_context(kToolsContext);
  Ref<Element*> input = use_ref<Element*>(nullptr);
  Ref<Element*> area = use_ref<Element*>(nullptr);
  StateHandle<FieldViews> views = use_state(FieldViews{});
  StateHandle<u32> edits = use_state(0u);
  // Selections and compositions fire no events: the end of each frame compares what the fields
  // hold with what shows.
  use_frame_watcher(tools, [tools, input, area, views] {
    views.set({field_view(tools, input.get()), field_view(tools, area.get())});
  });
  auto act = [&](Str label, Str id, Fn<void()> fn) {
    return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Xs, .on_click = fn}, label)->test_id(id);
  };
  Node* actions = tools ? div("flex flex-wrap gap-2",
                                 act("Select all", "text-select-all",
                                     [tools, input] {
                                       if (Element* el = input.get()) {
                                         TextFieldState s = text_field_state(&tools->rt->text_input, el);
                                         text_field_select(&tools->rt->text_input, el, 0, (u32)s.value.len());
                                         tools->rt->ui.focus(el);
                                       }
                                     }),
                                 act("Insert an emoji", "text-insert",
                                     [tools, input] {
                                       if (Element* el = input.get()) text_field_insert(&tools->rt->text_input, el, "\xF0\x9F\x99\x82");
                                     }))
                        : nullptr;
  return page(page_header("Text inputs",
                  "Editing in Input and Textarea: the caret and selection (shift, double and triple clicks, drags), undo and "
                  "redo, the clipboard (Ctrl+C, Ctrl+X, Ctrl+V), input methods composing at the caret."),
      block("Fields", "Select text and compose with an input method: the lines under each field follow.",
            div("grid w-full max-w-xl gap-6",
                   div("grid gap-2", Label({.for_id = "text-input"}, "Input"),
                          Input({.placeholder = "Type, select, paste...", .id = "text-input", .default_value = "Hello, inkwell",
                                     .on_input = [edits](Event&) { edits.set(edits.get() + 1); }})
                              ->ref(input),
                          field_status("input", views.get().input, "text-input-status")),
                   div("grid gap-2", Label({.for_id = "text-area"}, "Textarea"),
                          Textarea({.placeholder = "Several lines...", .id = "text-area",
                                        .default_value = "Lines wrap at the width of the field.\nEnter starts a new one.",
                                        .on_input = [edits](Event&) { edits.set(edits.get() + 1); }})
                              ->ref(area),
                          field_status("textarea", views.get().area, "text-area-status")),
                   actions, txt("text-xs text-muted-foreground", fmt("%u edits", edits.get()))->test_id("text-edits"))),
      block("Form controls", "The validated form of the gallery: submit with Enter.", component(gallery::SignUpForm)));
}

}  // namespace playground
