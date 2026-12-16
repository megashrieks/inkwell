#pragma once
// Input and Textarea examples from inkwell ui docs, and a sign up form validated on submit.
#include "example.h"
#include "kbd_demo.h"

namespace gallery {

inline Node* InputDemo() {
  return Field({}, FieldLabel({.for_id = "input-demo-api-key"}, "API Key"),
               Input({.placeholder = "sk-...", .type = "password", .id = "input-demo-api-key"}),
               FieldDescription({}, "Your API key is encrypted and stored securely."));
}

inline Node* InputFieldExample() {
  return Field({}, FieldLabel({.for_id = "input-field-username"}, "Username"),
               Input({.placeholder = "Enter your username", .type = "text", .id = "input-field-username"}),
               FieldDescription({}, "Choose a unique username for your account."));
}

inline Node* InputFieldGroupExample() {
  return FieldGroup({},
      Field({}, FieldLabel({.for_id = "fieldgroup-name"}, "Name"),
            Input({.placeholder = "Jordan Lee", .id = "fieldgroup-name"})),
      Field({}, FieldLabel({.for_id = "fieldgroup-email"}, "Email"),
            Input({.placeholder = "name@example.com", .type = "email", .id = "fieldgroup-email"}),
            FieldDescription({}, "We'll send updates to this address.")),
      Field({.orientation = FieldOrientation::Horizontal}, Button({.variant = ButtonVariant::Outline}, "Reset")->attr("type", "reset"),
            Button({}, "Submit")->attr("type", "submit")));
}

inline Node* InputDisabledExample() {
  return Field({.disabled = true}, FieldLabel({.for_id = "input-demo-disabled"}, "Email"),
               Input({.placeholder = "Email", .type = "email", .id = "input-demo-disabled", .disabled = true}),
               FieldDescription({}, "This field is currently disabled."));
}

inline Node* InputInvalidExample() {
  return Field({.invalid = true}, FieldLabel({.for_id = "input-invalid"}, "Invalid Input"),
               Input({.placeholder = "Error", .id = "input-invalid", .invalid = true}),
               FieldDescription({}, "This field contains validation errors."));
}

inline Node* InputFileExample() {
  return Field({}, FieldLabel({.for_id = "picture"}, "Picture"), Input({.type = "file", .id = "picture"}),
               FieldDescription({}, "Select a picture to upload."));
}

inline Node* InputInlineExample() {
  return Field({.orientation = FieldOrientation::Horizontal}, Input({.placeholder = "Search...", .type = "search"}),
               Button({}, "Search"));
}

inline Node* InputExamples() {
  auto labeled = [&](Str id, Str label, Str placeholder) {
    return Field({}, FieldLabel({.for_id = id}, label), Input({.placeholder = placeholder, .id = id}));
  };
  static constexpr NativeSelectOption plans[] = {{"personal", "Personal"}, {"team", "Team"}};
  return div(kExampleList, example("Demo", component(InputDemo)),
                example("Basic", Input({.placeholder = "Enter text"})->aria("label", "Enter text")),
                example("Field", component(InputFieldExample)),
                example("Field Group", component(InputFieldGroupExample)),
                example("Disabled", component(InputDisabledExample)), example("Invalid", component(InputInvalidExample)),
                example("File", component(InputFileExample)), example("Inline", component(InputInlineExample)),
                example("Grid", div("grid w-full grid-cols-2 gap-4",
                    labeled("input-first-name", "First name", "Jordan"), labeled("input-last-name", "Last name", "Lee"))),
                example("Required", Field({}, FieldLabel({.for_id = "input-required"}, "Email *"),
                    Input({.placeholder = "name@example.com", .type = "email", .id = "input-required"})->required())),
                example("Badge", Field({}, FieldLabel({.for_id = "input-badge"}, "Website", Badge({.variant = BadgeVariant::Secondary}, "Recommended")),
                    Input({.placeholder = "https://example.com", .type = "url", .id = "input-badge"}))),
                example("Input Group", InputGroup({}, InputGroupInput({.placeholder = "Search"})->aria("label", "Search"),
                    InputGroupAddon({}, icon("", icons::Search)))),
                example("Button Group", div(kKbdButtonGroup, Input({.placeholder = "Search"})->aria("label", "Search"),
                    Button({.variant = ButtonVariant::Outline}, "Search"))->role("group")),
                example("Form", el(Tag::Form, "grid w-full gap-4",
                    labeled("input-form-name", "Name", "Jordan Lee"), labeled("input-form-email", "Email", "name@example.com"),
                    NativeSelect({.options = {plans, IW_COUNT(plans)}, .label = "Plan"}), Button({}, "Save")->attr("type", "submit"))),
                example("RTL", labeled("input-rtl", "الاسم", "اسمك")->attr("dir", "rtl")));
}

inline Node* TextareaDemo() {
  return div(
      kExampleList,
      example("Demo", Textarea({.placeholder = "Type your message here.", .id = "gallery-textarea"})),
      example("Field",
                   Field({}, FieldLabel({.for_id = "textarea-message"}, "Message"),
                         FieldDescription({}, "Enter your message below."),
                         Textarea({.placeholder = "Type your message here.", .id = "textarea-message"}))),
      example("Disabled",
                   Field({.disabled = true}, FieldLabel({.for_id = "textarea-disabled"}, "Message"),
                         Textarea({.placeholder = "Type your message here.", .id = "textarea-disabled", .disabled = true}))),
      example("Invalid",
                   Field({.invalid = true}, FieldLabel({.for_id = "textarea-invalid"}, "Message"),
                         Textarea({.placeholder = "Type your message here.", .id = "textarea-invalid", .invalid = true}),
                         FieldDescription({}, "Please enter a valid message."))),
      example("Button",
                   div("grid w-full gap-2", Textarea({.placeholder = "Type your message here."}),
                          Button({}, "Send message"))));
}

// A plausible email address: text, an @, then text with a dot inside it; no spaces.
inline bool plausible_email(Str s) {
  usize at = s.len();
  for (usize i = 0; i < s.len(); i++) {
    if (s[i] == ' ') return false;
    if (s[i] != '@') continue;
    if (at != s.len()) return false;
    at = i;
  }
  if (at == 0 || at >= s.len()) return false;
  for (usize i = at + 2; i + 1 < s.len(); i++)
    if (s[i] == '.') return true;
  return false;
}

constexpr u32 kBioMax = 160;

struct SignUp {
  String name, email, password, bio;
  bool submitted = false;  // errors show from the first submit on
  bool show = false;       // the password in clear
  bool done = false;       // the last submit was valid
};

inline bool name_ok(const SignUp& v) { return v.name.len() >= 2; }
inline bool email_ok(const SignUp& v) { return plausible_email(v.email.str()); }
inline bool password_ok(const SignUp& v) { return v.password.len() >= 8; }

// the component's FormItem: a label that turns red on an error, the control, a description and the message.
inline Node* form_item(Str id, Str label, bool error, Node* control, Node* description, Str message) {
  return div("grid gap-2",
                el(Tag::Label, components::detail::merge(kLabel, "data-[error=true]:text-destructive"), label)
                    ->data("slot", "form-label")
                    ->data("error", error ? Str("true") : Str("false"))
                    ->attr("for", id),
                control, description, error ? el(Tag::P, "text-sm text-destructive", message)->data("slot", "form-message") : nullptr);
}

inline Node* form_description(Str text) {
  return el(Tag::P, "text-sm text-muted-foreground", text)->data("slot", "form-description");
}

inline Node* SignUpForm() {
  StateHandle<SignUp> s = use_state(SignUp());
  const SignUp& v = s.get();
  bool check = v.submitted;
  auto set = [](StateHandle<SignUp> s, String SignUp::* field) {
    return [s, field](Event& e) {
      s.update([&](SignUp& v) {
        (v.*field).clear();
        (v.*field).append(e.text);
        v.done = false;
      });
    };
  };
  auto submit = [s](Event&) {
    s.update([](SignUp& v) {
      v.submitted = true;
      v.done = name_ok(v) && email_ok(v) && password_ok(v);
    });
  };
  auto toggle = [s] { s.update([](SignUp& v) { v.show = !v.show; }); };
  return el(Tag::Form, "grid w-full max-w-md gap-6",
          form_item("signup-name", "Username", check && !name_ok(v),
                    Input({.placeholder = "alex", .id = "signup-name", .invalid = check && !name_ok(v),
                               .on_input = set(s, &SignUp::name)}),
                    form_description("This is your public display name."),
                    "Username must be at least 2 characters."),
          form_item("signup-email", "Email", check && !email_ok(v),
                    Input({.placeholder = "m@example.com", .type = "email", .id = "signup-email",
                               .invalid = check && !email_ok(v), .on_input = set(s, &SignUp::email)}),
                    nullptr, "Enter a valid email address."),
          form_item("signup-password", "Password", check && !password_ok(v),
                    div("relative",
                           Input({.classes = "pr-10", .type = v.show ? Str("text") : Str("password"), .id = "signup-password",
                                      .invalid = check && !password_ok(v), .on_input = set(s, &SignUp::password)}),
                           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm,
                                       .classes = "absolute top-0.5 right-0.5 text-muted-foreground", .on_click = toggle},
                                  icon("", v.show ? icons::EyeOff : icons::Eye))
                               ->attr("type", "button")
                               ->aria("label", v.show ? Str("Hide password") : Str("Show password"))),
                    form_description("At least 8 characters."), "Password must be at least 8 characters."),
          form_item("signup-bio", "Bio", false,
                    Textarea({.placeholder = "Tell us a little bit about yourself",
                                  .id = "signup-bio", .max_length = kBioMax, .on_input = set(s, &SignUp::bio)}),
                    form_description(fmt("%u/%u characters. The field grows with its text.",
                                                utf16_length(v.bio.str()), kBioMax)),
                    ""),
          div("flex items-center gap-4", Button({}, "Create account")->attr("type", "submit"),
                 v.done ? el(Tag::P, "text-sm text-muted-foreground",
                                fmt("Account created for %.*s.", (int)v.name.len(), v.name.str().ptr))
                        : nullptr))
      ->attr("id", "signup")
      ->on_submit(submit);
}

}  // namespace gallery
