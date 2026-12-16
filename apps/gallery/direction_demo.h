#pragma once
// Direction page: components under a DirectionProvider and a dir attribute, switched between right
// to left and left to right. Flex rows, grids, logical paddings and corners mirror, arrow keys follow
// the reading direction, and the menus, selects and dialogs in the top layer take the provided direction.
#include "example.h"

namespace gallery {

inline Node* DirectionMenu() {
  auto item = [&](Str label, Str shortcut = {}) {
    return DropdownMenuItem({}, label, shortcut.len() ? DropdownMenuShortcut({}, shortcut) : nullptr);
  };
  return DropdownMenu({},
                      DropdownMenuTrigger({}, Button({.variant = ButtonVariant::Outline}, "الحساب")->test_id("direction-menu")),
                      DropdownMenuContent({.classes = "w-56", .align = overlay::AnchoredAlign::Start},
                                          DropdownMenuLabel({}, "حسابي"),
                                          DropdownMenuGroup({}, item("الملف الشخصي", "Shift+Ctrl+P"),
                                                            item("الإعدادات", "Ctrl+S")),
                                          DropdownMenuSeparator({}),
                                          DropdownMenuSub({}, DropdownMenuSubTrigger({}, "دعوة المستخدمين"),
                                                          DropdownMenuSubContent({}, item("البريد الإلكتروني"),
                                                                                 item("رسالة"))),
                                          DropdownMenuSeparator({}), item("تسجيل الخروج", "Shift+Ctrl+Q")));
}

inline Node* DirectionMenubar() {
  auto item = [&](Str label, Str shortcut = {}) {
    return MenubarItem({}, label, shortcut.len() ? MenubarShortcut({}, shortcut) : nullptr);
  };
  auto menu = [&](Str label, auto... entries) {
    return MenubarMenu({.value = label}, MenubarTrigger({}, label),
                       MenubarContent({}, entries...));
  };
  return Menubar({.classes = "w-fit"},
                 menu("ملف", item("جديد", "Ctrl+N"), item("فتح", "Ctrl+O"), MenubarSeparator({}),
                      MenubarSub({}, MenubarSubTrigger({}, "مشاركة"),
                                 MenubarSubContent({}, item("البريد الإلكتروني"), item("نسخ الرابط"))),
                      MenubarSeparator({}), item("طباعة", "Ctrl+P")),
                 menu("تحرير", item("تراجع", "Ctrl+Z"), item("إعادة", "Ctrl+Y"), MenubarSeparator({}), item("قص"),
                      item("نسخ"), item("لصق")));
}

inline Node* DirectionDialog() {
  return Dialog({},
                DialogTrigger({}, Button({.variant = ButtonVariant::Outline}, "تعديل الملف")->test_id("direction-dialog")),
                DialogContent({},
                              DialogHeader({}, DialogTitle({}, "الملف الشخصي"),
                                           DialogDescription({}, "غيّر اسمك ثم احفظ.")),
                              Input({.id = "direction-dialog-name", .default_value = "ليلى"})->aria("label", "الاسم"),
                              DialogFooter({}, DialogClose({}, Button({.variant = ButtonVariant::Outline}, "إلغاء")),
                                           Button({}, "حفظ"))));
}

inline Node* DirectionExamples() {
  static constexpr NativeSelectOption fruits[] = {{"apple", "تفاح"}, {"banana", "موز"}, {"mango", "مانجو"}};
  auto rtl = use_state(true);
  Direction dir = rtl.get() ? Direction::Rtl : Direction::Ltr;
  Node* content = div(
      kExampleList,
      example("Mixed text",
              el(Tag::P, "max-w-md text-sm leading-relaxed",
                    "مرحبا بك في inkwell 2.0، مكتبة واجهات أصلية تدعم العربية و English معا. שלום עולם (123).")),
      example("Flex row and grid",
              div("flex flex-col gap-3",
                     div("flex items-center gap-2", Badge({}, "١"), Badge({.variant = BadgeVariant::Secondary}, "٢"),
                            Badge({.variant = BadgeVariant::Outline}, "٣")),
                     div("grid w-72 grid-cols-3 gap-2",
                            div("rounded-s-md border-s-4 border-primary bg-muted ps-2 py-1 text-sm", "أ"),
                            div("bg-muted ps-2 py-1 text-sm", "ب"),
                            div("rounded-e-md bg-muted ps-2 py-1 text-sm", "ج")))),
      example("Tabs",
              Tabs({.default_value = "account", .classes = "w-80"},
                   TabsList({}, TabsTrigger({.value = "account"}, "الحساب"),
                            TabsTrigger({.value = "password"}, "كلمة المرور")),
                   TabsContent({.value = "account", .classes = "text-sm"}, "عدّل بيانات حسابك هنا."),
                   TabsContent({.value = "password", .classes = "text-sm"}, "غيّر كلمة المرور هنا."))),
      example("Input and textarea",
              div("flex w-80 flex-col gap-3",
                     Input({.placeholder = "חיפוש...", .id = "direction-search"})->aria("label", "חיפוש"),
                     Textarea({.placeholder = "כתבו הודעה", .id = "direction-message"})->aria("label", "הודעה"))),
      example("Toggle group",
              ToggleGroup({.default_value = "right", .variant = ToggleVariant::Outline, .label = "محاذاة"},
                          ToggleGroupItem({.value = "right", .label = "يمين"}, "يمين"),
                          ToggleGroupItem({.value = "center", .label = "وسط"}, "وسط"),
                          ToggleGroupItem({.value = "left", .label = "يسار"}, "يسار"))),
      example("Menus, select and dialog",
              div("flex flex-wrap items-center gap-3", component(DirectionMenu),
                     Select({.options = {fruits, IW_COUNT(fruits)}, .default_value = "mango", .label = "فاكهة"}),
                     component(DirectionDialog))),
      example("Menubar", component(DirectionMenubar)));
  return div(
      "flex flex-col items-start gap-6",
      Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [rtl] { rtl.set(!rtl.get()); }},
             icon("", icons::Languages), rtl.get() ? "Right to left" : "Left to right")
          ->test_id("direction-toggle"),
      DirectionProvider({.direction = dir}, div("w-full", content)->attr("dir", direction_name(dir))));
}

}  // namespace gallery
