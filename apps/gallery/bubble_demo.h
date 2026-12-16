#pragma once
// Bubble (inkwell ui bubble docs examples).
#include "example.h"
#include "overlay_demo.h"

namespace gallery {

inline Node* BubbleDemo() {
  return div(
      "flex w-full max-w-sm flex-col gap-8",
      Bubble({.align = BubbleAlign::End}, BubbleContent({}, "Hey there! what's up?")),
      BubbleGroup({}, Bubble({.variant = BubbleVariant::Muted}, BubbleContent({}, "Hey! Want to see chat bubbles?")),
                  Bubble({.variant = BubbleVariant::Muted},
                         BubbleContent({}, "I can group messages, switch sides, and keep the whole thread easy to scan."),
                         BubbleReactions({.align = BubbleAlign::End}, el(Tag::Span, "", "👍")->aria("hidden", "true")))),
      Bubble({.align = BubbleAlign::End}, BubbleContent({}, "Sure. Hit me with your best demo.")),
      Bubble({.variant = BubbleVariant::Muted},
             BubbleContent({}, "Yes. You are reading a demo that is demoing itself. Very meta. Very on-brand."),
             BubbleReactions({.align = BubbleAlign::End},
                             el(Tag::Span, "", "👍")->aria("hidden", "true"), el(Tag::Span, "", "🔥")->aria("hidden", "true"),
                             el(Tag::Span, "", "👀")->aria("hidden", "true"), el(Tag::Span, "", "+2"))));
}

inline Node* BubbleVariantsDemo() {
  return div(
      "flex w-full max-w-sm flex-col gap-12", Bubble({}, BubbleContent({}, "This is the default primary bubble.")),
      Bubble({.variant = BubbleVariant::Secondary, .align = BubbleAlign::End},
             BubbleContent({}, "This is the secondary variant.")),
      Bubble({.variant = BubbleVariant::Muted},
             BubbleContent({}, "This one is muted. It uses a lower emphasis color for the chat bubble."),
             BubbleReactions({}, el(Tag::Span, "", "👍"))),
      Bubble({.variant = BubbleVariant::Tinted, .align = BubbleAlign::End},
             BubbleContent({}, "This one is tinted. The tint is a softer color derived from the primary color.")),
      Bubble({.variant = BubbleVariant::Outline}, BubbleContent({}, "We can also use an outlined variant.")),
      Bubble({.variant = BubbleVariant::Destructive, .align = BubbleAlign::End},
             BubbleContent({}, "Or a destructive variant with a reaction."),
             BubbleReactions({}, el(Tag::Span, "", "🔥"))),
      Bubble({.variant = BubbleVariant::Ghost},
             BubbleContent({}, "Ghost bubbles are for assistant text that should not be framed and can take full width.")));
}

inline Node* BubbleAlignmentDemo() {
  return div("flex w-full max-w-sm flex-col gap-8",
                Bubble({.variant = BubbleVariant::Muted},
                       BubbleContent({}, "This bubble is aligned to the start. This is the default alignment.")),
                Bubble({.align = BubbleAlign::End},
                       BubbleContent({}, "This bubble is aligned to the end. Use this for user messages.")));
}

inline Node* BubbleGroupExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-8", Bubble({.variant = BubbleVariant::Muted}, BubbleContent({}, "Can you tell me what's the issue?")),
      BubbleGroup({},
                  Bubble({.align = BubbleAlign::End}, BubbleContent({}, "You tell me!")),
                  Bubble({.align = BubbleAlign::End}, BubbleContent({}, "It worked yesterday. You broke it!")),
                  Bubble({.align = BubbleAlign::End}, BubbleContent({}, "Find the bug and fix it."),
                         BubbleReactions({.align = BubbleAlign::Start}, el(Tag::Span, "", "👀")))),
      Bubble({.variant = BubbleVariant::Muted},
             BubbleContent({}, "Want me to diff yesterday's you against today's you? It's a bit embarrassing.")));
}

inline Node* BubbleLinksButtonsDemo() {
  return div("flex w-full max-w-sm flex-col gap-8", Bubble({.variant = BubbleVariant::Muted}, BubbleContent({}, "How can I help you today?")),
                BubbleGroup({},
                            Bubble({.variant = BubbleVariant::Tinted, .align = BubbleAlign::End},
                                   BubbleContentAs(Tag::Button, {}, "I forgot my password")->attr("type", "button")),
                            Bubble({.variant = BubbleVariant::Tinted, .align = BubbleAlign::End},
                                   BubbleContentAs(Tag::Button, {}, "I need help with my subscription")->attr("type", "button")),
                            Bubble({.variant = BubbleVariant::Tinted, .align = BubbleAlign::End},
                                   BubbleContentAs(Tag::A, {}, "Something else. Talk to a human.")->attr("href", "#"))));
}

inline Node* BubbleReactionsDemo() {
  return div(
      "flex w-full max-w-sm flex-col gap-12",
      Bubble({.variant = BubbleVariant::Muted, .align = BubbleAlign::End},
             BubbleContent({}, "I do not need tests, I know my code works."),
             BubbleReactions({.align = BubbleAlign::Start}, el(Tag::Span, "", "👍"), el(Tag::Span, "", "😮"))),
      Bubble({.variant = BubbleVariant::Muted},
             BubbleContent({}, "Bold. Fine I will add tests. I will let you know when they are done."),
             BubbleReactions({}, el(Tag::Span, "", "👀"), el(Tag::Span, "", "🚀"), el(Tag::Span, "", "+2"))),
      Bubble({.variant = BubbleVariant::Default, .align = BubbleAlign::End},
             BubbleContent({}, "Tests passed on the first try. All 142 of them. Looking good!"),
             BubbleReactions({.align = BubbleAlign::Start, .side = BubbleReactionsSide::Top},
                             el(Tag::Span, "", "🎉"), el(Tag::Span, "", "👏"))),
      Bubble({.variant = BubbleVariant::Destructive}, BubbleContent({}, "Are you sure I can run this command?"),
             BubbleReactions({}, Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::Xs}, "Yes, run it"))));
}

inline Node* BubbleCollapsibleDemo() {
  StateHandle<bool> open = use_state(false);
  constexpr Str text =
      "The accessibility review found two focus states that were too subtle in dark mode.\n\n"
      "I checked dialog, menu, and drawer paths because each renders controls in a layered surface.\n\n"
      "The dialog and drawer are fine. The menu needs separate hover and focus tokens.";
  bool long_text = text.len() > 180;
  Str preview = long_text ? sub(text, 0, 180) : text;
  return div(
      "flex w-full max-w-sm flex-col gap-8", Bubble({.variant = BubbleVariant::Muted}, BubbleContent({}, "How can I help you today?")),
      Bubble({.variant = BubbleVariant::Muted, .align = BubbleAlign::End},
             BubbleContent({.classes = "whitespace-pre-line"},
                           Collapsible({.open = open.get(), .on_open_change = [open](bool v) { open.set(v); }},
                               el(Tag::Div, "", open.get() || !long_text ? text : fmt("%.*s...", (int)preview.len(), preview.ptr)),
                               long_text ? CollapsibleTrigger({},
                                                              Button({.variant = ButtonVariant::Link, .classes = "inline-flex gap-1 p-0 text-muted-foreground"},
                                                                     open.get() ? Str("Show less") : Str("Show more"),
                                                                     icon("group-aria-expanded:rotate-180",
                                                                             icons::ChevronDown)))
                                         : nullptr))));
}

struct BubbleMetadataProps { bool tooltip = false; };
inline Node* BubbleMetadataExample(const BubbleMetadataProps& p) {
  auto open = use_state(false);
  auto trigger = use_ref<Element*>(nullptr), content = use_ref<Element*>(nullptr);
  Str id = use_id();
  auto close = [open] { open.set(false); };
  auto layer = ov::use_dismissable_layer(content, {.open = open.get(), .on_interact_outside = [trigger](Event& e) {
    if (overlay_demo_inside(trigger.get(), e.target)) e.prevent_default();
  }, .on_dismiss = close});
  ov::use_focus_scope(content, {.active = open.get() && !p.tooltip, .loop = true});
  Node* action = BubbleContentAs(Tag::Button, {}, p.tooltip ? Str("Got it, thanks!") : Str("Payment failed"))
                     ->attr("type", "button")->ref(trigger);
  if (p.tooltip) {
    action->on_pointer_enter([open] { open.set(true); })->on_pointer_leave(close)
        ->on_focus([open] { open.set(true); })->on_blur(close);
    if (open.get()) action->aria("describedby", id);
  } else {
    action->on_click([open] { open.set(!open.get()); })->aria("haspopup", "dialog")
        ->aria("expanded", open.get() ? Str("true") : Str("false"));
  }
  Node* body = !open.get() ? nullptr :
      div(p.tooltip ? kTooltipContent : kPopoverContent,
             p.tooltip ? Str("Read at 10:42 AM") : Str("Your card was declined. Check the billing details and try again."))
          ->attr("id", id)->ref(content)->role(p.tooltip ? Str("tooltip") : Str("dialog"));
  if (body && !p.tooltip) body->tab_index(-1)->aria("label", "Payment details");
  return fragment(Bubble({.variant = p.tooltip ? BubbleVariant::Default : BubbleVariant::Destructive}, action),
      body ? ov::Portal({}, ov::layer_scope(layer,
          ov::AnchoredContent({.anchor = trigger, .side_offset = 4}, body))) : nullptr);
}

inline Node* BubbleExamples() {
  return div(kExampleList, example("Demo", component(BubbleDemo)),
                example("Variants", component(BubbleVariantsDemo)),
                example("Alignment", component(BubbleAlignmentDemo)),
                example("Bubble Group", component(BubbleGroupExample)),
                example("Links and Buttons", component(BubbleLinksButtonsDemo)),
                example("Reactions", component(BubbleReactionsDemo)),
                example("Show More / Collapsible", component(BubbleCollapsibleDemo)),
                example("Tooltip", component(BubbleMetadataExample, {.tooltip = true})),
                example("Popover", component(BubbleMetadataExample, {})));
}

}  // namespace gallery
