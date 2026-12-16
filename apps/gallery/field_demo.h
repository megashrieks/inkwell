#pragma once
// Field (inkwell ui field-demo, -input, -textarea, -select, -fieldset, -checkbox, -radio, -switch,
// -choice-card, -group, -responsive). Select is the default in the component's examples; NativeSelect stands in
// here. RadioGroup (the form controls' family) is not on this branch yet: FieldDemoRadio stands in
// with radio-group.tsx's classes. The slider example waits for Slider.
#include "example.h"

namespace gallery {

inline const Node* field_check(Str id, bool initial = false, bool disabled = false) {
  return Checkbox({.default_checked = initial, .disabled = disabled, .id = id});
}

// inkwell ui radio-group.tsx (RadioGroupItem): a stand-in until RadioGroup lands.
constexpr Str kFieldDemoRadio =
    "aspect-square size-4 shrink-0 rounded-full border border-input text-primary shadow-xs transition-[color,box-shadow] "
    "outline-none focus-visible:border-ring focus-visible:ring-[3px] focus-visible:ring-ring/50 disabled:cursor-not-allowed "
    "disabled:opacity-50 aria-invalid:border-destructive aria-invalid:ring-destructive/20 dark:bg-input/30 "
    "dark:aria-invalid:ring-destructive/40";
inline Node* FieldDemoRadio(StateHandle<Str> group, Str value, Str id) {
  bool on = group.get() == value;
  return el(Tag::Button, kFieldDemoRadio,
          on ? el(Tag::Span, "relative flex items-center justify-center",
                     icon("absolute top-1/2 left-1/2 size-2 -translate-x-1/2 -translate-y-1/2 fill-primary", icons::Circle))
                   ->data("slot", "radio-group-indicator")
             : nullptr)
      ->attr("type", "button")
      ->attr("id", id)
      ->role("radio")
      ->aria("checked", on ? Str("true") : Str("false"))
      ->data("state", on ? Str("checked") : Str("unchecked"))
      ->data("slot", "radio-group-item")
      ->on_click([group, value] { group.set(value); });
}

inline constexpr NativeSelectOption kFieldMonths[] = {
    {.value = "", .label = "MM"},   {.value = "01", .label = "01"}, {.value = "02", .label = "02"},
    {.value = "03", .label = "03"}, {.value = "04", .label = "04"}, {.value = "05", .label = "05"},
    {.value = "06", .label = "06"}, {.value = "07", .label = "07"}, {.value = "08", .label = "08"},
    {.value = "09", .label = "09"}, {.value = "10", .label = "10"}, {.value = "11", .label = "11"},
    {.value = "12", .label = "12"},
};
inline constexpr NativeSelectOption kFieldYears[] = {
    {.value = "", .label = "YYYY"},     {.value = "2024", .label = "2024"}, {.value = "2025", .label = "2025"},
    {.value = "2026", .label = "2026"}, {.value = "2027", .label = "2027"}, {.value = "2028", .label = "2028"},
    {.value = "2029", .label = "2029"},
};
inline constexpr NativeSelectOption kFieldDepartments[] = {
    {.value = "", .label = "Choose department"}, {.value = "engineering", .label = "Engineering"},
    {.value = "design", .label = "Design"},      {.value = "marketing", .label = "Marketing"},
    {.value = "sales", .label = "Sales"},        {.value = "support", .label = "Customer Support"},
    {.value = "hr", .label = "Human Resources"}, {.value = "finance", .label = "Finance"},
    {.value = "operations", .label = "Operations"},
};

inline Node* FieldDemo() {
  return div(
      "w-full max-w-md",
      el(Tag::Form, "",
            FieldGroup({},
                FieldSet({}, FieldLegend({}, "Payment Method"),
                         FieldDescription({}, "All transactions are secure and encrypted"),
                         FieldGroup({},
                                    Field({}, FieldLabel({.for_id = "checkout-7j9-card-name-43j"}, "Name on Card"),
                                          Input({.placeholder = "Evil Rabbit", .id = "checkout-7j9-card-name-43j"})->required()),
                                    Field({}, FieldLabel({.for_id = "checkout-7j9-card-number-uw1"}, "Card Number"),
                                          Input({.placeholder = "1234 5678 9012 3456", .id = "checkout-7j9-card-number-uw1"})
                                              ->required(),
                                          FieldDescription({}, "Enter your 16-digit card number")),
                                    div("grid grid-cols-3 gap-4",
                                           Field({}, FieldLabel({.for_id = "checkout-exp-month-ts6"}, "Month"),
                                                 NativeSelect({.options = {kFieldMonths, IW_COUNT(kFieldMonths)},
                                                                   .id = "checkout-exp-month-ts6"})),
                                           Field({}, FieldLabel({.for_id = "checkout-7j9-exp-year-f59"}, "Year"),
                                                 NativeSelect({.options = {kFieldYears, IW_COUNT(kFieldYears)},
                                                                   .id = "checkout-7j9-exp-year-f59"})),
                                           Field({}, FieldLabel({.for_id = "checkout-7j9-cvv"}, "CVV"),
                                                 Input({.placeholder = "123", .id = "checkout-7j9-cvv"})->required())))),
                FieldSeparator({}),
                FieldSet({}, FieldLegend({}, "Billing Address"),
                         FieldDescription({}, "The billing address associated with your payment method"),
                         FieldGroup({},
                                    Field({.orientation = FieldOrientation::Horizontal},
                                          field_check("checkout-7j9-same-as-shipping-wgm", true),
                                          FieldLabel({.for_id = "checkout-7j9-same-as-shipping-wgm", .classes = "font-normal"},
                                                     "Same as shipping address")))),
                FieldSet({},
                         FieldGroup({},
                                    Field({}, FieldLabel({.for_id = "checkout-7j9-optional-comments"}, "Comments"),
                                          Textarea({.classes = "resize-none", .placeholder = "Add any additional comments",
                                                        .id = "checkout-7j9-optional-comments"})))),
                Field({.orientation = FieldOrientation::Horizontal}, Button({}, "Submit")->attr("type", "submit"),
                      Button({.variant = ButtonVariant::Outline}, "Cancel")->attr("type", "button"))))
          ->on_submit([](Event&) {}));
}

inline Node* FieldInputExample() {
  return FieldSet({.classes = "w-full max-w-xs"},
                  FieldGroup({},
                             Field({}, FieldLabel({.for_id = "username"}, "Username"),
                                   Input({.placeholder = "Max Leiter", .type = "text", .id = "username"}),
                                   FieldDescription({}, "Choose a unique username for your account.")),
                             Field({}, FieldLabel({.for_id = "password"}, "Password"),
                                   FieldDescription({}, "Must be at least 8 characters long."),
                                   Input({.placeholder = "••••••••", .type = "password", .id = "password"}))));
}

inline Node* FieldTextareaExample() {
  return FieldSet({.classes = "w-full max-w-xs"},
                  FieldGroup({},
                             Field({}, FieldLabel({.for_id = "feedback"}, "Feedback"),
                                   Textarea({.placeholder = "Your feedback helps us improve...", .id = "feedback"}),
                                   FieldDescription({}, "Share your thoughts about our service."))));
}

inline Node* FieldSelectExample() {
  return Field({.classes = "w-full max-w-xs"}, FieldLabel({}, "Department"),
               NativeSelect({.options = {kFieldDepartments, IW_COUNT(kFieldDepartments)}, .label = "Department"}),
               FieldDescription({}, "Select your department or area of work."));
}

inline Node* FieldFieldsetExample() {
  return FieldSet({.classes = "w-full max-w-sm"}, FieldLegend({}, "Address Information"),
                  FieldDescription({}, "We need your address to deliver your order."),
                  FieldGroup({},
                             Field({}, FieldLabel({.for_id = "street"}, "Street Address"),
                                   Input({.placeholder = "123 Main St", .type = "text", .id = "street"})),
                             div("grid grid-cols-2 gap-4",
                                    Field({}, FieldLabel({.for_id = "city"}, "City"),
                                          Input({.placeholder = "Seattle", .type = "text", .id = "city"})),
                                    Field({}, FieldLabel({.for_id = "zip"}, "Postal Code"),
                                          Input({.placeholder = "90502", .type = "text", .id = "zip"})))));
}

inline Node* FieldCheckboxExample() {
  auto item = [&](Str id, Str label) {
    return Field({.orientation = FieldOrientation::Horizontal}, field_check(id),
                 FieldLabel({.for_id = id, .classes = "font-normal"}, label));
  };
  return FieldGroup({.classes = "w-full max-w-xs"},
      FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Label}, "Show these items on the desktop"),
               FieldDescription({}, "Select the items you want to show on the desktop."),
               FieldGroup({.classes = "gap-3"}, item("finder-pref-9k2-hard-disks-ljj", "Hard disks"),
                          item("finder-pref-9k2-external-disks-1yg", "External disks"),
                          item("finder-pref-9k2-cds-dvds-fzt", "CDs, DVDs, and iPods"),
                          item("finder-pref-9k2-connected-servers-6l2", "Connected servers"))),
      FieldSeparator({}),
      Field({.orientation = FieldOrientation::Horizontal}, field_check("finder-pref-9k2-sync-folders-nep", true),
            FieldContent({},
                         FieldLabel({.for_id = "finder-pref-9k2-sync-folders-nep"}, "Sync Desktop & Documents folders"),
                         FieldDescription({},
                                          "Your Desktop & Documents folders are being synced with iCloud Drive. You can "
                                          "access them from other devices."))));
}

inline Node* FieldRadioExample() {
  StateHandle<Str> plan = use_state(Str("monthly"));
  auto item = [&](Str value, Str id, Str label) {
    return Field({.orientation = FieldOrientation::Horizontal}, FieldDemoRadio(plan, value, id),
                 FieldLabel({.for_id = id, .classes = "font-normal"}, label));
  };
  return FieldSet({.classes = "w-full max-w-xs"},
                  FieldLegend({.variant = FieldLegendVariant::Label}, "Subscription Plan"),
                  FieldDescription({}, "Yearly and lifetime plans offer significant savings."),
                  div("grid gap-3", item("monthly", "plan-monthly", "Monthly ($9.99/month)"),
                         item("yearly", "plan-yearly", "Yearly ($99.99/year)"), item("lifetime", "plan-lifetime", "Lifetime ($299.99)"))
                      ->role("radiogroup")
                      ->data("slot", "radio-group"));
}

inline Node* FieldSwitchExample() {
  StateHandle<bool> on = use_state(false);
  return Field({.orientation = FieldOrientation::Horizontal, .classes = "w-fit"},
               FieldLabel({.for_id = "2fa"}, "Multi-factor authentication"),
               Switch({.checked = on.get(), .id = "2fa", .on_checked_change = [on](bool v) { on.set(v); }}));
}

inline Node* FieldChoiceCardExample() {
  StateHandle<Str> env = use_state(Str("kubernetes"));
  auto card = [&](Str value, Str id, Str title, Str description) {
    return FieldLabel({.for_id = id},
                      Field({.orientation = FieldOrientation::Horizontal},
                            FieldContent({}, FieldTitle({}, title), FieldDescription({}, description)),
                            FieldDemoRadio(env, value, id)));
  };
  return FieldGroup({.classes = "w-full max-w-xs"},
                    FieldSet({}, FieldLegend({.variant = FieldLegendVariant::Label}, "Compute Environment"),
                             FieldDescription({}, "Select the compute environment for your cluster."),
                             div("grid gap-3", card("kubernetes", "kubernetes-r2h", "Kubernetes", "Run GPU workloads on a K8s cluster."),
                                    card("vm", "vm-z4k", "Virtual Machine", "Access a cluster to run GPU workloads."))
                                 ->role("radiogroup")
                                 ->data("slot", "radio-group")));
}

inline Node* FieldGroupExample() {
  return FieldGroup({.classes = "w-full max-w-xs"},
      FieldSet({}, FieldLabel({}, "Responses"),
               FieldDescription({},
                                "Get notified when ChatGPT responds to requests that take time, like research or image "
                                "generation."),
               FieldGroup({}, Field({.orientation = FieldOrientation::Horizontal}, field_check("push", true, true),
                                        FieldLabel({.for_id = "push", .classes = "font-normal"}, "Push notifications")))
                   ->data("slot", "checkbox-group")),
      FieldSeparator({}),
      FieldSet({}, FieldLabel({}, "Tasks"),
               FieldDescription({}, "Get notified when tasks you've created have updates. ",
                                el(Tag::A, "", "Manage tasks")->attr("href", "#")),
               FieldGroup({},
                          Field({.orientation = FieldOrientation::Horizontal}, field_check("push-tasks"),
                                FieldLabel({.for_id = "push-tasks", .classes = "font-normal"}, "Push notifications")),
                          Field({.orientation = FieldOrientation::Horizontal}, field_check("email-tasks"),
                                FieldLabel({.for_id = "email-tasks", .classes = "font-normal"}, "Email notifications")))
                   ->data("slot", "checkbox-group")));
}

inline Node* FieldResponsiveExample() {
  return div(
      "w-full max-w-lg",
      el(Tag::Form, "",
            FieldSet({}, FieldLegend({}, "Profile"), FieldDescription({}, "Fill in your profile information."),
                     FieldGroup({},
                                Field({.orientation = FieldOrientation::Responsive},
                                      FieldContent({}, FieldLabel({.for_id = "name"}, "Name"),
                                                   FieldDescription({}, "Provide your full name for identification")),
                                      Input({.placeholder = "Evil Rabbit", .id = "name"})->required()),
                                Field({.orientation = FieldOrientation::Responsive},
                                      Button({}, "Submit")->attr("type", "submit"),
                                      Button({.variant = ButtonVariant::Outline}, "Cancel")->attr("type", "button")))))
          ->on_submit([](Event&) {}));
}

inline Node* FieldExamples() {
  return div(kExampleList, example("Demo", component(FieldDemo)),
                example("Input", component(FieldInputExample)), example("Textarea", component(FieldTextareaExample)),
                example("Select", component(FieldSelectExample)), example("Fieldset", component(FieldFieldsetExample)),
                example("Checkbox", component(FieldCheckboxExample)), example("Radio", component(FieldRadioExample)),
                example("Switch", component(FieldSwitchExample)),
                example("Choice Card", component(FieldChoiceCardExample)),
                example("Field Group", component(FieldGroupExample)),
                example("Responsive Layout", component(FieldResponsiveExample)));
}

}  // namespace gallery
