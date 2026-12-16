#pragma once
#include "example.h"

namespace gallery {
inline Node* SidebarOffcanvasTrigger() {
  // The plain function returns the button itself (SidebarTrigger({}) returns a component node: no test id).
  auto* n = components::detail::SidebarTrigger({});
  return n ? n->test_id("sidebar-offcanvas-trigger") : nullptr;
}

inline Node* SidebarWorkspaceMenu(StateHandle<bool> team) {
  return DropdownMenu({},
      DropdownMenuTrigger({}, SidebarMenuButton({},
          icon("", icons::List), team.get() ? Str("Team workspace") : Str("Personal workspace"))),
      DropdownMenuContent({},
          DropdownMenuLabel({}, "Switch workspace"),
          DropdownMenuItem({.on_select = [team](Event&) { team.set(false); }}, "Personal workspace"),
          DropdownMenuItem({.on_select = [team](Event&) { team.set(true); }}, "Team workspace")));
}

inline Node* SidebarPreferencesMenu(StateHandle<bool> alerts) {
  return DropdownMenu({},
      DropdownMenuTrigger({}, SidebarMenuButton({.label = "Preferences"},
          icon("", icons::Settings), "Preferences")),
      DropdownMenuContent({},
          DropdownMenuCheckboxItem({.checked = alerts.get(),
              .on_checked_change = [alerts](bool checked) { alerts.set(checked); }}, "Show notifications")));
}

// A custom trigger built on use_sidebar.
inline Node* SidebarProjectsToggle() {
  SidebarHandle h = use_sidebar();
  return Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Sm, .on_click = [h] { h.toggle(); }},
                h.mobile ? Str("Open projects") : h.open ? Str("Hide projects") : Str("Show projects"));
}

inline Node* SidebarProjects() {
  auto added = use_state(u32(0));
  return example("Projects with actions", SidebarProvider({.classes = "h-72 rounded-lg border"},
      components::Sidebar({.collapsible = SidebarCollapsible::Icon, .label = "Projects navigation"},
          SidebarHeader({}, SidebarInput({.placeholder = "Search projects"})->aria("label", "Search projects")),
          SidebarSeparator(),
          SidebarContent({}, SidebarGroup({}, SidebarGroupLabel({}, "Projects"),
              SidebarGroupAction({.label = "Add project", .on_click = [added] { added.set(added.get() + 1); }},
                                 icon("", icons::Plus)),
              SidebarGroupContent({}, SidebarMenu({},
                  SidebarMenuItem({},
                      SidebarMenuButton({.label = "Design system"}, icon("", icons::Folder), "Design system"),
                      SidebarMenuAction({.label = "More for Design system", .show_on_hover = true},
                                        icon("", icons::Ellipsis)),
                      SidebarMenuSub({},
                          SidebarMenuSubItem({}, SidebarMenuSubButton({.active = true, .label = "Tokens"}, "Tokens")),
                          SidebarMenuSubItem({}, SidebarMenuSubButton({.label = "Icons"}, "Icons")))),
                  SidebarMenuItem({},
                      SidebarMenuButton({.label = "Docs"}, icon("", icons::FileText), "Docs"),
                      SidebarMenuAction({.label = "More for Docs", .show_on_hover = true},
                                        icon("", icons::Ellipsis))))))),
          SidebarRail({})),
      SidebarInset({.classes = "items-start gap-2 p-3"}, component(SidebarProjectsToggle),
                   txt("text-sm", fmt("Projects added: %u", added.get())))))->test_id("sidebar-projects");
}

inline Node* SidebarPage() {
  auto team = use_state(false);
  auto alerts = use_state(true);
  auto workspace = [&](SidebarProps props, Str title, Str id, bool initial) {
    return example(title, SidebarProvider({.default_open = initial, .classes = "h-48 rounded-lg border"},
        components::Sidebar(props,
            props.collapsible == SidebarCollapsible::Offcanvas
                ? SidebarHeader({}, SidebarWorkspaceMenu(team)) : nullptr,
            SidebarContent({}, SidebarGroup({}, SidebarGroupLabel({}, "Workspace"),
                SidebarGroupContent({}, SidebarMenu({},
                    SidebarMenuItem({}, SidebarMenuButton({.active = true, .label = "Inbox"},
                        icon("", icons::Mail), "Inbox")),
                    SidebarMenuItem({}, SidebarMenuButton({.label = "Archive"}, icon("", icons::List), "Archive")),
                    SidebarMenuItem({}, SidebarMenuSkeleton({.show_icon = true})))))),
            props.collapsible == SidebarCollapsible::Icon
                ? SidebarFooter({}, SidebarPreferencesMenu(alerts)) : nullptr,
            SidebarRail({})),
        SidebarInset({.classes = "items-start gap-2 p-3"}, props.collapsible == SidebarCollapsible::Offcanvas
                         ? component(SidebarOffcanvasTrigger) : SidebarTrigger({}),
                     txt("text-sm", "Inbox contents"))))->test_id(id);
  };
  return page(section("Sidebar", "Toggle navigation with the trigger or Ctrl+B. On narrow screens it opens in a sheet.",
      workspace({.label = "Offcanvas navigation"}, "Offcanvas", "sidebar-offcanvas", true),
      workspace({.variant = SidebarVariant::Floating, .collapsible = SidebarCollapsible::Icon,
                 .label = "Floating navigation"}, "Floating with icons", "sidebar-icons", false),
      workspace({.side = SidebarSide::Right, .variant = SidebarVariant::Inset, .collapsible = SidebarCollapsible::None,
                 .label = "Fixed navigation"}, "Fixed inset on the right", "sidebar-inset", true),
      component(SidebarProjects)));
}
}  // namespace gallery
