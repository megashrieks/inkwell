#pragma once
// The story index: the story of each component page (by the gallery route's path), the
// playground's own component pages (components without a gallery page), and which page shows each
// header of src/ui/components, so a test can check every component header has a story.
#include "stories_overlays.h"

namespace playground {

struct StoryEntry {
  Str path;
  PageFn story;
};
inline constexpr StoryEntry kStories[] = {
    // Content and data display
    {"alert", AlertStory},
    {"aspect-ratio", AspectRatioStory},
    {"attachment", AttachmentStory},
    {"avatar", AvatarStory},
    {"badge", BadgeStory},
    {"breadcrumb", BreadcrumbStory},
    {"bubble", BubbleStory},
    {"callout", CalloutStory},
    {"card", CardStory},
    {"carousel", CarouselStory},
    {"charts", ChartsStory},
    {"code-block", CodeBlockStory},
    {"empty", EmptyStory},
    {"item", ItemStory},
    {"kbd", KbdStory},
    {"label", LabelStory},
    {"marker", MarkerStory},
    {"message", MessageStory},
    {"message-scroller", MessageScrollerStory},
    {"progress", ProgressStory},
    {"scroll-area", ScrollAreaStory},
    {"separator", SeparatorStory},
    {"shimmer", ShimmerStory},
    {"sidebar", SidebarStory},
    {"table", TableStory},
    {"data-table", DataTableStory},
    {"direction", DirectionStory},
    {"skeleton", SkeletonStory},
    {"spinner", SpinnerStory},
    {"titlebar", TitleBarStory},
    {"trace", TraceStory},
    // Disclosure
    {"accordion", AccordionStory},
    {"collapsible", CollapsibleStory},
    // Inputs
    {"button", ButtonStory},
    {"button-group", ButtonGroupStory},
    {"calendar", CalendarStory},
    {"date-picker", DatePickerStory},
    {"checkbox", CheckboxStory},
    {"field", FieldStory},
    {"form", InputStory},
    {"input", InputStory},
    {"input-group", InputGroupStory},
    {"multi-select", MultiSelectStory},
    {"native-select", NativeSelectStory},
    {"otp-input", OTPInputStory},
    {"pagination", PaginationStory},
    {"questionnaire", QuestionnaireStory},
    {"radio-group", RadioGroupStory},
    {"select", SelectStory},
    {"range-slider", RangeSliderStory},
    {"resizable", ResizableStory},
    {"slider", SliderStory},
    {"switch", SwitchStory},
    {"tabs", TabsStory},
    {"textarea", TextareaStory},
    {"theme-picker", ThemePickerStory},
    {"toggle", ToggleButtonStory},
    {"toggle-group", ToggleGroupStory},
    // Overlays
    {"alert-dialog", AlertDialogStory},
    {"command", CommandStory},
    {"context-menu", ContextMenuStory},
    {"dialog", DialogStory},
    {"dropdown-menu", DropdownMenuStory},
    {"hover-card", HoverCardStory},
    {"menubar", MenubarStory},
    {"navigation-menu", NavigationMenuStory},
    {"overlays", PopoverStory},
    {"popover", PopoverStory},
    {"sheet", SheetStory},
    {"toaster", ToasterStory},
    {"tooltip", TooltipStory},
};

// The second story of a page (form controls: the toggles below the input).
inline PageFn second_story(Str path) { return path == "form" ? ToggleStory : nullptr; }

inline PageFn find_story(Str path) {
  for (const StoryEntry& s : kStories)
    if (s.path == path) return s.story;
  return nullptr;
}

// Component pages the gallery has no page for: the story alone. None at present: Charts, the last
// one, now has a gallery page.
struct ExtraComponent {
  Str path;
  Str title;
  IconId icon;
  Str description;
};
inline constexpr Slice<const ExtraComponent> kExtraComponents = {};

inline const ExtraComponent* find_extra_component(Str path) {
  for (const ExtraComponent& c : kExtraComponents)
    if (c.path == path) return &c;
  return nullptr;
}

// The page (path under /components) showing each header of src/ui/components; a header shown on
// several pages has a row per page. Internal headers (shared parts, the umbrella header) have none.
struct HeaderPage {
  Str header;  // its file name without .h
  Str page;
};
inline constexpr HeaderPage kHeaderPages[] = {
    {"accordion", "accordion"},
    {"accordion", "collapsible"},
    {"alert", "alert"},
    {"aspect_ratio", "aspect-ratio"},
    {"attachment", "attachment"},
    {"avatar", "avatar"},
    {"badge", "badge"},
    {"breadcrumb", "breadcrumb"},
    {"bubble", "bubble"},
    {"button", "button"},
    {"button_group", "button-group"},
    {"calendar", "calendar"},
    {"callout", "callout"},
    {"card", "card"},
    {"carousel", "carousel"},
    {"charts", "charts"},
    {"code_block", "code-block"},
    {"command", "command"},
    {"data_table", "data-table"},
    {"date_picker", "date-picker"},
    {"dialog", "dialog"},
    {"dialog", "alert-dialog"},
    {"dialog", "sheet"},
    {"direction", "direction"},
    {"empty", "empty"},
    {"feedback", "spinner"},
    {"feedback", "skeleton"},
    {"field", "field"},
    {"form", "checkbox"},
    {"form", "switch"},
    {"hover_card", "hover-card"},
    {"input", "input"},
    {"input", "form"},
    {"input_group", "input-group"},
    {"item", "item"},
    {"kbd", "kbd"},
    {"label", "label"},
    {"layout", "separator"},
    {"layout", "scroll-area"},
    {"marker", "marker"},
    {"menu", "dropdown-menu"},
    {"menu", "context-menu"},
    {"menubar", "menubar"},
    {"message", "message"},
    {"message_scroller", "message-scroller"},
    {"multi_select", "multi-select"},
    {"native_select", "native-select"},
    {"navigation_menu", "navigation-menu"},
    {"otp_input", "otp-input"},
    {"pagination", "pagination"},
    {"popover", "popover"},
    {"progress", "progress"},
    {"questionnaire", "questionnaire"},
    {"radio_group", "radio-group"},
    {"select", "select"},
    {"range_slider", "range-slider"},
    {"resizable", "resizable"},
    {"shimmer", "shimmer"},
    {"sidebar", "sidebar"},
    {"slider", "slider"},
    {"table", "table"},
    {"tabs", "tabs"},
    {"textarea", "textarea"},
    {"theme_picker", "theme-picker"},
    {"titlebar", "titlebar"},
    {"toaster", "toaster"},
    {"toggle", "toggle"},
    {"toggle_group", "toggle-group"},
    {"tooltip", "tooltip"},
    {"trace", "trace"},
};
inline constexpr Str kInternalHeaders[] = {"common", "components", "numeric_attr", "overlay_parts", "roving_focus"};

}  // namespace playground
