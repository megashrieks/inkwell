#pragma once
// Key bindings (port of inkwell-ts keymap.ts). Binding names look like "Mod-Shift-z",
// "Alt-ArrowLeft" or "Ctrl-Enter": modifiers (Shift/s, Alt/a, Ctrl/c/Control, Meta/m/Cmd, Mod) and
// a key name. Mod is Cmd on macOS and Ctrl elsewhere. Names resolve to physical keys
// (platform::Key, US layout names): a shifted character ("!", "Z") means its key plus Shift.
// Dispatching a key event is one hash lookup.
#include "model/commands.h"

namespace iw::model {

// Whether Mod means Cmd (macOS) rather than Ctrl.
#if IW_OS_MACOS
constexpr bool kMacKeys = true;
#else
constexpr bool kMacKeys = false;
#endif

struct KeyBinding {
  Str name;
  Command command;
};

// Packed (key, mods) lookup key.
inline u32 key_code(platform::Key key, u8 mods) { return (u32)key | ((u32)mods << 16); }

// Parses a binding name. Returns false for unknown keys or modifiers.
bool parse_key_binding(Str name, platform::Key* key, u8* mods, bool mac = kMacKeys);
// The canonical name of a key and modifiers: "Shift-Ctrl-z" (modifier order Shift, Meta, Ctrl, Alt).
void key_binding_name(platform::Key key, u8 mods, String& out);

struct Keymap {
  HashMap<u32, Command> map;
  // Builds from bindings. False (and err) for unknown names and duplicates after normalization.
  bool build(Slice<const KeyBinding> bindings, String* err = nullptr, bool mac = kMacKeys);
  const Command* find(platform::Key key, u8 mods) const { return map.find(key_code(key, mods)); }
};

// Runs the command bound to the event (through run_command, so commands that are not multi-cursor
// aware work with every cursor). Keys pressed during IME composition belong to the IME.
bool keymap_handle(const Keymap& keymap, ViewLike& view, const KeyEvent& event);

struct KeymapOptions {
  Str name = "keymap";
  i32 priority = 100;
  bool edit_only = false;  // keys that only edit: left out of read-only views
};
// A plugin that binds keys to commands. Panics on invalid bindings (they are code, not input).
PluginRef keymap_plugin(Slice<const KeyBinding> bindings, const KeymapOptions& options = {});

// Editing and navigation keys on Windows and Linux, and on macOS (with the Emacs-style Ctrl keys).
Slice<const KeyBinding> pc_base_keymap();
Slice<const KeyBinding> mac_base_keymap();
Slice<const KeyBinding> base_keymap();  // the current platform's
// The platform's base keymap as a low-priority plugin, so any other keymap can override it.
PluginRef base_keymap_plugin();

}  // namespace iw::model
