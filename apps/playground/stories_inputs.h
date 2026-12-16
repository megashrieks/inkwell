#pragma once
// Stories of the components that take input: checkboxes, switches, radio groups, sliders, toggles,
// tabs, button and input groups, fields, selects, one-time codes, the calendar and questionnaires.
// The controlled ones show the value they report beside their controls.
#include "stories_display.h"

namespace playground {

// The value a controlled story's component reported, under its controls.
inline Node* reported_value(Str id, Str text) {
  return txt("font-mono text-xs break-all text-muted-foreground", text)->test_id(id);
}

inline Node* CheckboxStory() {
  StateHandle<bool> checked = use_state(true);
  StateHandle<bool> indeterminate = use_state(false);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  StateHandle<String> label = use_state(String("Accept terms and conditions"));
  Node* preview = div("flex items-center gap-3",
                         Checkbox({.checked = checked.get(), .indeterminate = indeterminate.get(), .disabled = disabled.get(),
                                       .invalid = invalid.get(), .id = "story-checkbox-box",
                                       .on_checked_change = [checked, indeterminate](bool on) {
                                         checked.set(on);
                                         indeterminate.set(false);
                                       }}),
                         Label({.for_id = "story-checkbox-box"}, label.get().str()))
                      ->test_id("story-checkbox");
  Node* controls = fragment(SwitchControl("checked", "story-checkbox-checked", checked),
                               SwitchControl("indeterminate", "story-checkbox-indeterminate", indeterminate),
                               SwitchControl("disabled", "story-checkbox-disabled", disabled),
                               SwitchControl("invalid", "story-checkbox-invalid", invalid),
                               TextControl("label", "story-checkbox-label", label));
  return story("Checkbox", preview, controls,
               fmt("Checkbox({.checked = %s%s%s%s, .id = \"terms\", .on_checked_change = [](bool on) { ... }})", story_flag(checked.get()),
                      indeterminate.get() ? ", .indeterminate = true" : "", disabled.get() ? ", .disabled = true" : "",
                      invalid.get() ? ", .invalid = true" : ""));
}

inline Node* SwitchStory() {
  StateHandle<bool> checked = use_state(false);
  StateHandle<bool> small = use_state(false);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  Node* preview = div("flex items-center gap-3",
                         Switch({.checked = checked.get(), .disabled = disabled.get(), .invalid = invalid.get(), .size = small.get() ? SwitchSize::Sm : SwitchSize::Default,
                                     .id = "story-switch-airplane", .on_checked_change = [checked](bool on) { checked.set(on); }}),
                         Label({.for_id = "story-switch-airplane"}, "Airplane mode"))
                      ->test_id("story-switch");
  Node* controls = fragment(SwitchControl("checked", "story-switch-checked", checked),
                               SwitchControl("small", "story-switch-small", small),
                               SwitchControl("disabled", "story-switch-disabled", disabled),
                               SwitchControl("invalid", "story-switch-invalid", invalid));
  return story("Switch", preview, controls,
               fmt("Switch({.checked = %s%s%s%s, .id = \"airplane\", .on_checked_change = ...})", story_flag(checked.get()),
                      small.get() ? ", .size = SwitchSize::Sm" : "", disabled.get() ? ", .disabled = true" : "", invalid.get() ? ", .invalid = true" : ""));
}

constexpr Str kOrientationNames[] = {"vertical", "horizontal"};

inline Node* RadioGroupStory() {
  StateHandle<String> value = use_state(String("comfortable"));
  StateHandle<u32> orientation = use_state(0u);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> item_disabled = use_state(false);
  bool horizontal = orientation.get() == 1;
  auto choice = [&](Str v, Str id, Str label, bool off) {
    return div("flex items-center gap-3", RadioGroupItem({.value = v, .id = id, .disabled = off}), Label({.for_id = id}, label));
  };
  Node* preview = div("", RadioGroup({.value = value.get().str(), .disabled = disabled.get(),
                        .orientation = horizontal ? Orientation::Horizontal : Orientation::Vertical,
                        .classes = horizontal ? Str("flex gap-6") : Str(), .label = "Density",
                        .on_value_change = [value](Str v) { value.set(String(v)); }},
                       choice("default", "story-radio-default", "Default", false),
                       choice("comfortable", "story-radio-comfortable", "Comfortable", item_disabled.get()),
                       choice("compact", "story-radio-compact", "Compact", false)))
                      ->test_id("story-radio-group");
  Node* controls = fragment(OptionsControl("orientation", kOrientationNames, orientation),
                               SwitchControl("disabled", "story-radio-disabled", disabled),
                               SwitchControl("second item disabled", "story-radio-item-disabled", item_disabled),
                               reported_value("story-radio-value", fmt("value: \"%s\"", value.get().c_str())));
  return story("Radio Group", preview, controls,
               fmt("RadioGroup({.value = \"%s\"%s%s, .on_value_change = ...}, "
                      "RadioGroupItem({.value = \"default\", .id = \"r1\"}), ...)",
                      value.get().c_str(), horizontal ? ", .orientation = Orientation::Horizontal" : "", disabled.get() ? ", .disabled = true" : ""));
}

constexpr Str kSliderStepNames[] = {"1", "5", "10", "25"};
constexpr f32 kSliderSteps[] = {1, 5, 10, 25};

inline Node* SliderStory() {
  StateHandle<f32> value = use_state(35.0f);
  StateHandle<u32> step = use_state(1u);
  StateHandle<u32> orientation = use_state(1u);
  StateHandle<bool> disabled = use_state(false);
  bool vertical = orientation.get() == 0;
  Node* preview = div(vertical ? Str("flex h-48 items-center") : Str("w-72"),
                         Slider({.step = kSliderSteps[step.get()], .value = value.get(), .label = "Blend", .disabled = disabled.get(),
                                     .orientation = vertical ? Orientation::Vertical : Orientation::Horizontal,
                                     .on_value_change = [value](f32 v) { value.set(v); }}))
                      ->test_id("story-slider");
  Node* controls = fragment(StepperControl<{0, 100, 5}>("value", value, fmt("%g", (f64)value.get())),
                               OptionsControl("step", kSliderStepNames, step), OptionsControl("orientation", kOrientationNames, orientation),
                               SwitchControl("disabled", "story-slider-disabled", disabled));
  Str sn = kSliderStepNames[step.get()];
  return story("Slider", preview, controls,
               fmt("Slider({.step = %.*s, .value = %g, .label = \"Blend\"%s%s, .on_value_change = [v](f32 x) { v.set(x); }})",
                      (int)sn.len(), sn.ptr, (f64)value.get(), vertical ? ", .orientation = Orientation::Vertical" : "",
                      disabled.get() ? ", .disabled = true" : ""));
}

inline Node* RangeSliderStory() {
  StateHandle<RangeSliderValue> range = use_state(RangeSliderValue{500, 2000});
  StateHandle<u32> step = use_state(2u);
  StateHandle<f32> gap = use_state(1.0f);
  StateHandle<bool> disabled = use_state(false);
  constexpr f32 kRangeSteps[] = {50, 100, 250, 500};
  constexpr Str kRangeStepNames[] = {"50", "100", "250", "500"};
  RangeSliderValue r = range.get();
  Node* preview = div("flex w-80 flex-col gap-2", txt("text-sm font-medium", fmt("Price: %g to %g credits", (f64)r.low, (f64)r.high)),
                         RangeSlider({.value = r, .max = 5000, .step = kRangeSteps[step.get()],
                                          .min_steps_between = (u32)gap.get(), .disabled = disabled.get(),
                                          .on_value_change = [range](RangeSliderValue v) { range.set(v); }}))
                      ->test_id("story-range-slider");
  Node* controls = fragment(OptionsControl("step", kRangeStepNames, step),
                               StepperControl<{0, 5, 1}>("min steps between", gap, fmt("%.0f", (f64)gap.get())),
                               SwitchControl("disabled", "story-range-disabled", disabled));
  Str sn = kRangeStepNames[step.get()];
  return story("Range Slider", preview, controls,
               fmt("RangeSlider({.value = RangeSliderValue{%g, %g}, .max = 5000, .step = %.*s, .min_steps_between = %.0f%s, .on_value_change = ...})",
                      (f64)r.low, (f64)r.high, (int)sn.len(), sn.ptr, (f64)gap.get(), disabled.get() ? ", .disabled = true" : ""));
}

inline Node* ResizableStory() {
  StateHandle<u32> orientation = use_state(1u);
  bool vertical = orientation.get() == 0;
  auto pane = [&](Str text) { return div("flex size-full items-center justify-center bg-card text-sm font-medium", text); };
  ResizablePanel panels[] = {{"Preview", pane("Preview"), 2}, {"Details", pane("Details")}};
  Node* preview = div("h-48 w-96",
                         ResizablePanelGroup({.orientation = vertical ? Orientation::Vertical : Orientation::Horizontal,
                                                  .classes = "rounded-md border"},
                                             panels))
                      ->test_id("story-resizable");
  Node* controls = OptionsControl("orientation", kOrientationNames, orientation);
  return story("Resizable", preview, controls,
               fmt("ResizablePanelGroup({%s.classes = \"rounded-md border\"}, panels)  // {{\"Preview\", preview, 2}, {\"Details\", details}}",
                      vertical ? ".orientation = Orientation::Vertical, " : ""));
}

constexpr Str kToggleVariantNames[] = {"default", "outline"};
constexpr Str kToggleSizeNames[] = {"default", "sm", "lg"};
constexpr Str kToggleSizeCode[] = {"Default", "Sm", "Lg"};
static_assert(IW_COUNT(kToggleVariantNames) == (u32)ToggleVariant::Count && IW_COUNT(kToggleSizeNames) == (u32)ToggleSize::Count);

inline Node* ToggleButtonStory() {
  StateHandle<bool> pressed = use_state(false);
  StateHandle<ToggleVariant> variant = use_state(ToggleVariant::Outline);
  StateHandle<ToggleSize> size = use_state(ToggleSize::Default);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> text = use_state(true);
  Node* preview = div("", Toggle({.pressed = pressed.get(), .disabled = disabled.get(), .variant = variant.get(), .size = size.get(),
                              .label = "Toggle bookmark", .on_pressed_change = [pressed](bool on) { pressed.set(on); }},
                         icon("", icons::Bookmark), text.get() ? Str("Bookmark") : Str()))
                      ->test_id("story-toggle");
  Node* controls = fragment(SwitchControl("pressed", "story-toggle-pressed", pressed),
                               OptionsControl("variant", kToggleVariantNames, variant), OptionsControl("size", kToggleSizeNames, size),
                               SwitchControl("disabled", "story-toggle-button-disabled", disabled),
                               SwitchControl("text", "story-toggle-text", text));
  Str sc = kToggleSizeCode[(u32)size.get()];
  return story("Toggle", preview, controls,
               fmt("Toggle({.pressed = %s, .variant = ToggleVariant::%s, .size = ToggleSize::%.*s%s, .on_pressed_change = ...}, icon%s)",
                      story_flag(pressed.get()), variant.get() == ToggleVariant::Outline ? "Outline" : "Default", (int)sc.len(), sc.ptr,
                      disabled.get() ? ", .disabled = true" : "", text.get() ? ", \"Bookmark\"" : ""));
}

constexpr Str kToggleGroupTypeNames[] = {"single", "multiple"};

inline Node* ToggleGroupStory() {
  StateHandle<u32> type = use_state(1u);
  StateHandle<ToggleVariant> variant = use_state(ToggleVariant::Default);
  StateHandle<ToggleSize> size = use_state(ToggleSize::Default);
  StateHandle<f32> spacing = use_state(0.0f);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<String> value = use_state(String("bold"));
  bool multiple = type.get() == 1;
  Node* preview = div("", ToggleGroup({.multiple = multiple, .value = value.get().str(), .disabled = disabled.get(),
                        .variant = variant.get(), .size = size.get(), .spacing = (u8)spacing.get(), .label = "Text formatting",
                        .on_value_change = [value](Str v) { value.set(String(v)); }},
                       gallery::format_items())
                      ->key(type.get()))
                      ->test_id("story-toggle-group");
  Node* controls = fragment(OptionsControl("type", kToggleGroupTypeNames, type), OptionsControl("variant", kToggleVariantNames, variant),
                               OptionsControl("size", kToggleSizeNames, size),
                               StepperControl<{0, 4, 1}>("spacing", spacing, fmt("%.0f", (f64)spacing.get())),
                               SwitchControl("disabled", "story-toggle-group-disabled", disabled),
                               reported_value("story-toggle-group-value", fmt("value: \"%s\"", value.get().c_str())));
  Str sc = kToggleSizeCode[(u32)size.get()];
  return story("Toggle Group", preview, controls,
               fmt("ToggleGroup({%s.value = \"%s\", .variant = ToggleVariant::%s, "
                      ".size = ToggleSize::%.*s, .spacing = %.0f, .on_value_change = ...}, items...)",
                      multiple ? ".multiple = true, " : "", value.get().c_str(), variant.get() == ToggleVariant::Outline ? "Outline" : "Default",
                      (int)sc.len(), sc.ptr, (f64)spacing.get()));
}

constexpr Str kTabsListVariantNames[] = {"default", "line"};
static_assert(IW_COUNT(kTabsListVariantNames) == (u32)TabsListVariant::Count);

inline Node* TabsStory() {
  StateHandle<String> value = use_state(String("account"));
  StateHandle<TabsListVariant> variant = use_state(TabsListVariant::Default);
  StateHandle<u32> orientation = use_state(1u);
  StateHandle<bool> manual = use_state(false);
  StateHandle<bool> disabled = use_state(false);
  bool vertical = orientation.get() == 0;
  auto panel = [&](Str v, Str text) {
    return TabsContent({.value = v}, div("rounded-lg border p-4 text-sm text-muted-foreground", text));
  };
  Node* preview = div("w-full max-w-sm",
                         Tabs({.value = value.get().str(),
                               .orientation = vertical ? Orientation::Vertical : Orientation::Horizontal, .manual = manual.get(),
                               .on_value_change = [value](Str v) { value.set(String(v)); }},
                              TabsList({.variant = variant.get(), .label = "Settings"},
                                       TabsTrigger({.value = "account"}, "Account"),
                                       TabsTrigger({.value = "password"}, "Password"),
                                       TabsTrigger({.value = "team", .disabled = disabled.get()}, "Team")),
                              panel("account", "Make changes to your account here."), panel("password", "Change your password here."),
                              panel("team", "Invite people to your team.")))
                      ->test_id("story-tabs");
  Node* controls = fragment(OptionsControl("list variant", kTabsListVariantNames, variant),
                               OptionsControl("orientation", kOrientationNames, orientation),
                               SwitchControl("manual activation", "story-tabs-manual", manual),
                               SwitchControl("third tab disabled", "story-tabs-disabled", disabled),
                               reported_value("story-tabs-value", fmt("value: \"%s\"", value.get().c_str())));
  return story("Tabs", preview, controls,
               fmt("Tabs({.value = \"%s\"%s%s, .on_value_change = ...}, TabsList({.variant = "
                      "TabsListVariant::%s}, triggers...), contents...)",
                      value.get().c_str(), vertical ? ", .orientation = Orientation::Vertical" : "", manual.get() ? ", .manual = true" : "",
                      variant.get() == TabsListVariant::Line ? "Line" : "Default"));
}

constexpr Str kButtonGroupSizeNames[] = {"sm", "default", "lg"};
constexpr ButtonSize kButtonGroupSizes[] = {ButtonSize::Sm, ButtonSize::Default, ButtonSize::Lg};

inline Node* ButtonGroupStory() {
  StateHandle<u32> orientation = use_state(1u);
  StateHandle<u32> size = use_state(1u);
  StateHandle<bool> separator = use_state(false);
  StateHandle<bool> nested = use_state(false);
  bool vertical = orientation.get() == 0;
  ButtonSize s = kButtonGroupSizes[size.get()];
  ButtonVariant v = separator.get() ? ButtonVariant::Secondary : ButtonVariant::Outline;
  Node* group = ButtonGroup({.orientation = vertical ? Orientation::Vertical : Orientation::Horizontal},
                            Button({.variant = v, .size = s}, "Archive"), separator.get() ? ButtonGroupSeparator({.orientation = vertical ? Orientation::Horizontal : Orientation::Vertical}) : nullptr,
                            Button({.variant = v, .size = s}, "Report"), separator.get() ? ButtonGroupSeparator({.orientation = vertical ? Orientation::Horizontal : Orientation::Vertical}) : nullptr,
                            Button({.variant = v, .size = s}, "Snooze"));
  Node* preview = div("", (nested.get() ? ButtonGroup({}, group,
                                              ButtonGroup({}, Button({.variant = ButtonVariant::Outline, .size = s == ButtonSize::Sm ? ButtonSize::IconSm : s == ButtonSize::Lg ? ButtonSize::IconLg : ButtonSize::Icon},
                                                                         icon("", icons::Ellipsis))
                                                                      ->aria("label", "More options")))
                                : group))
                      ->test_id("story-button-group");
  Node* controls = fragment(OptionsControl("orientation", kOrientationNames, orientation),
                               OptionsControl("button size", kButtonGroupSizeNames, size),
                               SwitchControl("separators (secondary buttons)", "story-button-group-separator", separator),
                               SwitchControl("nested group", "story-button-group-nested", nested));
  return story("Button Group", preview, controls,
               fmt("ButtonGroup({%s}, Button({.variant = ButtonVariant::%s}, \"Archive\"), %s...)",
                      vertical ? ".orientation = Orientation::Vertical" : "", separator.get() ? "Secondary" : "Outline",
                      separator.get() ? "ButtonGroupSeparator(), " : ""));
}

constexpr Str kInputGroupAlignNames[] = {"inline-start", "inline-end", "block-start", "block-end"};
constexpr Str kInputGroupAlignCode[] = {"InlineStart", "InlineEnd", "BlockStart", "BlockEnd"};
static_assert(IW_COUNT(kInputGroupAlignNames) == (u32)InputGroupAlign::Count);

inline Node* InputGroupStory() {
  StateHandle<InputGroupAlign> align = use_state(InputGroupAlign::InlineStart);
  StateHandle<String> addon = use_state(String("https://"));
  StateHandle<bool> button = use_state(true);
  StateHandle<bool> invalid = use_state(false);
  StateHandle<bool> disabled = use_state(false);
  Node* group = InputGroup({},
                           InputGroupInput({.placeholder = "example.com", .disabled = disabled.get(), .invalid = invalid.get()})
                               ->aria("label", "Address"),
                           InputGroupAddon({.align = align.get()}, InputGroupText({}, addon.get().str())),
                           button.get() ? InputGroupAddon({.align = InputGroupAlign::InlineEnd},
                                                          InputGroupButton({.size = InputGroupButtonSize::IconXs, .label = "Copy"},
                                                                           icon("", icons::Copy)))
                                        : nullptr);
  if (disabled.get()) group->data("disabled", "true");
  Node* preview = div("w-full max-w-sm", group)->test_id("story-input-group");
  Node* controls = fragment(OptionsControl("addon align", kInputGroupAlignNames, align),
                               TextControl("addon text", "story-input-group-addon", addon),
                               SwitchControl("button addon", "story-input-group-button", button),
                               SwitchControl("invalid", "story-input-group-invalid", invalid),
                               SwitchControl("disabled", "story-input-group-disabled", disabled));
  Str ac = kInputGroupAlignCode[(u32)align.get()];
  return story("Input Group", preview, controls,
               fmt("InputGroup({}, InputGroupInput({...}), InputGroupAddon({.align = InputGroupAlign::%.*s}, "
                      "InputGroupText({}, \"%s\"))%s)",
                      (int)ac.len(), ac.ptr, addon.get().c_str(), button.get() ? ", InputGroupAddon({.align = InlineEnd}, InputGroupButton(...))" : ""));
}

constexpr Str kFieldOrientationNames[] = {"vertical", "horizontal", "responsive"};
constexpr Str kFieldOrientationCode[] = {"Vertical", "Horizontal", "Responsive"};
static_assert(IW_COUNT(kFieldOrientationNames) == (u32)FieldOrientation::Count);

inline Node* FieldStory() {
  StateHandle<FieldOrientation> orientation = use_state(FieldOrientation::Vertical);
  StateHandle<bool> description = use_state(true);
  StateHandle<bool> invalid = use_state(false);
  StateHandle<bool> disabled = use_state(false);
  Str errors[] = {"Enter a name of at least 3 characters."};
  Node* preview = div("w-full max-w-md",
                         FieldGroup({},
                                    Field({.orientation = orientation.get(), .invalid = invalid.get(), .disabled = disabled.get()},
                                          FieldLabel({.for_id = "story-field-name"}, "Name on card"),
                                          Input({.placeholder = "Evil Rabbit", .id = "story-field-name", .disabled = disabled.get(),
                                                     .invalid = invalid.get()}),
                                          description.get() ? FieldDescription({}, "As it is printed on the card.") : nullptr,
                                          invalid.get() ? FieldError({.errors = {errors, 1}}) : nullptr)))
                      ->test_id("story-field");
  Node* controls = fragment(OptionsControl("orientation", kFieldOrientationNames, orientation),
                               SwitchControl("description", "story-field-description", description),
                               SwitchControl("invalid (shows the error)", "story-field-invalid", invalid),
                               SwitchControl("disabled", "story-field-disabled", disabled));
  Str oc = kFieldOrientationCode[(u32)orientation.get()];
  return story("Field", preview, controls,
               fmt("Field({.orientation = FieldOrientation::%.*s%s%s}, "
                      "FieldLabel({.for_id = \"name\"}, \"Name on card\"), Input(...)%s%s)",
                      (int)oc.len(), oc.ptr, invalid.get() ? ", .invalid = true" : "", disabled.get() ? ", .disabled = true" : "",
                      description.get() ? ", FieldDescription(...)" : "", invalid.get() ? ", FieldError({.errors = errors})" : ""));
}

constexpr Str kNativeSelectSizeNames[] = {"default", "sm"};

inline Node* NativeSelectStory() {
  StateHandle<String> value = use_state(String("in-progress"));
  StateHandle<NativeSelectSize> size = use_state(NativeSelectSize::Default);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  Node* preview = div("", NativeSelect({.options = {gallery::kNativeStatus, IW_COUNT(gallery::kNativeStatus)}, .value = value.get(),
                                    .size = size.get(), .disabled = disabled.get(), .invalid = invalid.get(),
                                    .label = "Status", .on_value_change = [value](Str v) { value.set(String(v)); }}))
                      ->test_id("story-native-select");
  Node* controls = fragment(OptionsControl("size", kNativeSelectSizeNames, size),
                               SwitchControl("disabled", "story-native-select-disabled", disabled),
                               SwitchControl("invalid", "story-native-select-invalid", invalid),
                               reported_value("story-native-select-value", fmt("value: \"%s\"", value.get().c_str())));
  return story("Native Select", preview, controls,
               fmt("NativeSelect({.options = {kStatus, %u}, .value = \"%s\"%s%s%s, .label = \"Status\", .on_value_change = ...})",
                      (u32)IW_COUNT(gallery::kNativeStatus), value.get().c_str(), size.get() == NativeSelectSize::Sm ? ", .size = NativeSelectSize::Sm" : "",
                      disabled.get() ? ", .disabled = true" : "", invalid.get() ? ", .invalid = true" : ""));
}

constexpr Str kOtpLengthNames[] = {"4", "6", "8"};
constexpr u32 kOtpLengths[] = {4, 6, 8};
constexpr Str kOtpPatternNames[] = {"any", "digits", "digits and chars"};
constexpr Str kOtpPatternCode[] = {"Any", "Digits", "DigitsAndChars"};

inline Node* OTPInputStory() {
  StateHandle<u32> length = use_state(1u);
  StateHandle<OTPInputPattern> pattern = use_state(OTPInputPattern::Digits);
  StateHandle<bool> separator = use_state(true);
  StateHandle<bool> disabled = use_state(false);
  StateHandle<bool> invalid = use_state(false);
  StateHandle<String> value = use_state(String());
  u32 n = kOtpLengths[length.get()];
  u32 half = separator.get() ? n / 2 : n;
  auto slots = [&](u32 from, u32 to) { return repeat(to - from, [&, from](u32 i) { return OTPInputSlot({.index = from + i})->key(from + i); }); };
  Node* preview = div("", OTPInput({.value = value.get().str(), .disabled = disabled.get(), .invalid = invalid.get(),
                                .max_length = n, .pattern = pattern.get(), .on_value_change = [value](Str v) { value.set(String(v)); }},
                           OTPInputGroup({}, slots(0, half)), separator.get() ? OTPInputSeparator() : nullptr,
                           separator.get() ? OTPInputGroup({}, slots(half, n)) : nullptr)
                      ->key(n * 2 + (separator.get() ? 1 : 0)))
                      ->test_id("story-otp");
  Node* controls = fragment(OptionsControl("length", kOtpLengthNames, length), OptionsControl("pattern", kOtpPatternNames, pattern),
                               SwitchControl("separator", "story-otp-separator", separator),
                               SwitchControl("disabled", "story-otp-disabled", disabled),
                               SwitchControl("invalid", "story-otp-invalid", invalid),
                               reported_value("story-otp-value", fmt("value: \"%s\"", value.get().c_str())));
  Str pc = kOtpPatternCode[(u32)pattern.get()];
  return story("OTP Input", preview, controls,
               fmt("OTPInput({.value = v, .max_length = %u, .pattern = OTPInputPattern::%.*s, .on_value_change = ...}, "
                      "OTPInputGroup({}, OTPInputSlot({.index = 0}), ...)%s)",
                      n, (int)pc.len(), pc.ptr, separator.get() ? ", OTPInputSeparator(), OTPInputGroup(...)" : ""));
}

constexpr Str kCalendarModeNames[] = {"single", "multiple", "range"};
constexpr Str kCalendarModeCode[] = {"Single", "Multiple", "Range"};
constexpr Str kCaptionLayoutNames[] = {"label", "dropdown", "months", "years"};
constexpr Str kCaptionLayoutCode[] = {"Label", "Dropdown", "DropdownMonths", "DropdownYears"};

inline Node* CalendarStory() {
  StateHandle<u32> mode = use_state(0u);
  StateHandle<f32> months = use_state(1.0f);
  StateHandle<CaptionLayout> caption = use_state(CaptionLayout::Label);
  StateHandle<bool> week_numbers = use_state(false);
  StateHandle<bool> outside = use_state(true);
  Date today = date_today();
  CalendarProps p{.mode = (CalendarMode)(mode.get() + 1), .number_of_months = (u32)months.get(), .caption_layout = caption.get(),
                  .show_outside_days = outside.get(), .show_week_number = week_numbers.get(), .today = today, .classes = "rounded-lg border"};
  if (p.mode == CalendarMode::Single) p.single.default_value = today;
  if (p.mode == CalendarMode::Range) p.range.default_value = {today, add_days(today, 5)};
  Node* preview = div("", Calendar(p)->key(mode.get()))->test_id("story-calendar");
  Node* controls = fragment(OptionsControl("mode", kCalendarModeNames, mode),
                               StepperControl<{1, 3, 1}>("months", months, fmt("%u", (u32)months.get())),
                               OptionsControl("caption", kCaptionLayoutNames, caption),
                               SwitchControl("week numbers", "story-calendar-weeks", week_numbers),
                               SwitchControl("outside days", "story-calendar-outside", outside));
  Str mc = kCalendarModeCode[mode.get()], cc = kCaptionLayoutCode[(u32)caption.get()];
  return story("Calendar", preview, controls,
               fmt("Calendar({.mode = CalendarMode::%.*s, .number_of_months = %u, .caption_layout = CaptionLayout::%.*s%s%s})",
                      (int)mc.len(), mc.ptr, (u32)months.get(), (int)cc.len(), cc.ptr, outside.get() ? "" : ", .show_outside_days = false",
                      week_numbers.get() ? ", .show_week_number = true" : ""));
}

constexpr Str kDatePickerVariantNames[] = {"single", "range", "presets", "date of birth", "input"};
constexpr Str kDatePickerVariantCode[] = {"Single", "Range", "Presets", "DateOfBirth", "Input"};

inline Node* DatePickerStory() {
  StateHandle<DatePickerVariant> variant = use_state(DatePickerVariant::Single);
  StateHandle<bool> weekends = use_state(false);
  constexpr Date today{2025, 6, 12};
  DatePickerProps p{.variant = variant.get(), .today = today, .placeholder = "Pick a date"};
  if (weekends.get()) p.disabled = {.days_of_week = 0b1000001};
  Node* preview = div("", DatePicker(p)->key((u32)variant.get()))->test_id("story-date-picker");
  Node* controls = fragment(OptionsControl("variant", kDatePickerVariantNames, variant),
                               SwitchControl("disable weekends", "story-date-picker-weekends", weekends));
  Str vc = kDatePickerVariantCode[(u32)variant.get()];
  return story("Date Picker", preview, controls,
               fmt("DatePicker({.variant = DatePickerVariant::%.*s, .today = {2025, 6, 12}%s, .placeholder = \"Pick a date\"})",
                      (int)vc.len(), vc.ptr, weekends.get() ? ", .disabled = {.days_of_week = 0b1000001}" : ""));
}

constexpr Str kSelectPositionNames[] = {"item aligned", "anchored"};
constexpr Str kSelectPositionCode[] = {"ItemAligned", "Anchored"};

inline Node* SelectStory() {
  static constexpr NativeSelectOption fruits[] = {
      {"apple", "Apple", "Orchard"}, {"pear", "Pear", "Orchard"}, {"plum", "Plum", "Orchard", true},
      {"banana", "Banana", "Tropical"}, {"mango", "Mango", "Tropical"}, {"papaya", "Papaya", "Tropical"}};
  StateHandle<String> value = use_state(String("mango"));
  StateHandle<SelectPosition> position = use_state(SelectPosition::ItemAligned);
  StateHandle<bool> disabled = use_state(false);
  Node* preview = div("", Select({.options = {fruits, IW_COUNT(fruits)}, .value = value.get().str(),
                                         .disabled = disabled.get(), .label = "Fruit", .placeholder = "Select a fruit",
                                         .on_value_change = [value](Str v) { value.set(String(v)); },
                                         .content = {.position = position.get()}}))
                      ->test_id("story-select");
  Node* controls = fragment(OptionsControl("position", kSelectPositionNames, position),
                               SwitchControl("disabled", "story-select-disabled", disabled),
                               reported_value("story-select-value", fmt("value: \"%s\"", value.get().c_str())));
  Str pc = kSelectPositionCode[(u32)position.get()];
  return story("Select", preview, controls,
               fmt("Select({.options = {kFruits, %u}, .value = \"%s\"%s, .label = \"Fruit\", .on_value_change = ..., "
                      ".content = {.position = SelectPosition::%.*s}})",
                      (u32)IW_COUNT(fruits), value.get().c_str(), disabled.get() ? ", .disabled = true" : "", (int)pc.len(), pc.ptr));
}
inline Node* MultiSelectStory() {
  static constexpr MultiSelectOption tags[] = {
      {"ui", "Core UI"}, {"layout", "Layout"}, {"paint", "GPU Paint"}, {"text", "Text Shaping"}, {"a11y", "Accessibility"}};
  static constexpr Str initial[] = {"ui", "paint"};
  StateHandle<bool> creatable = use_state(true);
  StateHandle<bool> disabled = use_state(false);
  Node* preview = div("w-80",
                         MultiSelect({.options = {tags, IW_COUNT(tags)},
                                          .default_value = {initial, IW_COUNT(initial)},
                                          .creatable = creatable.get(),
                                          .disabled = disabled.get(),
                                          .placeholder = "Add tags...",
                                          .label = "Tags"}))
                      ->test_id("story-multi-select");
  Node* controls = fragment(SwitchControl("creatable", "story-multi-select-creatable", creatable),
                               SwitchControl("disabled", "story-multi-select-disabled", disabled));
  return story("Multi Select", preview, controls,
               fmt("MultiSelect({.options = {kTags, %u}, .default_value = kInitial%s%s, .label = \"Tags\"})",
                      (u32)IW_COUNT(tags), creatable.get() ? ", .creatable = true" : "",
                      disabled.get() ? ", .disabled = true" : ""));
}
inline Node* QuestionnaireStory() {
  static constexpr Str questions[] = {"Show the grid?", "Show labels?", "Snap to guides?", "Show rulers?"};
  static constexpr Str ids[] = {"story-q-0", "story-q-1", "story-q-2", "story-q-3"};
  StateHandle<f32> count = use_state(2.0f);
  StateHandle<String> submit = use_state(String("Submit"));
  StateHandle<u32> answers = use_state(0u);
  StateHandle<i32> submitted = use_state(-1);
  u32 n = (u32)count.get();
  auto question = [&](u32 i) {
    return Field({}, Label({.for_id = ids[i]}, questions[i]),
                 Checkbox({.checked = (answers.get() >> i & 1) != 0, .id = ids[i],
                               .on_checked_change = [answers, i](bool on) { answers.set(on ? answers.get() | 1u << i : answers.get() & ~(1u << i)); }}));
  };
  Node* preview = div("flex flex-col gap-4",
                         Questionnaire({.on_submit = [answers, submitted] { submitted.set((i32)answers.get()); }, .submit_label = submit.get().str()},
                                       n > 0 ? question(0) : nullptr, n > 1 ? question(1) : nullptr, n > 2 ? question(2) : nullptr,
                                       n > 3 ? question(3) : nullptr),
                         txt("text-sm text-muted-foreground",
                                 submitted.get() < 0 ? Str("Not submitted") : fmt("Submitted: answers 0x%x", (u32)submitted.get())))
                      ->test_id("story-questionnaire");
  Node* controls = fragment(StepperControl<{1, 4, 1}>("questions", count, fmt("%u", n)),
                               TextControl("submit label", "story-questionnaire-submit", submit));
  return story("Questionnaire", preview, controls,
               fmt("Questionnaire({.on_submit = ..., .submit_label = \"%s\"}, Field({}, Label(...), Checkbox(...)), ...)",
                      submit.get().c_str()));
}
// The window previews the highlighted theme. In a dialog, Escape also closes it and puts the kept theme back.
inline Node* ThemePickerStory() {
  StateHandle<bool> dialog = use_state(false);
  StateHandle<Str> saved = use_state(Str("None"));
  ThemePickerProps props{.on_value_change = [saved](const ThemeRow& r) { saved.set(cstr(r.name)); }};
  Node* picker =
      dialog.get()
          ? Dialog({},
                   DialogTrigger({},
                       Button({.variant = ButtonVariant::Outline}, "Change theme")->test_id("story-theme-picker-trigger")),
                   DialogContent({.classes = "sm:max-w-md"}, DialogTitle({}, "Theme"), ThemePicker(props)))
          : div("w-full max-w-md", ThemePicker(props))->test_id("story-theme-picker");
  Str last = saved.get();
  Node* preview = div("flex w-full flex-col items-center gap-3", picker,
                         el(Tag::P, "text-sm text-muted-foreground", fmt("Last saved: %.*s", (int)last.len(), last.ptr)));
  return story("Theme Picker", preview, SwitchControl("dialog", "story-theme-picker-dialog", dialog),
               dialog.get()
                   ? Str("Dialog({}, trigger, DialogContent({}, title, ThemePicker({.on_value_change = save})))")
                   : Str("ThemePicker({.on_value_change = save})"));
}

}  // namespace playground
