#pragma once
// OTP input: one text input and visual slots. Slots read one grapheme
// each from the input value and show a fake caret in the active one while focused. Groups and
// separators compose the layout.
#include "ui/components/common.h"
#include "ui/icons.h"
#include "ui/overlay.h"
#include "ui/text_input.h"

namespace iw::ui::components {

enum class OTPInputPattern : u8 { Any, Digits, DigitsAndChars };

// Uncontrolled by default, from default_value; with `value` set the parent owns the code, and an edit
// calls on_value_change only:
//   OTPInput({.value = code.get(), .on_value_change = [code](Str v) { code.set(String(v)); }}, ...)
struct OTPInputProps {
  Str classes;            // input className (merged last)
  Str container_classes;  // containerClassName (merged last)
  Str id;
  Str name;
  overlay::Controlled<Str> value;  // set: controlled
  Str default_value;  // uncontrolled initial value
  bool disabled = false;
  bool invalid = false;  // aria-invalid on slots
  bool required = false;
  u32 max_length = 6;  // in grapheme clusters, like the native selection boundaries
  OTPInputPattern pattern = OTPInputPattern::Any;
  Fn<void(Str value)> on_value_change;  // valid during the call only: copy it to keep it, e.g. [s](Str v) { s.set(String(v)); }
  void own() { value.own(); }  // component calls it: copies a String value (overlay::Controlled)
};

struct OTPInputSlotProps {
  u32 index = 0;
  bool invalid = false;  // aria-invalid on this slot
  Str classes;
};

constexpr Str kOTPInputContainer = "flex items-center gap-2 has-disabled:opacity-50";
constexpr Str kOTPInputGroup = "flex items-center gap-1";
constexpr Str kOTPInputSlot =
    "relative flex size-8 items-center justify-center rounded-none border border-input bg-transparent "
    "font-medium text-sm text-foreground aria-invalid:border-destructive";
constexpr Str kOTPInputInput =
    "disabled:cursor-not-allowed pointer-events-none absolute inset-0 h-full w-full opacity-0";
constexpr Str kOTPInputFakeCaretWrap = "pointer-events-none absolute inset-0 flex items-center justify-center";
constexpr Str kOTPInputFakeCaret = "h-4 w-0.5 animate-caret-blink bg-current duration-1000";

namespace detail {

struct OTPInputContext {
  Ref<Element*> input;
  Str value;
  u32 max_length = 0;
  u32 first = 0, last = 0;  // inclusive visual selection
  bool focused = false;
  bool show_caret = false;
  bool invalid = false;
  bool operator==(const OTPInputContext& o) const {
    return input.index == o.input.index && input.gen == o.input.gen && value == o.value && max_length == o.max_length &&
           first == o.first && last == o.last && focused == o.focused && show_caret == o.show_caret && invalid == o.invalid;
  }
};
inline const Context<OTPInputContext> kOTPInputContext{};

inline bool otp_allowed(u32 cp, OTPInputPattern p) {
  switch (p) {
    case OTPInputPattern::Digits:
      return cp >= '0' && cp <= '9';
    case OTPInputPattern::DigitsAndChars:
      return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z');
    default:
      return true;
  }
}

inline u32 otp_count(Str s) {
  u32 count = 0;
  for (u32 i = 0; i < s.len(); i = text::cluster_next(s, i)) count++;
  return count;
}

inline Str otp_filter(Str in, OTPInputPattern pattern, u32 room, Arena& a) {
  if (!in.len() || !room) return {};
  if (pattern != OTPInputPattern::Any) {
    char* out = arena_array<char>(a, min<usize>(room, in.len()));
    u32 n = 0;
    for (usize i = 0; i < in.len() && n < room; i++)
      if (otp_allowed((u8)in[i], pattern)) out[n++] = in[i];
    return Str(out, n);
  }
  u32 end = 0;
  while (end < in.len() && room--) end = text::cluster_next(in, end);
  return sub(in, 0, end);
}

inline Str otp_char_at(Str s, u32 index) {
  u32 i = 0;
  while (index-- && i < s.len()) i = text::cluster_next(s, i);
  return i < s.len() ? sub(s, i, text::cluster_next(s, i) - i) : Str();
}

inline TextSelection otp_range(const TextEdit& edit, const TextSelection* old, u32 length) {
  TextSelection sel = edit.sel;
  Str value = edit.value.str();
  if (!sel.collapsed() || !length || !value.len()) return sel;
  u32 start = sel.start();
  if (start == value.len() && otp_count(value) < length) return sel;
  bool back = old && !old->collapsed() && start < old->end();
  if (start == value.len() || back) start = text::cluster_prev(value, start);
  u32 end = text::cluster_next(value, start);
  return back ? text_range(end, start) : text_range(start, end);
}

inline Node* otp_root(const OTPInputProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.value, p.on_value_change || p.disabled,
                                    "OTPInput: .value with no on_value_change drops every edit; "
                                    "use .default_value for a starting value");
#endif
  ArenaScope scope(scratch());
  auto code = overlay::use_controllable_state(p.value, otp_filter(p.default_value, p.pattern, p.max_length, scratch()),
                                              p.on_value_change);
  // Context outlives this render and may be compared after the next edit.
  Str shown = str(otp_filter(code.value, p.pattern, p.max_length, scratch()));
  auto input = use_ref<Element*>(nullptr);
  auto revision = use_state(0u);
  auto refresh = [revision] { revision.set(revision.get() + 1); };
  Document* doc = document();
  use_layout_effect([doc, input, revision, pattern = p.pattern, length = p.max_length] {
    if (!doc->text_input || !input.get()) return;
    TextField* f = text_field(doc->text_input, input.get());
    f->on_selection_change = [revision] { revision.set(revision.get() + 1); };
    f->normalize_selection = [length](const TextEdit& edit, const TextSelection* old) { return otp_range(edit, old, length); };
    f->filter_insert = [pattern, length](const TextEdit& edit, Str incoming, Arena& arena) {
      Str v = edit.value.str();
      u32 kept = otp_count(sub(v, 0, edit.sel.start())) + otp_count(sub(v, edit.sel.end()));
      return otp_filter(incoming, pattern, length > kept ? length - kept : 0, arena);
    };
  }, p.pattern, p.max_length);
  OTPInputContext c;
  c.input = input;
  c.value = shown;
  c.max_length = p.max_length;
  c.invalid = p.invalid;
  c.focused = !p.disabled && input.get() && (input.get()->state & StateFocus);
  if (c.focused && p.max_length && input.get()->text_field()) {
    TextSelection sel = input.get()->text_field()->edit.sel;
    u32 start = otp_count(sub(shown, 0, sel.start())), end = otp_count(sub(shown, 0, sel.end()));
    c.first = min(start, p.max_length - 1);
    c.last = end > start ? min(end - 1, p.max_length - 1) : c.first;
    c.show_caret = sel.collapsed() && start < p.max_length;
  }

  Node* field = el(Tag::Input, merge(kOTPInputInput, p.classes))
                    ->data("slot", "otp-input")
                    ->attr("type", "text")
                    ->attr("autocomplete", "one-time-code")
                    ->value(shown)
                    ->ref(input)
                    ->on_focus([doc, input, revision] {
                      Element* el = input.get();
                      if (el && doc->text_input && last_input_keyboard(doc))
                        text_field_select(doc->text_input, el, (u32)el->text.len(), (u32)el->text.len());
                      revision.set(revision.get() + 1);
                    })->on_blur(refresh)
                    ->on(EventType::Input, [set = code.set](Event& e) { set(e.text); });
  if (p.id.len()) field->attr("id", p.id);
  if (p.name.len()) field->attr("name", p.name);
  if (p.required) field->required();
  if (p.invalid) field->aria("invalid", "true");
  if (p.disabled) field->disabled();
  if (p.pattern == OTPInputPattern::Digits) field->attr("inputmode", "numeric");
  Node* root = div(merge(merge(kOTPInputContainer, "relative"), p.container_classes),
                      children(), field);
  return provide(kOTPInputContext, c, root);
}
}  // namespace detail

template<typename... C> Node* OTPInput(const OTPInputProps& p, C&&... children) {
  OTPInputProps props = p;
  props.default_value = str(p.default_value);
  return component(detail::otp_root, props, forward<C>(children)...);
}

struct OTPInputPartProps {
  Str classes;
};

template<typename... C> Node* OTPInputGroup(const OTPInputPartProps& p, C&&... children) {
  return div(detail::merge(kOTPInputGroup, p.classes), forward<C>(children)...)->data("slot", "otp-input-group");
}

namespace detail {
inline Node* otp_slot(const OTPInputSlotProps& p) {
  const detail::OTPInputContext& c = use_context(detail::kOTPInputContext);
  Str ch = detail::otp_char_at(c.value, p.index);
  bool active = c.focused && p.index < c.max_length && p.index >= c.first && p.index <= c.last;
  bool caret = active && c.show_caret && !ch.len();
  static constexpr Str selected = class_literals::join([] {
    return class_literals::parts(kOTPInputSlot, "border-foreground/50 bg-accent text-accent-foreground");
  });
  Node* n = div(detail::merge(active ? selected : kOTPInputSlot, p.classes),
                   ch.len() ? txt("", ch) : nullptr,
                   caret ? div(kOTPInputFakeCaretWrap, div(kOTPInputFakeCaret)) : nullptr)
                ->data("slot", "otp-input-slot")
                ->data("active", active ? Str("true") : Str("false"));
  n->aria("hidden", "true")->on_pointer_down([doc = document(), input = c.input, index = p.index](Event& e) {
    Element* el = input.get();
    if (!el || (el->state & StateDisabled) || !doc->text_input || e.button != platform::MouseButton::Left) return;
    e.prevent_default();
    focus(doc, el, true);
    el = input.get();
    if (!el || (el->state & StateDisabled) || !doc->text_input) return;
    Str ch = otp_char_at(el->text, index);
    u32 from = ch.len() ? (u32)(ch.ptr - el->text.ptr) : (u32)el->text.len();
    text_field_select(doc->text_input, el, from, from + (u32)ch.len());
  });
  if (c.invalid || p.invalid) n->aria("invalid", "true");
  return n;
}
}  // namespace detail
inline constexpr LibraryComponent<detail::otp_slot> OTPInputSlot{};

inline Node* OTPInputSeparator(const OTPInputPartProps& p = {}) {
  return div(detail::merge("", p.classes), icon("", icons::Minus))->data("slot", "otp-input-separator")->role("separator");
}

}  // namespace iw::ui::components
