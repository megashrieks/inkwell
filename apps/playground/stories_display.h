#pragma once
// Stories of the components that show content: alerts, avatars, media, chat parts, items, empty
// states, keys, labels, progress, traces, code, the title bar, charts, carousels, message lists,
// tables and the sidebar. Each one renders a component from props in state beside the controls that
// change them and the call that renders it (stories.h has the pattern; story_index.h maps them to pages).
#include "controls.h"
#include "ui/components/charts.h"

namespace playground {

inline const char* story_flag(bool on) { return on ? "true" : "false"; }

constexpr Str kAlertVariantNames[] = {"default", "destructive"};
static_assert(IW_COUNT(kAlertVariantNames) == (u32)AlertVariant::Count);

inline Node* AlertStory() {
  StateHandle<AlertVariant> variant = use_state(AlertVariant::Default);
  StateHandle<bool> icon = use_state(true);
  StateHandle<String> title = use_state(String("Heads up!"));
  StateHandle<String> description = use_state(String("You can add components to your app with the cli."));
  bool destructive = variant.get() == AlertVariant::Destructive;
  Node* preview = div("w-full max-w-md",
                         Alert({.variant = variant.get()},
                               icon.get() ? iw::ui::icon("", destructive ? icons::CircleAlert : icons::Terminal) : nullptr,
                               AlertTitle({}, title.get().str()), AlertDescription({}, description.get().str())))
                      ->test_id("story-alert");
  Node* controls = fragment(OptionsControl("variant", kAlertVariantNames, variant),
                               SwitchControl("icon", "story-alert-icon", icon),
                               TextControl("title", "story-alert-title", title),
                               TextControl("description", "story-alert-description", description));
  return story("Alert", preview, controls,
               fmt("Alert({.variant = AlertVariant::%s}, %sAlertTitle({}, \"%s\"), AlertDescription({}, ...))",
                      destructive ? "Destructive" : "Default", icon.get() ? "icon(\"\", icon), " : "", title.get().c_str()));
}

constexpr Str kCalloutStoryVariantNames[] = {"info", "warning", "tip", "danger"};
constexpr Str kCalloutStoryVariantCode[] = {"Info", "Warning", "Tip", "Danger"};
static_assert(IW_COUNT(kCalloutStoryVariantNames) == (u32)CalloutVariant::Count);
static_assert(IW_COUNT(kCalloutStoryVariantCode) == (u32)CalloutVariant::Count);

inline Node* CalloutStory() {
  StateHandle<CalloutVariant> variant = use_state(CalloutVariant::Info);
  StateHandle<String> title = use_state(String("Note"));
  StateHandle<String> body = use_state(String("Callouts highlight notes with a dashed outer border and a solid start accent."));
  Node* preview = div("w-full max-w-md",
                         Callout({.variant = variant.get(), .title = title.get().str()}, body.get().str()))
                      ->test_id("story-callout");
  Node* controls = fragment(OptionsControl("variant", kCalloutStoryVariantNames, variant),
                               TextControl("title", "story-callout-title", title),
                               TextControl("body", "story-callout-body", body));
  Str vc = kCalloutStoryVariantCode[(u32)variant.get()];
  return story("Callout", preview, controls,
               fmt("Callout({.variant = CalloutVariant::%.*s, .title = \"%s\"}, \"%s\")",
                      (int)vc.len(), vc.ptr, title.get().c_str(), body.get().c_str()));
}

constexpr Str kAvatarSizeNames[] = {"sm", "default", "lg"};
constexpr Str kAvatarSizeCode[] = {"Sm", "Default", "Lg"};
constexpr Str kAvatarImageNames[] = {"picture", "none", "broken"};

inline Node* AvatarStory() {
  StateHandle<AvatarSize> size = use_state(AvatarSize::Default);
  StateHandle<u32> image = use_state(0u);
  StateHandle<String> initials = use_state(String("EF"));
  StateHandle<bool> badge = use_state(false);
  StateHandle<bool> group = use_state(false);
  Str src = image.get() == 0 ? gallery::gallery_picture() : image.get() == 2 ? Str("playground:missing-avatar") : Str();
  auto face = [&](Str fallback) {
    return Avatar({.image = {src, "Evil Rabbit"}, .size = size.get(), .fallback = AvatarFallback({}, fallback)},
                  badge.get() ? AvatarBadge({}) : nullptr);
  };
  Node* preview = div("", group.get() ? AvatarGroup({}, face(initials.get().str()), face("LR"), face("MJ"), AvatarGroupCount({}, "+3"))
                                         : face(initials.get().str()))
                      ->test_id("story-avatar");
  Node* controls = fragment(OptionsControl("size", kAvatarSizeNames, size), OptionsControl("image", kAvatarImageNames, image),
                               TextControl("fallback", "story-avatar-fallback", initials),
                               SwitchControl("badge", "story-avatar-badge", badge),
                               SwitchControl("group", "story-avatar-group", group));
  Str sc = kAvatarSizeCode[(u32)size.get()];
  return story("Avatar", preview, controls,
               fmt("Avatar({.image = {src, \"Evil Rabbit\"}, .size = AvatarSize::%.*s, .fallback = AvatarFallback({}, \"%s\")}%s)",
                      (int)sc.len(), sc.ptr, initials.get().c_str(), badge.get() ? ", AvatarBadge({})" : ""));
}

constexpr Str kRatioNames[] = {"16 / 9", "4 / 3", "1 / 1", "3 / 4"};
constexpr f32 kRatios[] = {16.0f / 9, 4.0f / 3, 1, 3.0f / 4};
constexpr Str kRatioCode[] = {"16.0f / 9", "4.0f / 3", "1", "3.0f / 4"};

inline Node* AspectRatioStory() {
  StateHandle<u32> ratio = use_state(0u);
  StateHandle<bool> rounded = use_state(true);
  f32 r = kRatios[ratio.get()];
  Node* preview = div(rounded.get() ? Str("w-64 overflow-hidden rounded-lg") : Str("w-64"),
                         iw::ui::components::AspectRatio({.ratio = r}, img("size-full object-cover", gallery::gallery_picture(), "The coast")))
                      ->test_id("story-aspect-ratio");
  Node* controls = fragment(OptionsControl("ratio", kRatioNames, ratio),
                               SwitchControl("rounded", "story-aspect-rounded", rounded));
  Str rc = kRatioCode[ratio.get()];
  return story("Aspect Ratio", preview, controls,
               fmt("AspectRatio({.ratio = %.*s}, img(\"size-full object-cover\", src))", (int)rc.len(), rc.ptr));
}

inline Node* AttachmentStory() {
  StateHandle<String> name = use_state(String("Checkerboard.png"));
  StateHandle<bool> preview_image = use_state(true);
  Node* preview = div("", Attachment({.name = name.get().str(), .preview_src = preview_image.get() ? gallery::attachment_checker() : Str()}))
                      ->test_id("story-attachment");
  Node* controls = fragment(TextControl("name", "story-attachment-name", name),
                               SwitchControl("image preview", "story-attachment-preview", preview_image));
  return story("Attachment", preview, controls,
               fmt("Attachment({.name = \"%s\"%s})", name.get().c_str(), preview_image.get() ? ", .preview_src = src" : ""));
}

constexpr Str kBubbleVariantNames[] = {"default", "secondary", "muted", "tinted", "outline", "ghost", "destructive"};
constexpr Str kBubbleVariantCode[] = {"Default", "Secondary", "Muted", "Tinted", "Outline", "Ghost", "Destructive"};
constexpr Str kStartEndNames[] = {"start", "end"};
static_assert(IW_COUNT(kBubbleVariantNames) == (u32)BubbleVariant::Count);

inline Node* BubbleStory() {
  StateHandle<BubbleVariant> variant = use_state(BubbleVariant::Default);
  StateHandle<BubbleAlign> align = use_state(BubbleAlign::End);
  StateHandle<String> text = use_state(String("Hey there! What's up?"));
  StateHandle<bool> reactions = use_state(false);
  Node* preview = div("flex w-full max-w-sm flex-col",
                         Bubble({.variant = variant.get(), .align = align.get()}, BubbleContent({}, text.get().str()),
                                reactions.get() ? BubbleReactions({}, icon("size-3.5", icons::Heart)) : nullptr))
                      ->test_id("story-bubble");
  Node* controls = fragment(OptionsControl("variant", kBubbleVariantNames, variant),
                               OptionsControl("align", kStartEndNames, align), TextControl("text", "story-bubble-text", text),
                               SwitchControl("reactions", "story-bubble-reactions", reactions));
  Str vc = kBubbleVariantCode[(u32)variant.get()];
  return story("Bubble", preview, controls,
               fmt("Bubble({.variant = BubbleVariant::%.*s, .align = BubbleAlign::%s}, BubbleContent({}, \"%s\"))",
                      (int)vc.len(), vc.ptr, align.get() == BubbleAlign::End ? "End" : "Start", text.get().c_str()));
}

constexpr Str kMarkerVariantNames[] = {"default", "separator", "border"};
constexpr Str kMarkerVariantCode[] = {"Default", "Separator", "Border"};
static_assert(IW_COUNT(kMarkerVariantNames) == (u32)MarkerVariant::Count);
constexpr Str kMarkerIconNames[] = {"none", "icon", "spinner"};

inline Node* MarkerStory() {
  StateHandle<MarkerVariant> variant = use_state(MarkerVariant::Default);
  StateHandle<u32> icon = use_state(1u);
  StateHandle<bool> shimmer = use_state(false);
  StateHandle<String> text = use_state(String("Switched to a new branch"));
  Node* mark = icon.get() == 1 ? MarkerIcon({}, iw::ui::icon("", icons::GitBranch)) : icon.get() == 2 ? MarkerIcon({}, Spinner()) : nullptr;
  Node* preview = div("w-full max-w-sm", Marker({.variant = variant.get()}, mark,
                                                   MarkerContent({.classes = shimmer.get() ? Str("shimmer") : Str()},
                                                                 text.get().str())))
                      ->test_id("story-marker");
  Node* controls = fragment(OptionsControl("variant", kMarkerVariantNames, variant), OptionsControl("icon", kMarkerIconNames, icon),
                               SwitchControl("shimmer", "story-marker-shimmer", shimmer),
                               TextControl("text", "story-marker-text", text));
  Str vc = kMarkerVariantCode[(u32)variant.get()];
  return story("Marker", preview, controls,
               fmt("Marker({.variant = MarkerVariant::%.*s}, MarkerIcon({}, icon), MarkerContent({%s}, \"%s\"))",
                      (int)vc.len(), vc.ptr, shimmer.get() ? ".classes = \"shimmer\"" : "", text.get().c_str()));
}

inline Node* MessageStory() {
  StateHandle<MessageAlign> align = use_state(MessageAlign::Start);
  StateHandle<bool> avatar = use_state(true);
  StateHandle<bool> header = use_state(true);
  StateHandle<String> text = use_state(String("It is 4:55 PM. On a Friday."));
  bool end = align.get() == MessageAlign::End;
  Node* preview = div("w-full max-w-md",
                         Message({.align = align.get()},
                                 avatar.get() ? MessageAvatar({}, gallery::message_avatar_chip(end ? Str("ME") : Str("R"))) : nullptr,
                                 MessageContent({}, header.get() ? MessageHeader({}, end ? Str("You") : Str("Rabbit")) : nullptr,
                                                Bubble({.variant = end ? BubbleVariant::Default : BubbleVariant::Muted},
                                                       BubbleContent({}, text.get().str())))))
                      ->test_id("story-message");
  Node* controls = fragment(OptionsControl("align", kStartEndNames, align), SwitchControl("avatar", "story-message-avatar", avatar),
                               SwitchControl("header", "story-message-header", header),
                               TextControl("text", "story-message-text", text));
  return story("Message", preview, controls,
               fmt("Message({.align = MessageAlign::%s}, %sMessageContent({}, %sBubble({}, BubbleContent({}, \"%s\"))))",
                      end ? "End" : "Start", avatar.get() ? "MessageAvatar({}, chip), " : "",
                      header.get() ? "MessageHeader({}, name), " : "", text.get().c_str()));
}

constexpr Str kEmptyMediaNames[] = {"default", "icon"};
static_assert(IW_COUNT(kEmptyMediaNames) == (u32)EmptyMediaVariant::Count);

inline Node* EmptyStory() {
  StateHandle<EmptyMediaVariant> media = use_state(EmptyMediaVariant::Icon);
  StateHandle<String> title = use_state(String("No projects yet"));
  StateHandle<String> description = use_state(String("You have not created any projects. Get started by creating your first."));
  StateHandle<bool> actions = use_state(true);
  StateHandle<bool> border = use_state(true);
  Node* preview = div("", Empty({.classes = border.get() ? Str("w-full max-w-md border") : Str("w-full max-w-md")},
                        EmptyHeader({}, EmptyMedia({.variant = media.get()}, icon(media.get() == EmptyMediaVariant::Icon ? Str() : Str("size-10"), icons::Folder)),
                                    EmptyTitle({}, title.get().str()), EmptyDescription({}, description.get().str())),
                        actions.get() ? EmptyContent({}, div("flex gap-2", Button({}, "Create project"),
                                                                    Button({.variant = ButtonVariant::Outline}, "Import project")))
                                      : nullptr))
                      ->test_id("story-empty");
  Node* controls = fragment(OptionsControl("media", kEmptyMediaNames, media), TextControl("title", "story-empty-title", title),
                               TextControl("description", "story-empty-description", description),
                               SwitchControl("actions", "story-empty-actions", actions),
                               SwitchControl("dashed border", "story-empty-border", border));
  return story("Empty", preview, controls,
               fmt("Empty({%s}, EmptyHeader({}, EmptyMedia({.variant = EmptyMediaVariant::%s}, icon), "
                      "EmptyTitle({}, \"%s\"), EmptyDescription({}, ...))%s)",
                      border.get() ? ".classes = \"border\"" : "", media.get() == EmptyMediaVariant::Icon ? "Icon" : "Default",
                      title.get().c_str(), actions.get() ? ", EmptyContent({}, buttons)" : ""));
}

constexpr Str kItemVariantNames[] = {"default", "outline", "muted"};
constexpr Str kItemVariantCode[] = {"Default", "Outline", "Muted"};
constexpr Str kItemSizeNames[] = {"default", "sm"};
constexpr Str kItemMediaNames[] = {"none", "icon", "image"};
static_assert(IW_COUNT(kItemVariantNames) == (u32)ItemVariant::Count && IW_COUNT(kItemSizeNames) == (u32)ItemSize::Count);

inline Node* ItemStory() {
  StateHandle<ItemVariant> variant = use_state(ItemVariant::Outline);
  StateHandle<ItemSize> size = use_state(ItemSize::Default);
  StateHandle<u32> media = use_state(1u);
  StateHandle<bool> description = use_state(true);
  StateHandle<bool> actions = use_state(true);
  Node* m = media.get() == 1 ? ItemMedia({.variant = ItemMediaVariant::Icon}, icon("", icons::BadgeCheck))
          : media.get() == 2 ? ItemMedia({.variant = ItemMediaVariant::Image},
                                         img("", gallery::gallery_picture(), "The coast"))
                             : nullptr;
  Node* preview = div("w-full max-w-md",
                         Item({.variant = variant.get(), .size = size.get()}, m,
                              ItemContent({}, ItemTitle({}, "Your profile has been verified."),
                                          description.get() ? ItemDescription({}, "Verified accounts show a badge next to their name.") : nullptr),
                              actions.get() ? ItemActions({}, Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm}, "Review"))
                                            : nullptr))
                      ->test_id("story-item");
  Node* controls = fragment(OptionsControl("variant", kItemVariantNames, variant), OptionsControl("size", kItemSizeNames, size),
                               OptionsControl("media", kItemMediaNames, media),
                               SwitchControl("description", "story-item-description", description),
                               SwitchControl("actions", "story-item-actions", actions));
  Str vc = kItemVariantCode[(u32)variant.get()];
  return story("Item", preview, controls,
               fmt("Item({.variant = ItemVariant::%.*s, .size = ItemSize::%s}, ItemMedia(...), "
                      "ItemContent({}, ItemTitle(...)), ItemActions(...))",
                      (int)vc.len(), vc.ptr, size.get() == ItemSize::Sm ? "Sm" : "Default"));
}

inline Node* KbdStory() {
  StateHandle<String> keys = use_state(String("Ctrl+Shift+P"));
  StateHandle<bool> group = use_state(true);
  Str parts[8];
  u32 n = 0;
  Str all = keys.get().str();
  for (usize start = 0, i = 0; i <= all.len() && n < IW_COUNT(parts); i++)
    if (i == all.len() || all.ptr[i] == '+') {
      if (i > start) parts[n++] = Str(all.ptr + start, i - start);
      start = i + 1;
    }
  Node* list = repeat(n, [&](u32 i) {
    return fragment(i && group.get() ? txt("text-xs text-muted-foreground", "+") : nullptr, Kbd({}, parts[i]))->key(i);
  });
  Node* preview = div("", group.get() ? KbdGroup({}, list) : div("flex items-center gap-2", list))->test_id("story-kbd");
  Node* controls = fragment(TextControl("keys (split on +)", "story-kbd-keys", keys),
                               SwitchControl("group", "story-kbd-group", group));
  return story("Kbd", preview, controls,
               group.get() ? Str("KbdGroup({}, Kbd({}, \"Ctrl\"), \"+\", Kbd({}, \"P\"))") : Str("Kbd({}, \"Ctrl\")"));
}

inline Node* LabelStory() {
  StateHandle<String> text = use_state(String("Accept terms and conditions"));
  StateHandle<bool> disabled = use_state(false);
  Node* preview = div("flex items-center gap-3", Checkbox({.disabled = disabled.get(), .id = "story-label-terms"}),
                         Label({.for_id = "story-label-terms"}, text.get().str()))
                      ->test_id("story-label");
  Node* controls = fragment(TextControl("text", "story-label-text", text),
                               SwitchControl("control disabled (peer-disabled dims it)", "story-label-disabled", disabled));
  return story("Label", preview, controls,
               fmt("Label({.for_id = \"terms\"}, \"%s\")  // a press focuses or toggles #terms", text.get().c_str()));
}

inline Node* ProgressStory() {
  StateHandle<f32> value = use_state(60.0f);
  StateHandle<bool> indeterminate = use_state(false);
  Node* preview = div("w-[60%]", Progress({.value = value.get(), .indeterminate = indeterminate.get()}))->test_id("story-progress");
  Node* controls = fragment(StepperControl<{0, 100, 10}>("value", value, fmt("%.0f%%", (f64)value.get())),
                               SwitchControl("indeterminate", "story-progress-indeterminate", indeterminate));
  return story("Progress", preview, controls,
               indeterminate.get() ? Str("Progress({.indeterminate = true, .classes = \"w-[60%]\"})")
                                   : fmt("Progress({.value = %.0f, .classes = \"w-[60%%]\"})", (f64)value.get()));
}

inline Node* ShimmerStory() {
  StateHandle<String> text = use_state(String("Thinking about your question..."));
  StateHandle<f32> duration = use_state(2.0f);
  StateHandle<f32> spread = use_state(2.0f);
  Node* preview = div("", Shimmer({.text = text.get().str(), .duration_s = duration.get(), .spread = spread.get(), .classes = "text-lg"}))
                      ->test_id("story-shimmer");
  Node* controls = fragment(TextControl("text", "story-shimmer-text", text),
                               StepperControl<{0.5f, 6, 0.5f}>("duration", duration, fmt("%.1f s", (f64)duration.get())),
                               StepperControl<{0, 8, 1}>("spread", spread, fmt("%.0f px", (f64)spread.get())));
  return story("Shimmer", preview, controls,
               fmt("Shimmer({.text = \"%s\", .duration_s = %.1f, .spread = %.0f})", text.get().c_str(), (f64)duration.get(),
                      (f64)spread.get()));
}

constexpr Str kTraceStatusNames[] = {"none", "running", "error", "pending"};
constexpr Str kTraceStatusCode[] = {"None", "Running", "Error", "Pending"};

inline Node* TraceStory() {
  StateHandle<TraceStatus> status = use_state(TraceStatus::Running);
  StateHandle<bool> open = use_state(true);
  StateHandle<String> title = use_state(String("Ran git diff --stat HEAD~1"));
  TraceStatus s = status.get();
  Node* glyph = s == TraceStatus::Running ? icon("animate-spin", icons::LoaderCircle)
              : s == TraceStatus::Error   ? icon("", icons::CircleAlert)
                                          : icon("", icons::Terminal);
  Node* preview = div("w-full max-w-md",
                         Trace({}, TraceLine({.status = s}, TraceIcon({}, glyph), TraceTitle({}, "Thinking")),
                               TraceCollapsible({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); }},
                                                TraceCollapsibleTrigger({}, TraceLine({}, TraceIcon({}, icon("", icons::Terminal)),
                                                                                          TraceTitle({}, title.get().str()))),
                                                TraceCollapsibleContent({}, el(Tag::Pre, "rounded-md bg-muted p-3 text-xs",
                                                                                      " package.json | 2 +-\n 1 file changed")))))
                      ->test_id("story-trace");
  Node* controls = fragment(OptionsControl("status", kTraceStatusNames, status), SwitchControl("open", "story-trace-open", open),
                               TextControl("step title", "story-trace-title", title));
  Str sc = kTraceStatusCode[(u32)s];
  return story("Trace", preview, controls,
               fmt("Trace({}, TraceLine({.status = TraceStatus::%.*s}, ...), "
                      "TraceCollapsible({.open = %s, .on_open_change = ...}, ...))",
                      (int)sc.len(), sc.ptr, story_flag(open.get())));
}

constexpr Str kCodeFileNames[] = {"python", "typescript", "both"};

inline Node* CodeBlockStory() {
  static constexpr u32 focus[] = {2};
  static constexpr CodeFile files[] = {
      {"greet.py", syntax::Lang::Python, "def greet(name):\n    return f'Hello, {name}'", {focus, 1}},
      {"greet.ts", syntax::Lang::TypeScript, "export function greet(name: string) {\n  return 'Hello, ' + name;\n}", {focus, 1}}};
  StateHandle<u32> which = use_state(0u);
  StateHandle<bool> numbers = use_state(true);
  StateHandle<String> title = use_state(String());
  Slice<const CodeFile> shown = which.get() == 2 ? Slice<const CodeFile>(files, 2) : Slice<const CodeFile>(files + which.get(), 1);
  Node* preview = div("w-full max-w-md", CodeBlock({.files = shown, .title = title.get().str(), .numbers = numbers.get()}))
                      ->test_id("story-code-block");
  Node* controls = fragment(OptionsControl("files", kCodeFileNames, which),
                               SwitchControl("line numbers", "story-code-numbers", numbers),
                               TextControl("title", "story-code-title", title, "greet"));
  return story("Code Block", preview, controls,
               fmt("CodeBlock({.files = {files, %u}, .title = \"%s\", .numbers = %s})", (u32)shown.len,
                      title.get().c_str(), story_flag(numbers.get())));
}

inline Node* TitleBarStory() {
  StateHandle<String> title = use_state(String("inkwell playground"));
  StateHandle<bool> active = use_state(true);
  StateHandle<bool> maximized = use_state(false);
  StateHandle<bool> win10 = use_state(false);
  platform::WindowFrame f = gallery::preview_frame(active.get(), maximized.get(), win10.get());
  // The bar's look without being one (no window areas), as the gallery's previews.
  Node* preview = div(components::detail::merge(kTitleBar, "w-full max-w-xl rounded-md border"), icon(kTitleBarIcon, icons::Layers),
                         txt(kTitleBarTitle, title.get().str()), TitleBarButtons(f, {.interactive = false}))
                      ->data("active", active.get() ? Str("true") : Str("false"))
                      ->test_id("story-titlebar");
  Node* controls = fragment(TextControl("title", "story-titlebar-title", title),
                               SwitchControl("window active", "story-titlebar-active", active),
                               SwitchControl("maximized", "story-titlebar-maximized", maximized),
                               SwitchControl("Windows 10 buttons", "story-titlebar-win10", win10));
  return story("Title Bar", preview, controls,
               fmt("TitleBar({.title = \"%s\", .icon = icons::Layers})  // the window's own bar", title.get().c_str()));
}

constexpr Str kChartKindNames[] = {"area", "bar", "line", "pie", "radar", "radial"};
constexpr Str kChartKindCode[] = {"CartesianKind::Area", "CartesianKind::Bar", "CartesianKind::Line",
                                  "PolarKind::Pie",      "PolarKind::Radar",   "PolarKind::Radial"};

inline Node* ChartsStory() {
  static constexpr f32 desktop[] = {186, 305, 237, 73, 209, 214};
  static constexpr f32 mobile[] = {80, 200, 120, 190, 130, 140};
  static constexpr Str months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun"};
  static const ChartSeries series[] = {{"Desktop", {desktop, 6}, "var(--chart-1)"}, {"Mobile", {mobile, 6}, "var(--chart-2)"}};
  StateHandle<u32> kind = use_state(1u);
  StateHandle<bool> two = use_state(true);
  StateHandle<bool> step = use_state(false);
  StateHandle<bool> horizontal = use_state(false);
  StateHandle<f32> inner = use_state(0.0f);
  u32 k = kind.get();
  bool polar = k >= 3;
  // Pie and radial charts show one series (a sector or ring per sample).
  u32 count = two.get() && k != 3 && k != 5 ? 2 : 1;
  Node* chart = polar ? PolarChart({.series = {series, count}, .labels = {months, 6}, .kind = (PolarKind)(k - 3),
                                        .inner_radius = inner.get(), .classes = "h-[240px] w-[320px]"})
                      : CartesianChart({.series = {series, count}, .labels = {months, 6}, .kind = (CartesianKind)k,
                                            .curve = step.get() ? ChartCurve::Step : ChartCurve::Linear,
                                            .horizontal = horizontal.get(), .classes = "h-[240px] w-[360px]"});
  Node* preview = div("", chart)->test_id("story-chart");
  Node* controls = fragment(OptionsControl("kind", kChartKindNames, kind), SwitchControl("two series", "story-chart-two", two),
                               polar ? nullptr : SwitchControl("step", "story-chart-step", step),
                               polar ? nullptr : SwitchControl("horizontal", "story-chart-horizontal", horizontal),
                               polar ? StepperControl<{0, 0.8f, 0.2f}>("inner radius", inner, fmt("%.1f", (f64)inner.get())) : nullptr);
  Str kc = kChartKindCode[k];
  return story("Charts", preview, controls,
               fmt("%s({.series = {series, %u}, .labels = {months, 6}, .kind = %.*s%s})", polar ? "PolarChart" : "CartesianChart",
                      count, (int)kc.len(), kc.ptr, polar ? (inner.get() > 0 ? ", .inner_radius = r" : "") : step.get() ? ", .curve = ChartCurve::Step" : ""));
}

constexpr Str kCarouselWidthNames[] = {"w-48", "w-64", "w-80"};

inline Node* CarouselStory() {
  static constexpr Str names[] = {"Dawn", "Midday", "Dusk", "Night", "Storm", "Fog", "Snow", "Rain"};
  StateHandle<f32> count = use_state(3.0f);
  StateHandle<u32> width = use_state(1u);
  u32 n = (u32)count.get();
  Node* preview = div("", Carousel({.count = n, .label = "Sky studies", .classes = kCarouselWidthNames[width.get()]}, [&](u32 i) {
                    return div("flex h-40 items-center justify-center rounded-lg border bg-muted", txt("text-2xl font-semibold", names[i]));
                  })->key(n))
                      ->test_id("story-carousel");
  Node* controls = fragment(StepperControl<{1, 8, 1}>("slides", count, fmt("%u", n)),
                               OptionsControl("width", kCarouselWidthNames, width));
  Str w = kCarouselWidthNames[width.get()];
  return story("Carousel", preview, controls,
               fmt("Carousel({.count = %u, .label = \"Sky studies\", .classes = \"%.*s\"}, [&](u32 i) { return slide(i); })", n,
                      (int)w.len(), w.ptr));
}

inline Node* MessageScrollerStory() {
  StateHandle<f32> count = use_state(40.0f);
  StateHandle<bool> alternate = use_state(true);
  VirtualListHandle list = use_virtual_list();
  u32 n = (u32)count.get();
  bool alt = alternate.get();
  Node* preview = div("w-full max-w-md",
                         MessageScroller({.count = n,
                                              .row = [alt](u32 i) {
                                                bool end = alt && i % 2;
                                                return Message({.align = end ? MessageAlign::End : MessageAlign::Start, .classes = "p-2"},
                                                               MessageContent({}, Bubble({.variant = end ? BubbleVariant::Default : BubbleVariant::Muted},
                                                                                             BubbleContent({}, fmt("Message %u", i + 1)))));
                                              },
                                              .version = alt ? 1u : 0u,
                                              .classes = "h-64 rounded-md border",
                                              .handle = list,
                                              .aria_label = "Conversation"}))
                      ->test_id("story-message-scroller");
  Node* controls = fragment(StepperControl<{0, 500, 20}>("messages", count, fmt("%u", n)),
                               SwitchControl("alternate sides", "story-scroller-alternate", alternate),
                               Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm,
                                           .on_click = [list] { list.scroll_to_index(0, ScrollAlign::Start); }},
                                      "Scroll to the first"));
  return story("Message Scroller", preview, controls,
               fmt("MessageScroller({.count = %u, .row = row, .classes = \"h-64 rounded-md border\", .handle = use_virtual_list()})", n));
}

struct StoryInvoice {
  Str id, status, amount;
};
constexpr StoryInvoice kStoryInvoices[] = {{"INV001", "Paid", "$250.00"},    {"INV002", "Pending", "$150.00"},
                                           {"INV003", "Unpaid", "$350.00"},  {"INV004", "Paid", "$450.00"},
                                           {"INV005", "Paid", "$550.00"}};

inline Node* TableStory() {
  StateHandle<f32> rows = use_state(3.0f);
  StateHandle<bool> caption = use_state(true);
  u32 n = (u32)rows.get();
  Node* preview =
      div("w-full max-w-md",
             Table({}, caption.get() ? TableCaption({}, "Recent invoices.") : nullptr,
                   TableHeader({}, TableRow({}, TableHead({}, "Invoice"), TableHead({}, "Status"),
                                                TableHead({.classes = "text-right"}, "Amount"))),
                   TableBody({}, repeat(n, [&](u32 i) {
                               const StoryInvoice& inv = kStoryInvoices[i];
                               return TableRow({}, TableCell({.classes = "font-medium"}, inv.id),
                                               TableCell({}, inv.status),
                                               TableCell({.classes = "text-right"}, inv.amount))
                                   ->key(i);
                             }))))
          ->test_id("story-table");
  Node* controls = fragment(StepperControl<{1, 5, 1}>("rows", rows, fmt("%u", n)),
                               SwitchControl("caption", "story-table-caption", caption));
  return story("Table", preview, controls,
               fmt("Table({}, %sTableHeader({}, head), TableBody({}, rows))  // %u rows",
                      caption.get() ? "TableCaption({}, \"Recent invoices.\"), " : "", n));
}

constexpr DataTableColumn kStoryInvoiceColumns[] = {
    {.title = "Invoice", .width = 120, .sortable = true, .hideable = false, .cell_classes = "font-medium"},
    {.title = "Status", .width = 120, .sortable = true},
    {.title = "Amount", .width = 120, .sortable = true, .align_end = true},
};

inline Str story_invoice_field(u32 item, u32 column) {
  const StoryInvoice& inv = kStoryInvoices[item];
  return column == 0 ? inv.id : column == 1 ? inv.status : inv.amount;
}

inline Node* DataTableStory() {
  StateHandle<bool> loading = use_state(false);
  StateHandle<bool> selectable = use_state(true);
  DataTableHandle table =
      use_data_table({.columns = Slice<const DataTableColumn>(kStoryInvoiceColumns, IW_COUNT(kStoryInvoiceColumns)),
                          .count = (u32)IW_COUNT(kStoryInvoices),
                          .compare = [](u32 a, u32 b, u32 c) {
                            Str x = story_invoice_field(a, c), y = story_invoice_field(b, c);
                            for (usize i = 0; i < x.len() && i < y.len(); i++)
                              if (x[i] != y[i]) return (u8)x[i] < (u8)y[i] ? -1 : 1;
                            return x.len() < y.len() ? -1 : x.len() > y.len() ? 1 : 0;
                          },
                          .selectable = selectable.get()});
  Node* preview = div("w-full max-w-md",
                         DataTable({.table = table,
                                        .cell = [](u32 item, u32 column) { return txt("", story_invoice_field(item, column)); },
                                        .loading = loading.get(),
                                        .classes = "h-[240px] rounded-md border",
                                        .aria_label = "Invoices"}))
                      ->test_id("story-data-table");
  Node* controls = fragment(SwitchControl("loading", "story-data-table-loading", loading),
                               SwitchControl("selectable", "story-data-table-selectable", selectable));
  return story("Data Table", preview, controls,
               fmt("DataTable({.table = use_data_table({.columns = columns, .count = %u, .compare = compare%s}), "
                      ".cell = cell%s, .aria_label = \"Invoices\"})",
                      (u32)IW_COUNT(kStoryInvoices), selectable.get() ? "" : ", .selectable = false",
                      loading.get() ? ", .loading = true" : ""));
}

constexpr Str kSidebarSideNames[] = {"left", "right"};
constexpr Str kSidebarVariantNames[] = {"sidebar", "floating", "inset"};
constexpr Str kSidebarVariantCode[] = {"Sidebar", "Floating", "Inset"};
constexpr Str kSidebarCollapsibleNames[] = {"offcanvas", "icon", "none"};
constexpr Str kSidebarCollapsibleCode[] = {"Offcanvas", "Icon", "None"};

inline Node* SidebarStory() {
  StateHandle<SidebarSide> side = use_state(SidebarSide::Left);
  StateHandle<SidebarVariant> variant = use_state(SidebarVariant::Sidebar);
  StateHandle<SidebarCollapsible> collapsible = use_state(SidebarCollapsible::Icon);
  StateHandle<bool> open = use_state(true);
  auto entry = [&](IconId ic, Str label, bool active) {
    return SidebarMenuItem({}, SidebarMenuButton({.active = active, .label = label}, icon("", ic), label));
  };
  Node* preview =
      div("w-full",
             SidebarProvider({.open = open.get(), .on_open_change = [open](bool o) { open.set(o); },
                              .classes = "h-64 overflow-hidden rounded-lg border"},
                             components::Sidebar({.side = side.get(), .variant = variant.get(), .collapsible = collapsible.get()},
                                                 SidebarContent({}, SidebarGroup({},
                                                                                     SidebarGroupLabel({}, "Workspace"),
                                                                                     SidebarGroupContent({}, SidebarMenu({}, entry(icons::Inbox, "Inbox", true),
                                                                                                                             entry(icons::Archive, "Archive", false),
                                                                                                                             entry(icons::Settings, "Settings", false))))),
                                                 SidebarRail({})),
                             SidebarInset({.classes = "items-start gap-2 p-3"}, SidebarTrigger({}), txt("text-sm", "Inbox contents")))
                 ->key((u32)side.get() * 9 + (u32)variant.get() * 3 + (u32)collapsible.get()))
          ->test_id("story-sidebar");
  Node* controls = fragment(OptionsControl("side", kSidebarSideNames, side), OptionsControl("variant", kSidebarVariantNames, variant),
                               OptionsControl("collapsible", kSidebarCollapsibleNames, collapsible),
                               SwitchControl("open", "story-sidebar-open", open));
  Str vc = kSidebarVariantCode[(u32)variant.get()], cc = kSidebarCollapsibleCode[(u32)collapsible.get()];
  return story("Sidebar", preview, controls,
               fmt("SidebarProvider({.open = %s, .on_open_change = ...}, Sidebar({.side = SidebarSide::%s, "
                      ".variant = SidebarVariant::%.*s, .collapsible = SidebarCollapsible::%.*s}, ...), SidebarInset(...))",
                      story_flag(open.get()), side.get() == SidebarSide::Right ? "Right" : "Left", (int)vc.len(), vc.ptr, (int)cc.len(), cc.ptr));
}

inline constexpr Str kDirectionNames[] = {"ltr", "rtl"};

inline Node* DirectionStory() {
  StateHandle<Direction> dir = use_state(Direction::Rtl);
  bool rtl = dir.get() == Direction::Rtl;
  Node* preview =
      DirectionProvider({.direction = dir.get()},
                        div("flex w-80 flex-col gap-3",
                               div("flex items-center gap-2", Badge({}, "1"), Badge({.variant = BadgeVariant::Secondary}, "2"),
                                      Badge({.variant = BadgeVariant::Outline}, "3")),
                               div("rounded-s-md border-s-4 border-primary bg-muted ps-3 py-1 text-sm text-start", "שלום עולם (123)"),
                               Input({.placeholder = "חיפוש...", .id = "story-direction-search"})->aria("label", "חיפוש"))
                            ->attr("dir", kDirectionNames[(u32)dir.get()])
                            ->test_id("story-direction"));
  Node* controls = fragment(OptionsControl("direction", kDirectionNames, dir));
  return story("Direction", preview, controls,
               fmt("DirectionProvider({.direction = Direction::%s}, div(\"...\", ...)->attr(\"dir\", \"%s\"))", rtl ? "Rtl" : "Ltr",
                      rtl ? "rtl" : "ltr"));
}

}  // namespace playground
