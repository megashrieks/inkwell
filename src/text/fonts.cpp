#include "text/fonts.h"
#include "text/internal/color_tables.h"
#include "text/unicode_tables.h"
#include "text/native_shape_internal.h"
#if IW_OS_LINUX
#include "text/internal/linux_bitmap_fallback.h"
#endif

#include <stdlib.h>
#if !IW_OS_WINDOWS
#include <dirent.h>
#include <sys/stat.h>
#endif

namespace iw::text {

namespace {
namespace fontsx {

struct Face {
  String path;
  const u8* data = nullptr;  // memory font (path empty)
  usize size = 0;
  u32 index = 0;
  u16 weight = 400;
  bool italic = false;
  bool tried = false;  // a load was attempted
  bool ok = false;
#if IW_OS_LINUX
  bool from_discovery = false;
#endif
  Font font;
};

// Where a family's faces come from. Windows: known files of the fonts directory with their style.
// macOS: files to open (collections contribute every font of the family). Linux: file name
// prefixes in the scanned font directories.
struct KnownFace {
  const char* file;
  u16 weight;
  bool italic;
  u8 index;
};

struct Spec {
  const char* name;  // family name (prefix) the fonts must have, "" for any
  const KnownFace* known = nullptr;
  u32 known_count = 0;
  const char* const* paths = nullptr;
  u32 path_count = 0;
};

struct Family {
  String name;
  Array<Face*> faces;
  const Spec* specs = nullptr;  // candidates in preference order, discovered on first use
  u32 spec_count = 0;
  bool discovered = false;
  const Face* matched[20] = {};  // match_family results of weights 100..1000 (by 100) x italic
};

#define IW_SPEC_KNOWN(name, faces) Spec{name, faces, IW_COUNT(faces), nullptr, 0}
#define IW_SPEC_PATHS(name, paths) Spec{name, nullptr, 0, paths, IW_COUNT(paths)}

#if IW_OS_WINDOWS
constexpr KnownFace kSegoeUI[] = {
    {"segoeuil.ttf", 300, false, 0},  {"seguili.ttf", 300, true, 0},  {"segoeuisl.ttf", 350, false, 0},
    {"seguisli.ttf", 350, true, 0},   {"segoeui.ttf", 400, false, 0}, {"segoeuii.ttf", 400, true, 0},
    {"seguisb.ttf", 600, false, 0},   {"seguisbi.ttf", 600, true, 0}, {"segoeuib.ttf", 700, false, 0},
    {"segoeuiz.ttf", 700, true, 0},   {"seguibl.ttf", 900, false, 0}, {"seguibli.ttf", 900, true, 0}};
constexpr KnownFace kGeorgia[] = {{"georgia.ttf", 400, false, 0}, {"georgiai.ttf", 400, true, 0},
                                  {"georgiab.ttf", 700, false, 0}, {"georgiaz.ttf", 700, true, 0}};
constexpr KnownFace kConsolas[] = {{"consola.ttf", 400, false, 0}, {"consolai.ttf", 400, true, 0},
                                   {"consolab.ttf", 700, false, 0}, {"consolaz.ttf", 700, true, 0}};
constexpr KnownFace kSymbol[] = {{"seguisym.ttf", 400, false, 0}};
constexpr KnownFace kEmoji[] = {{"seguiemj.ttf", 400, false, 0}};
constexpr KnownFace kHistoric[] = {{"seguihis.ttf", 400, false, 0}};
constexpr KnownFace kYaHei[] = {
    {"msyhl.ttc", 300, false, 0}, {"msyh.ttc", 400, false, 0}, {"msyhbd.ttc", 700, false, 0}};
constexpr KnownFace kYuGothic[] = {{"YuGothL.ttc", 300, false, 0}, {"YuGothR.ttc", 400, false, 0},
                                   {"YuGothM.ttc", 500, false, 0}, {"YuGothB.ttc", 700, false, 0}};
constexpr KnownFace kMalgun[] = {
    {"malgunsl.ttf", 300, false, 0}, {"malgun.ttf", 400, false, 0}, {"malgunbd.ttf", 700, false, 0}};
constexpr KnownFace kNirmala[] = {
    {"Nirmala.ttc", 350, false, 2}, {"Nirmala.ttc", 400, false, 0}, {"Nirmala.ttc", 700, false, 1}};
constexpr KnownFace kLeelawadee[] = {
    {"LeelUIsl.ttf", 350, false, 0}, {"LeelawUI.ttf", 400, false, 0}, {"LeelaUIb.ttf", 700, false, 0}};
constexpr KnownFace kEbrima[] = {{"ebrima.ttf", 400, false, 0}, {"ebrimabd.ttf", 700, false, 0}};
constexpr KnownFace kGadugi[] = {{"gadugi.ttf", 400, false, 0}, {"gadugib.ttf", 700, false, 0}};
constexpr KnownFace kArial[] = {{"arial.ttf", 400, false, 0}, {"ariali.ttf", 400, true, 0},
                                {"arialbd.ttf", 700, false, 0}, {"arialbi.ttf", 700, true, 0}};
constexpr KnownFace kTimes[] = {{"times.ttf", 400, false, 0}, {"timesi.ttf", 400, true, 0},
                                {"timesbd.ttf", 700, false, 0}, {"timesbi.ttf", 700, true, 0}};
constexpr KnownFace kTahoma[] = {{"tahoma.ttf", 400, false, 0}, {"tahomabd.ttf", 700, false, 0}};
constexpr KnownFace kCambriaMath[] = {{"cambria.ttc", 400, false, 1}};
constexpr KnownFace kSimSunExtB[] = {{"simsunb.ttf", 400, false, 0}};

constexpr Spec kSans[] = {IW_SPEC_KNOWN("Segoe UI", kSegoeUI)};
constexpr Spec kSerif[] = {IW_SPEC_KNOWN("Georgia", kGeorgia)};
constexpr Spec kMono[] = {IW_SPEC_KNOWN("Consolas", kConsolas)};
// The order DirectWrite's system fallback picks in Chromium (measured with Edge: Hebrew, Arabic,
// arrows and card suits come from Times New Roman, Thai from Tahoma, stars, triangles and check
// marks from Segoe UI Symbol, Hangul from Malgun Gothic), then broader coverage.
constexpr Spec kFallbacks[] = {
    IW_SPEC_KNOWN("Times New Roman", kTimes),    IW_SPEC_KNOWN("Segoe UI Symbol", kSymbol),
    IW_SPEC_KNOWN("Segoe UI Emoji", kEmoji),     IW_SPEC_KNOWN("Tahoma", kTahoma),
    IW_SPEC_KNOWN("Segoe UI", kSegoeUI),         IW_SPEC_KNOWN("Segoe UI Historic", kHistoric),
    IW_SPEC_KNOWN("Microsoft YaHei", kYaHei),    IW_SPEC_KNOWN("Yu Gothic", kYuGothic),
    IW_SPEC_KNOWN("Malgun Gothic", kMalgun),     IW_SPEC_KNOWN("Nirmala UI", kNirmala),
    IW_SPEC_KNOWN("Leelawadee UI", kLeelawadee), IW_SPEC_KNOWN("Ebrima", kEbrima),
    IW_SPEC_KNOWN("Gadugi", kGadugi),            IW_SPEC_KNOWN("Arial", kArial),
    IW_SPEC_KNOWN("Cambria Math", kCambriaMath), IW_SPEC_KNOWN("SimSun-ExtB", kSimSunExtB)};
constexpr bool kSansFirst = false;  // the chain above starts where DirectWrite starts
#elif IW_OS_MACOS
#define IW_SYS "/System/Library/Fonts/"
#define IW_SUP "/System/Library/Fonts/Supplemental/"
constexpr const char* kSystemFont[] = {IW_SYS "SFNS.ttf", IW_SYS "SFNSItalic.ttf"};
constexpr const char* kHelveticaNeue[] = {IW_SYS "HelveticaNeue.ttc"};
constexpr const char* kHelvetica[] = {IW_SYS "Helvetica.ttc"};
constexpr const char* kArial[] = {IW_SUP "Arial.ttf", IW_SUP "Arial Bold.ttf", IW_SUP "Arial Italic.ttf",
                                  IW_SUP "Arial Bold Italic.ttf"};
constexpr const char* kGeorgia[] = {IW_SUP "Georgia.ttf", IW_SUP "Georgia Bold.ttf", IW_SUP "Georgia Italic.ttf",
                                    IW_SUP "Georgia Bold Italic.ttf"};
constexpr const char* kTimes[] = {IW_SYS "Times.ttc"};
constexpr const char* kMenlo[] = {IW_SYS "Menlo.ttc"};
constexpr const char* kCourierNew[] = {IW_SUP "Courier New.ttf", IW_SUP "Courier New Bold.ttf",
                                       IW_SUP "Courier New Italic.ttf", IW_SUP "Courier New Bold Italic.ttf"};
constexpr const char* kAppleSymbols[] = {IW_SYS "Apple Symbols.ttf"};
constexpr const char* kArialUnicode[] = {IW_SUP "Arial Unicode.ttf"};
constexpr const char* kPingFang[] = {IW_SYS "PingFang.ttc"};
constexpr const char* kHiragino[] = {IW_SYS "\xE3\x83\x92\xE3\x83\xA9\xE3\x82\xAE\xE3\x83\x8E\xE8\xA7\x92\xE3\x82\xB4"
                                            "\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF W3.ttc",
                                     IW_SYS "\xE3\x83\x92\xE3\x83\xA9\xE3\x82\xAE\xE3\x83\x8E\xE8\xA7\x92\xE3\x82\xB4"
                                            "\xE3\x82\xB7\xE3\x83\x83\xE3\x82\xAF W6.ttc"};
constexpr const char* kSDGothic[] = {IW_SYS "AppleSDGothicNeo.ttc"};
constexpr const char* kHeiti[] = {IW_SYS "STHeiti Light.ttc", IW_SYS "STHeiti Medium.ttc"};
constexpr const char* kGeneva[] = {IW_SYS "Geneva.ttf"};
constexpr const char* kDevanagari[] = {IW_SYS "Kohinoor.ttc", IW_SUP "Devanagari Sangam MN.ttc"};
constexpr const char* kThai[] = {IW_SYS "Thonburi.ttc", IW_SUP "Thonburi.ttc"};
constexpr const char* kAppleEmoji[] = {IW_SYS "Apple Color Emoji.ttc"};

constexpr Spec kSans[] = {IW_SPEC_PATHS("", kSystemFont), IW_SPEC_PATHS("Helvetica Neue", kHelveticaNeue),
                          IW_SPEC_PATHS("Helvetica", kHelvetica), IW_SPEC_PATHS("Arial", kArial)};
constexpr Spec kSerif[] = {IW_SPEC_PATHS("Georgia", kGeorgia), IW_SPEC_PATHS("Times", kTimes)};
constexpr Spec kMono[] = {IW_SPEC_PATHS("Menlo", kMenlo), IW_SPEC_PATHS("Courier New", kCourierNew)};
constexpr Spec kFallbacks[] = {
    IW_SPEC_PATHS("Apple Symbols", kAppleSymbols), IW_SPEC_PATHS("Arial Unicode", kArialUnicode),
    IW_SPEC_PATHS("PingFang", kPingFang),          IW_SPEC_PATHS("Hiragino", kHiragino),
    IW_SPEC_PATHS("Apple SD Gothic Neo", kSDGothic), IW_SPEC_PATHS("Heiti", kHeiti),
    IW_SPEC_PATHS("Geneva", kGeneva),              IW_SPEC_PATHS("Menlo", kMenlo),
    IW_SPEC_PATHS("Apple Color Emoji", kAppleEmoji)};
constexpr Spec kScriptFallbacks[] = {IW_SPEC_PATHS("", kDevanagari), IW_SPEC_PATHS("", kThai)};
constexpr bool kSansFirst = true;
#undef IW_SYS
#undef IW_SUP
#else
constexpr const char* kDejaVuSans[] = {"DejaVuSans.", "DejaVuSans-"};
constexpr const char* kNotoSans[] = {"NotoSans-", "NotoSans["};
constexpr const char* kLiberationSans[] = {"LiberationSans-"};
constexpr const char* kDejaVuSerif[] = {"DejaVuSerif.", "DejaVuSerif-"};
constexpr const char* kNotoSerif[] = {"NotoSerif-", "NotoSerif["};
constexpr const char* kLiberationSerif[] = {"LiberationSerif-"};
constexpr const char* kDejaVuMono[] = {"DejaVuSansMono"};
constexpr const char* kLiberationMono[] = {"LiberationMono-"};
constexpr const char* kNotoMono[] = {"NotoSansMono-", "NotoSansMono["};
constexpr const char* kNotoSymbols[] = {"NotoSansSymbols-", "NotoSansSymbols["};
constexpr const char* kNotoSymbols2[] = {"NotoSansSymbols2-"};
constexpr const char* kNotoCJK[] = {"NotoSansCJK"};
constexpr const char* kDroid[] = {"DroidSansFallback"};
constexpr const char* kWenQuanYi[] = {"wqy-zenhei"};
constexpr const char* kFreeSans[] = {"FreeSans"};
constexpr const char* kSymbola[] = {"Symbola"};
constexpr const char* kDevanagari[] = {"NotoSansDevanagari"};
constexpr const char* kThai[] = {"NotoSansThai-", "NotoSansThai["};
constexpr const char* kNotoEmoji[] = {"NotoColorEmoji"};

constexpr Spec kSans[] = {IW_SPEC_PATHS("DejaVu Sans", kDejaVuSans), IW_SPEC_PATHS("Noto Sans", kNotoSans),
                          IW_SPEC_PATHS("Liberation Sans", kLiberationSans)};
constexpr Spec kSerif[] = {IW_SPEC_PATHS("DejaVu Serif", kDejaVuSerif), IW_SPEC_PATHS("Noto Serif", kNotoSerif),
                           IW_SPEC_PATHS("Liberation Serif", kLiberationSerif)};
constexpr Spec kMono[] = {IW_SPEC_PATHS("DejaVu Sans Mono", kDejaVuMono),
                          IW_SPEC_PATHS("Liberation Mono", kLiberationMono),
                          IW_SPEC_PATHS("Noto Sans Mono", kNotoMono)};
constexpr Spec kFallbacks[] = {
    IW_SPEC_PATHS("DejaVu Sans", kDejaVuSans),       IW_SPEC_PATHS("Noto Sans", kNotoSans),
    IW_SPEC_PATHS("Noto Sans Symbols", kNotoSymbols), IW_SPEC_PATHS("Noto Sans Symbols 2", kNotoSymbols2),
    IW_SPEC_PATHS("Noto Sans CJK", kNotoCJK),         IW_SPEC_PATHS("Droid Sans Fallback", kDroid),
    IW_SPEC_PATHS("WenQuanYi Zen Hei", kWenQuanYi),   IW_SPEC_PATHS("FreeSans", kFreeSans),
    IW_SPEC_PATHS("Symbola", kSymbola),             IW_SPEC_PATHS("Noto Color Emoji", kNotoEmoji)};
constexpr Spec kScriptFallbacks[] = {IW_SPEC_PATHS("Noto Sans Devanagari", kDevanagari),
                                     IW_SPEC_PATHS("Noto Sans Thai", kThai)};
constexpr bool kSansFirst = true;  // fontconfig's fallback starts with the sans family
#endif
#undef IW_SPEC_KNOWN
#undef IW_SPEC_PATHS

}  // namespace fontsx
}  // namespace

struct FontCollection {
  Array<native_shape::FaceHandle> native_faces;  // populated only by native shaping
  u64 revision = 0;
  fontsx::Family generic[3];
  Array<fontsx::Family*> fallbacks;
#if IW_OS_LINUX
  HashMap<u64, const fontsx::Face*> covering;  // code point and style -> covering face (null caches a miss)
#else
  HashMap<u32, u8> char_family;  // code point -> 1 + chain index of the family drawing it, 0: none
#endif
  bool sans_first = true;        // the fallback chain starts with the sans family
  Array<String> files;           // Linux: font files of the scanned directories
  bool scanned = false;
#if IW_OS_LINUX
  bool color_fallback_scanned = false;
#endif
#if !IW_OS_WINDOWS
  bool script_fallbacks = false;
#endif
  u32 faces_loaded = 0;
  u32 fallback_chars = 0;
  u64 load_ns = 0;
  u64 discover_ns = 0;
};

namespace label_internal {
u64 font_revision(const FontCollection* c) { return c->revision; }
}

native_shape::FaceHandle* native_shape::lookup(FontCollection* c, const Font& font, FaceHandle* temporary) {
#ifdef IW_TEST_NATIVE_FACE_LOOKUP
  IW_TEST_NATIVE_FACE_LOOKUP();
#endif
  if (c) {
    for (auto& h : c->native_faces) if (h.font == &font) return &h;
    auto remember = [&](const fontsx::Face* f) {
      c->native_faces.push(FaceHandle(&f->font));
      return &c->native_faces.last();
    };
    for (const auto& family : c->generic)
      for (auto* f : family.faces) if (&f->font == &font) return remember(f);
    for (const auto* family : c->fallbacks)
      for (auto* f : family->faces) if (&f->font == &font) return remember(f);
  }
  // A caller-supplied face outside the collection has only the duration of this call.
  *temporary = FaceHandle(&font);
  return temporary;
}

namespace {
namespace fontsx {

bool load(FontCollection* c, Face* f) {
  if (f->tried) return f->ok;
  f->tried = true;
  u64 t0 = time_ns();
  f->ok = f->data ? font_init(&f->font, f->data, f->size, f->index) : font_load(&f->font, f->path.str(), f->index);
  c->load_ns += time_ns() - t0;
  c->faces_loaded += f->ok;
  return f->ok;
}

bool usable(const Face* f) { return !f->tried || f->ok; }

// Rank of a face weight for a requested weight (CSS Fonts 4 font matching): lower is preferred.
i32 weight_rank(i32 want, i32 have) {
  if (have == want) return 0;
  if (want >= 400 && want <= 500) {
    if (have > want && have <= 500) return have - want;  // up to 500 first
    if (have < want) return 1000 + want - have;           // then lighter, descending
    return 2000 + have - want;                            // then heavier than 500
  }
  if (want < 400) return have < want ? want - have : 1000 + have - want;
  return have > want ? have - want : 1000 + want - have;
}

// Prefer normal width in discovered Linux families, then the requested style and nearest weight.
template<bool covering = false>
i32 pick(const Family& fam, u16 weight, bool italic, [[maybe_unused]] u32 cp = 0) {
  i32 best = -1, best_group = 0, best_weight = 0;
  for (u32 i = 0; i < fam.faces.len; i++) {
    const Face* f = fam.faces[i];
    if (!usable(f)) continue;
    i32 group = f->italic != italic;
#if IW_OS_LINUX
    if constexpr (covering) {
      // Discovered faces are already loaded. Explicit faces keep their normal style matching.
      if (!f->from_discovery || !font_glyph(f->font, cp)) continue;
    }
    if (f->from_discovery && f->font.width != 5) group += 2;
#endif
    i32 rank = weight_rank(weight, f->weight);
    if (best >= 0 && group == best_group && rank == best_weight) {
#if IW_OS_LINUX
      const Face* prev = fam.faces[(u32)best];
      if (!f->from_discovery || !prev->from_discovery || f->font.width >= prev->font.width) continue;
#else
      continue;
#endif
    }
    if (best >= 0 && (group > best_group || (group == best_group && rank > best_weight))) continue;
    best = (i32)i;
    best_group = group;
    best_weight = rank;
  }
  return best;
}

FaceRef face_ref(const Face* f, FontStyle s) {
  u8 synth = SynthNone;
  if (s.weight > f->weight + 200) synth |= SynthBold;
  if (s.italic && !f->font.italic) synth |= SynthOblique;
  return {&f->font, synth};
}

// The loaded face of fam for a style, skipping faces that fail to load.
const Face* match_family(FontCollection* c, Family& fam, FontStyle s) {
  u32 slot = s.weight % 100 == 0 && s.weight >= 100 && s.weight <= 1000 ? (s.weight / 100u - 1) * 2 + s.italic : 20;
  if (slot < 20 && fam.matched[slot]) return fam.matched[slot];
  for (;;) {
    i32 i = pick(fam, s.weight, s.italic);
    if (i < 0) return nullptr;
    const Face* f = fam.faces[(u32)i];
    if (load(c, fam.faces[(u32)i])) {
      if (slot < 20) fam.matched[slot] = f;
      return f;
    }
  }
}

#if !IW_OS_WINDOWS
bool has_face(const Family& fam, const Font& font) {
  for (const Face* f : fam.faces) {
#if IW_OS_LINUX
    if (f->font.width != font.width) continue;
#endif
    if (f->weight == font.weight && f->italic == font.italic) return true;
  }
  return false;
}

#if IW_OS_LINUX
bool family_prefix(Str family, Str prefix) {
  auto next = [](Str s, usize& i) -> char {
    while (i < s.len()) {
      char ch = s[i++];
      if (ch != ' ' && ch != '-') return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
    }
    return 0;
  };
  usize a = 0, b = 0;
  while (char ch = next(prefix, b))
    if (next(family, a) != ch) return false;
  return true;
}
#endif

// Keep discovered faces loaded: discovery had to open them anyway.
void add_file(FontCollection* c, Family& fam, Str path, Str name) {
  FileMap m;
  if (!file_map(path, &m)) return;
  u32 n = font_count(m.data, m.size);
  file_unmap(&m);
  String family;
  for (u32 i = 0; i < n && i < 64; i++) {
    Face* f = heap_new<Face>();
    f->path.append(path);
    f->index = i;
#if IW_OS_LINUX
    f->from_discovery = true;
#endif
    bool keep = load(c, f);
    if (keep && name.len()) {
      keep = font_family_name(f->font, &family);
#if IW_OS_LINUX
      keep = keep && family_prefix(family.str(), name);
#else
      keep = keep && starts_with(family.str(), name);
#endif
    }
#if !IW_OS_LINUX
    keep = keep && (f->font.width == 5 || f->font.width == 0);
#endif
    keep = keep && !has_face(fam, f->font);  // the first of duplicates wins
    if (!keep) {
      if (f->ok) {
        font_unload(&f->font);
        c->faces_loaded--;
      }
      heap_delete(f);
      continue;
    }
    f->weight = f->font.weight;
    f->italic = f->font.italic;
    fam.faces.push(f);
  }
}

#endif

#if IW_OS_WINDOWS
void windows_fonts_dir(String* out) {
  const char* w = getenv("WINDIR");
  out->append(w && *w ? cstr(w) : Str("C:\\Windows"));
  out->append("\\Fonts\\");
}
#elif IW_OS_LINUX
bool font_extension(const char* name) {
  usize n = strlen(name);
  if (n < 5 || name[n - 4] != '.') return false;
  char e[3] = {(char)(name[n - 3] | 0x20), (char)(name[n - 2] | 0x20), (char)(name[n - 1] | 0x20)};
  return (e[0] == 't' && e[1] == 't' && (e[2] == 'f' || e[2] == 'c')) || (e[0] == 'o' && e[1] == 't' && e[2] == 'f');
}

void scan_dir(Array<String>* out, const char* dir, u32 depth) {
  DIR* d = opendir(dir);
  if (!d) return;
  while (dirent* e = readdir(d)) {
    if (e->d_name[0] == '.') continue;
    String path;
    path.append(cstr(dir));
    if (path.len() && path.str()[path.len() - 1] != '/') path.append('/');
    path.append(cstr(e->d_name));
    bool is_dir = e->d_type == DT_DIR;
    if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
      struct stat st;
      is_dir = stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
    }
    if (is_dir) {
      if (depth < 8) scan_dir(out, path.c_str(), depth + 1);  // the limit also stops symlink cycles
    } else if (font_extension(e->d_name)) {
      out->push(move(path));
    }
  }
  closedir(d);
}

// Font directories: <dir> elements of FONTCONFIG_FILE (or /etc/fonts/fonts.conf,
// /etc/fonts/local.conf, and the user's fontconfig/fonts.conf), prefix="xdg" and ~ expanded,
// then the standard directories. Duplicates are skipped.
void font_dirs(Array<String>* dirs) {
  auto strip_slash = [](Str s) {
    while (s.len() > 1 && s[s.len() - 1] == '/') s = sub(s, 0, s.len() - 1);
    return s;
  };
  const char* home_env = getenv("HOME");
  Str home = home_env && *home_env ? strip_slash(cstr(home_env)) : Str();
  const char* xdg = getenv("XDG_DATA_HOME");
  String xdg_home;
  if (xdg && *xdg) {
    xdg_home.append(strip_slash(cstr(xdg)));
  } else if (home.len()) {
    if (!(home.len() == 1 && home[0] == '/')) xdg_home.append(home);
    xdg_home.append("/.local/share");
  }
  auto add = [&](Str prefix, Str dir) {
    prefix = strip_slash(prefix);
    dir = strip_slash(dir);
    if (!dir.len()) return;
    String d;
    if (starts_with(dir, "~/") && home.len()) {
      if (!(home.len() == 1 && home[0] == '/')) d.append(home);
      d.append(sub(dir, 1));
    } else if (dir == "~" && home.len()) {
      d.append(home);
    } else {
      if (prefix.len()) {
        if (!(prefix.len() == 1 && prefix[0] == '/' && dir[0] == '/')) d.append(prefix);
        if (prefix[prefix.len() - 1] != '/' && dir[0] != '/') d.append('/');
      }
      d.append(dir);
    }
    if (d.len()) {
      Str norm = strip_slash(d.str());
      d.buf.len = (u32)norm.len() + 1;
      d.buf[norm.len()] = 0;
    }
    for (const String& e : *dirs)
      if (e.str() == d.str()) return;
    dirs->push(move(d));
  };
  auto parse_conf = [&](const char* path) {
    Array<u8> conf;
    if (!file_read(cstr(path), &conf)) return;
    Str s((const char*)conf.data, conf.len);
    usize pos = 0;
    while (pos < s.len()) {
      isize at = find(s, Str("<dir"), pos);
      if (at < 0) break;
      isize cmt = find(s, Str("<!--"), pos);
      if (cmt >= 0 && cmt < at) {
        isize cend = find(s, Str("-->"), (usize)cmt + 4);
        if (cend < 0) break;
        pos = (usize)cend + 3;
        continue;
      }
      usize after = (usize)at + 4;
      if (after < s.len() && s[after] != '>' && s[after] != ' ' && s[after] != '\t' && s[after] != '\n' && s[after] != '\r') {
        pos = after;
        continue;
      }
      isize gt = find(s, '>', after);
      if (gt < 0) break;
      if (gt > (isize)after && s[gt - 1] == '/') {
        pos = (usize)gt + 1;
        continue;
      }
      isize end = find(s, Str("</dir>"), (usize)gt);
      if (end < 0) break;
      pos = (usize)end + 6;
      Str attrs = sub(s, (usize)at, (usize)(gt - at)), dir = sub(s, (usize)gt + 1, (usize)(end - gt - 1));
      while (dir.len() && (dir[0] == ' ' || dir[0] == '\n' || dir[0] == '\r' || dir[0] == '\t')) dir = sub(dir, 1);
      while (dir.len() && (dir[dir.len() - 1] == ' ' || dir[dir.len() - 1] == '\n' || dir[dir.len() - 1] == '\r' ||
                           dir[dir.len() - 1] == '\t'))
        dir = sub(dir, 0, dir.len() - 1);
      if (!dir.len()) continue;
      if (find(attrs, Str("\"xdg\"")) >= 0 || find(attrs, Str("'xdg'")) >= 0) {
        if (xdg_home.len()) add(xdg_home.str(), dir);
      } else {
        add({}, dir);
      }
    }
  };
  const char* fc_file = getenv("FONTCONFIG_FILE");
  if (fc_file && *fc_file) {
    parse_conf(fc_file);
  } else {
    parse_conf("/etc/fonts/fonts.conf");
    parse_conf("/etc/fonts/local.conf");
    const char* xdg_cfg = getenv("XDG_CONFIG_HOME");
    String user_conf;
    if (xdg_cfg && *xdg_cfg) {
      Str cfg = strip_slash(cstr(xdg_cfg));
      if (!(cfg.len() == 1 && cfg[0] == '/')) user_conf.append(cfg);
      user_conf.append("/fontconfig/fonts.conf");
    } else if (home.len()) {
      if (!(home.len() == 1 && home[0] == '/')) user_conf.append(home);
      user_conf.append("/.config/fontconfig/fonts.conf");
    }
    if (user_conf.len()) parse_conf(user_conf.c_str());
  }
  add({}, "/usr/share/fonts");
  add({}, "/usr/local/share/fonts");
  if (xdg_home.len()) add(xdg_home.str(), "fonts");
  add({}, "~/.fonts");
}

void scan(FontCollection* c) {
  if (c->scanned) return;
  c->scanned = true;
  Array<String> dirs;
  font_dirs(&dirs);
  for (const String& d : dirs) scan_dir(&c->files, d.c_str(), 0);
}

Str base_name(Str path) {
  usize i = path.len();
  while (i > 0 && path[i - 1] != '/') i--;
  return sub(path, i);
}

u16 sfnt_be16(const u8* p) { return (u16)((u32)p[0] << 8 | p[1]); }
u32 sfnt_be32(const u8* p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

// Fast SFNT directory check for a face carrying a supported color table (COLR v0+CPAL, sbix v1,
// or CBDT+CBLC v3), matching color_init's table validation and find_table's EOF length clamping.
bool has_color_table(const u8* data, usize size, u32 index) {
  if (size < 12 || size > 0x7FFFFFFFu) return false;
  u32 dir = 0;
  if (sfnt_be32(data) == ot_tag('t', 't', 'c', 'f')) {
    u32 count = sfnt_be32(data + 8);
    if (index >= count || (u64)12 + (u64)(index + 1) * 4 > size) return false;
    dir = sfnt_be32(data + 12 + index * 4);
  } else if (index != 0) {
    return false;
  }
  if (dir > size - 12) return false;
  u32 sfnt = sfnt_be32(data + dir);
  if (sfnt != 0x00010000u && sfnt != ot_tag('O', 'T', 'T', 'O') && sfnt != ot_tag('t', 'r', 'u', 'e')) return false;
  u32 num = sfnt_be16(data + dir + 4);
  if ((u64)dir + 12 + (u64)num * 16 > size) return false;
  u32 colr_off = 0, colr_len = 0, cpal_off = 0, cpal_len = 0;
  u32 sbix_off = 0, sbix_len = 0, cbdt_off = 0, cbdt_len = 0, cblc_off = 0, cblc_len = 0;
  for (u32 i = 0; i < num; i++) {
    const u8* rec = data + dir + 12 + i * 16;
    u32 tag = sfnt_be32(rec);
    u32 off = sfnt_be32(rec + 8);
    u32 len = sfnt_be32(rec + 12);
    if (off > size) continue;
    len = (u32)min<usize>(len, size - off);
    if (tag == ot_tag('C', 'O', 'L', 'R')) {
      colr_off = off;
      colr_len = len;
    } else if (tag == ot_tag('C', 'P', 'A', 'L')) {
      cpal_off = off;
      cpal_len = len;
    } else if (tag == ot_tag('s', 'b', 'i', 'x')) {
      sbix_off = off;
      sbix_len = len;
    } else if (tag == ot_tag('C', 'B', 'D', 'T')) {
      cbdt_off = off;
      cbdt_len = len;
    } else if (tag == ot_tag('C', 'B', 'L', 'C')) {
      cblc_off = off;
      cblc_len = len;
    }
  }
  if (detail::valid_colr_v0({data + colr_off, colr_len}, {data + cpal_off, cpal_len})) return true;
  if (detail::valid_sbix({data + sbix_off, sbix_len})) return true;
  if (detail::valid_cbdt({data + cblc_off, cblc_len}, {data + cbdt_off, cbdt_len})) return true;
  return false;
}

bool collection_has_path(const FontCollection* c, Str path, u32 index) {
  auto has = [&](const Family& fam) {
    for (const Face* f : fam.faces)
      if (f->index == index && f->path.str() == path) return true;
    return false;
  };
  for (const Family& fam : c->generic)
    if (has(fam)) return true;
  for (const Family* fam : c->fallbacks)
    if (has(*fam)) return true;
  return false;
}

// Lazily discovers any installed color font not matched by NotoColorEmoji's filename prefix.
// Only runs on the first Emoji_Presentation miss that found no color face in the standard chain.
void discover_color_fallback(FontCollection* c) {
  if (c->color_fallback_scanned) return;
  c->color_fallback_scanned = true;
  u64 t0 = time_ns();
  scan(c);
  bool added = false;
  for (const String& file : c->files) {
    if (!font_extension(file.c_str())) continue;
    FileMap m;
    if (!file_map(file.str(), &m)) continue;
    u32 n = font_count(m.data, m.size);
    Array<u32> indices;
    for (u32 i = 0; i < n && i < 64; i++)
      if (has_color_table(m.data, m.size, i)) indices.push(i);
    file_unmap(&m);
    for (u32 idx : indices) {
      if (collection_has_path(c, file.str(), idx)) continue;
      Face* f = heap_new<Face>();
      f->path.append(file.str());
      f->index = idx;
      f->from_discovery = true;
      if (!load(c, f) || !f->font.color) {
        if (f->ok) {
          font_unload(&f->font);
          c->faces_loaded--;
        }
        heap_delete(f);
        continue;
      }
      f->weight = f->font.weight;
      f->italic = f->font.italic;
      Family* fam = heap_new<Family>();
      fam->discovered = true;
      font_family_name(f->font, &fam->name);
      fam->faces.push(f);
      c->fallbacks.push(fam);
      added = true;
    }
  }
  if (added) {
    c->covering.clear();
    c->revision++;
  }
  c->discover_ns += time_ns() - t0;
}
#endif

// Fills fam from its first spec that yields faces.
void discover(FontCollection* c, Family& fam) {
  if (fam.discovered) return;
  fam.discovered = true;
  u64 t0 = time_ns();
  for (u32 s = 0; s < fam.spec_count && !fam.faces.len; s++) {
    const Spec& spec = fam.specs[s];
#if IW_OS_WINDOWS
    String dir;
    windows_fonts_dir(&dir);
    for (u32 i = 0; i < spec.known_count; i++) {
      const KnownFace& k = spec.known[i];
      Face* f = heap_new<Face>();
      f->path.append(dir.str());
      f->path.append(cstr(k.file));
      f->index = k.index;
      f->weight = k.weight;
      f->italic = k.italic;
      fam.faces.push(f);
    }
#elif IW_OS_MACOS
    for (u32 i = 0; i < spec.path_count; i++) add_file(c, fam, cstr(spec.paths[i]), cstr(spec.name));
#else
    scan(c);
    for (const String& file : c->files) {
      Str b = base_name(file.str());
      for (u32 i = 0; i < spec.path_count; i++) {
        if (!starts_with(b, cstr(spec.paths[i]))) continue;
        add_file(c, fam, file.str(), cstr(spec.name));
        break;
      }
    }
#endif
    if (fam.faces.len) {
      fam.name.clear();
      if (spec.name[0]) fam.name.append(cstr(spec.name));
      else if (load(c, fam.faces[0])) font_family_name(fam.faces[0]->font, &fam.name);  // the system font
    }
  }
  c->discover_ns += time_ns() - t0;
}

void destroy_family(Family& fam) {
  for (Face* f : fam.faces) {
    font_unload(&f->font);
    heap_delete(f);
  }
  fam.faces.release();
}

// Families tried for a missing code point: the sans family (unless the platform's chain starts
// elsewhere), then the fallback families.
u32 chain_length(const FontCollection* c) { return (c->sans_first ? 1 : 0) + c->fallbacks.len; }
Family& chain_family(FontCollection* c, u32 i) {
  if (c->sans_first) return i == 0 ? c->generic[(u32)Generic::Sans] : *c->fallbacks[i - 1];
  return *c->fallbacks[i];
}

}  // namespace fontsx
}  // namespace

FontCollection* fonts_create() { return heap_new<FontCollection>(); }

namespace {
constexpr bool emoji_presentation_bounds_ok() {
  for (const ucd::CodeRange& range : ucd::kEmojiPresentation) {
    bool in_low = range.first >= 0x231A && range.last <= 0x2B55;
    bool in_high = range.first >= 0x1F004 && range.last <= 0x1FAF8;
    if (!in_low && !in_high) return false;
  }
  return true;
}
static_assert(emoji_presentation_bounds_ok());

// Emoji_Presentation: drawn as emoji by default, so a font with color glyphs for it is preferred to
// earlier families in the chain that only have an outline.
bool emoji_presentation(u32 cp) {
  if (cp < 0x231A || (cp > 0x2B55 && cp < 0x1F004) || cp > 0x1FAF8) return false;
  const ucd::CodeRange* r = ucd::kEmojiPresentation;
  u32 lo = 0, hi = IW_COUNT(ucd::kEmojiPresentation);
  while (lo < hi) {
    u32 mid = lo + (hi - lo) / 2;
    if (r[mid].last < cp) lo = mid + 1;
    else hi = mid;
  }
  return lo < IW_COUNT(ucd::kEmojiPresentation) && r[lo].first <= cp;
}
}  // namespace

#if IW_OS_LINUX
namespace bitmap_discovery {
bool covers(const u8* data, usize size, u32 index, u32 cp);

void enumerate(FontCollection* c, u32 cp, Visit visit, void* context) {
  fontsx::scan(c);
  for (const String& path : c->files) {
    FileMap m;
    if (!file_map(path.str(), &m)) continue;
    u32 count = min(font_count(m.data, m.size), 64u);  // same per-collection limit as outline discovery
    for (u32 i = 0; i < count; i++)
      if (covers(m.data, m.size, i, cp)) visit(context, path.str(), i);
    file_unmap(&m);
  }
}
}  // namespace bitmap_discovery
#endif

FontCollection* fonts_create_system() {
  using namespace fontsx;
  FontCollection* c = fonts_create();
  c->sans_first = kSansFirst;
  const Spec* specs[3] = {kSans, kSerif, kMono};
  const u32 counts[3] = {IW_COUNT(kSans), IW_COUNT(kSerif), IW_COUNT(kMono)};
  for (u32 g = 0; g < 3; g++) {
    c->generic[g].specs = specs[g];
    c->generic[g].spec_count = counts[g];
  }
  for (const Spec& s : kFallbacks) {
    Family* fam = heap_new<Family>();
    fam->specs = &s;
    fam->spec_count = 1;
    c->fallbacks.push(fam);
  }
  return c;
}

FontCollection* fonts_system() {
  static FontCollection* system = nullptr;
  if (!system) system = fonts_create_system();
  return system;
}

void fonts_destroy(FontCollection* c) {
  if (!c) return;
  for (auto& h : c->native_faces) if (h.release) h.release(h.object);
  for (fontsx::Family& f : c->generic) fontsx::destroy_family(f);
  for (fontsx::Family* f : c->fallbacks) {
    fontsx::destroy_family(*f);
    heap_delete(f);
  }
  heap_delete(c);
}

bool fonts_add(FontCollection* c, Generic family, bool fallback, Str path, const u8* data, usize size, u32 index) {
  using namespace fontsx;
  Face* f = heap_new<Face>();
  f->path.append(path);
  f->data = data;
  f->size = size;
  f->index = index;
  if (!load(c, f)) {
    heap_delete(f);
    return false;
  }
  f->weight = f->font.weight;
  f->italic = f->font.italic;
  Family* fam = &c->generic[(u32)family];
  if (fallback) {
    fam = heap_new<Family>();
    c->fallbacks.push(fam);
  }
  fam->discovered = true;
  if (!fam->name.len()) font_family_name(f->font, &fam->name);
  fam->faces.push(f);
  memset(fam->matched, 0, sizeof fam->matched);
#if IW_OS_LINUX
  c->covering.clear();
#else
  c->char_family.clear();
#endif
  c->revision++;
  return true;
}

FaceRef fonts_match(FontCollection* c, FontStyle s) {
  using namespace fontsx;
  Family& fam = c->generic[(u32)s.family];
  discover(c, fam);
  if (const Face* f = match_family(c, fam, s)) return face_ref(f, s);
  for (u32 i = 0; i < chain_length(c); i++) {  // no usable face: any font is better than nothing
    Family& alt = chain_family(c, i);
    discover(c, alt);
    if (const Face* f = match_family(c, alt, s)) return face_ref(f, s);
  }
  return {};
}

FaceRef fonts_fallback(FontCollection* c, FontStyle s, FaceRef primary, u32 cp) {
  using namespace fontsx;
#if !IW_OS_WINDOWS
  // Only system collections get these extra families, and only on the first complex-script miss.
  if (((cp >= 0x900 && cp <= 0x97f) || (cp >= 0xe01 && cp <= 0xe5b)) &&
      c->generic[0].specs && !c->script_fallbacks) {
    for (const Spec& spec : kScriptFallbacks) {
      Family* fam = heap_new<Family>();
      fam->specs = &spec;
      fam->spec_count = 1;
      c->fallbacks.push(fam);
    }
    c->script_fallbacks = true;
  }
#endif
#if IW_OS_LINUX
  const u64 key = ((u64)cp << 32) | ((u32)s.family << 17) | ((u32)s.weight << 1) | s.italic;
  const Face* found = nullptr;
  if (const Face** cached = c->covering.find(key)) {
    found = *cached;
  } else {
    c->fallback_chars++;
    auto discovered_cover = [&](const Family& fam) -> const Face* {
      i32 alt = pick<true>(fam, s.weight, s.italic, cp);
      return alt < 0 ? nullptr : fam.faces[(u32)alt];
    };
    // Sans already heads the Linux chain. For Serif/Mono, try a covering width
    // in the requested family before leaving it for another family.
    // An emoji takes the first color face covering it, else the first face.
    bool emoji = emoji_presentation(cp);
    const Face* outline = nullptr;
    auto take = [&](const Face* f) {
      if (!f) return;
      if (emoji) {
        u16 g = font_glyph(f->font, cp);
        if (!f->font.color || !g || !detail::font_has_color_glyph(f->font, g)) {
          if (!outline) outline = f;
          return;
        }
      }
      found = f;
    };
    if (s.family != Generic::Sans) {
      Family& requested = c->generic[(u32)s.family];
      discover(c, requested);
      take(discovered_cover(requested));
    }
    u32 tried = 0;
    for (; !found && tried < chain_length(c); tried++) {
      Family& fam = chain_family(c, tried);
      discover(c, fam);
      const Face* f = match_family(c, fam, s);
      if (!f) continue;
      take(font_glyph(f->font, cp) ? f : discovered_cover(fam));
    }
    if (emoji && !found && c->generic[0].specs && !c->color_fallback_scanned) {
      discover_color_fallback(c);
      for (; !found && tried < chain_length(c); tried++) {
        Family& fam = chain_family(c, tried);
        discover(c, fam);
        const Face* f = match_family(c, fam, s);
        if (!f) continue;
        take(font_glyph(f->font, cp) ? f : discovered_cover(fam));
      }
    }
    if (!found) found = outline;
    c->covering.set(key, found);
  }
  return found ? face_ref(found, s) : primary;
#else
  bool added;
  u8& slot = c->char_family.get_or_add(cp, &added);
  if (added) {
    slot = 0;
    c->fallback_chars++;
    // An emoji takes the first color face covering it, else the first face.
    bool emoji = emoji_presentation(cp);
    u8 chosen = 0;
    for (u32 i = 0; i < chain_length(c) && i < 255; i++) {
      Family& fam = chain_family(c, i);
      discover(c, fam);
      const Face* f = match_family(c, fam, s);
      if (f) {
        u16 g = font_glyph(f->font, cp);
        if (g) {
          if (!chosen) chosen = (u8)(i + 1);
          if (!emoji || (f->font.color && detail::font_has_color_glyph(f->font, g))) {
            chosen = (u8)(i + 1);
            break;
          }
        }
      }
    }
    c->char_family.set(cp, chosen);  // the slot moved if discovery added entries
  }
  u8 found = *c->char_family.find(cp);
  if (!found) return primary;
  const Face* f = match_family(c, chain_family(c, found - 1u), s);
  return f ? face_ref(f, s) : primary;
#endif
}

Str fonts_family_name(FontCollection* c, Generic family) {
  fontsx::Family& fam = c->generic[(u32)family];
  fontsx::discover(c, fam);
  return fam.name.str();
}

FontStats fonts_stats(const FontCollection* c) {
  FontStats s;
  auto count = [&](const fontsx::Family& f) {
    s.faces_known += f.faces.len;
    for (const fontsx::Face* face : f.faces)
      if (face->ok) s.mapped_bytes += face->font.size;
  };
  for (const fontsx::Family& f : c->generic) count(f);
  for (const fontsx::Family* f : c->fallbacks) count(*f);
  s.faces_loaded = c->faces_loaded;
  s.load_ms = (f64)c->load_ns * 1e-6;
  s.discover_ms = (f64)c->discover_ns * 1e-6;
  s.fallback_chars = c->fallback_chars;
  return s;
}

}  // namespace iw::text
