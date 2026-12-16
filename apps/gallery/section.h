#pragma once
// Gallery sections: a titled block per family, built from the reusable inkwell ui components.
#include "ui/components/components.h"
#include "ui/icons.h"

namespace gallery {

using namespace iw;
using namespace iw::ui;
using namespace iw::ui::components;

template<typename... C> Node* section(Str title, Str description, C&&... content) {
  return el(Tag::Section, "flex flex-col gap-5",
               div("flex flex-col gap-1", el(Tag::H2, "text-xl font-semibold tracking-tight", title),
                      el(Tag::P, "text-sm text-muted-foreground", description)),
               forward<C>(content)...);
}

// The content column of a page.
template<typename... C> Node* page(C&&... content) {
  return div("mx-auto flex max-w-5xl flex-col gap-12 px-6 py-10", forward<C>(content)...);
}

}  // namespace gallery
