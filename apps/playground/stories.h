#pragma once
// Stories: the components with live prop controls. Each story renders one component from its
// props in state, the controls that change them, and the call that renders it. The components
// section shows a component's story above its gallery page (the component's examples); story_index.h
// finds them by the gallery route's path.
#include "controls.h"

namespace playground {

constexpr Str kButtonVariantNames[] = {"default", "destructive", "outline", "secondary", "ghost", "link"};
constexpr Str kButtonVariantCode[] = {"Default", "Destructive", "Outline", "Secondary", "Ghost", "Link"};
constexpr Str kButtonSizeNames[] = {"default", "xs", "sm", "lg", "icon", "icon-xs", "icon-sm", "icon-lg"};
constexpr Str kButtonSizeCode[] = {"Default", "Xs", "Sm", "Lg", "Icon", "IconXs", "IconSm", "IconLg"};
static_assert(IW_COUNT(kButtonVariantNames) == (u32)ButtonVariant::Count && IW_COUNT(kButtonSizeNames) == (u32)ButtonSize::Count);

enum class IconSlot : u8 { None, Start, End };
constexpr Str kIconSlotNames[] = {"none", "start", "end"};

inline bool icon_only(ButtonSize s) { return s >= ButtonSize::Icon; }

inline Node* ButtonStory() {
  StateHandle<ButtonVariant> variant = use_state(ButtonVariant::Default);
  StateHandle<ButtonSize> size = use_state(ButtonSize::Default);
  StateHandle<IconSlot> icon = use_state(IconSlot::None);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<String> label = use_state(String("Button"));
  StateHandle<u32> clicks = use_state(0u);
  ButtonVariant v = variant.get();
  ButtonSize s = size.get();
  bool only = icon_only(s);
  Str text = label.get().str();
  Node* preview = Button({.variant = v, .size = s, .disabled = disabled.get(), .on_click = [clicks] { clicks.set(clicks.get() + 1); }},
                         !only && icon.get() == IconSlot::Start ? iw::ui::icon("", icons::Mail) : nullptr,
                         only ? iw::ui::icon("", icons::Mail) : nullptr, only ? Str() : text,
                         !only && icon.get() == IconSlot::End ? iw::ui::icon("", icons::ChevronRight) : nullptr)
                      ->test_id("story-button");
  if (only) preview->aria("label", text.len() ? text : Str("Mail"));
  Node* controls = fragment(
      OptionsControl("variant", kButtonVariantNames, variant), OptionsControl("size", kButtonSizeNames, size),
      OptionsControl("icon", kIconSlotNames, icon), TextControl("label", "story-button-label", label),
      SwitchControl("disabled", "story-button-disabled", disabled),
      txt("text-xs text-muted-foreground", fmt("clicked %u times", clicks.get()))->test_id("story-button-clicks"));
  Str vc = kButtonVariantCode[(u32)v], sc = kButtonSizeCode[(u32)s];
  Str start_arg = only || icon.get() == IconSlot::Start ? Str(", icon(\"\", icons::Mail)") : Str();
  Str label_arg = only ? Str() : fmt(", \"%.*s\"", (int)text.len(), text.ptr);
  Str end_arg = !only && icon.get() == IconSlot::End ? Str(", icon(\"\", icons::ChevronRight)") : Str();
  Str cls = button_classes(v, s);
  Str code = fmt("Button({.variant = ButtonVariant::%.*s, .size = ButtonSize::%.*s%s}%.*s%.*s%.*s)\n// class=\"%.*s\"",
                    (int)vc.len(), vc.ptr, (int)sc.len(), sc.ptr, disabled.get() ? ", .disabled = true" : "", (int)start_arg.len(),
                    start_arg.ptr, (int)label_arg.len(), label_arg.ptr, (int)end_arg.len(), end_arg.ptr, (int)cls.len(), cls.ptr);
  return story("Button", preview, controls, code);
}

constexpr Str kBadgeVariantNames[] = {"default", "secondary", "destructive", "outline", "ghost", "link"};
constexpr Str kBadgeVariantCode[] = {"Default", "Secondary", "Destructive", "Outline", "Ghost", "Link"};
static_assert(IW_COUNT(kBadgeVariantNames) == (u32)BadgeVariant::Count);

inline Node* BadgeStory() {
  StateHandle<BadgeVariant> variant = use_state(BadgeVariant::Default);
  StateHandle<bool> icon = use_state(false);
  StateHandle<bool> link = use_state(false);
  StateHandle<String> label = use_state(String("Badge"));
  BadgeVariant v = variant.get();
  Str text = label.get().str();
  Node* badge = link.get() ? el(Tag::A, badge_classes(v), icon.get() ? iw::ui::icon("", icons::BadgeCheck) : nullptr, text)
                                 ->attr("href", "#")
                                 ->data("slot", "badge")
                           : Badge({.variant = v}, icon.get() ? iw::ui::icon("", icons::BadgeCheck) : nullptr, text);
  Node* controls = fragment(OptionsControl("variant", kBadgeVariantNames, variant),
                               TextControl("label", "story-badge-label", label),
                               SwitchControl("icon", "story-badge-icon", icon),
                               SwitchControl("as a link ([a&]:hover)", "story-badge-link", link));
  Str vc = kBadgeVariantCode[(u32)v];
  Str code = fmt("Badge({.variant = BadgeVariant::%.*s}%s, \"%.*s\")", (int)vc.len(), vc.ptr,
                    icon.get() ? ", icon(\"\", icons::BadgeCheck)" : "", (int)text.len(), text.ptr);
  return story("Badge", badge->test_id("story-badge"), controls, code);
}

constexpr Str kCardWidthNames[] = {"w-64", "w-80", "w-96", "w-full"};
constexpr Str kCardWidths[] = {"w-64", "w-80", "w-96", "w-full"};

inline Node* CardStory() {
  StateHandle<u32> width = use_state(1u);
  StateHandle<bool> description = use_state(true);
  StateHandle<bool> action = use_state(true);
  StateHandle<bool> footer = use_state(true);
  StateHandle<bool> divided = use_state(false);
  Node* card = Card({.classes = kCardWidths[width.get()]},
                    CardHeader({.classes = divided.get() ? Str("border-b") : Str()}, CardTitle({}, "Notifications"),
                               description.get() ? CardDescription({}, "You have 3 unread messages.") : nullptr,
                               action.get() ? CardAction({}, Button({.variant = ButtonVariant::Link}, "Mark all read"))
                                            : nullptr),
                    CardContent({}, el(Tag::P, "text-sm", "Your call has been confirmed for tomorrow at 10:00.")),
                    footer.get() ? CardFooter({.classes = divided.get() ? Str("border-t") : Str()},
                                              Button({.classes = "w-full"}, icon("", icons::Check), "Mark as read"))
                                 : nullptr)
                   ->test_id("story-card");
  Node* controls = fragment(OptionsControl("width", kCardWidthNames, width),
                               SwitchControl("description", "story-card-description", description),
                               SwitchControl("action", "story-card-action", action),
                               SwitchControl("footer", "story-card-footer", footer),
                               SwitchControl("borders ([.border-b]:pb-6)", "story-card-divided", divided));
  return story("Card", card, controls,
               "Card({.classes = \"w-80\"}, CardHeader({}, CardTitle({}, ...), CardDescription({}, ...), "
               "CardAction({}, ...)), CardContent({}, ...), CardFooter({}, ...))");
}

constexpr Str kInputTypeNames[] = {"text", "password", "email", "number", "search"};

inline Node* InputStory() {
  StateHandle<u32> type = use_state(0u);
  StateHandle<String> placeholder = use_state(String("Email"));
  StateHandle<String> value = use_state(String());
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  StateHandle<bool> read_only = use_state(false);
  Str t = kInputTypeNames[type.get()];
  Node* input = div("grid w-full max-w-sm gap-3", Label({.for_id = "story-input"}, "Field"),
                       Input({.placeholder = placeholder.get().str(), .type = t, .id = "story-input",
                                  .value = value.get().str(), .disabled = disabled.get(),
                                  .read_only = read_only.get(), .invalid = invalid.get(),
                                  .on_input = [value](Event& e) { value.set(String(e.text)); }}),
                       txt("text-xs text-muted-foreground",
                               t == "password" ? Str("Value hidden") :
                               fmt("value: \"%s\" (%zu bytes)", value.get().c_str(), value.get().len()))
                           ->test_id("story-input-value"));
  Node* controls = fragment(OptionsControl("type", kInputTypeNames, type),
                               TextControl("placeholder", "story-input-placeholder", placeholder),
                               SwitchControl("disabled", "story-input-disabled", disabled),
                               SwitchControl("read only", "story-input-readonly", read_only),
                               SwitchControl("invalid (aria-invalid)", "story-input-invalid", invalid));
  Str code = fmt("Input({.placeholder = \"%s\", .type = \"%.*s\", .value = v%s%s%s, "
                    ".on_input = [v](Event& e) { v.set(String(e.text)); }})",
                    placeholder.get().c_str(), (int)t.len(), t.ptr, disabled.get() ? ", .disabled = true" : "",
                    read_only.get() ? ", .read_only = true" : "", invalid.get() ? ", .invalid = true" : "");
  return story("Input", input, controls, code);
}

inline Node* ToggleStory() {
  StateHandle<bool> checked = use_state(true);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  StateHandle<bool> small = use_state(false);
  auto change = [checked](bool on) { checked.set(on); };
  CheckboxProps cb = {.checked = checked.get(), .disabled = disabled.get(), .invalid = invalid.get(),
                      .id = "story-checkbox", .on_checked_change = change};
  SwitchProps sw = {.checked = checked.get(), .disabled = disabled.get(), .invalid = invalid.get(),
                    .size = small.get() ? SwitchSize::Sm : SwitchSize::Default,
                    .id = "story-switch", .on_checked_change = change};
  Node* preview = div("flex flex-col gap-6", div("flex items-center gap-3", Checkbox(cb), Label({.for_id = "story-checkbox"}, "Checkbox")),
                         div("flex items-center gap-3", Switch(sw), Label({.for_id = "story-switch"}, "Switch")));
  Node* controls = fragment(SwitchControl("checked", "story-toggle-checked", checked),
                               SwitchControl("disabled", "story-toggle-disabled", disabled),
                               SwitchControl("invalid", "story-toggle-invalid", invalid),
                               SwitchControl("small (switch)", "story-toggle-small", small));
  Str code = fmt("Checkbox({.checked = %s%s%s, .on_checked_change = ...}); Switch({.checked = %s%s, .on_checked_change = ...})",
                    checked.get() ? "true" : "false", disabled.get() ? ", .disabled = true" : "",
                    invalid.get() ? ", .invalid = true" : "", checked.get() ? "true" : "false", small.get() ? ", .size = SwitchSize::Sm" : "");
  return story("Checkbox and Switch", preview, controls, code);
}

inline Node* TextareaStory() {
  StateHandle<String> placeholder = use_state(String("Type your message here."));
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  Node* preview = div("grid w-full max-w-md gap-3", Label({.for_id = "story-textarea"}, "Message"),
                         Textarea({.placeholder = placeholder.get().str(), .id = "story-textarea", .disabled = disabled.get(),
                                       .invalid = invalid.get()}));
  Node* controls = fragment(TextControl("placeholder", "story-textarea-placeholder", placeholder),
                               SwitchControl("disabled", "story-textarea-disabled", disabled),
                               SwitchControl("invalid", "story-textarea-invalid", invalid));
  return story("Textarea", preview, controls,
               "Textarea({.placeholder = \"...\", .id = \"message\"})  // field-sizing-content: grows with its text");
}

inline Node* SeparatorStory() {
  StateHandle<bool> vertical = use_state(false);
  bool v = vertical.get();
  Node* preview = v ? div("flex h-6 items-center gap-4 text-sm", txt("", "Blog"),
                             Separator({.orientation = Orientation::Vertical}), txt("", "Docs"),
                             Separator({.orientation = Orientation::Vertical}), txt("", "Source"))
                    : div("w-64 text-sm", txt("font-medium", "the reference"), Separator({.classes = "my-4"}),
                             txt("text-muted-foreground", "An open-source UI component library."));
  return story("Separator", preview, SwitchControl("vertical", "story-separator-vertical", vertical),
               v ? Str("Separator({.orientation = Orientation::Vertical})  // data-orientation=vertical: h-full w-px")
                 : Str("Separator({.classes = \"my-4\"})"));
}

constexpr Str kScrollHeightNames[] = {"h-40", "h-72", "h-96"};
constexpr Str kScrollAreaSizes[] = {"h-40 w-56 rounded-md border", "h-72 w-56 rounded-md border", "h-96 w-56 rounded-md border"};

inline Node* ScrollAreaStory() {
  StateHandle<f32> rows = use_state(50.0f);
  StateHandle<u32> height = use_state(1u);
  u32 n = (u32)rows.get();
  Node* list = ScrollArea({.classes = kScrollAreaSizes[height.get()]},
                          div("p-4", el(Tag::H4, "mb-4 text-sm leading-none font-medium", "Tags"),
                                 repeat(n, [&](u32 i) {
                                   return fragment(div("text-sm", fmt("v1.2.0-beta.%u", n - i)),
                                                      i + 1 < n ? Separator({.classes = "my-2"}) : nullptr);
                                 })))
                   ->test_id("story-scroll-area");
  Node* controls = fragment(StepperControl<{0, 500, 25}>("rows", rows, fmt("%u", n)),
                               OptionsControl("height", kScrollHeightNames, height));
  return story("Scroll Area", list, controls, "ScrollArea({.classes = \"h-72 w-56 rounded-md border\"}, content...)");
}

constexpr Str kAccordionTypeNames[] = {"single", "multiple"};

inline Node* AccordionStory() {
  StateHandle<u32> type = use_state(0u);
  StateHandle<bool> collapsible = use_state(true);
  StateHandle<bool> disabled_item = use_state(false);
  StateHandle<String> open = use_state(String("item-1"));
  bool multiple = type.get() == 1;
  auto item = [&](Str value, Str title, Str body, bool disabled) {
    return AccordionItem({.value = value, .disabled = disabled},
                         AccordionTrigger({}, title), AccordionContent({}, body));
  };
  Node* acc = Accordion({.multiple = multiple, .collapsible = collapsible.get(), .value = open.get().str(),
                         .on_value_change = [open](Str v) { open.set(String(v)); },
                         .classes = "w-full max-w-md"},
                        item("item-1", "Is it accessible?", "Yes. It adheres to the WAI-ARIA design pattern.", false),
                        item("item-2", "Is it styled?", "Yes. It comes with default styles that match the other components.",
                             disabled_item.get()),
                        item("item-3", "Is it animated?", "Yes. It animates its height with the accordion keyframes.", false));
  Node* controls = fragment(OptionsControl("type", kAccordionTypeNames, type),
                               SwitchControl("collapsible", "story-accordion-collapsible", collapsible),
                               SwitchControl("second item disabled", "story-accordion-disabled", disabled_item),
                               txt("text-xs text-muted-foreground", fmt("value: \"%s\"", open.get().c_str()))
                                   ->test_id("story-accordion-value"));
  Str code = fmt("Accordion({%s%s.value = open, .on_value_change = ...}, "
                    "AccordionItem({.value = \"item-1\"}, ...))",
                    multiple ? ".multiple = true, " : "", collapsible.get() ? ".collapsible = true, " : "");
  return story("Accordion", div("w-full max-w-md", acc)->test_id("story-accordion"), controls, code);
}

inline Node* CollapsibleStory() {
  StateHandle<bool> open = use_state(false);
  StateHandle<bool> disabled = use_state(false);
  Node* c = Collapsible({.open = open.get(), .disabled = disabled.get(),
                         .on_open_change = [open](bool o) { open.set(o); }, .classes = "flex w-[350px] flex-col gap-2"},
                        div("flex items-center justify-between gap-4 px-4", el(Tag::H4, "text-sm font-semibold", "@peduarte starred 3 repositories"),
                               CollapsibleTrigger({},
                                                  Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Icon,
                                                              .classes = "size-8"},
                                                         icon("", icons::ChevronsUpDown))
                                                      ->aria("label", "Toggle"))),
                        div("rounded-md border px-4 py-2 font-mono text-sm", "@ui/primitives"),
                        CollapsibleContent({.classes = "flex flex-col gap-2"},
                                           div("rounded-md border px-4 py-2 font-mono text-sm", "@ui/colors"),
                                           div("rounded-md border px-4 py-2 font-mono text-sm", "@ui/styles")));
  Node* controls = fragment(SwitchControl("open", "story-collapsible-open", open),
                               SwitchControl("disabled", "story-collapsible-disabled", disabled));
  return story("Collapsible", c, controls,
               fmt("Collapsible({.open = %s%s, .on_open_change = ...}, ...)",
                      open.get() ? "true" : "false", disabled.get() ? ", .disabled = true" : ""));
}

constexpr Str kSpinnerSizeNames[] = {"size-3", "size-4", "size-6", "size-8"};
constexpr Str kSpinnerColorNames[] = {"current", "primary", "muted", "destructive"};
constexpr Str kSpinnerClasses[4][4] = {
    {"size-3", "size-3 text-primary", "size-3 text-muted-foreground", "size-3 text-destructive"},
    {"size-4", "size-4 text-primary", "size-4 text-muted-foreground", "size-4 text-destructive"},
    {"size-6", "size-6 text-primary", "size-6 text-muted-foreground", "size-6 text-destructive"},
    {"size-8", "size-8 text-primary", "size-8 text-muted-foreground", "size-8 text-destructive"},
};

inline Node* SpinnerStory() {
  StateHandle<u32> size = use_state(2u);
  StateHandle<u32> color = use_state(0u);
  StateHandle<bool> in_button = use_state(false);
  Str cls = kSpinnerClasses[size.get()][color.get()];
  Node* preview = in_button.get() ? Button({.variant = ButtonVariant::Outline, .disabled = true}, Spinner({.classes = cls}), "Please wait")
                                  : Spinner({.classes = cls});
  Node* controls = fragment(OptionsControl("size", kSpinnerSizeNames, size),
                               OptionsControl("color", kSpinnerColorNames, color),
                               SwitchControl("in a button", "story-spinner-button", in_button));
  return story("Spinner", preview, controls,
               fmt("Spinner({.classes = \"%.*s\"})  // size-4 animate-spin, role=status", (int)cls.len(), cls.ptr));
}

constexpr Str kSkeletonShapeNames[] = {"card", "profile", "lines"};

inline Node* SkeletonStory() {
  StateHandle<u32> shape = use_state(1u);
  Node* preview = nullptr;
  switch (shape.get()) {
    case 0:
      preview = div("flex flex-col gap-3", Skeleton({.classes = "h-[125px] w-[250px] rounded-xl"}),
                       div("space-y-2", Skeleton({.classes = "h-4 w-[250px]"}),
                              Skeleton({.classes = "h-4 w-[200px]"})));
      break;
    case 1:
      preview = div("flex items-center gap-4", Skeleton({.classes = "size-12 rounded-full"}),
                       div("space-y-2", Skeleton({.classes = "h-4 w-[250px]"}),
                              Skeleton({.classes = "h-4 w-[200px]"})));
      break;
    default:
      preview = div("w-72 space-y-2", Skeleton({.classes = "h-4 w-full"}), Skeleton({.classes = "h-4 w-full"}),
                       Skeleton({.classes = "h-4 w-2/3"}));
      break;
  }
  return story("Skeleton", preview, OptionsControl("shape", kSkeletonShapeNames, shape),
               "Skeleton({.classes = \"h-4 w-[250px]\"})  // animate-pulse rounded-md bg-accent");
}

// A popover whose placement props are live: AnchoredContent's side, align, offsets, collisions and arrow.
constexpr Str kSideNames[] = {"top", "right", "bottom", "left"};
constexpr Str kAlignNames[] = {"start", "center", "end"};

inline Node* PopoverStory() {
  StateHandle<u32> side = use_state((u32)SideBottom);
  StateHandle<u32> align = use_state(1u);
  StateHandle<f32> side_offset = use_state(4.0f);
  StateHandle<f32> align_offset = use_state(0.0f);
  StateHandle<bool> collisions = use_state(true);
  StateHandle<bool> arrow = use_state(true);
  StateHandle<bool> open = use_state(false);
  Ref<Element*> trigger = use_ref<Element*>(nullptr);
  PresenceState pr = use_presence(open.get());
  overlay::Layer* layer = overlay::use_dismissable_layer(pr.ref,
      {.open = pr.open,
       // A press on the trigger toggles the popover rather than dismissing it (the reference PopoverContent).
       .on_interact_outside = [trigger](Event& e) {
         if (gallery::overlay_demo_inside(trigger.get(), e.target)) e.prevent_default();
       },
       .on_dismiss = [open] { open.set(false); }});
  overlay::use_focus_scope(pr.ref, {.active = pr.open, .anchor = trigger});
  Node* content = nullptr;
  if (pr.mounted) {
    content = overlay::Portal({.open = pr.open},
        overlay::layer_scope(layer,
            overlay::AnchoredContent({.anchor = trigger, .side = (Side)side.get(), .align = (overlay::AnchoredAlign)align.get(),
                     .side_offset = side_offset.get(), .align_offset = align_offset.get(),
                     .avoid_collisions = collisions.get(), .name = "popover"},
                div(gallery::kPopoverContent, div("grid gap-2", el(Tag::H4, "leading-none font-medium", "Placement"),
                                                        el(Tag::P, "text-sm text-muted-foreground",
                                                              "Change the props beside: the content moves at once.")),
                       arrow.get() ? overlay::AnchoredArrow({.classes = "fill-popover"}) : nullptr)
                    ->ref(pr.ref)
                    ->tab_index(-1)
                    ->role("dialog")
                    ->data("slot", "popover-content")
                    ->data("state", overlay::data_state(pr.open))
                    ->test_id("story-popover"))));
  }
  Node* preview = fragment(Button({.variant = ButtonVariant::Outline, .on_click = [open] { open.set(!open.get()); }}, "Open popover")
                                  ->ref(trigger)
                                  ->aria("expanded", open.get() ? Str("true") : Str("false"))
                                  ->test_id("story-popover-trigger"),
                              content);
  Node* controls = fragment(OptionsControl("side", kSideNames, side), OptionsControl("align", kAlignNames, align),
                               StepperControl<{-16, 48, 4}>("side offset", side_offset, fmt("%.0f px", (f64)side_offset.get())),
                               StepperControl<{-32, 32, 4}>("align offset", align_offset, fmt("%.0f px", (f64)align_offset.get())),
                               SwitchControl("avoid collisions", "story-popover-collisions", collisions),
                               SwitchControl("arrow", "story-popover-arrow", arrow));
  Str sn = kSideNames[side.get()], an = kAlignNames[align.get()];
  Str code = fmt("overlay::AnchoredContent({.anchor = trigger, .side = Side%c%.*s, .align = AnchoredAlign::%c%.*s, "
                    ".side_offset = %.0f, .align_offset = %.0f%s, .name = \"popover\"}, content)",
                    sn.ptr[0] - 32, (int)sn.len() - 1, sn.ptr + 1, an.ptr[0] - 32, (int)an.len() - 1, an.ptr + 1,
                    (f64)side_offset.get(), (f64)align_offset.get(), collisions.get() ? "" : ", .avoid_collisions = false");
  return story("Popover", preview, controls, code);
}

}  // namespace playground
