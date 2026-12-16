#pragma once
// The gallery's pages as routes (ui/router.h). The app shell (gallery.cpp) holds the history
// buttons, the sidebar of links and the page area, where the matched route's page shows; back and
// forward also follow Alt+Left / Alt+Right and the mouse's back and forward buttons. The overview
// links to each component page.
#include "anim_demo.h"
#include "badge_demo.h"
#include "bubble_demo.h"
#include "button_demo.h"
#include "callout_demo.h"
#include "card_demo.h"
#include "charts_demo.h"
#include "code_block_demo.h"
#include "command_page.h"
#include "theme_picker_page.h"
#include "combobox_page.h"
#include "dialog_demo.h"
#include "direction_demo.h"
#include "ui/components/detail/drawer.h"
#include "field_demo.h"
#include "form_demo.h"
#include "gesture_demo.h"
#include "input_demo.h"
#include "input_group_demo.h"
#include "otp_input_demo.h"
#include "kbd_demo.h"
#include "label_demo.h"
#include "images_demo.h"
#include "list_demo.h"
#include "marker_demo.h"
#include "message_demo.h"
#include "message_scroller_demo.h"
#include "native_select_demo.h"
#include "select_demo.h"
#include "multi_select_demo.h"
#include "overlay_demo.h"
#include "popover_demo.h"
#include "dropdown_menu_demo.h"
#include "menubar_demo.h"
#include "context_menu_demo.h"
#include "date_picker_demo.h"
#include "controls_pages.h"
#include "progress_demo.h"
#include "shimmer_demo.h"
#include "toaster_demo.h"
#include "titlebar_demo.h"
#include "tooltip_demo.h"
#include "trace_demo.h"
#include "breadcrumb_demo.h"
#include "pagination_demo.h"
#include "navigation_menu_demo.h"
#include "ui/router.h"
#include "table_demo.h"
#include "virtual_list_demo.h"
#include "calendar_demo.h"
#include "avatar_demo.h"
#include "aspect_ratio_demo.h"
#include "attachment_demo.h"
#include "typography_demo.h"
#include "carousel_demo.h"
#include "sidebar_demo.h"
#include "slider_demo.h"
#include "range_slider_demo.h"
#include "resizable_demo.h"
#include "questionnaire_demo.h"

namespace gallery {

inline Node* button_section() { return section("Button", "Six variants in every size, with icons.", component(ButtonDemo)); }
inline Node* overlay_section() {
  return section("Popover, Tooltip, Dialog, Dropdown Menu",
                 "Overlays in the top layer: anchored to their trigger, dismissed with Escape or a press outside, "
                 "a modal dialog trapping the focus over a backdrop, a menu driven by the keyboard.",
                 component(OverlayDemo));
}
inline Node* badge_section() { return section("Badge", "Labels for status and counts.", component(BadgeDemo)); }
inline Node* card_section() { return section("Card", "Header with an action, content and footer.", component(CardDemo)); }
inline Node* form_section() {
  return section("Input, Label, Checkbox, Switch", "Form controls with labels, disabled and invalid states.",
                 component(FormDemo));
}
inline Node* separator_section() { return section("Separator", "Horizontal and vertical rules.", component(SeparatorDemo)); }
inline Node* textarea_section() {
  return section("Textarea", "Multi-line fields that grow with their text.", component(TextareaDemo));
}
inline Node* signup_section() {
  return section("Form", "Validated on submit: errors under the fields, a password you can show, a character count.",
                 component(SignUpForm));
}
inline Node* scroll_area_section() { return section("Scroll Area", "200 rows in a scroll container.", component(ListDemo)); }
inline Node* scrollbar_markers_section() {
  return section("Scrollbar Markers", "Warnings and errors marked on the track: press one to jump to its line. The thumb is painted by the list.",
                 component(MarkedLogDemo));
}
inline Node* accordion_section() {
  return section("Accordion", "One item open at a time: its content grows and shrinks with its height.",
                 component(AccordionDemo));
}
inline Node* collapsible_section() {
  return section("Collapsible", "Content that opens and closes with the collapsible keyframes.", component(CollapsibleDemo));
}
inline Node* spinner_section() {
  return section("Spinner", "A spinning Loader2 in every size, in buttons and in badges.", component(SpinnerDemo));
}
inline Node* skeleton_section() { return section("Skeleton", "Pulsing placeholders.", component(SkeletonDemo)); }
inline Node* titlebar_section() {
  return section("Title Bar", "The window's title bar, drawn by the app: drag it, double click it, switch back to the system's.",
                 component(TitleBarDemo));
}
inline Node* motion_section() {
  return section("Motion", "Keyframes, a notification that enters and leaves, and hover transitions.",
                 component(MotionDemo));
}
inline Node* label_section() {
  return section("Label", "Renders an accessible label associated with controls.", component(LabelExamples));
}
inline Node* kbd_section() {
  return section("Kbd", "Used to display textual user input from keyboard.", component(KbdExamples));
}
inline Node* field_section() {
  return section("Field", "Combine labels, controls, and help text to compose accessible form fields and grouped inputs.",
                 component(FieldExamples));
}
inline Node* native_select_section() {
  return section("Native Select", "A styled native HTML select element with consistent design system integration.",
                 component(NativeSelectExamples));
}
inline Node* input_section() {
  return section("Input", "Text inputs for forms, validation states, and inline actions.", component(InputExamples));
}
inline Node* otp_input_section() {
  return section("OTP input", "One-time password input with slots, grouping, and pattern filters.", component(OTPInputExamples));
}
inline Node* message_section() {
  return section("Message", "Conversation rows with avatars, headers, footers, and actions.", component(MessageExamples));
}
inline Node* bubble_section() {
  return section("Bubble", "Chat bubble surface variants, alignment, reactions, and collapsible content.", component(BubbleExamples));
}
inline Node* marker_section() {
  return section("Marker", "Inline status markers, separators, and bordered timeline rows.", component(MarkerExamples));
}
inline Node* trace_section() {
  return section("Trace", "Agent step lines with status, descriptions, links, and collapsible detail.", component(TraceExamples));
}
inline Node* input_group_section() {
  return section("Input Group", "Add icons, text, buttons and keyboard hints to a text control.", component(InputGroupExamples));
}

inline Node* dialog_section() {
  return section("Dialog", "A window over the page: the page behind is inert until it closes.", component(DialogExamples));
}
inline Node* alert_dialog_section() {
  return section("Alert Dialog", "A modal dialog that interrupts with important content and expects a response.",
                 component(AlertDialogExamples));
}
inline Node* popover_section() {
  return section("Popover", "Rich content in a portal, anchored to its trigger.", component(PopoverExamples));
}
inline Node* dropdown_menu_section() {
  return section("Dropdown Menu", "A menu of actions or options opened from a button.", component(DropdownMenuExamples));
}
inline Node* context_menu_section() {
  return section("Context Menu", "A menu of actions at the pointer, opened with a right click or the Menu key.",
                 component(ContextMenuExamples));
}
inline Node* tooltip_section() {
  return section("Tooltip", "A popup describing an element on hover or keyboard focus.", component(TooltipExamples));
}
inline Node* hover_card_section() {
  return section("Hover Card", "A preview of what a link leads to, for pointer users.", component(HoverCardExamples));
}
inline Node* sheet_section() {
  return section("Sheet", "A dialog sliding in from a side of the window.", component(SheetExamples));
}

inline Node* OverviewPage();
inline Node* DrawerPage() {
  return page(section("Drawer", "Drag the grip down to dismiss the panel.",
      Dialog({},
             DialogTrigger({}, Button({}, "Open drawer")),
             component(iw::ui::components::detail::DrawerContent, DialogContentProps{},
                  dialog_title("Details"), dialog_description("Drag the grip or use Close to return.")))));
}
inline Node* ButtonPage() { return page(button_section()); }
inline Node* ImagesPage() {
  return page(section("Images", "One progressive JPEG shared across five fits. Try an invalid source to see the error state.",
                          component(ImagesDemo)));
}
inline Node* OverlaysPage() { return page(overlay_section()); }
inline Node* BadgePage() { return page(badge_section()); }
inline Node* CalloutPage() {
  return page(section("Callout",
                          "Dashed-border callout blocks with a dashed colored start accent for info, warning, tip/success, and danger/error notes.",
                          component(CalloutExamples)));
}
inline Node* CardPage() { return page(card_section()); }
inline Node* FormPage() { return page(form_section()); }
inline Node* TextareaPage() { return page(textarea_section()); }
inline Node* SignUpPage() { return page(signup_section()); }
inline Node* SeparatorPage() { return page(separator_section()); }
inline Node* ScrollAreaPage() {
  return page(section("Scroll Area", "Size the outer box and let its content overflow. Hover to reveal the "
                      "thumb, drag it, or focus the viewport and scroll with the arrow keys.", component(ScrollAreaExamples)),
              scrollbar_markers_section(),
              section("Scroll Snap", "Slides that scrolling comes to rest on: scroll a notch, press an arrow key, "
                      "drag or fling, and it ends on a slide.", component(SnapCarouselDemo)));
}
inline Node* AccordionPage() { return page(accordion_section()); }
inline Node* CollapsiblePage() { return page(collapsible_section()); }
inline Node* SpinnerPage() { return page(spinner_section()); }
inline Node* SkeletonPage() { return page(skeleton_section()); }
inline Node* MotionPage() { return page(motion_section()); }
inline Node* LabelPage() { return page(label_section()); }
inline Node* KbdPage() { return page(kbd_section()); }
inline Node* FieldPage() { return page(field_section()); }
inline Node* NativeSelectPage() { return page(native_select_section()); }
inline Node* InputPage() { return page(input_section()); }
inline Node* OTPInputPage() { return page(otp_input_section()); }
inline Node* MessagePage() { return page(message_section()); }
inline Node* BubblePage() { return page(bubble_section()); }
inline Node* MarkerPage() { return page(marker_section()); }
inline Node* TracePage() { return page(trace_section()); }
inline Node* InputGroupPage() { return page(input_group_section()); }
inline Node* VirtualListPage() {
  return page(section("Virtual list",
                      "100,000 rows: only those near the viewport exist. Click, Shift and Ctrl (Cmd) select, the arrows, "
                      "Page Up, Page Down, Home and End move, typing a name jumps to it.",
                      component(FilesDemo)),
              section("Chat", "Messages of measured heights; the list stays at its end while new ones arrive.",
                      component(ChatDemo)),
              section("Sticky headers", "2,106 contacts: the header of the group at the top stays pinned.",
                      component(ContactsDemo)));
}
inline Node* TablePage() {
  return page(section("Table", "A responsive table component.", component(TableExamples)));
}
inline Node* DataTablePage() {
  return page(section("Data table",
                      "Filter 10,000 payments by email. Select rows and sort a column, Shift+click another to add a "
                      "sort level: selection follows the payments. Use Table options to show or hide columns or "
                      "clear the selection.",
                      component(DataTableDemo)),
              section("States", "Rows sorted by comparison, skeleton rows while loading, and the empty state.",
                      component(DataTableStatesDemo)),
              section("App-owned selection",
                      "The app keeps the marks and draws them with row_state; the email column fills the width.",
                      component(MarkedTableDemo)));}
inline Node* TitleBarPage() { return page(titlebar_section()); }
inline Node* GesturesPage() {
  return page(section("Gestures",
                          "Drags with a start threshold and pointer capture: a carousel that snaps to the slide a fling "
                          "lands on, a card swiped away, panes resized from a handle.",
                          component(GestureDemo)));
}
inline Node* ToasterPage() {
  return page(section("Toaster", "Toasts stacked in a corner of the window: hover the stack to expand it, swipe a toast away.", component(ToasterDemo)),
              section("Types", "Default, success, info, warning, error, and a loading toast a promise resolves.",
                      component(ToasterTypes)));
}
inline Node* ProgressPage() {
  return page(section("Progress", "An indicator showing the completion progress of a task.", component(ProgressDemo)));
}
inline Node* ChartsPage() {
  return page(section("Charts", "Cartesian and polar charts with tooltips and legends.", component(ChartsDemo)));
}
inline Node* ShimmerPage() {
  return page(section("Shimmer", "Text with a band of light sweeping across it, for loading and thinking states.", component(ShimmerDemo)),
              section("Duration, spread and size", "A slower sweep, a wider band, larger text.", component(ShimmerVariants)),
              section("Background tiles", "Two images repeat together. Hover the second swatch to move its tile.", component(BackgroundTiles)));
}
inline Node* calendar_page(PageFn examples) {
  return page(section("Calendar", "Select dates, move between months, or choose a range.", component(examples)));
}
inline Node* CalendarPage() { return calendar_page(CalendarExamples); }
inline Node* AvatarPage() {
  return page(section("Avatar", "Pictures, initials, status badges, and groups.", component(AvatarExamples)));
}
inline Node* AspectRatioPage() {
  return page(section("Aspect Ratio", "Keep an image proportional as its container resizes.", component(AspectRatioExamples)));
}
inline Node* CarouselPage() {
  return page(section("Carousel", "Swipe through the sky studies, or use the arrow buttons.", component(CarouselExample)));
}

inline Node* AttachmentPage() {
  return page(section("Attachment", "Show a filename with an optional image preview.", component(AttachmentExamples)));
}

inline Node* SliderPage() {
  return page(section("Slider", "Drag the handle or use the arrow keys to adjust a blend.", component(SliderExamples)));
}
inline Node* DialogPage() { return page(dialog_section()); }
inline Node* AlertDialogPage() { return page(alert_dialog_section()); }
inline Node* SheetPage() { return page(sheet_section()); }
inline Node* PopoverPage() { return page(popover_section()); }
inline Node* DropdownMenuPage() { return page(dropdown_menu_section()); }
inline Node* SelectPage() {
  return page(section("Select", "Choose a fruit from a grouped list.", component(SelectExamples)));
}
inline Node* MenubarPage() {
  return page(section("Menubar", "Press Alt or F10 to focus the menus. Use the arrow keys to navigate.", component(MenubarExample)));
}
inline Node* DirectionPage() {
  return page(section("Direction", "Switch the components between right to left and left to right.", component(DirectionExamples)));
}
inline Node* ContextMenuPage() { return page(context_menu_section()); }
inline Node* TooltipPage() { return page(tooltip_section()); }
inline Node* HoverCardPage() { return page(hover_card_section()); }

inline Node* RangeSliderPage() {
  return page(section("Range Slider", "Drag either endpoint or use the keyboard to narrow an interval.", component(RangeSliderExamples)));
}

inline Node* ResizablePage() {
  return page(section("Resizable", "Drag a divider or focus it and use the arrow keys to resize adjacent panels.",
                          component(ResizableExamples)));
}

inline Node* QuestionnairePage() {
  return page(section("Questionnaire", "Choose the preview settings, then submit both answers.", component(QuestionnaireDemo)));
}
// Pages of the navigation components (breadcrumb_demo.h...): several demos each.
inline Node* BreadcrumbsPage() { return page(component(BreadcrumbSections)); }
inline Node* PaginationsPage() { return page(component(PaginationSections)); }
inline Node* NavigationMenusPage() { return page(component(NavigationMenuSections)); }

inline Node* NotFoundPage() {
  Str path = use_location().path;
  return page(div("flex flex-col items-start gap-3", icon("size-8 text-muted-foreground", icons::CircleHelp),
                         el(Tag::H2, "text-xl font-semibold tracking-tight", "Nothing here"),
                         el(Tag::P, "text-sm text-muted-foreground", fmt("No section at %.*s.", (int)path.len(), path.ptr)),
                         Link({.to = "/", .classes = button_classes(ButtonVariant::Outline, ButtonSize::Sm)},
                              "All components")));
}

namespace routes {
inline constexpr Route Overview = {.index = true, .component = OverviewPage, .title = "All components"};
inline constexpr Route Buttons = {.path = "button", .component = ButtonPage, .title = "Button"};
inline constexpr Route Overlays = {.path = "overlays", .component = OverlaysPage, .title = "Overlays"};
inline constexpr Route Badges = {.path = "badge", .component = BadgePage, .title = "Badge"};
inline constexpr Route Cards = {.path = "card", .component = CardPage, .title = "Card"};
inline constexpr Route Forms = {.path = "form", .component = FormPage, .title = "Form controls"};
inline constexpr Route Textareas = {.path = "textarea", .component = TextareaPage, .title = "Textarea"};
inline constexpr Route SignUp = {.path = "sign-up", .component = SignUpPage, .title = "Validated form"};
inline constexpr Route Separators = {.path = "separator", .component = SeparatorPage, .title = "Separator"};
inline constexpr Route ScrollAreas = {.path = "scroll-area", .component = ScrollAreaPage, .title = "Scroll Area"};
inline constexpr Route Accordions = {.path = "accordion", .component = AccordionPage, .title = "Accordion"};
inline constexpr Route Collapsibles = {.path = "collapsible", .component = CollapsiblePage, .title = "Collapsible"};
inline constexpr Route Spinners = {.path = "spinner", .component = SpinnerPage, .title = "Spinner"};
inline constexpr Route Skeletons = {.path = "skeleton", .component = SkeletonPage, .title = "Skeleton"};
inline constexpr Route Motion = {.path = "motion", .component = MotionPage, .title = "Motion"};
inline constexpr Route VirtualLists = {.path = "virtual-list", .component = VirtualListPage, .title = "Virtual list"};
inline constexpr Route Tables = {.path = "table", .component = TablePage, .title = "Table"};
inline constexpr Route DataTables = {.path = "data-table", .component = DataTablePage, .title = "Data table"};
inline constexpr Route TitleBars = {.path = "titlebar", .component = TitleBarPage, .title = "Title Bar"};
inline constexpr Route Labels = {.path = "label", .component = LabelPage, .title = "Label"};
inline constexpr Route Kbds = {.path = "kbd", .component = KbdPage, .title = "Kbd"};
inline constexpr Route Fields = {.path = "field", .component = FieldPage, .title = "Field"};
inline constexpr Route NativeSelects = {.path = "native-select", .component = NativeSelectPage, .title = "Native Select"};
inline constexpr Route Inputs = {.path = "input", .component = InputPage, .title = "Input"};
inline constexpr Route OTPInputs = {.path = "otp-input", .component = OTPInputPage, .title = "OTP input"};
inline constexpr Route Messages = {.path = "message", .component = MessagePage, .title = "Message"};
inline constexpr Route Bubbles = {.path = "bubble", .component = BubblePage, .title = "Bubble"};
inline constexpr Route Markers = {.path = "marker", .component = MarkerPage, .title = "Marker"};
inline constexpr Route Traces = {.path = "trace", .component = TracePage, .title = "Trace"};
inline constexpr Route InputGroups = {.path = "input-group", .component = InputGroupPage, .title = "Input Group"};
inline constexpr Route Images = {.path = "images", .component = ImagesPage, .title = "Images"};
inline constexpr Route Gestures = {.path = "gestures", .component = GesturesPage, .title = "Gestures"};
inline constexpr Route Toasters = {.path = "toaster", .component = ToasterPage, .title = "Toaster"};
inline constexpr Route Progresses = {.path = "progress", .component = ProgressPage, .title = "Progress"};
inline constexpr Route Charts = {.path = "charts", .component = ChartsPage, .title = "Charts"};
inline constexpr Route Shimmers = {.path = "shimmer", .component = ShimmerPage, .title = "Shimmer"};
inline constexpr Route Code = {.path = "code-block", .component = CodeBlockPage, .title = "Code Block"};
inline constexpr Route Missing = {.path = "*", .component = NotFoundPage, .title = "Not found"};
inline constexpr Route Checkboxes = {.path = "checkbox", .component = CheckboxPage, .title = "Checkbox"};
inline constexpr Route Switches = {.path = "switch", .component = SwitchPage, .title = "Switch"};
inline constexpr Route RadioGroups = {.path = "radio-group", .component = RadioGroupPage, .title = "Radio Group"};
inline constexpr Route Toggles = {.path = "toggle", .component = TogglePage, .title = "Toggle"};
inline constexpr Route ToggleGroups = {.path = "toggle-group", .component = ToggleGroupPage, .title = "Toggle Group"};
inline constexpr Route Tabs = {.path = "tabs", .component = TabsPage, .title = "Tabs"};
inline constexpr Route ButtonGroups = {.path = "button-group", .component = ButtonGroupPage, .title = "Button Group"};
inline constexpr Route Alerts = {.path = "alert", .component = AlertPage, .title = "Alert"};
inline constexpr Route Callouts = {.path = "callout", .component = CalloutPage, .title = "Callout"};
inline constexpr Route EmptyStates = {.path = "empty", .component = EmptyPage, .title = "Empty"};
inline constexpr Route Items = {.path = "item", .component = ItemPage, .title = "Item"};
inline constexpr Route Calendars = {.path = "calendar", .component = CalendarPage, .title = "Calendar"};
inline constexpr Route Avatars = {.path = "avatar", .component = AvatarPage, .title = "Avatar"};
inline constexpr Route AspectRatios = {.path = "aspect-ratio", .component = AspectRatioPage, .title = "Aspect Ratio"};
inline constexpr Route Attachments = {.path = "attachment", .component = AttachmentPage, .title = "Attachment"};
inline constexpr Route Typography = {.path = "typography", .component = TypographyPage, .title = "Typography"};
inline constexpr Route Carousels = {.path = "carousel", .component = CarouselPage, .title = "Carousel"};
inline constexpr Route Sidebars = {.path = "sidebar", .component = SidebarPage, .title = "Sidebar"};
inline constexpr Route MessageScrollers = {.path = "message-scroller", .component = MessageScrollerPage, .title = "Message Scroller"};
inline constexpr Route Sliders = {.path = "slider", .component = SliderPage, .title = "Slider"};
inline constexpr Route RangeSliders = {.path = "range-slider", .component = RangeSliderPage, .title = "Range Slider"};
inline constexpr Route Resizable = {.path = "resizable", .component = ResizablePage, .title = "Resizable"};
inline constexpr Route Questionnaires = {.path = "questionnaire", .component = QuestionnairePage, .title = "Questionnaire"};
inline constexpr Route Dialogs = {.path = "dialog", .component = DialogPage, .title = "Dialog"};
inline constexpr Route AlertDialogs = {.path = "alert-dialog", .component = AlertDialogPage, .title = "Alert Dialog"};
inline constexpr Route Sheets = {.path = "sheet", .component = SheetPage, .title = "Sheet"};
inline constexpr Route Drawers = {.path = "drawer", .component = DrawerPage, .title = "Drawer"};
inline constexpr Route Popovers = {.path = "popover", .component = PopoverPage, .title = "Popover"};
inline constexpr Route DropdownMenus = {.path = "dropdown-menu", .component = DropdownMenuPage, .title = "Dropdown Menu"};
inline constexpr Route Menubars = {.path = "menubar", .component = MenubarPage, .title = "Menubar"};
inline constexpr Route Tooltips = {.path = "tooltip", .component = TooltipPage, .title = "Tooltip"};
inline constexpr Route HoverCards = {.path = "hover-card", .component = HoverCardPage, .title = "Hover Card"};
inline constexpr Route ContextMenus = {.path = "context-menu", .component = ContextMenuPage, .title = "Context Menu"};
inline constexpr Route Selects = {.path = "select", .component = SelectPage, .title = "Select"};
inline constexpr Route MultiSelects = {.path = "multi-select", .component = MultiSelectPage, .title = "Multi Select"};
inline constexpr Route Directions = {.path = "direction", .component = DirectionPage, .title = "Direction"};
inline constexpr Route DatePickers = {.path = "date-picker", .component = DatePickerPage, .title = "Date Picker"};
inline constexpr Route Breadcrumbs = {.path = "breadcrumb", .component = BreadcrumbsPage, .title = "Breadcrumb"};
inline constexpr Route Paginations = {.path = "pagination", .component = PaginationsPage, .title = "Pagination"};
inline constexpr Route NavigationMenus = {.path = "navigation-menu", .component = NavigationMenusPage, .title = "Navigation Menu"};
inline constexpr Route Commands = {.path = "command", .component = CommandPage, .title = "Command"};
inline constexpr Route Combobox = {.path = "combobox", .component = ComboboxPage, .title = "Combobox"};
inline constexpr Route ThemePickers = {.path = "theme-picker", .component = ThemePickerPage, .title = "Theme Picker"};
inline constexpr const Route* kTable[] = {&Overview,    &Buttons,     &Overlays,   &Badges,       &Cards,
                                          &Forms,       &Textareas,   &SignUp,     &Separators,   &ScrollAreas,
                                          &Accordions,  &Collapsibles, &Spinners,   &Skeletons,    &Motion,
                                          &VirtualLists, &Tables, &DataTables, &TitleBars, &Labels,     &Kbds,         &Fields,
                                          &NativeSelects, &Inputs,      &OTPInputs, &Messages,     &Bubbles,
                                          &Markers,      &Traces,      &InputGroups,
                                          &Checkboxes, &Switches, &RadioGroups, &Toggles, &ToggleGroups,
                                          &Tabs, &ButtonGroups, &Alerts, &Callouts, &EmptyStates, &Items, &Images,
                                          &Gestures, &Toasters, &Progresses, &Charts, &Shimmers, &Code, &Calendars, &Avatars, &AspectRatios,
                                          &Attachments, &Typography, &Carousels, &Sidebars, &MessageScrollers, &Sliders, &RangeSliders,
                                          &Questionnaires, &Dialogs, &AlertDialogs, &Sheets, &Drawers, &Popovers, &DropdownMenus, &Tooltips,
                                          &HoverCards, &ContextMenus, &Selects, &MultiSelects, &DatePickers, &Menubars, &Breadcrumbs, &Paginations, &NavigationMenus,
                                          &Directions, &Commands, &Combobox, &ThemePickers, &Resizable, &Missing};
}  // namespace routes

struct NavItem {
  const Route* route;
  IconId icon;
  Str description;
};
inline constexpr NavItem kNavItems[] = {
    {&routes::Overview, icons::LayoutGrid, "Browse the gallery by component."},
    {&routes::Buttons, icons::MousePointer, "Choose an action, size, or icon."},
    {&routes::Overlays, icons::MessageSquare, "Open a popover, tooltip, dialog, or menu."},
    {&routes::Badges, icons::Tag, "Mark a status or display a count."},
    {&routes::Cards, icons::CreditCard, "Group related content and actions."},
    {&routes::Forms, icons::TextCursorInput, "Combine inputs, labels, and selection controls."},
    {&routes::Textareas, icons::NotebookPen, "Write and edit multi-line text."},
    {&routes::SignUp, icons::UserPlus, "Validate fields and submit a form."},
    {&routes::Separators, icons::SeparatorHorizontal, "Divide content with a horizontal or vertical rule."},
    {&routes::ScrollAreas, icons::List, "Scroll a list inside a bounded viewport."},
    {&routes::Accordions, icons::ChevronDown, "Expand one section at a time."},
    {&routes::Collapsibles, icons::ChevronsUpDown, "Reveal or hide additional content."},
    {&routes::Spinners, icons::LoaderCircle, "Indicate an action in progress."},
    {&routes::Skeletons, icons::Square, "Show placeholders while content loads."},
    {&routes::Motion, icons::Sparkles, "Preview keyframes and hover transitions."},
    {&routes::VirtualLists, icons::ListOrdered, "Browse large collections without mounting every row."},
    {&routes::Tables, icons::Rows2, "Lay out rows and columns with a caption and a footer."},
    {&routes::DataTables, icons::Table, "Sort, filter, select rows, and choose visible columns."},
    {&routes::TitleBars, icons::Frame, "Control a window from its title bar."},
    {&routes::Labels, icons::Type, "Associate a caption with a control."},
    {&routes::Kbds, icons::Keyboard, "Display a key or keyboard shortcut."},
    {&routes::Fields, icons::ListChecks, "Group controls with labels and help text."},
    {&routes::NativeSelects, icons::ChevronsUpDown, "Choose an option from a native menu."},
    {&routes::Inputs, icons::TextCursorInput, "Enter a value in a text field."},
    {&routes::OTPInputs, icons::Key, "Enter a one-time verification code."},
    {&routes::Messages, icons::MessageCircle, "Arrange a conversation with avatars and actions."},
    {&routes::Bubbles, icons::MessageSquare, "Display a message and its reactions."},
    {&routes::Markers, icons::Minus, "Mark a step or status in a timeline."},
    {&routes::Traces, icons::ListOrdered, "Inspect the steps and sources behind a result."},
    {&routes::InputGroups, icons::TextCursorInput, "Add icons and actions to an input."},
    {&routes::Checkboxes, icons::SquareCheck, "Select individual items or an entire group."},
    {&routes::Switches, icons::ToggleRight, "Turn a setting on or off."},
    {&routes::RadioGroups, icons::CircleDot, "Choose one option from a set."},
    {&routes::Toggles, icons::Bold, "Press a button to switch its state."},
    {&routes::ToggleGroups, icons::Italic, "Select one or more buttons in a group."},
    {&routes::Tabs, icons::LayoutGrid, "Switch between panels of related content."},
    {&routes::ButtonGroups, icons::MousePointer, "Join related actions in a single control."},
    {&routes::Alerts, icons::MessageSquare, "Call attention to an important message."},
    {&routes::Callouts, icons::Info, "Highlight info, warning, success, and error notes with a dashed frame."},
    {&routes::EmptyStates, icons::Square, "Explain what to do when a view is empty."},
    {&routes::Items, icons::List, "Compose a list row with media and actions."},
    {&routes::Images, icons::LayoutGrid, "Fit and crop a picture in different ways."},
    {&routes::Gestures, icons::Hand, "Drag, swipe, or resize a surface."},
    {&routes::Toasters, icons::Bell, "Show a brief notification."},
    {&routes::Progresses, icons::ChartBar, "Track how much of a task is complete."},
    {&routes::Charts, icons::ChartArea, "Explore Cartesian and polar charts."},
    {&routes::Shimmers, icons::Sparkles, "Animate a highlight across text."},
    {&routes::Code, icons::Type, "Read, switch, and copy highlighted source."},
    {&routes::Calendars, icons::LayoutGrid, "Pick a date or range of dates."},
    {&routes::Avatars, icons::UserPlus, "Show a profile picture, initials, or group."},
    {&routes::AspectRatios, icons::Square, "Keep an image in proportion as it resizes."},
    {&routes::Attachments, icons::Paperclip, "Show a filename and an image preview."},
    {&routes::Typography, icons::Type, "Style headings, prose, lists, and tables with semantic elements."},
    {&routes::Carousels, icons::ArrowRight, "Swipe or step through a set of slides."},
    {&routes::Sidebars, icons::PanelLeft, "Collapse desktop navigation to a rail or icons."},
    {&routes::MessageScrollers, icons::MessageCircle, "Follow new messages without losing your reading position."},
    {&routes::Sliders, icons::Minus, "Adjust a numeric setting in steps."},
    {&routes::RangeSliders, icons::Minus, "Choose both ends of a numeric interval."},
    {&routes::Questionnaires, icons::List, "Submit a set of answers together."},
    {&routes::Dialogs, icons::SquareTerminal, "Open a window over the page."},
    {&routes::AlertDialogs, icons::TriangleAlert, "Interrupt with a question that needs an answer."},
    {&routes::Sheets, icons::PanelRight, "Slide a panel in from a side of the window."},
    {&routes::Drawers, icons::PanelRight, "Drag a bottom panel to dismiss it."},
    {&routes::Popovers, icons::MessageCircle, "Show rich content anchored to a trigger."},
    {&routes::DropdownMenus, icons::ChevronDown, "Choose an action or option from a menu."},
    {&routes::Tooltips, icons::Info, "Describe an element on hover or focus."},
    {&routes::HoverCards, icons::UserRound, "Preview what a link leads to."},
    {&routes::ContextMenus, icons::MousePointer, "Choose an action at the pointer with a right click."},
    {&routes::Selects, icons::ChevronsUpDown, "Choose one value from a grouped list."},
    {&routes::MultiSelects, icons::ListChecks, "Select multiple items as removable pills with search and custom tags."},
    {&routes::DatePickers, icons::LayoutGrid, "Choose dates from a pop-up calendar."},
    {&routes::Menubars, icons::List, "Navigate application menus with the keyboard or pointer."},
    {&routes::Breadcrumbs, icons::ChevronsRight, "Show where a page sits in the hierarchy."},
    {&routes::Paginations, icons::Ellipsis, "Move between the pages of a long list."},
    {&routes::NavigationMenus, icons::Menu, "Open link panels from a top navigation bar."},
    {&routes::Directions, icons::Languages, "Mirror components for right to left languages."},
    {&routes::Commands, icons::Search, "Search and choose an action from a command palette."},
    {&routes::Combobox, icons::Search, "Filter and choose a workspace in a popover."},
    {&routes::ThemePickers, icons::Palette, "Preview and choose a color theme for the window."},
    {&routes::Resizable, icons::Columns2, "Adjust adjacent panels with a divider."},
};

inline Node* OverviewPage() {
  Navigator navigate = use_navigate();
  return page(section("All components", "Browse the component examples.",
      div("grid gap-2 md:grid-cols-2",
             map(Slice<const NavItem>(kNavItems + 1, IW_COUNT(kNavItems) - 1), [&](const NavItem& it) {
               Str description_id = fmt("overview-description-%.*s", (int)it.route->path.len(), it.route->path.ptr);
               return el(Tag::A, "flex flex-col items-start gap-1 rounded-none px-3 py-2 hover:bg-accent focus-visible:ring-2",
                            txt("text-sm font-medium", it.route->title),
                            txt("text-sm text-muted-foreground", it.description)->attr("id", description_id))
                   ->attr("href", href(*it.route))
                   ->aria("label", it.route->title)
                   ->aria("describedby", description_id)
                   ->on_click([navigate, route = it.route](Event& e) {
                     e.prevent_default();
                     navigate(*route);
                   })
                   ->key((u64)(uintptr_t)it.route);
             }))));
}

// the component guide's sidebar menu button (sidebar.tsx, size default): the link of the current page is
// data-active="true".
constexpr Str kSidebarLink =
    "flex h-8 w-full shrink-0 items-center gap-2 overflow-hidden rounded-none p-2 text-left text-sm outline-hidden ring-sidebar-ring "
    "transition-[width,height,padding] hover:bg-sidebar-accent hover:text-sidebar-accent-foreground focus-visible:ring-2 "
    "active:bg-sidebar-accent active:text-sidebar-accent-foreground data-[active=true]:bg-sidebar-accent "
    "data-[active=true]:font-medium data-[active=true]:text-sidebar-accent-foreground [&>svg]:size-4 [&>svg]:shrink-0";

inline Node* Sidebar() {
  return el(Tag::Nav, "flex w-56 shrink-0 flex-col gap-1 overflow-auto border-r bg-sidebar p-2 text-sidebar-foreground",
               div("flex h-8 shrink-0 items-center px-2 text-xs font-medium text-sidebar-foreground/70", "Components"),
               map(Slice<const NavItem>(kNavItems, IW_COUNT(kNavItems)),
                      [&](const NavItem& it) {
                        return Link({.route = it.route, .classes = kSidebarLink}, icon("", it.icon), it.route->title)
                            ->key((u64)(uintptr_t)it.route);
                      }))
      ->aria("label", "Sections");
}

// Back and forward: they render again after each navigation (use_location), to enable or disable.
inline Node* HistoryButtons() {
  (void)use_location();
  Router* r = use_router();
  Navigator nav = use_navigate();
  return div("flex items-center gap-1",
                Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm, .disabled = !r || !r->can_go(-1),
                            .on_click = [nav] { nav.back(); }},
                       icon("", icons::ArrowLeft))
                    ->aria("label", "Back")
                    ->test_id("back"),
                Button({.variant = ButtonVariant::Ghost, .size = ButtonSize::IconSm, .disabled = !r || !r->can_go(1),
                            .on_click = [nav] { nav.forward(); }},
                       icon("", icons::ArrowRight))
                    ->aria("label", "Forward")
                    ->test_id("forward"));
}

// Where the pages show: the scroll container whose offsets each history entry keeps.
inline Node* PageArea() {
  return el(Tag::Main, "min-h-0 flex-1 overflow-auto", Outlet())->test_id("page")->ref(use_scroll_restoration());
}

}  // namespace gallery
