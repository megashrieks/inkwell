#pragma once
// Buttons: every variant in every size, with icons and disabled (inkwell ui button demos).
#include "example.h"

namespace gallery {

constexpr Str kVariantNames[] = {"Default", "Destructive", "Outline", "Secondary", "Ghost", "Link"};
static_assert(IW_COUNT(kVariantNames) == (u32)ButtonVariant::Count);

inline Node* button_row(ButtonVariant v) {
  Str name = kVariantNames[(u32)v];
  Node* main = Button({.variant = v}, name);
  if (v == ButtonVariant::Default) main->test_id("hover-target");
  return example(name, div("flex w-full flex-wrap items-center gap-3",
                Button({.variant = v, .size = ButtonSize::Xs}, "Extra small"),
                Button({.variant = v, .size = ButtonSize::Sm}, "Small"),
                main,
                Button({.variant = v, .size = ButtonSize::Lg}, "Large"),
                Button({.variant = v}, icon("", icons::Mail), "Login with Email"),
                Button({.variant = v, .size = ButtonSize::IconXs}, icon("", icons::Plus))->aria("label", "Add"),
                Button({.variant = v, .size = ButtonSize::IconSm}, icon("", icons::Send))->aria("label", "Send"),
                Button({.variant = v, .size = ButtonSize::Icon}, icon("", icons::ChevronRight))->aria("label", "Next"),
                Button({.variant = v, .size = ButtonSize::IconLg}, icon("", icons::Heart))->aria("label", "Like"),
                Button({.variant = v, .disabled = true}, "Disabled")));
}

inline Node* ButtonDemo() {
  Node* proof = example("At the proof desk",
      div("flex flex-wrap items-center gap-3",
             Button({.size = ButtonSize::Sm}, "Save proof"),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Compare pages"),
             Button({.variant = ButtonVariant::Destructive, .size = ButtonSize::Sm}, "Discard draft"),
             Button({.size = ButtonSize::Sm, .disabled = true}, "Send to press")));
  return div(kExampleList, button_row(ButtonVariant::Default), proof, button_row(ButtonVariant::Secondary),
                button_row(ButtonVariant::Destructive), button_row(ButtonVariant::Outline),
                button_row(ButtonVariant::Ghost), button_row(ButtonVariant::Link),
                Button({.variant = ButtonVariant::Outline, .classes = "w-fit", .as = Tag::A}, "Login")
                    ->attr("href", "#login"));
}

}  // namespace gallery
