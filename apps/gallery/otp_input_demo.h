#pragma once
// OTP input (inkwell ui otp-input docs examples).
#include "example.h"

namespace gallery {

inline Node* OTPInputDemo() {
  return OTPInput({.max_length = 6},
                  OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                OTPInputSlot({.index = 2})),
                  OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 3}), OTPInputSlot({.index = 4}),
                                OTPInputSlot({.index = 5})));
}

inline Node* OTPInputPatternExample() {
  return OTPInput({.max_length = 6, .pattern = OTPInputPattern::DigitsAndChars},
                  OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                OTPInputSlot({.index = 2}), OTPInputSlot({.index = 3}),
                                OTPInputSlot({.index = 4}), OTPInputSlot({.index = 5})));
}

inline Node* OTPInputSeparatorExample() {
  return OTPInput({.max_length = 6}, OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1})),
                  OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 2}), OTPInputSlot({.index = 3})), OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 4}), OTPInputSlot({.index = 5})));
}

inline Node* OTPInputDisabledExample() {
  return OTPInput({.value = "123456", .disabled = true, .max_length = 6},
                  OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                OTPInputSlot({.index = 2})), OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 3}), OTPInputSlot({.index = 4}),
                                OTPInputSlot({.index = 5})));
}

inline Node* OTPInputControlledExample() {
  StateHandle<String> value = use_state(String(""));
  return div("space-y-2",
                OTPInput({.value = value.get().str(), .max_length = 6, .on_value_change = [value](Str v) {
                            value.set(String(v));
                          }},
                         OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                       OTPInputSlot({.index = 2}), OTPInputSlot({.index = 3}),
                                       OTPInputSlot({.index = 4}), OTPInputSlot({.index = 5}))),
                el(Tag::P, "text-sm",
                      value.get().len() ? fmt("You entered: %.*s", (int)value.get().len(), value.get().str().ptr)
                                         : Str("Enter your one-time password.")));
}

inline Node* OTPInputInvalidExample() {
  StateHandle<String> value = use_state(String("000000"));
  return OTPInput({.value = value.get().str(), .max_length = 6, .on_value_change = [value](Str v) { value.set(String(v)); }},
                  OTPInputGroup({}, OTPInputSlot({.index = 0, .invalid = true}), OTPInputSlot({.index = 1, .invalid = true})),
                  OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 2, .invalid = true}), OTPInputSlot({.index = 3, .invalid = true})),
                  OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 4, .invalid = true}), OTPInputSlot({.index = 5, .invalid = true})));
}

inline Node* OTPInputFourDigitsExample() {
  return OTPInput({.max_length = 4, .pattern = OTPInputPattern::Digits},
                  OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                OTPInputSlot({.index = 2}), OTPInputSlot({.index = 3})));
}

inline Node* OTPInputAlphanumericExample() {
  return OTPInput({.max_length = 6, .pattern = OTPInputPattern::DigitsAndChars},
                  OTPInputGroup({}, OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                OTPInputSlot({.index = 2})), OTPInputSeparator(),
                  OTPInputGroup({}, OTPInputSlot({.index = 3}), OTPInputSlot({.index = 4}),
                                OTPInputSlot({.index = 5})));
}

inline Node* OTPInputFormExample() {
  return Card({.classes = "w-full max-w-md"},
      CardHeader({}, CardTitle({}, "Verify your login"),
                 CardDescription({}, "Enter the verification code we sent to your email address: ",
                                 el(Tag::Span, "font-medium", "m@example.com"), ".")),
      CardContent({},
                  Field({}, div("flex items-center justify-between", FieldLabel({.for_id = "otp-verification"}, "Verification code"),
                                       Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Xs},
                                              icon("", icons::RefreshCw), "Resend Code")),
                        OTPInput({.id = "otp-verification", .required = true, .max_length = 6},
                                 OTPInputGroup({.classes = "*:data-[slot=otp-input-slot]:h-12 *:data-[slot=otp-input-slot]:w-11 "
                                               "*:data-[slot=otp-input-slot]:text-xl"},
                                               OTPInputSlot({.index = 0}), OTPInputSlot({.index = 1}),
                                               OTPInputSlot({.index = 2})),
                                 OTPInputSeparator({.classes = "mx-2"}),
                                 OTPInputGroup({.classes = "*:data-[slot=otp-input-slot]:h-12 *:data-[slot=otp-input-slot]:w-11 "
                                               "*:data-[slot=otp-input-slot]:text-xl"},
                                               OTPInputSlot({.index = 3}), OTPInputSlot({.index = 4}),
                                               OTPInputSlot({.index = 5}))),
                        FieldDescription({}, el(Tag::A, "underline underline-offset-4 hover:text-primary-text", "I no longer have access to this email address.")
                                                     ->attr("href", "#")))),
      CardFooter({},
                 Field({}, Button({.classes = "w-full"}, "Verify")->attr("type", "submit"),
                       el(Tag::P, "text-sm text-muted-foreground", "Having trouble signing in? ",
                             el(Tag::A, "underline underline-offset-4 transition-colors hover:text-primary-text", "Contact support")
                                 ->attr("href", "#")))));
}

inline Node* OTPInputExamples() {
  return div(kExampleList, example("Demo", component(OTPInputDemo)),
                example("Pattern", component(OTPInputPatternExample)),
                example("Separator", component(OTPInputSeparatorExample)),
                example("Disabled", component(OTPInputDisabledExample)),
                example("Controlled", component(OTPInputControlledExample)),
                example("Invalid", component(OTPInputInvalidExample)),
                example("Four Digits", component(OTPInputFourDigitsExample)),
                example("Alphanumeric", component(OTPInputAlphanumericExample)),
                example("Form", component(OTPInputFormExample)),
                example("RTL", div("", component(OTPInputFourDigitsExample))->attr("dir", "rtl")));
}

}  // namespace gallery
