#pragma once
// Trace: lines that can stand alone or be wrapped in a collapsible trigger
// to show extra detail.
#include "ui/components/accordion.h"
#include "ui/icons.h"

namespace iw::ui::components {

enum class TraceStatus : u8 { None, Running, Error, Pending };

struct TraceLineProps {
  TraceStatus status = TraceStatus::None;
  Str classes;
};

struct TraceCollapsibleProps {
  bool default_open = false;
  overlay::Controlled<bool> open;  // controlled when set
  bool disabled = false;
  Fn<void(bool open)> on_open_change;
  Str classes;
};

constexpr Str kTrace =
    "flex w-full min-w-0 select-text flex-col gap-2 *:has-[>[data-slot=trace-line]]:flex *:has-[>[data-slot=trace-line]]:w-fit "
    "*:has-[>[data-slot=trace-line]]:max-w-full *:has-[>[data-slot=trace-line]]:min-w-0 "
    "*:has-[>[data-slot=trace-line]]:rounded-none *:has-[>[data-slot=trace-line]]:text-start "
    "*:has-[>[data-slot=trace-line]]:outline-none *:has-[>[data-slot=trace-line]]:focus-visible:ring-1 "
    "*:has-[>[data-slot=trace-line]]:focus-visible:ring-ring";
constexpr Str kTraceLine =
    "flex w-fit max-w-full min-w-0 items-center gap-2 text-sm text-muted-foreground transition-colors "
    "in-[a,button]:cursor-pointer in-[a:hover,button:hover]:text-foreground data-[status=error]:text-destructive "
    "data-[status=error]:in-[a:hover,button:hover]:text-destructive data-[status=pending]:opacity-60 "
    "data-[status=running]:*:data-[slot=trace-title]:shimmer";
constexpr Str kTraceIcon =
    "flex size-4 shrink-0 items-center justify-center [&_svg]:pointer-events-none [&_svg:not([class*='size-'])]:size-4 "
    "[[data-slot=trace-title]~&]:-ml-1";
constexpr Str kTraceTitle =
    "min-w-0 truncate motion-reduce:shimmer-none";
constexpr Str kTraceDescription =
    "shrink-0 text-muted-foreground/70 tabular-nums";
constexpr Str kTraceCollapsible =
    "flex w-full min-w-0 flex-col";
constexpr Str kTraceCollapsibleTrigger =
    "group/trace-collapsible-trigger flex w-fit max-w-full min-w-0 cursor-pointer items-center gap-1 rounded-none text-start "
    "text-muted-foreground transition-colors outline-none hover:text-foreground focus-visible:ring-1 "
    "focus-visible:ring-ring has-[[data-status=error]]:text-destructive";
constexpr Str kTraceCollapsibleContent =
    "min-w-0 overflow-hidden duration-200 [--ui-accordion-content-height:var(--ui-collapsible-content-height)] "
    "data-open:animate-accordion-down data-closed:animate-accordion-up";
constexpr Str kTraceCollapsibleContentInner =
    "mt-2 mb-1 ml-[calc(--spacing(2)-1px)] min-w-0 border-l pr-1 pl-4 leading-relaxed wrap-break-word "
    "text-muted-foreground";
constexpr Str kTraceStatusNames[] = {"", "running", "error", "pending"};

namespace detail {
inline Node* trace_collapsible(const TraceCollapsibleProps& p) {
#if IW_DEBUG
  overlay_detail::check_fixed_value(p.open, p.on_open_change || p.disabled,
                                    "TraceCollapsible: .open with no on_open_change drops every change; "
                                    "use .default_open for a starting value");
#endif
  return collapsible_root({.default_open = p.default_open,
                         .open = p.open,
                         .disabled = p.disabled,
                         .on_open_change = p.on_open_change,
                         .classes = merge(kTraceCollapsible, p.classes)}, "trace-collapsible");
}

inline Node* trace_collapsible_trigger() {
  Node* n = CollapsibleTrigger({});
  return n->data("slot", "trace-collapsible-trigger");
}

inline Node* trace_collapsible_content() {
  Node* n = CollapsibleContent({.classes = kTraceCollapsibleContent});
  if (!n) return nullptr;
  return n->data("slot", "trace-collapsible-content");
}
}  // namespace detail

struct TracePartProps {
  Str classes;
};

template<typename... C> Node* Trace(const TracePartProps& p, C&&... children) {
  return div(detail::merge(kTrace, p.classes), forward<C>(children)...)->data("slot", "trace");
}

template<typename... C> Node* TraceLine(const TraceLineProps& p, C&&... children) {
  Node* n = el(Tag::Span, detail::merge(kTraceLine, p.classes), forward<C>(children)...)->data("slot", "trace-line");
  if (p.status != TraceStatus::None) n->data("status", kTraceStatusNames[(u32)p.status]);
  return n;
}

template<typename... C> Node* TraceIcon(const TracePartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kTraceIcon, p.classes), forward<C>(children)...)->data("slot", "trace-icon")->aria("hidden", "true");
}

template<typename... C> Node* TraceTitle(const TracePartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kTraceTitle, p.classes), forward<C>(children)...)->data("slot", "trace-title");
}

template<typename... C> Node* TraceDescription(const TracePartProps& p, C&&... children) {
  return el(Tag::Span, detail::merge(kTraceDescription, p.classes), forward<C>(children)...)->data("slot", "trace-description");
}

template<typename... C> Node* TraceCollapsible(const TraceCollapsibleProps& p, C&&... children) {
  return component(detail::trace_collapsible, p, forward<C>(children)...);
}

template<typename... C> Node* TraceCollapsibleTrigger(const TracePartProps& p, C&&... children) {
  Node* trigger = el(Tag::Button, detail::merge(kTraceCollapsibleTrigger, p.classes), forward<C>(children)...,
                        TraceIcon({.classes = "transition-transform group-aria-expanded/trace-collapsible-trigger:rotate-90"},
                                  icon("", icons::ChevronRight)))->attr("type", "button");
  return component(detail::trace_collapsible_trigger, trigger);
}

template<typename... C> Node* TraceCollapsibleContent(const TracePartProps& p, C&&... children) {
  Node* inner = div(detail::merge(kTraceCollapsibleContentInner, p.classes), forward<C>(children)...)
                    ->data("slot", "trace-collapsible-content-inner");
  return component(detail::trace_collapsible_content, inner);
}

}  // namespace iw::ui::components
