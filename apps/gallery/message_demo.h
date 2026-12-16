#pragma once
// Message (inkwell ui message docs examples).
#include "example.h"
#include "attachment_demo.h"

namespace gallery {

inline Node* message_avatar_chip(Str text) {
  return div("flex size-8 items-center justify-center rounded-full bg-muted text-xs font-medium", text);
}

inline Node* MessageDemo() {
  return div(
      "flex w-full max-w-sm flex-col gap-6",
      Message({.align = MessageAlign::End},
              MessageAvatar({}, message_avatar_chip("ME")),
              MessageContent({}, Bubble({}, BubbleContent({}, "Deploying to prod real quick.")))),
      Message({}, MessageAvatar({}, message_avatar_chip("R")),
              MessageContent({}, Bubble({.variant = BubbleVariant::Muted}, BubbleContent({}, "It is 4:55 PM. On a Friday.")))),
      Message({.align = MessageAlign::End}, MessageAvatar({}, message_avatar_chip("ME")),
              MessageContent({}, Bubble({}, BubbleContent({}, "It is a one-line change.")), MessageFooter({}, "Delivered"))),
      Message({}, MessageAvatar({}, message_avatar_chip("R")),
              MessageContent({},
                             BubbleGroup({}, Bubble({.variant = BubbleVariant::Muted},
                                                        BubbleContent({}, "It is always a one-line change 😭.")),
                                         Bubble({.variant = BubbleVariant::Muted},
                                                BubbleContent({}, "Alright, let me take a look."),
                                                BubbleReactions({}, el(Tag::Span, "", "👍")))))),
      Marker({},
             MarkerContent({.classes = "shimmer"}, el(Tag::Span, "font-medium", "Oliver"),
                           " is typing..."))->role("status"));
}

inline Node* MessageAvatarExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-6",
      Message({}, MessageAvatar({}, message_avatar_chip("R")),
              MessageContent({},
                             Bubble({.variant = BubbleVariant::Muted},
                                    BubbleContent({}, "The build failed during dependency installation.")))),
      Message({.align = MessageAlign::End}, MessageAvatar({}, message_avatar_chip("ME")),
              MessageContent({}, Bubble({}, BubbleContent({}, "Can you share the exact error?")))),
      Message({}, MessageAvatar({}, message_avatar_chip("R")),
              MessageContent({},
                             BubbleGroup({}, Bubble({.variant = BubbleVariant::Muted},
                                                        BubbleContent({}, "Here is the error from the logs")),
                                         Bubble({.variant = BubbleVariant::Muted},
                                                BubbleContent({},
                                                              "Something went wrong with the build. The libraries are not installed correctly."))))));
}

inline Node* MessageGroupExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-6",
      MessageGroup({},
                   Message({}, MessageAvatar({}), MessageContent({}, Bubble({.variant = BubbleVariant::Muted},
                                                                                             BubbleContent({}, "I checked the registry addresses.")))),
                   Message({}, MessageAvatar({}, message_avatar_chip("CN")),
                           MessageContent({}, Bubble({.variant = BubbleVariant::Muted},
                                                         BubbleContent({}, "The component and example JSON now live under the UI registry."))))));
}

inline Node* MessageHeaderFooterExample() {
  return div("flex w-full max-w-sm flex-col gap-8",
                Message({}, MessageContent({}, MessageHeader({}, "Olivia"),
                                               Bubble({.variant = BubbleVariant::Muted},
                                                      BubbleContent({}, "I already checked the logs.")))),
                Message({.align = MessageAlign::End},
                        MessageContent({}, Bubble({}, BubbleContent({}, "Send the report to the team. Ping @alex if you need help.")),
                                       MessageFooter({}, "Read ", el(Tag::Span, "font-normal", "Yesterday")))));
}

inline Node* MessageActionsExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-8",
      Message({},
              MessageContent({},
                             Bubble({.variant = BubbleVariant::Muted},
                                    BubbleContent({}, "The install failure is coming from the workspace package.")),
                             MessageFooter({},
                                           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconXs},
                                                  icon("", icons::Copy))
                                               ->aria("label", "Copy"),
                                           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconXs},
                                                  icon("", icons::Check))
                                               ->aria("label", "Acknowledge"),
                                           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconXs},
                                                  icon("", icons::CircleX))
                                               ->aria("label", "Dismiss")))),
      Message({.align = MessageAlign::End},
              MessageContent({}, Bubble({}, BubbleContent({}, "Okay drop me a link. Taking a look...")),
                             MessageFooter({.classes = "gap-2"},
                                           el(Tag::Span, "font-normal text-destructive", "Failed to send"),
                                           Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconXs},
                                                  icon("", icons::RotateCcw))
                                               ->aria("label", "Retry")))));
}

inline Node* MessageAttachmentExample() {
  return div(
      "flex w-full max-w-sm flex-col gap-8",
      Message({.align = MessageAlign::End},
              MessageContent({},
                             Attachment({.name = "Checkerboard.png", .preview_src = attachment_checker()}),
                             Bubble({}, BubbleContent({}, "Here is the image. Can you add it to the PDF cover page?")))),
      Message({},
              MessageContent({},
                             Bubble({.variant = BubbleVariant::Muted},
                                    BubbleContent({}, "Done. Here is the PDF with the image as the cover page.")),
                             Attachment({.name = "sales-dashboard.pdf"}))),
      Message({.align = MessageAlign::End},
              MessageContent({}, Bubble({}, BubbleContent({}, "Thanks. Looks good.")))));
}

inline Node* MessageExamples() {
  return div(kExampleList, example("Demo", component(MessageDemo)),
                example("Avatar", component(MessageAvatarExample)),
                example("Group", component(MessageGroupExample)),
                example("Header and Footer", component(MessageHeaderFooterExample)),
                example("Actions", component(MessageActionsExample)),
                example("Attachment", component(MessageAttachmentExample)));
}

}  // namespace gallery
