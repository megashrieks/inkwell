#pragma once
// Navigation Menu (inkwell ui navigation-menu-demo, its desktop look: content under each item, no
// viewport), the same menu with one shared viewport and an indicator (the reference's look, the registry's
// default: moving between items morphs the viewport to the new content), and a menu of router links to the gallery's navigation pages (the current page's link is active).
#include "section.h"
#include "ui/router.h"

namespace gallery {

struct NavMenuDemoEntry {
  Str title, href, description;
};

inline constexpr NavMenuDemoEntry kNavMenuDemoComponents[] = {
    {"Alert Dialog", "/docs/primitives/alert-dialog",
     "A modal dialog that interrupts the user with important content and expects a response."},
    {"Hover Card", "/docs/primitives/hover-card", "For sighted users to preview content available behind a link."},
    {"Progress", "/docs/primitives/progress",
     "Displays an indicator showing the completion progress of a task, typically displayed as a progress bar."},
    {"Scroll-area", "/docs/primitives/scroll-area", "Visually or semantically separates content."},
    {"Tabs", "/docs/primitives/tabs",
     "A set of layered sections of content (known as tab panels) that are displayed one at a time."},
    {"Tooltip", "/docs/primitives/tooltip",
     "A popup that displays information related to an element when the element receives keyboard focus or the mouse "
     "hovers over it."},
};

// The demo's ListItem: a link with a title and a two-line description.
inline Node* nav_menu_list_item(Str href, Str title, Str text) {
  return el(Tag::Li, "",
               NavigationMenuLink({.href = href}, div("text-sm leading-none font-medium", title),
                                  el(Tag::P, "line-clamp-2 text-sm leading-snug text-muted-foreground", text)));
}

// The Home item's content: a hero link and three entries.
inline Node* nav_menu_home_content() {
  return NavigationMenuContent({},
      el(Tag::Ul, "grid gap-2 md:w-[400px] lg:w-[500px] lg:grid-cols-[.75fr_1fr]",
            el(Tag::Li, "row-span-3",
                  NavigationMenuLink({.href = "/",
                                      .classes = "flex h-full w-full flex-col justify-end rounded-md bg-linear-to-b "
                                                 "from-muted/50 to-muted p-4 no-underline outline-hidden transition-all "
                                                 "duration-200 select-none focus:shadow-md md:p-6"},
                                     div("mb-2 text-lg font-medium sm:mt-4", "inkwell ui"),
                                     el(Tag::P, "text-sm leading-tight text-muted-foreground",
                                           "Native components styled with utility classes."))),
            nav_menu_list_item("/docs", "Introduction", "Reusable components built on the overlay primitives and utility classes."),
            nav_menu_list_item("/docs/installation", "Installation", "How to install dependencies and structure your app."),
            nav_menu_list_item("/docs/primitives/typography", "Typography", "Styles for headings, paragraphs, lists...etc")));
}

inline Node* nav_menu_components_content() {
  return NavigationMenuContent({},
      el(Tag::Ul, "grid gap-2 sm:w-[400px] md:w-[500px] md:grid-cols-2 lg:w-[600px]",
            map(Slice<const NavMenuDemoEntry>(kNavMenuDemoComponents, IW_COUNT(kNavMenuDemoComponents)),
                   [&](const NavMenuDemoEntry& c) {
                     return nav_menu_list_item(c.href, c.title, c.description)->key(c.title);
                   })));
}

// navigation-menu-demo.
inline Node* NavigationMenuDemo() {
  auto plain = [&](Str label) { return NavigationMenuLink({.href = "#"}, label); };
  auto with_icon = [&](u32 ic, Str label) {
    return NavigationMenuLink({.href = "#", .classes = "flex-row items-center gap-2"}, icon("", ic), label);
  };
  return NavigationMenu({.viewport = false},
      NavigationMenuList({.classes = "flex-wrap"},
          NavigationMenuItem({}, NavigationMenuTrigger({}, "Home"), nav_menu_home_content()),
          NavigationMenuItem({}, NavigationMenuTrigger({}, "Components"), nav_menu_components_content()),
          NavigationMenuItem({}, NavigationMenuLink({.href = "/docs", .classes = kNavigationMenuTriggerStyle}, "Docs")),
          NavigationMenuItem({.classes = "hidden md:block"}, NavigationMenuTrigger({}, "List"),
              NavigationMenuContent({},
                  el(Tag::Ul, "grid w-[300px] gap-4",
                        el(Tag::Li, "",
                              NavigationMenuLink({.href = "#"}, div("font-medium", "Components"),
                                                 div("text-muted-foreground", "Browse all components in the library.")),
                              NavigationMenuLink({.href = "#"}, div("font-medium", "Documentation"),
                                                 div("text-muted-foreground", "Learn how to use the library.")),
                              NavigationMenuLink({.href = "#"}, div("font-medium", "Blog"),
                                                 div("text-muted-foreground", "Read our latest blog posts.")))))),
          NavigationMenuItem({.classes = "hidden md:block"}, NavigationMenuTrigger({}, "Simple"),
                             NavigationMenuContent({},
                                                   el(Tag::Ul, "grid w-[200px] gap-4",
                                                         el(Tag::Li, "", plain("Components"), plain("Documentation"),
                                                               plain("Blocks"))))),
          NavigationMenuItem({.classes = "hidden md:block"}, NavigationMenuTrigger({}, "With Icon"),
                             NavigationMenuContent({},
                                                   el(Tag::Ul, "grid w-[200px] gap-4",
                                                         el(Tag::Li, "", with_icon(icons::CircleHelp, "Backlog"),
                                                               with_icon(icons::Circle, "To Do"),
                                                               with_icon(icons::CircleCheck, "Done")))))));
}

// The default look: the content over one viewport below the menu, which morphs its size from Home's
// content to Components' (and back) as the pointer or the arrow keys move between them; the indicator
// marks the open trigger. viewport_align = Trigger would center it under the open trigger instead.
inline Node* NavigationMenuViewportDemo() {
  return NavigationMenu({},
      NavigationMenuList({},
          NavigationMenuItem({.value = "home"}, NavigationMenuTrigger({}, "Home"), nav_menu_home_content()),
          NavigationMenuItem({.value = "components"}, NavigationMenuTrigger({}, "Components"),
                             nav_menu_components_content()),
          NavigationMenuItem({}, NavigationMenuLink({.href = "/docs", .classes = kNavigationMenuTriggerStyle}, "Docs")),
          NavigationMenuIndicator()));
}

// Router links: the gallery's navigation pages; the link of the page that shows is active.
inline Node* NavigationMenuRouterDemo() {
  auto page = [&](Str to, Str title, Str text) {
    return el(Tag::Li, "",
                 NavigationMenuLink({.to = to, .end = true}, div("text-sm leading-none font-medium", title),
                                    el(Tag::P, "line-clamp-2 text-sm leading-snug text-muted-foreground", text)));
  };
  return NavigationMenu({.viewport = false},
      NavigationMenuList({},
          NavigationMenuItem({}, NavigationMenuLink({.to = "/", .end = true, .classes = kNavigationMenuTriggerStyle},
                                                        "All components")),
          NavigationMenuItem({}, NavigationMenuTrigger({}, "Navigation"),
              NavigationMenuContent({},
                  el(Tag::Ul, "grid w-[320px] gap-2",
                        page("/breadcrumb", "Breadcrumb", "The path to the current page, from the matched routes."),
                        page("/pagination", "Pagination", "Page links, Previous and Next, a paginator."),
                        page("/navigation-menu", "Navigation Menu", "This page: triggers, content and links.")))),
          NavigationMenuItem({}, NavigationMenuLink({.to = "/overlays", .classes = kNavigationMenuTriggerStyle},
                                                        "Overlays"))));
}

inline Node* NavigationMenuSections() {
  return div(
      "flex flex-col gap-12",
      section("Navigation Menu", "Hover or press a trigger; the arrow keys move between them, Escape closes.",
              div("flex min-h-[340px] items-start justify-center", component(NavigationMenuDemo))),
      section("Viewport", "One viewport for the whole menu: moving between items morphs it to the new content.",
              div("flex min-h-[340px] items-start justify-center", component(NavigationMenuViewportDemo))),
      section("Router links", "Links to the gallery's pages: the current page's link is active.",
              div("flex min-h-[260px] items-start justify-center", component(NavigationMenuRouterDemo))));
}

}  // namespace gallery
