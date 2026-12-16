#pragma once
// The event log: the DOM events the document dispatches (Tools listens with capture document
// listeners while the log shows), newest first, with their target and details. Pointer moves and
// enters and leaves are off by default (one per mouse move, one per element under the pointer);
// repeats on the same target are counted on one row.
#include "inspector.h"

namespace playground {

constexpr const char* kEventTypeNames[] = {
    "PointerDown", "PointerUp", "PointerMove", "PointerEnter", "PointerLeave", "Click", "DoubleClick", "ContextMenu",
    "Wheel",       "KeyDown",   "KeyUp",       "Text",         "Focus",        "Blur",  "FocusIn",     "FocusOut",
    "Scroll",      "Input",     "Change",      "Submit", "PointerCancel", "SetRange",
};
static_assert(IW_COUNT(kEventTypeNames) == (u32)EventType::Count, "a name per event type");

// "A", "7", "F5", "Enter", "ArrowLeft"...
inline Str key_label(platform::Key k) {
  using platform::Key;
  if (k >= Key::A && k <= Key::Z) return fmt("%c", 'A' + ((u32)k - (u32)Key::A));
  if (k >= Key::Num0 && k <= Key::Num9) return fmt("%c", '0' + ((u32)k - (u32)Key::Num0));
  if (k >= Key::F1 && k <= Key::F24) return fmt("F%u", 1 + ((u32)k - (u32)Key::F1));
  if (k >= Key::Kp0 && k <= Key::Kp9) return fmt("Numpad%u", (u32)k - (u32)Key::Kp0);
  static constexpr const char* kNamed[] = {"Escape", "Enter", "Tab", "Backspace", "Insert", "Delete", "ArrowLeft", "ArrowRight",
                                           "ArrowUp", "ArrowDown", "PageUp", "PageDown", "Home", "End", "Space", "CapsLock",
                                           "ScrollLock", "NumLock", "PrintScreen", "Pause", "Menu", "Shift", "Control", "Alt",
                                           "Super", "Minus", "Equal", "BracketLeft", "BracketRight", "Backslash", "Semicolon",
                                           "Quote", "Comma", "Period", "Slash", "Backquote"};
  if (k >= Key::Escape && k <= Key::Grave) return cstr(kNamed[(u32)k - (u32)Key::Escape]);
  return fmt("key %u", (u32)k);
}

inline Str event_details(const LoggedEvent& le) {
  char buf[96];
  TextBuf d(buf, sizeof buf);
  if (le.mods & platform::ModCtrl) d.put("Ctrl+");
  if (le.mods & platform::ModAlt) d.put("Alt+");
  if (le.mods & platform::ModShift) d.put("Shift+");
  if (le.mods & platform::ModSuper) d.put("Super+");
  switch (le.type) {
    case EventType::KeyDown:
    case EventType::KeyUp: d.put(key_label(le.key)); break;
    case EventType::Text:
    case EventType::Input:
    case EventType::Change:
      d.put('"');
      d.put(cstr(le.text));
      d.put('"');
      break;
    case EventType::PointerDown:
    case EventType::PointerUp:
    case EventType::Click:
    case EventType::DoubleClick:
    case EventType::ContextMenu:
    case EventType::PointerMove:
    case EventType::Wheel: {
      static constexpr const char* kButtons[] = {"", "left ", "right ", "middle ", "back ", "forward "};
      d.put(cstr(kButtons[(u32)le.button]));
      char at[48];
      snprintf(at, sizeof at, "at %.0f, %.0f", (f64)le.pos.x, (f64)le.pos.y);
      d.put(cstr(at));
      break;
    }
    default: break;
  }
  if (le.count > 1) {
    char n[24];
    snprintf(n, sizeof n, "  x%u", le.count);
    d.put(cstr(n));
  }
  return str(d.str());
}

constexpr Str kLogRow = "grid grid-cols-[6.5rem_minmax(0,1fr)] gap-x-2 border-b px-3 py-1 font-mono text-[11px]";

inline Node* EventLogPanel(const ToolProps& p) {
  Tools* t = p.tools;
  (void)use_signal(&t->events);
  return div(
      "flex min-h-0 flex-1 flex-col",
      div("flex flex-wrap items-center gap-2 border-b px-3 py-2",
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Xs,
                         .on_click = [t] {
                           t->log_paused = !t->log_paused;
                           t->events.notify();
                         }},
                    icon("", t->log_paused ? icons::Play : icons::Pause), t->log_paused ? Str("Resume") : Str("Pause"))
                 ->test_id("events-pause"),
             Button({.variant = ButtonVariant::Outline, .size = ButtonSize::Xs, .on_click = [t] { tools_clear_log(t); }},
                    icon("", icons::Trash2), "Clear")
                 ->test_id("events-clear"),
             div("flex items-center gap-1.5",
                    Switch({.checked = t->log_moves, .size = SwitchSize::Sm, .id = "events-moves",
                                .on_checked_change = [t](bool on) {
                                  t->log_moves = on;
                                  t->events.notify();
                                }}),
                    Label({.for_id = "events-moves"}, "moves")),
             div("flex items-center gap-1.5",
                    Switch({.checked = t->log_hover, .size = SwitchSize::Sm, .id = "events-hover",
                                .on_checked_change = [t](bool on) {
                                  t->log_hover = on;
                                  t->events.notify();
                                }}),
                    Label({.for_id = "events-hover"}, "enter/leave")),
             div("flex-1"), txt("text-xs text-muted-foreground", fmt("%u events", t->log_count))->test_id("events-count")),
      div("min-h-0 flex-1 overflow-auto",
             t->log_count ? repeat(t->log_count,
                                      [&](u32 i) {
                                        const LoggedEvent& le = t->log[tools_log_index(t, t->log_count - 1 - i)];
                                        f64 s = (f64)(le.at - t->log_epoch) * 1e-9;
                                        return div(kLogRow,
                                                      txt("font-semibold text-foreground", cstr(kEventTypeNames[(u32)le.type])),
                                                      txt("truncate text-sky-700 dark:text-sky-300", le.what[0] ? cstr(le.what) : Str("(nothing)")),
                                                      txt("text-muted-foreground tabular-nums", fmt("%.3f s", s)),
                                                      txt("truncate text-muted-foreground", event_details(le)))
                                            ->key(le.seq)
                                            ->data("event", cstr(kEventTypeNames[(u32)le.type]));
                                      })
                          : txt("block p-3 text-xs text-muted-foreground",
                                    "Interact with the page: its events show here (the tools' own are left out)."))
          ->role("log")
          ->aria("label", "Events")
          ->test_id("events-list"));
}

}  // namespace playground
