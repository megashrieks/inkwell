#pragma once
// Trace (inkwell ui trace docs examples).
#include "example.h"
#include "overlay_demo.h"

namespace gallery {

inline Node* TraceDemo() {
  Node* sources = Trace({},
      el(Tag::A, "block",
            TraceLine({}, TraceIcon({}, icon("", icons::Globe)), TraceTitle({}, "pnpm install | pnpm.io"),
                      TraceIcon({}, icon("", icons::ArrowUpRight))))
          ->attr("href", "https://pnpm.io/cli/install#--frozen-lockfile")
          ->attr("target", "_blank"),
      el(Tag::A, "block",
            TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                      TraceTitle({}, "Continuous Integration | pnpm.io"),
                      TraceIcon({}, icon("", icons::ArrowUpRight))))
          ->attr("href", "https://pnpm.io/continuous-integration")
          ->attr("target", "_blank"));

  Node* reasoning = Trace({},
      TraceLine({.status = TraceStatus::Running}, TraceIcon({}, icon("animate-spin", icons::LoaderCircle)),
                TraceTitle({}, "Thinking")),
      TraceCollapsible({.default_open = true},
                       TraceCollapsibleTrigger({}, TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                             TraceTitle({}, "Ran git diff --stat HEAD~1 -- package.json pnpm-lock.yaml"))),
                       TraceCollapsibleContent({},
                           el(Tag::Pre, "rounded-md bg-muted p-3 text-xs",
                                 " package.json | 2 +-\n 1 file changed, 1 insertion(+), 1 deletion(-)"))),
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                                                         TraceTitle({}, "Used 2 sources"))),
                       TraceCollapsibleContent({}, sources)));

  return div(
      "flex w-full max-w-sm flex-col gap-4 text-sm",
      Message({.align = MessageAlign::End},
              MessageContent({}, Bubble({.variant = BubbleVariant::Muted, .align = BubbleAlign::End},
                                            BubbleContent({}, "Why does pnpm install fail in CI?")))),
      Message({},
              MessageContent({.classes = "gap-4"},
                             reasoning,
                             el(Tag::P, "",
                                   "The last commit bumped a version in package.json without updating pnpm-lock.yaml, so the frozen install fails."))));
}

inline Node* TraceStaticExample() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::GitBranch)),
                         TraceTitle({}, "Created branch fix/frozen-lockfile")));
}

inline Node* TraceStatusExample() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::CircleCheck)), TraceTitle({}, "Ran pnpm install")),
               TraceLine({.status = TraceStatus::Error}, TraceIcon({}, icon("", icons::CircleAlert)),
                         TraceTitle({}, "Failed to run pnpm lint")),
               TraceLine({.status = TraceStatus::Running}, TraceIcon({}, icon("animate-spin", icons::LoaderCircle)),
                         TraceTitle({}, "Running pnpm build")),
               TraceLine({.status = TraceStatus::Pending}, TraceIcon({}, icon("", icons::Circle)),
                         TraceTitle({}, "Run pnpm test")));
}

inline Node* TraceDescriptionExample() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                         TraceTitle({}, "Edited components/settings/notification-preferences-form.tsx"),
                         TraceDescription({.classes = "font-mono"}, "+48 -12")),
               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)), TraceTitle({}, "Ran pnpm test"),
                         TraceDescription({}, "14s")),
               TraceLine({}, TraceIcon({}, icon("", icons::Search)), TraceTitle({}, "Searched for useChat"),
                         TraceDescription({}, "8 results")));
}

inline Node* TraceCollapsibleExample() {
  return div(
      "w-full max-w-sm",
      TraceCollapsible({},
                       TraceCollapsibleTrigger({},
                                               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                                         TraceTitle({}, "Ran node --version"))),
                       TraceCollapsibleContent({},
                                               el(Tag::Pre, "rounded-md bg-muted p-3 text-xs", "$ node --version\nv24.18.0"))));
}

inline Node* TraceOpenExample() {
  StateHandle<bool> open = use_state(false);
  return div(
      "flex w-full max-w-sm flex-col items-start gap-4",
      TraceCollapsible({.default_open = true},
          TraceCollapsibleTrigger({},
                                  TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                            TraceTitle({}, "Ran node --version"))),
          TraceCollapsibleContent({}, el(Tag::Pre, "rounded-md bg-muted p-3 text-xs", "$ node --version\nv24.18.0"))),
      TraceCollapsible({.open = open.get(), .on_open_change = [open](bool v) { open.set(v); }},
          TraceCollapsibleTrigger({},
                                  TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                            TraceTitle({}, "Ran pnpm --version"))),
          TraceCollapsibleContent({}, el(Tag::Pre, "rounded-md bg-muted p-3 text-xs", "$ pnpm --version\n10.33.4"))),
      Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [open] { open.set(!open.get()); }},
             open.get() ? Str("Hide the pnpm output") : Str("Show the pnpm output")));
}

inline Node* TraceLinkExample() {
  return Trace({.classes = "max-w-sm"},
      el(Tag::A, "block", TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                                       TraceTitle({}, "Read apps/v4/lib/docs.ts"), TraceIcon({}, icon("", icons::ChevronRight))))
          ->attr("href", "#"),
      el(Tag::A, "block", TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                                       TraceTitle({}, "Install Astro | docs.astro.build"),
                                       TraceIcon({}, icon("", icons::ArrowUpRight))))
          ->attr("href", "https://docs.astro.build/en/install-and-setup/")
          ->attr("target", "_blank"));
}

inline Node* TraceGroupExample() {
  return Trace({.classes = "max-w-sm"},
               TraceLine({}, TraceIcon({}, icon("", icons::Search)),
                         TraceTitle({}, "Searched for minimumReleaseAge")),
               TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                         TraceTitle({}, "Read pnpm-workspace.yaml")),
               TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                         TraceTitle({}, "Ran pnpm install")));
}

inline Node* TraceSourcesExample() {
  return div(
      "w-full max-w-sm",
      TraceCollapsible({.default_open = true},
          TraceCollapsibleTrigger({},
                                  TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                                            TraceTitle({}, "Used 3 sources"))),
          TraceCollapsibleContent({},
              Trace({},
                    el(Tag::A, "block", TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                                                     TraceTitle({}, "Install Astro | docs.astro.build"),
                                                     TraceIcon({}, icon("", icons::ArrowUpRight))))
                        ->attr("href", "https://docs.astro.build/en/install-and-setup/")
                        ->attr("target", "_blank"),
                    el(Tag::A, "block", TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                                                     TraceTitle({}, "create-astro | npmjs.com"),
                                                     TraceIcon({}, icon("", icons::ArrowUpRight))))
                        ->attr("href", "https://www.npmjs.com/package/create-astro")
                        ->attr("target", "_blank"),
                    el(Tag::A, "block", TraceLine({}, TraceIcon({}, icon("", icons::Globe)),
                                                     TraceTitle({}, "Settings: minimumReleaseAge | pnpm.io"),
                                                     TraceIcon({}, icon("", icons::ArrowUpRight))))
                        ->attr("href", "https://pnpm.io/settings#minimumreleaseage")
                        ->attr("target", "_blank")))));
}

inline Node* TraceStepsExample() {
  return div(
      "w-full max-w-sm",
      TraceCollapsible({.default_open = true},
          TraceCollapsibleTrigger({}, TraceLine({.status = TraceStatus::Running}, TraceTitle({}, "Looking into the slow deploy"))),
          TraceCollapsibleContent({},
              Trace({},
                    TraceCollapsible({},
                        TraceCollapsibleTrigger({}, TraceLine({}, TraceIcon({}, icon("", icons::Search)),
                                                                  TraceTitle({}, "Searched for the checkout build log"))),
                        TraceCollapsibleContent({}, div("flex flex-wrap gap-1.5", Badge({.variant = BadgeVariant::Secondary}, "example.com"),
                                                               Badge({.variant = BadgeVariant::Secondary}, "github.com")))),
                    el(Tag::A, "block", TraceLine({}, TraceIcon({}, icon("", icons::FileText)),
                                                     TraceTitle({}, "Read the last twelve deploys"),
                                                     TraceIcon({}, icon("", icons::ChevronRight))))
                        ->attr("href", "#"),
                    TraceCollapsible({},
                        TraceCollapsibleTrigger({},
                                                TraceLine({.status = TraceStatus::Running},
                                                          TraceIcon({}, icon("", icons::Search)),
                                                          TraceTitle({}, "Searching for the cache key"))),
                        TraceCollapsibleContent({},
                                                el(Tag::Pre, "rounded-md bg-muted p-3 text-xs", "cache key image optimization")))))));
}

struct TracePanelExampleProps { bool sheet = false; };
inline Node* TracePanelExample(const TracePanelExampleProps& p) {
  auto open = use_state(false);
  auto close = [open] { open.set(false); };
  Str title = use_id();
  Node* trigger = el(Tag::Button, "", TraceLine({}, TraceIcon({}, icon("", icons::Search)),
      TraceTitle({}, "Explored 4 files"), TraceIcon({}, icon("", icons::ChevronRight))))
      ->attr("type", "button")->aria("haspopup", "dialog")->on_click([open] { open.set(true); });
  Node* panel = nullptr;
  if (open.get()) {
    Str classes = p.sheet ? Str("fixed inset-y-0 right-0 flex w-80 flex-col gap-4 border-l bg-background p-6 shadow-lg") : kDialogContent;
    panel = div(classes, el(Tag::H2, kDialogTitle, "Explored files")->attr("id", title),
        Trace({}, TraceLine({}, TraceTitle({}, "package.json")), TraceLine({}, TraceTitle({}, "pnpm-lock.yaml")),
                      TraceLine({}, TraceTitle({}, "README.md")), TraceLine({}, TraceTitle({}, "index.ts"))),
        Button({.variant = ButtonVariant::Outline, .on_click = close}, "Close"))->role("dialog")->aria("labelledby", title);
  }
  return fragment(Trace({}, trigger),
      panel ? ov::Modal({.backdrop = kDialogOverlay, .layer = {.on_dismiss = close}}, panel) : nullptr);
}

inline Node* TraceCommitExample() {
  auto file = [&](Str name, Str stats) {
    return TraceCollapsible({}, TraceCollapsibleTrigger({}, TraceLine({}, TraceTitle({}, name),
        TraceDescription({}, stats))), TraceCollapsibleContent({}, el(Tag::Code, "", "+ export default config")));
  };
  return TraceCollapsible({.default_open = true}, TraceCollapsibleTrigger({},
      TraceLine({}, TraceIcon({}, icon("", icons::GitBranch)), TraceTitle({}, "Committed build configuration"))),
      TraceCollapsibleContent({}, Trace({}, file("Added config.ts", "+1"), file("Edited index.ts", "+1 -1"))));
}

inline Node* TraceWholeTurnExample() {
  return TraceCollapsible({}, TraceCollapsibleTrigger({}, TraceLine({}, TraceTitle({}, "Reviewed the deploy"))),
      TraceCollapsibleContent({}, component(TraceStepsExample), el(Tag::P, "my-3", "Updated the cache configuration."),
                              component(TraceCommitExample)));
}

inline Node* TraceExamples() {
  return div(kExampleList, example("Demo", component(TraceDemo)), example("Trace Line", component(TraceStaticExample)),
                example("Status", component(TraceStatusExample)),
                example("Description", component(TraceDescriptionExample)),
                example("Collapsible", component(TraceCollapsibleExample)),
                example("Open State", component(TraceOpenExample)), example("Link", component(TraceLinkExample)),
                example("Group", component(TraceGroupExample)), example("Sources", component(TraceSourcesExample)),
                example("Dialog", component(TracePanelExample, {})),
                example("Sheet", component(TracePanelExample, {.sheet = true})),
                example("Chain of Thought", component(TraceStepsExample)),
                example("Commit", component(TraceCommitExample)), example("Whole Turn", component(TraceWholeTurnExample)));
}

}  // namespace gallery
