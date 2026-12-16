// Key bindings (port of inkwell-ts keymap.ts) and the base keymaps.
#include "model/keymap.h"

namespace iw::model {

using PKey = platform::Key;

namespace {

struct NamedKey {
  const char* name;
  PKey key;
};

const NamedKey kNamedKeys[] = {
    {"Enter", PKey::Enter},         {"Backspace", PKey::Backspace}, {"Delete", PKey::Delete},     {"Del", PKey::Delete},
    {"Escape", PKey::Escape},       {"Esc", PKey::Escape},          {"Tab", PKey::Tab},           {"Space", PKey::Space},
    {"ArrowLeft", PKey::Left},      {"Left", PKey::Left},           {"ArrowRight", PKey::Right},  {"Right", PKey::Right},
    {"ArrowUp", PKey::Up},          {"Up", PKey::Up},               {"ArrowDown", PKey::Down},    {"Down", PKey::Down},
    {"Home", PKey::Home},           {"End", PKey::End},             {"PageUp", PKey::PageUp},     {"PageDown", PKey::PageDown},
    {"Insert", PKey::Insert},       {"CapsLock", PKey::CapsLock},   {"Pause", PKey::Pause},       {"PrintScreen", PKey::PrintScreen},
    {"ContextMenu", PKey::Menu},
};

// Characters by physical key on a US layout: unshifted and shifted.
struct CharKey {
  char plain, shifted;
  PKey key;
};
const CharKey kCharKeys[] = {
    {'0', ')', PKey::Num0},      {'1', '!', PKey::Num1},         {'2', '@', PKey::Num2},          {'3', '#', PKey::Num3},
    {'4', '$', PKey::Num4},      {'5', '%', PKey::Num5},         {'6', '^', PKey::Num6},          {'7', '&', PKey::Num7},
    {'8', '*', PKey::Num8},      {'9', '(', PKey::Num9},         {'-', '_', PKey::Minus},         {'=', '+', PKey::Equal},
    {'[', '{', PKey::LeftBracket}, {']', '}', PKey::RightBracket}, {'\\', '|', PKey::Backslash},   {';', ':', PKey::Semicolon},
    {'\'', '"', PKey::Apostrophe}, {',', '<', PKey::Comma},      {'.', '>', PKey::Period},        {'/', '?', PKey::Slash},
    {'`', '~', PKey::Grave},
};

bool ieq(Str a, const char* b) {
  usize n = strlen(b);
  if (a.len() != n) return false;
  for (usize i = 0; i < n; i++) {
    char x = a[i], y = b[i];
    if (x >= 'A' && x <= 'Z') x = (char)(x + 32);
    if (y >= 'A' && y <= 'Z') y = (char)(y + 32);
    if (x != y) return false;
  }
  return true;
}

bool parse_key_name(Str name, PKey* key, u8* mods) {
  if (name.len() == 1) {
    char c = name[0];
    if (c >= 'a' && c <= 'z') {
      *key = (PKey)((u32)PKey::A + (u32)(c - 'a'));
      return true;
    }
    if (c >= 'A' && c <= 'Z') {
      *key = (PKey)((u32)PKey::A + (u32)(c - 'A'));
      *mods |= platform::ModShift;
      return true;
    }
    if (c == ' ') {
      *key = PKey::Space;
      return true;
    }
    for (const CharKey& k : kCharKeys) {
      if (k.plain == c) {
        *key = k.key;
        return true;
      }
      if (k.shifted == c) {
        *key = k.key;
        *mods |= platform::ModShift;
        return true;
      }
    }
    return false;
  }
  for (const NamedKey& k : kNamedKeys) {
    if (name == cstr(k.name)) {
      *key = k.key;
      return true;
    }
  }
  if (name.len() >= 2 && name.len() <= 3 && name[0] == 'F') {
    i32 n = 0;
    for (usize i = 1; i < name.len(); i++) {
      if (name[i] < '0' || name[i] > '9') return false;
      n = n * 10 + (name[i] - '0');
    }
    if (n >= 1 && n <= 24) {
      *key = (PKey)((u32)PKey::F1 + (u32)(n - 1));
      return true;
    }
  }
  return false;
}

}  // namespace

bool parse_key_binding(Str name, PKey* key, u8* mods, bool mac) {
  *mods = 0;
  // Split on '-', except a trailing '-' that is the key itself ("Ctrl--").
  usize start = 0;
  for (usize i = 0; i < name.len(); i++) {
    if (name[i] != '-' || i == name.len() - 1 || i == start) continue;
    Str mod = sub(name, start, i - start);
    if (ieq(mod, "cmd") || ieq(mod, "meta") || ieq(mod, "m")) *mods |= platform::ModSuper;
    else if (ieq(mod, "a") || ieq(mod, "alt")) *mods |= platform::ModAlt;
    else if (ieq(mod, "c") || ieq(mod, "ctrl") || ieq(mod, "control")) *mods |= platform::ModCtrl;
    else if (ieq(mod, "s") || ieq(mod, "shift")) *mods |= platform::ModShift;
    else if (ieq(mod, "mod")) *mods |= mac ? platform::ModSuper : platform::ModCtrl;
    else return false;
    start = i + 1;
  }
  return parse_key_name(sub(name, start), key, mods);
}

void key_binding_name(PKey key, u8 mods, String& out) {
  if (mods & platform::ModShift) out.append("Shift-");
  if (mods & platform::ModSuper) out.append("Meta-");
  if (mods & platform::ModCtrl) out.append("Ctrl-");
  if (mods & platform::ModAlt) out.append("Alt-");
  if (key >= PKey::A && key <= PKey::Z) {
    out.append((char)('a' + ((u32)key - (u32)PKey::A)));
    return;
  }
  for (const CharKey& k : kCharKeys) {
    if (k.key == key) {
      out.append(k.plain);
      return;
    }
  }
  if (key >= PKey::F1 && key <= PKey::F24) {
    out.appendf("F%u", (u32)key - (u32)PKey::F1 + 1);
    return;
  }
  for (const NamedKey& k : kNamedKeys) {
    if (k.key == key) {
      out.append(cstr(k.name));
      return;
    }
  }
  out.append("Unknown");
}

bool Keymap::build(Slice<const KeyBinding> bindings, String* err, bool mac) {
  for (const KeyBinding& b : bindings) {
    PKey key;
    u8 mods;
    if (!parse_key_binding(b.name, &key, &mods, mac)) {
      if (err) err->appendf("Unrecognized key binding: %.*s", (int)b.name.len(), b.name.ptr);
      return false;
    }
    bool added = false;
    map.get_or_add(key_code(key, mods), &added) = b.command;
    if (!added) {
      if (err) err->appendf("Duplicate key binding: %.*s", (int)b.name.len(), b.name.ptr);
      return false;
    }
  }
  return true;
}

bool keymap_handle(const Keymap& keymap, ViewLike& view, const KeyEvent& event) {
  if (event.composing) return false;
  const Command* c = keymap.find(event.key, event.mods);
  if (!c) return false;
  ViewLike* v = &view;
  DispatchFn dispatch = [v](Transaction& tr) { v->dispatch(v, tr); };
  return run_command(*c, *view.state, &dispatch, &view);
}

static bool keymap_hook(const Plugin* plugin, ViewLike& view, const KeyEvent& event) {
  return keymap_handle(*(const Keymap*)plugin->spec.data, view, event);
}

static void keymap_destroy(void* data) { heap_delete((Keymap*)data); }

PluginRef keymap_plugin(Slice<const KeyBinding> bindings, const KeymapOptions& options) {
  Keymap* km = heap_new<Keymap>();
  String err;
  if (!km->build(bindings, &err)) IW_PANIC("keymap %.*s: %s", (int)options.name.len(), options.name.ptr, err.c_str());
  PluginSpec spec;
  spec.name = options.name;
  spec.priority = options.priority;
  spec.edit_only = options.edit_only;
  spec.props.handle_key_down = keymap_hook;
  spec.data = km;
  spec.destroy_data = keymap_destroy;
  return plugin_create(spec);
}

// ------------------------------------------------------------------------------------------
// Base keymaps

namespace {

constexpr Command kBackspaceList[] = {delete_selection(), delete_char(-1), join_backward(), select_node_backward()};
constexpr Command kDeleteList[] = {delete_selection(), delete_char(1), join_forward(), select_node_forward()};
constexpr Command kBackspaceWordList[] = {delete_selection(), delete_char(-1, StepUnit::Word), join_backward(), select_node_backward()};
constexpr Command kDeleteWordList[] = {delete_selection(), delete_char(1, StepUnit::Word), join_forward(), select_node_forward()};
constexpr Command kEnterList[] = {newline_in_code(), create_paragraph_near(), lift_empty_block(), split_block()};
constexpr Command kMetaBackspaceList[] = {delete_selection(), delete_to_line_boundary(-1), join_backward(), select_node_backward()};
constexpr Command kMetaDeleteList[] = {delete_selection(), delete_to_line_boundary(1), join_forward(), select_node_forward()};
constexpr Command kCtrlKList[] = {delete_to_line_boundary(1, false), join_forward()};

constexpr Command kBackspace = chain_commands(kBackspaceList);
constexpr Command kDelete = chain_commands(kDeleteList);
constexpr Command kBackspaceWord = chain_commands(kBackspaceWordList);
constexpr Command kDeleteWord = chain_commands(kDeleteWordList);

#define IW_SHARED_KEYS                                                                                                       \
  {"Enter", chain_commands(kEnterList)}, {"Mod-Enter", exit_code()}, {"Backspace", kBackspace}, {"Shift-Backspace", kBackspace}, \
      {"Delete", kDelete}, {"Mod-a", select_all()}, {"Escape", collapse_selection()}, {"ArrowLeft", arrow(-1)},             \
      {"ArrowRight", arrow(1)}, {"Shift-ArrowLeft", arrow(-1, StepUnit::Char, true)},                                         \
      {"Shift-ArrowRight", arrow(1, StepUnit::Char, true)}, {"ArrowUp", move_vertically(-1)}, {"ArrowDown", move_vertically(1)}, \
      {"Shift-ArrowUp", move_vertically(-1, true)}, {"Shift-ArrowDown", move_vertically(1, true)},                            \
      {"Home", move_line_boundary(-1)}, {"End", move_line_boundary(1)}, {"Shift-Home", move_line_boundary(-1, true)},         \
      {"Shift-End", move_line_boundary(1, true)}, {"Mod-Alt-ArrowUp", add_cursor_vertical(-1)},                               \
      {"Mod-Alt-ArrowDown", add_cursor_vertical(1)}

const KeyBinding kPcKeymap[] = {
    IW_SHARED_KEYS,
    {"Ctrl-Backspace", kBackspaceWord},
    {"Ctrl-Delete", kDeleteWord},
    {"Ctrl-ArrowLeft", arrow(-1, StepUnit::Word)},
    {"Ctrl-ArrowRight", arrow(1, StepUnit::Word)},
    {"Shift-Ctrl-ArrowLeft", arrow(-1, StepUnit::Word, true)},
    {"Shift-Ctrl-ArrowRight", arrow(1, StepUnit::Word, true)},
    {"Ctrl-Home", move_doc_boundary(-1)},
    {"Ctrl-End", move_doc_boundary(1)},
    {"Shift-Ctrl-Home", move_doc_boundary(-1, true)},
    {"Shift-Ctrl-End", move_doc_boundary(1, true)},
};

const KeyBinding kMacKeymap[] = {
    IW_SHARED_KEYS,
    {"Alt-Backspace", chain_commands(kBackspaceWordList)},
    {"Alt-Delete", chain_commands(kDeleteWordList)},
    {"Meta-Backspace", chain_commands(kMetaBackspaceList)},
    {"Meta-Delete", chain_commands(kMetaDeleteList)},
    {"Alt-ArrowLeft", arrow(-1, StepUnit::Word)},
    {"Alt-ArrowRight", arrow(1, StepUnit::Word)},
    {"Shift-Alt-ArrowLeft", arrow(-1, StepUnit::Word, true)},
    {"Shift-Alt-ArrowRight", arrow(1, StepUnit::Word, true)},
    {"Meta-ArrowLeft", move_line_boundary(-1)},
    {"Meta-ArrowRight", move_line_boundary(1)},
    {"Shift-Meta-ArrowLeft", move_line_boundary(-1, true)},
    {"Shift-Meta-ArrowRight", move_line_boundary(1, true)},
    {"Meta-ArrowUp", move_doc_boundary(-1)},
    {"Meta-ArrowDown", move_doc_boundary(1)},
    {"Shift-Meta-ArrowUp", move_doc_boundary(-1, true)},
    {"Shift-Meta-ArrowDown", move_doc_boundary(1, true)},
    {"Ctrl-h", kBackspace},
    {"Ctrl-d", kDelete},
    {"Ctrl-k", chain_commands(kCtrlKList)},
    {"Ctrl-a", select_textblock_start()},
    {"Ctrl-e", select_textblock_end()},
    {"Ctrl-f", move_caret(1)},
    {"Ctrl-b", move_caret(-1)},
    {"Ctrl-n", move_vertically(1)},
    {"Ctrl-p", move_vertically(-1)},
};

#undef IW_SHARED_KEYS

}  // namespace

Slice<const KeyBinding> pc_base_keymap() { return {kPcKeymap, IW_COUNT(kPcKeymap)}; }
Slice<const KeyBinding> mac_base_keymap() { return {kMacKeymap, IW_COUNT(kMacKeymap)}; }

Slice<const KeyBinding> base_keymap() {
#if IW_OS_MACOS
  return mac_base_keymap();
#else
  return pc_base_keymap();
#endif
}

PluginRef base_keymap_plugin() { return keymap_plugin(base_keymap(), {.name = "baseKeymap", .priority = -100}); }

}  // namespace iw::model
