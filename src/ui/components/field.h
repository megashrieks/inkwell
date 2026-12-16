#pragma once
// Field: accessible form fields composed from labels, controls and help text.
// FieldSet (a fieldset) groups fields under a FieldLegend; FieldGroup stacks fields and is the
// @container/field-group whose width switches responsive fields from a column to a row; Field (role
// group) holds a FieldLabel, a control, a FieldDescription and a FieldError, vertical, horizontal or
// responsive; FieldContent stacks a label and its description beside a control; FieldTitle is a
// label that names no control; FieldSeparator is a rule with optional text over it. The styles react
// to what the field holds (has-[...], group-*/field selectors): data-invalid turns the field
// destructive, data-disabled dims its labels, a FieldLabel wrapping a Field becomes a choice card
// that outlines itself when the control inside is checked.
//
//   FieldSet({}, FieldLegend({}, "Address"), FieldDescription({}, "Where we deliver."),
//            FieldGroup({}, Field({}, FieldLabel({.for_id = "street"}, "Street"), Input({.id = "street"}))))
//   Field({.orientation = FieldOrientation::Horizontal}, Checkbox({.id = "sync"}),
//         FieldLabel({.for_id = "sync"}, "Sync folders"))
#include "ui/components/label.h"
#include "ui/components/layout.h"

namespace iw::ui::components {

enum class FieldLegendVariant : u8 { Legend, Label };
enum class FieldOrientation : u8 { Vertical, Horizontal, Responsive, Count };

constexpr Str kFieldSet = "flex flex-col gap-6 has-[>[data-slot=checkbox-group]]:gap-3 has-[>[data-slot=radio-group]]:gap-3";
constexpr Str kFieldLegend = "mb-3 font-medium data-[variant=legend]:text-base data-[variant=label]:text-sm";
constexpr Str kFieldGroup =
    "group/field-group @container/field-group flex w-full flex-col gap-7 data-[slot=checkbox-group]:gap-3 "
    "[&>[data-slot=field-group]]:gap-4";
inline constexpr Str kFieldBase = "group/field flex w-full gap-3 data-[invalid=true]:text-destructive";
inline constexpr Str kFieldOrientations[] = {
    "flex-col [&>*:where(:not([role=checkbox],[role=switch],[role=radio]))]:w-full [&>.sr-only]:w-auto",
    "flex-row items-center [&>[data-slot=field-label]]:flex-auto has-[>[data-slot=field-content]]:items-start "
    "has-[>[data-slot=field-content]]:[&>[role=checkbox],[role=radio]]:mt-px",
    "flex-col @md/field-group:flex-row @md/field-group:items-center "
    "[&>*:where(:not([role=checkbox],[role=switch],[role=radio]))]:w-full "
    "@md/field-group:[&>*:where(:not([role=checkbox],[role=switch],[role=radio]))]:w-auto "
    "[&>.sr-only]:w-auto @md/field-group:[&>[data-slot=field-label]]:flex-auto "
    "@md/field-group:has-[>[data-slot=field-content]]:items-start "
    "@md/field-group:has-[>[data-slot=field-content]]:[&>[role=checkbox],[role=radio]]:mt-px",
};
static_assert(IW_COUNT(kFieldOrientations) == (u32)FieldOrientation::Count);
constexpr Str kFieldOrientationNames[] = {"vertical", "horizontal", "responsive"};
constexpr Str kFieldContent = "group/field-content flex flex-1 flex-col gap-1.5 leading-snug";
inline constexpr Str kFieldLabel =
    "group/field-label peer/field-label flex w-fit gap-2 leading-snug group-data-[disabled=true]/field:opacity-50 "
    "group-data-[invalid=true]/field:text-destructive "
    "has-[>[data-slot=field]]:w-full has-[>[data-slot=field]]:flex-col has-[>[data-slot=field]]:rounded-none "
    "has-[>[data-slot=field]]:border [&>*]:data-[slot=field]:p-4 "
    "has-data-[state=checked]:border-primary has-data-[state=checked]:bg-primary/10";
constexpr Str kFieldTitle =
    "flex w-fit items-center gap-2 text-sm leading-snug font-medium group-data-[disabled=true]/field:opacity-50";
constexpr Str kFieldDescription =
    "text-sm leading-normal font-normal text-muted-foreground group-has-[[data-orientation=horizontal]]/field:text-balance "
    "last:mt-0 nth-last-2:-mt-1 [[data-variant=legend]+&]:-mt-1.5 [&>a]:underline [&>a]:underline-offset-4 "
    "[&>a:hover]:text-primary-text";
constexpr Str kFieldSeparator = "relative -my-2 h-5 text-sm group-data-[variant=outline]/field-group:-mb-2";
constexpr Str kFieldSeparatorLine = "absolute inset-0 top-1/2";
constexpr Str kFieldSeparatorContent = "relative mx-auto block w-fit bg-background px-2 text-muted-foreground";
constexpr Str kFieldError = "text-xs font-normal text-destructive";
constexpr Str kFieldErrorList = "ml-4 flex list-disc flex-col gap-1";

struct FieldPartProps {
  Str classes;
};

// <fieldset>: fields under a legend.
template<typename... C> Node* FieldSet(const FieldPartProps& p, C&&... children) {
  return el(Tag::Fieldset, detail::merge(kFieldSet, p.classes), forward<C>(children)...)->data("slot", "field-set");
}

struct FieldLegendProps {
  FieldLegendVariant variant = FieldLegendVariant::Legend;  // label: the size of a label (text-sm)
  Str classes;
};
template<typename... C> Node* FieldLegend(const FieldLegendProps& p, C&&... children) {
  return el(Tag::Legend, detail::merge(kFieldLegend, p.classes), forward<C>(children)...)
      ->data("slot", "field-legend")
      ->data("variant", p.variant == FieldLegendVariant::Label ? Str("label") : Str("legend"));
}

// Fields stacked; the container whose width (@md: 28rem) lays responsive fields out in a row. A
// group of checkboxes is a FieldGroup with ->data("slot", "checkbox-group") (closer together).
template<typename... C> Node* FieldGroup(const FieldPartProps& p, C&&... children) {
  return div(detail::merge(kFieldGroup, p.classes), forward<C>(children)...)->data("slot", "field-group");
}

struct FieldProps {
  FieldOrientation orientation = FieldOrientation::Vertical;
  bool invalid = false;   // data-invalid: the field's text turns destructive
  bool disabled = false;  // data-disabled: its labels and titles dim
  Str classes;
};

inline constexpr auto kFieldClasses = class_literals::variants<kFieldBase, kFieldOrientations>();
inline constexpr Str field_classes(FieldOrientation o) {
  return kFieldClasses[(u32)o];
}

// <Field>: a group of a label, a control and its help.
template<typename... C> Node* Field(const FieldProps& p, C&&... children) {
  Node* n = div(detail::merge(field_classes(p.orientation), p.classes), forward<C>(children)...)
                ->role("group")
                ->data("slot", "field")
                ->data("orientation", kFieldOrientationNames[(u32)p.orientation]);
  if (p.invalid) n->data("invalid", "true");
  if (p.disabled) n->data("disabled", "true");
  return n;
}

// A label and its description stacked beside the control of a horizontal field.
template<typename... C> Node* FieldContent(const FieldPartProps& p, C&&... children) {
  return div(detail::merge(kFieldContent, p.classes), forward<C>(children)...)->data("slot", "field-content");
}

inline Str field_label_classes() {
  return class_literals::joined<kLabel, kFieldLabel>;
}

namespace detail {
template<typename... C> Node* field_label_element(const LabelProps& p, C&&... children) {
  Node* n = el(Tag::Label, merge(field_label_classes(), p.classes), forward<C>(children)...)
                ->data("slot", "field-label");
  if (p.for_id.len()) n->attr("for", p.for_id);
  return n;
}
}  // namespace detail

// <FieldLabel htmlFor=...>: a Label (clicking it activates its control) styled for fields; wrapping
// a whole Field it is a choice card.
template<typename... C> Node* FieldLabel(const LabelProps& p, C&&... children) {
  return detail::field_label_element(p, detail::child_view(forward<C>(children))...);
}

// A title that labels no control (a card's heading, a slider's name).
template<typename... C> Node* FieldTitle(const FieldPartProps& p, C&&... children) {
  return div(detail::merge(kFieldTitle, p.classes), forward<C>(children)...)->data("slot", "field-label");
}

template<typename... C> Node* FieldDescription(const FieldPartProps& p, C&&... children) {
  return el(Tag::P, detail::merge(kFieldDescription, p.classes), forward<C>(children)...)
      ->data("slot", "field-description");
}

// A horizontal rule between fields; children (optional) show over its middle ("Or continue with").
template<typename... C> Node* FieldSeparator(const FieldPartProps& p, C&&... children) {
  constexpr bool content = sizeof...(C) > 0;
  Node* text = nullptr;
  if constexpr (content)
    text = el(Tag::Span, kFieldSeparatorContent, forward<C>(children)...)->data("slot", "field-separator-content");
  return div(detail::merge(kFieldSeparator, p.classes), Separator({.classes = kFieldSeparatorLine}), text)
      ->data("slot", "field-separator")
      ->data("content", content ? Str("true") : Str("false"));
}

struct FieldErrorProps {
  // Messages (react-hook-form's errors): shown when no children are given. Duplicates show once;
  // empty ones (an error without a message) show nothing. One message is the text, several a list.
  Slice<const Str> errors;
  Str classes;
};

// <FieldError>: role alert. Null when there is nothing to show.
template<typename... C> Node* FieldError(const FieldErrorProps& p, C&&... children) {
  Node* content = nullptr;
  if constexpr (sizeof...(C) > 0) {
    content = fragment(forward<C>(children)...);
  } else {
    // Unique messages in the order they first appear (a Map keyed by message).
    u32 n = 0;
    Str* unique = alloc<Str>(p.errors.len ? p.errors.len : 1);
    for (Str e : p.errors) {
      bool seen = false;
      for (u32 i = 0; i < n && !seen; i++) seen = unique[i] == e;
      if (!seen) unique[n++] = e;
    }
    if (n == 1) {
      if (unique[0].len()) content = txt("", unique[0]);
    } else if (n > 1) {
      content = el(Tag::Ul, kFieldErrorList, map(Slice<const Str>(unique, n), [&](Str e, u32 i) {
                        return e.len() ? el(Tag::Li, "", e)->key(i) : nullptr;
                      }));
    }
  }
  if (!content) return nullptr;
  return div(detail::merge(kFieldError, p.classes), content)->role("alert")->data("slot", "field-error");
}

}  // namespace iw::ui::components
