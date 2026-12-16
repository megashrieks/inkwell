// Theme data and CSS colors (see theme.h for the sources and their licenses).
#include "ui/theme.h"

namespace iw::ui {

// ---------------------------------------------------------------------------------------------
// OKLab / OKLCh to sRGB (CSS Color 4, sample code matrices)

namespace theme_impl {

u8 to_u8(f64 v) {
  if (!(v > 0.0)) return 0;
  if (v >= 255.0) return 255;
  return (u8)(v + 0.5);
}

u8 encode_srgb(f64 linear) {
  if (!__builtin_isfinite(linear)) return linear > 0 ? 255 : 0;
  f64 sign = linear < 0 ? -1 : 1, a = linear * sign;
  f64 v = a <= 0.0031308 ? 12.92 * a : 1.055 * pow(a, 1 / 2.4) - 0.055;
  return to_u8(v * sign * 255.0);
}

}  // namespace theme_impl

Color oklab_to_srgb(f64 l, f64 a, f64 b, f64 alpha) {
  using namespace theme_impl;
  f64 l_ = l + 0.3963377773761749 * a + 0.2158037573099136 * b;
  f64 m_ = l - 0.1055613458156586 * a - 0.0638541728258133 * b;
  f64 s_ = l - 0.0894841775298119 * a - 1.2914855480194092 * b;
  f64 lc = l_ * l_ * l_, mc = m_ * m_ * m_, sc = s_ * s_ * s_;
  f64 x = 1.2268798758459243 * lc - 0.5578149944602171 * mc + 0.2813910456659647 * sc;
  f64 y = -0.0405757452148008 * lc + 1.1122868032803170 * mc - 0.0717110580655164 * sc;
  f64 z = -0.0763729366746601 * lc - 0.4214933324022432 * mc + 1.5869240198367816 * sc;
  f64 r = 3.2409699419045226 * x - 1.537383177570094 * y - 0.4986107602930034 * z;
  f64 g = -0.9692436362808796 * x + 1.8759675015077202 * y + 0.04155505740717559 * z;
  f64 bl = 0.05563007969699366 * x - 0.20397695888897652 * y + 1.0569715142428786 * z;
  return {encode_srgb(r), encode_srgb(g), encode_srgb(bl), to_u8(alpha * 255.0)};
}

Color oklch_to_srgb(f64 l, f64 c, f64 h, f64 alpha) {
  f64 rad = h * (3.14159265358979323846 / 180);
  return oklab_to_srgb(l, c * cos(rad), c * sin(rad), alpha);
}

namespace theme_impl {

f64 decode_srgb(u8 v) {
  f64 c = v / 255.0;
  return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

void srgb_to_oklab(Color c, f64* l, f64* a, f64* b) {
  f64 r = decode_srgb(c.r), g = decode_srgb(c.g), bl = decode_srgb(c.b);
  f64 lc = 0.4122214708 * r + 0.5363325363 * g + 0.0514459929 * bl;
  f64 mc = 0.2119034982 * r + 0.6806995451 * g + 0.1073969566 * bl;
  f64 sc = 0.0883024619 * r + 0.2817188376 * g + 0.6299787005 * bl;
  f64 l_ = cbrt(lc), m_ = cbrt(mc), s_ = cbrt(sc);
  *l = 0.2104542553 * l_ + 0.7936177850 * m_ - 0.0040720468 * s_;
  *a = 1.9779984951 * l_ - 2.4285922050 * m_ + 0.4505937099 * s_;
  *b = 0.0259040371 * l_ + 0.7827717662 * m_ - 0.8086757660 * s_;
}

}  // namespace theme_impl

Color mix_oklab(Color x, Color y, f32 t) {
  using namespace theme_impl;
  f64 ax = x.a / 255.0, ay = y.a / 255.0;
  f64 alpha = ax * (1 - t) + ay * t;
  if (!(alpha > 0) || !__builtin_isfinite(alpha)) return {0, 0, 0, 0};
  f64 l1, a1, b1, l2, a2, b2;
  srgb_to_oklab(x, &l1, &a1, &b1);
  srgb_to_oklab(y, &l2, &a2, &b2);
  // Premultiplied interpolation.
  f64 l = (l1 * ax * (1 - t) + l2 * ay * t) / alpha;
  f64 a = (a1 * ax * (1 - t) + a2 * ay * t) / alpha;
  f64 b = (b1 * ax * (1 - t) + b2 * ay * t) / alpha;
  return oklab_to_srgb(l, a, b, alpha);
}

Color mix_srgb(Color x, Color y, f32 t) {
  using namespace theme_impl;
  f64 ax = x.a / 255.0, ay = y.a / 255.0;
  f64 alpha = ax * (1 - t) + ay * t;
  if (!(alpha > 0) || !__builtin_isfinite(alpha)) return {0, 0, 0, 0};
  auto ch = [&](u8 p, u8 q) { return to_u8((p * ax * (1 - t) + q * ay * t) / alpha); };
  return {ch(x.r, y.r), ch(x.g, y.g), ch(x.b, y.b), to_u8(alpha * 255.0)};
}

// ---------------------------------------------------------------------------------------------
// CSS color parsing

namespace theme_impl {

struct NamedColor {
  const char* name;
  u32 rgb;
};
// CSS Color 4 named colors (w3c/csswg-drafts css-color-4/Overview.bs), sorted for binary search.
constexpr NamedColor kNamedColors[] = {
    {"aliceblue", 0xf0f8ff}, {"antiquewhite", 0xfaebd7}, {"aqua", 0x00ffff}, {"aquamarine", 0x7fffd4},
    {"azure", 0xf0ffff}, {"beige", 0xf5f5dc}, {"bisque", 0xffe4c4}, {"black", 0x000000},
    {"blanchedalmond", 0xffebcd}, {"blue", 0x0000ff}, {"blueviolet", 0x8a2be2}, {"brown", 0xa52a2a},
    {"burlywood", 0xdeb887}, {"cadetblue", 0x5f9ea0}, {"chartreuse", 0x7fff00}, {"chocolate", 0xd2691e},
    {"coral", 0xff7f50}, {"cornflowerblue", 0x6495ed}, {"cornsilk", 0xfff8dc}, {"crimson", 0xdc143c},
    {"cyan", 0x00ffff}, {"darkblue", 0x00008b}, {"darkcyan", 0x008b8b}, {"darkgoldenrod", 0xb8860b},
    {"darkgray", 0xa9a9a9}, {"darkgreen", 0x006400}, {"darkgrey", 0xa9a9a9}, {"darkkhaki", 0xbdb76b},
    {"darkmagenta", 0x8b008b}, {"darkolivegreen", 0x556b2f}, {"darkorange", 0xff8c00}, {"darkorchid", 0x9932cc},
    {"darkred", 0x8b0000}, {"darksalmon", 0xe9967a}, {"darkseagreen", 0x8fbc8f}, {"darkslateblue", 0x483d8b},
    {"darkslategray", 0x2f4f4f}, {"darkslategrey", 0x2f4f4f}, {"darkturquoise", 0x00ced1}, {"darkviolet", 0x9400d3},
    {"deeppink", 0xff1493}, {"deepskyblue", 0x00bfff}, {"dimgray", 0x696969}, {"dimgrey", 0x696969},
    {"dodgerblue", 0x1e90ff}, {"firebrick", 0xb22222}, {"floralwhite", 0xfffaf0}, {"forestgreen", 0x228b22},
    {"fuchsia", 0xff00ff}, {"gainsboro", 0xdcdcdc}, {"ghostwhite", 0xf8f8ff}, {"gold", 0xffd700},
    {"goldenrod", 0xdaa520}, {"gray", 0x808080}, {"green", 0x008000}, {"greenyellow", 0xadff2f},
    {"grey", 0x808080}, {"honeydew", 0xf0fff0}, {"hotpink", 0xff69b4}, {"indianred", 0xcd5c5c},
    {"indigo", 0x4b0082}, {"ivory", 0xfffff0}, {"khaki", 0xf0e68c}, {"lavender", 0xe6e6fa},
    {"lavenderblush", 0xfff0f5}, {"lawngreen", 0x7cfc00}, {"lemonchiffon", 0xfffacd}, {"lightblue", 0xadd8e6},
    {"lightcoral", 0xf08080}, {"lightcyan", 0xe0ffff}, {"lightgoldenrodyellow", 0xfafad2}, {"lightgray", 0xd3d3d3},
    {"lightgreen", 0x90ee90}, {"lightgrey", 0xd3d3d3}, {"lightpink", 0xffb6c1}, {"lightsalmon", 0xffa07a},
    {"lightseagreen", 0x20b2aa}, {"lightskyblue", 0x87cefa}, {"lightslategray", 0x778899}, {"lightslategrey", 0x778899},
    {"lightsteelblue", 0xb0c4de}, {"lightyellow", 0xffffe0}, {"lime", 0x00ff00}, {"limegreen", 0x32cd32},
    {"linen", 0xfaf0e6}, {"magenta", 0xff00ff}, {"maroon", 0x800000}, {"mediumaquamarine", 0x66cdaa},
    {"mediumblue", 0x0000cd}, {"mediumorchid", 0xba55d3}, {"mediumpurple", 0x9370db}, {"mediumseagreen", 0x3cb371},
    {"mediumslateblue", 0x7b68ee}, {"mediumspringgreen", 0x00fa9a}, {"mediumturquoise", 0x48d1cc}, {"mediumvioletred", 0xc71585},
    {"midnightblue", 0x191970}, {"mintcream", 0xf5fffa}, {"mistyrose", 0xffe4e1}, {"moccasin", 0xffe4b5},
    {"navajowhite", 0xffdead}, {"navy", 0x000080}, {"oldlace", 0xfdf5e6}, {"olive", 0x808000},
    {"olivedrab", 0x6b8e23}, {"orange", 0xffa500}, {"orangered", 0xff4500}, {"orchid", 0xda70d6},
    {"palegoldenrod", 0xeee8aa}, {"palegreen", 0x98fb98}, {"paleturquoise", 0xafeeee}, {"palevioletred", 0xdb7093},
    {"papayawhip", 0xffefd5}, {"peachpuff", 0xffdab9}, {"peru", 0xcd853f}, {"pink", 0xffc0cb},
    {"plum", 0xdda0dd}, {"powderblue", 0xb0e0e6}, {"purple", 0x800080}, {"rebeccapurple", 0x663399},
    {"red", 0xff0000}, {"rosybrown", 0xbc8f8f}, {"royalblue", 0x4169e1}, {"saddlebrown", 0x8b4513},
    {"salmon", 0xfa8072}, {"sandybrown", 0xf4a460}, {"seagreen", 0x2e8b57}, {"seashell", 0xfff5ee},
    {"sienna", 0xa0522d}, {"silver", 0xc0c0c0}, {"skyblue", 0x87ceeb}, {"slateblue", 0x6a5acd},
    {"slategray", 0x708090}, {"slategrey", 0x708090}, {"snow", 0xfffafa}, {"springgreen", 0x00ff7f},
    {"steelblue", 0x4682b4}, {"tan", 0xd2b48c}, {"teal", 0x008080}, {"thistle", 0xd8bfd8},
    {"tomato", 0xff6347}, {"turquoise", 0x40e0d0}, {"violet", 0xee82ee}, {"wheat", 0xf5deb3},
    {"white", 0xffffff}, {"whitesmoke", 0xf5f5f5}, {"yellow", 0xffff00}, {"yellowgreen", 0x9acd32},
};

char lower(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }

constexpr NamedColor kSystemColors[] = {
    {"canvas", 0xffffff}, {"canvastext", 0x000000}, {"linktext", 0x0000ee}, {"visitedtext", 0x551a8b},
    {"activetext", 0xff0000}, {"buttonface", 0xefefef}, {"buttontext", 0x000000}, {"buttonborder", 0x767676},
    {"field", 0xffffff}, {"fieldtext", 0x000000}, {"highlight", 0xb5d5ff}, {"highlighttext", 0x000000},
    {"selecteditem", 0x0075ff}, {"selecteditemtext", 0xffffff}, {"mark", 0xffff00}, {"marktext", 0x000000},
    {"graytext", 0x808080}, {"accentcolor", 0x0075ff}, {"accentcolortext", 0xffffff},
};

bool eq_nocase(Str a, Str b) {
  if (a.len() != b.len()) return false;
  for (usize i = 0; i < a.len(); i++)
    if (lower(a[i]) != lower(b[i])) return false;
  return true;
}

i32 cmp_nocase(Str a, const char* b) {
  usize i = 0;
  for (; i < a.len() && b[i]; i++) {
    char x = lower(a[i]), y = b[i];
    if (x != y) return x < y ? -1 : 1;
  }
  if (i < a.len()) return 1;
  return b[i] ? -1 : 0;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }

Str trim(Str s) {
  while (s.len() && is_space(s[0])) s = sub(s, 1);
  while (s.len() && is_space(s[s.len() - 1])) s = {s.ptr, s.len() - 1};
  return s;
}

i32 hex_digit(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  c = lower(c);
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

// A number with an optional unit ("12", "-0.5", "50%", "120deg", ".5turn", "1e2"). none parses as 0
// (CSS "missing component").
struct NumTok {
  f64 v = 0;
  Str unit;
  bool none = false;
};

bool parse_num_tok(Str s, NumTok* out) {
  *out = {};
  if (eq_nocase(s, "none")) {
    out->none = true;
    return true;
  }
  usize i = 0;
  f64 sign = 1;
  if (i < s.len() && (s[i] == '+' || s[i] == '-')) sign = s[i++] == '-' ? -1 : 1;
  f64 v = 0;
  bool digits = false;
  while (i < s.len() && s[i] >= '0' && s[i] <= '9') v = v * 10 + (s[i++] - '0'), digits = true;
  if (i < s.len() && s[i] == '.') {
    i++;
    f64 scale = 0.1;
    while (i < s.len() && s[i] >= '0' && s[i] <= '9') v += (s[i++] - '0') * scale, scale *= 0.1, digits = true;
  }
  if (!digits) return false;
  if (i + 1 < s.len() && (s[i] == 'e' || s[i] == 'E') && ((s[i + 1] >= '0' && s[i + 1] <= '9') || s[i + 1] == '-' || s[i + 1] == '+')) {
    usize j = i + 1;
    i32 esign = 1, e = 0;
    if (s[j] == '-' || s[j] == '+') esign = s[j++] == '-' ? -1 : 1;
    if (j < s.len() && s[j] >= '0' && s[j] <= '9') {
      while (j < s.len() && s[j] >= '0' && s[j] <= '9') {
        if (e < 1000) e = e * 10 + (s[j] - '0');
        j++;
      }
      if (v != 0) v *= pow(10.0, esign * e);
      i = j;
    }
  }
  if (!__builtin_isfinite(v)) return false;
  out->v = sign * v;
  out->unit = sub(s, i);
  return true;
}

// Splits the arguments of a color function on spaces, commas and a slash (the slash becomes its
// own token "/"). Returns the count, at most 8.
u32 split_color_args(Str s, Str* out) {
  u32 n = 0;
  usize i = 0;
  while (i < s.len() && n < 8) {
    while (i < s.len() && (is_space(s[i]) || s[i] == ',')) i++;
    if (i >= s.len()) break;
    if (s[i] == '/') {
      out[n++] = Str(s.ptr + i, 1);
      i++;
      continue;
    }
    usize j = i;
    while (j < s.len() && !is_space(s[j]) && s[j] != ',' && s[j] != '/') j++;
    out[n++] = Str(s.ptr + i, j - i);
    i = j;
  }
  return n;
}

// Channel value: number in [0, range] or percentage of range.
bool channel(Str tok, f64 range, f64* out) {
  NumTok t;
  if (!parse_num_tok(tok, &t)) return false;
  if (t.none) return (*out = 0), true;
  if (t.unit == "%") {
    f64 v = t.v * 0.01 * range;
    if (!__builtin_isfinite(v)) return false;
    return (*out = v), true;
  }
  if (!t.unit.empty()) return false;
  *out = t.v;
  return true;
}

bool alpha_value(Str tok, f64* out) {
  NumTok t;
  if (!parse_num_tok(tok, &t)) return false;
  if (t.none) return (*out = 0), true;
  if (t.unit == "%") return (*out = clamp(t.v * 0.01, 0.0, 1.0)), true;
  if (!t.unit.empty()) return false;
  *out = clamp(t.v, 0.0, 1.0);
  return true;
}

bool angle_deg(Str tok, f64* out) {
  NumTok t;
  if (!parse_num_tok(tok, &t)) return false;
  f64 v = 0;
  if (t.none || t.unit.empty() || eq_nocase(t.unit, "deg")) v = t.none ? 0 : t.v;
  else if (eq_nocase(t.unit, "turn")) v = t.v * 360;
  else if (eq_nocase(t.unit, "rad")) v = t.v * (180 / 3.14159265358979323846);
  else if (eq_nocase(t.unit, "grad")) v = t.v * 0.9;
  else return false;
  if (!__builtin_isfinite(v)) return false;
  *out = v;
  return true;
}

// Three channels, then an optional alpha (after "/", or a 4th comma argument).
bool color_args(Str args, Str ch[3], f64* alpha) {
  Str tok[8];
  u32 n = split_color_args(args, tok);
  *alpha = 1;
  if (n == 3) {
    ch[0] = tok[0], ch[1] = tok[1], ch[2] = tok[2];
    return true;
  }
  if (n == 5 && tok[3] == "/") {
    ch[0] = tok[0], ch[1] = tok[1], ch[2] = tok[2];
    return alpha_value(tok[4], alpha);
  }
  if (n == 4 && tok[3] != "/") {
    ch[0] = tok[0], ch[1] = tok[1], ch[2] = tok[2];
    return alpha_value(tok[3], alpha);
  }
  return false;
}

f64 hue_to_rgb(f64 p, f64 q, f64 t) {
  if (t < 0) t += 1;
  if (t > 1) t -= 1;
  if (t < 1.0 / 6) return p + (q - p) * 6 * t;
  if (t < 0.5) return q;
  if (t < 2.0 / 3) return p + (q - p) * (2.0 / 3 - t) * 6;
  return p;
}

}  // namespace theme_impl

bool parse_color(Str s, Color* out) {
  using namespace theme_impl;
  s = trim(s);
  if (s.empty()) return false;
  if (s[0] == '#') {
    Str h = sub(s, 1);
    i32 d[8];
    if (h.len() != 3 && h.len() != 4 && h.len() != 6 && h.len() != 8) return false;
    for (usize i = 0; i < h.len(); i++)
      if ((d[i] = hex_digit(h[i])) < 0) return false;
    if (h.len() <= 4) {
      *out = {(u8)(d[0] * 17), (u8)(d[1] * 17), (u8)(d[2] * 17), (u8)(h.len() == 4 ? d[3] * 17 : 255)};
    } else {
      *out = {(u8)(d[0] * 16 + d[1]), (u8)(d[2] * 16 + d[3]), (u8)(d[4] * 16 + d[5]), (u8)(h.len() == 8 ? d[6] * 16 + d[7] : 255)};
    }
    return true;
  }
  isize paren = find(s, '(');
  if (paren < 0) {
    if (eq_nocase(s, "transparent")) {
      *out = {0, 0, 0, 0};
      return true;
    }
    usize lo = 0, hi = IW_COUNT(kNamedColors);
    while (lo < hi) {
      usize mid = (lo + hi) / 2;
      i32 c = cmp_nocase(s, kNamedColors[mid].name);
      if (c == 0) {
        *out = rgb(kNamedColors[mid].rgb);
        return true;
      }
      if (c < 0) hi = mid;
      else lo = mid + 1;
    }
    // CSS system colors, light scheme values (Chromium's).
    for (const NamedColor& sc : kSystemColors)
      if (cmp_nocase(s, sc.name) == 0) return (*out = rgb(sc.rgb)), true;
    return false;
  }
  if (s[s.len() - 1] != ')') return false;
  Str fn = trim(sub(s, 0, (usize)paren));
  Str args = sub(s, (usize)paren + 1, s.len() - (usize)paren - 2);
  Str ch[3];
  f64 alpha;
  if (!color_args(args, ch, &alpha)) return false;
  if (eq_nocase(fn, "rgb") || eq_nocase(fn, "rgba")) {
    f64 r, g, b;
    if (!channel(ch[0], 255, &r) || !channel(ch[1], 255, &g) || !channel(ch[2], 255, &b)) return false;
    *out = {to_u8(r), to_u8(g), to_u8(b), to_u8(alpha * 255)};
    return true;
  }
  if (eq_nocase(fn, "hsl") || eq_nocase(fn, "hsla")) {
    f64 h, sat, l;
    if (!angle_deg(ch[0], &h) || !channel(ch[1], 100, &sat) || !channel(ch[2], 100, &l)) return false;
    h = fmod(fmod(h, 360) + 360, 360) / 360;
    sat = clamp(sat / 100, 0.0, 1.0), l = clamp(l / 100, 0.0, 1.0);
    f64 q = l < 0.5 ? l * (1 + sat) : l + sat - l * sat, p = 2 * l - q;
    *out = {to_u8(hue_to_rgb(p, q, h + 1.0 / 3) * 255), to_u8(hue_to_rgb(p, q, h) * 255),
            to_u8(hue_to_rgb(p, q, h - 1.0 / 3) * 255), to_u8(alpha * 255)};
    return true;
  }
  if (eq_nocase(fn, "oklch")) {
    f64 l, c, h;
    if (!channel(ch[0], 1, &l) || !channel(ch[1], 0.4, &c) || !angle_deg(ch[2], &h)) return false;
    *out = oklch_to_srgb(clamp(l, 0.0, 1.0), max(c, 0.0), h, alpha);
    return true;
  }
  if (eq_nocase(fn, "oklab")) {
    f64 l, a, b;
    if (!channel(ch[0], 1, &l) || !channel(ch[1], 0.4, &a) || !channel(ch[2], 0.4, &b)) return false;
    *out = oklab_to_srgb(clamp(l, 0.0, 1.0), a, b, alpha);
    return true;
  }
  return false;
}

bool parse_color_oklab(Str s, f32 out[3]) {
  using namespace theme_impl;
  s = trim(s);
  isize paren = find(s, '(');
  if (paren < 0 || s[s.len() - 1] != ')') return false;
  Str fn = trim(sub(s, 0, (usize)paren));
  Str ch[3];
  f64 alpha, l, a, b;
  if (!color_args(sub(s, (usize)paren + 1, s.len() - (usize)paren - 2), ch, &alpha)) return false;
  if (eq_nocase(fn, "oklch")) {
    f64 c, h;
    if (!channel(ch[0], 1, &l) || !channel(ch[1], 0.4, &c) || !angle_deg(ch[2], &h)) return false;
    f64 rad = h * (3.14159265358979323846 / 180);
    a = max(c, 0.0) * cos(rad), b = max(c, 0.0) * sin(rad);
  } else if (eq_nocase(fn, "oklab")) {
    if (!channel(ch[0], 1, &l) || !channel(ch[1], 0.4, &a) || !channel(ch[2], 0.4, &b)) return false;
  } else {
    return false;
  }
  l = clamp(l, 0.0, 1.0);
  // Linear sRGB (Ottosson's matrices): in gamut when every channel is in 0..1.
  f64 l_ = l + 0.3963377774 * a + 0.2158037573 * b, m_ = l - 0.1055613458 * a - 0.0638541728 * b;
  f64 s_ = l - 0.0894841775 * a - 1.2914855480 * b;
  f64 l3 = l_ * l_ * l_, m3 = m_ * m_ * m_, s3 = s_ * s_ * s_;
  f64 rgb[3] = {4.0767416621 * l3 - 3.3077115913 * m3 + 0.2309699292 * s3,
                -1.2684380046 * l3 + 2.6097574011 * m3 - 0.3413193965 * s3,
                -0.0041960863 * l3 - 0.7034186147 * m3 + 1.7076147010 * s3};
  bool inside = true;
  for (f64 v : rgb) inside = inside && v >= -1e-4 && v <= 1 + 1e-4;
  if (inside) return false;
  if (!__builtin_isfinite(a) || !__builtin_isfinite(b) || fabs(a) > 1e38 || fabs(b) > 1e38) return false;
  out[0] = (f32)l, out[1] = (f32)a, out[2] = (f32)b;
  return true;
}

// ---------------------------------------------------------------------------------------------
// Paper and leaf utility ramps. Lightness is shared across families; chroma peaks at step 500.

namespace theme_impl {

constexpr const char* kFamilies[] = {
    "red", "orange", "amber", "yellow", "lime", "green", "emerald", "teal", "cyan", "sky", "blue", "indigo", "violet",
    "purple", "fuchsia", "pink", "rose", "slate", "gray", "zinc", "neutral", "stone", "mauve", "olive", "mist", "taupe",
};
constexpr u16 kShades[] = {50, 100, 200, 300, 400, 500, 600, 700, 800, 900, 950};
constexpr u32 kFamilyCount = IW_COUNT(kFamilies), kShadeCount = IW_COUNT(kShades);

constexpr const char* kPalette[] = {
    // red 50..950
    "oklch(97% 0.01924 20)", "oklch(93% 0.04292 20)", "oklch(86% 0.08140 20)",
    "oklch(78% 0.11840 20)", "oklch(69% 0.14208 20)", "oklch(60% 0.14800 20)",
    "oklch(52% 0.14060 20)", "oklch(44% 0.11988 20)", "oklch(36% 0.09620 20)",
    "oklch(28% 0.06512 20)", "oklch(21% 0.04144 20)",
    // orange 50..950
    "oklch(97% 0.01924 47)", "oklch(93% 0.04292 47)", "oklch(86% 0.08140 47)",
    "oklch(78% 0.11840 47)", "oklch(69% 0.14208 47)", "oklch(60% 0.14800 47)",
    "oklch(52% 0.14060 47)", "oklch(44% 0.11988 47)", "oklch(36% 0.09620 47)",
    "oklch(28% 0.06512 47)", "oklch(21% 0.04144 47)",
    // amber 50..950
    "oklch(97% 0.01924 74)", "oklch(93% 0.04292 74)", "oklch(86% 0.08140 74)",
    "oklch(78% 0.11840 74)", "oklch(69% 0.14208 74)", "oklch(60% 0.14800 74)",
    "oklch(52% 0.14060 74)", "oklch(44% 0.11988 74)", "oklch(36% 0.09620 74)",
    "oklch(28% 0.06512 74)", "oklch(21% 0.04144 74)",
    // yellow 50..950
    "oklch(97% 0.01924 99)", "oklch(93% 0.04292 99)", "oklch(86% 0.08140 99)",
    "oklch(78% 0.11840 99)", "oklch(69% 0.14208 99)", "oklch(60% 0.14800 99)",
    "oklch(52% 0.14060 99)", "oklch(44% 0.11988 99)", "oklch(36% 0.09620 99)",
    "oklch(28% 0.06512 99)", "oklch(21% 0.04144 99)",
    // lime 50..950
    "oklch(97% 0.01924 120)", "oklch(93% 0.04292 120)", "oklch(86% 0.08140 120)",
    "oklch(78% 0.11840 120)", "oklch(69% 0.14208 120)", "oklch(60% 0.14800 120)",
    "oklch(52% 0.14060 120)", "oklch(44% 0.11988 120)", "oklch(36% 0.09620 120)",
    "oklch(28% 0.06512 120)", "oklch(21% 0.04144 120)",
    // green 50..950
    "oklch(97% 0.01924 143)", "oklch(93% 0.04292 143)", "oklch(86% 0.08140 143)",
    "oklch(78% 0.11840 143)", "oklch(69% 0.14208 143)", "oklch(60% 0.14800 143)",
    "oklch(52% 0.14060 143)", "oklch(44% 0.11988 143)", "oklch(36% 0.09620 143)",
    "oklch(28% 0.06512 143)", "oklch(21% 0.04144 143)",
    // emerald 50..950
    "oklch(97% 0.01924 161)", "oklch(93% 0.04292 161)", "oklch(86% 0.08140 161)",
    "oklch(78% 0.11840 161)", "oklch(69% 0.14208 161)", "oklch(60% 0.14800 161)",
    "oklch(52% 0.14060 161)", "oklch(44% 0.11988 161)", "oklch(36% 0.09620 161)",
    "oklch(28% 0.06512 161)", "oklch(21% 0.04144 161)",
    // teal 50..950
    "oklch(97% 0.01924 178)", "oklch(93% 0.04292 178)", "oklch(86% 0.08140 178)",
    "oklch(78% 0.11840 178)", "oklch(69% 0.14208 178)", "oklch(60% 0.14800 178)",
    "oklch(52% 0.14060 178)", "oklch(44% 0.11988 178)", "oklch(36% 0.09620 178)",
    "oklch(28% 0.06512 178)", "oklch(21% 0.04144 178)",
    // cyan 50..950
    "oklch(97% 0.01924 202)", "oklch(93% 0.04292 202)", "oklch(86% 0.08140 202)",
    "oklch(78% 0.11840 202)", "oklch(69% 0.14208 202)", "oklch(60% 0.14800 202)",
    "oklch(52% 0.14060 202)", "oklch(44% 0.11988 202)", "oklch(36% 0.09620 202)",
    "oklch(28% 0.06512 202)", "oklch(21% 0.04144 202)",
    // sky 50..950
    "oklch(97% 0.01924 224)", "oklch(93% 0.04292 224)", "oklch(86% 0.08140 224)",
    "oklch(78% 0.11840 224)", "oklch(69% 0.14208 224)", "oklch(60% 0.14800 224)",
    "oklch(52% 0.14060 224)", "oklch(44% 0.11988 224)", "oklch(36% 0.09620 224)",
    "oklch(28% 0.06512 224)", "oklch(21% 0.04144 224)",
    // blue 50..950
    "oklch(97% 0.01924 254)", "oklch(93% 0.04292 254)", "oklch(86% 0.08140 254)",
    "oklch(78% 0.11840 254)", "oklch(69% 0.14208 254)", "oklch(60% 0.14800 254)",
    "oklch(52% 0.14060 254)", "oklch(44% 0.11988 254)", "oklch(36% 0.09620 254)",
    "oklch(28% 0.06512 254)", "oklch(21% 0.04144 254)",
    // indigo 50..950
    "oklch(97% 0.01924 275)", "oklch(93% 0.04292 275)", "oklch(86% 0.08140 275)",
    "oklch(78% 0.11840 275)", "oklch(69% 0.14208 275)", "oklch(60% 0.14800 275)",
    "oklch(52% 0.14060 275)", "oklch(44% 0.11988 275)", "oklch(36% 0.09620 275)",
    "oklch(28% 0.06512 275)", "oklch(21% 0.04144 275)",
    // violet 50..950
    "oklch(97% 0.01924 296)", "oklch(93% 0.04292 296)", "oklch(86% 0.08140 296)",
    "oklch(78% 0.11840 296)", "oklch(69% 0.14208 296)", "oklch(60% 0.14800 296)",
    "oklch(52% 0.14060 296)", "oklch(44% 0.11988 296)", "oklch(36% 0.09620 296)",
    "oklch(28% 0.06512 296)", "oklch(21% 0.04144 296)",
    // purple 50..950
    "oklch(97% 0.01924 310)", "oklch(93% 0.04292 310)", "oklch(86% 0.08140 310)",
    "oklch(78% 0.11840 310)", "oklch(69% 0.14208 310)", "oklch(60% 0.14800 310)",
    "oklch(52% 0.14060 310)", "oklch(44% 0.11988 310)", "oklch(36% 0.09620 310)",
    "oklch(28% 0.06512 310)", "oklch(21% 0.04144 310)",
    // fuchsia 50..950
    "oklch(97% 0.01924 327)", "oklch(93% 0.04292 327)", "oklch(86% 0.08140 327)",
    "oklch(78% 0.11840 327)", "oklch(69% 0.14208 327)", "oklch(60% 0.14800 327)",
    "oklch(52% 0.14060 327)", "oklch(44% 0.11988 327)", "oklch(36% 0.09620 327)",
    "oklch(28% 0.06512 327)", "oklch(21% 0.04144 327)",
    // pink 50..950
    "oklch(97% 0.01924 345)", "oklch(93% 0.04292 345)", "oklch(86% 0.08140 345)",
    "oklch(78% 0.11840 345)", "oklch(69% 0.14208 345)", "oklch(60% 0.14800 345)",
    "oklch(52% 0.14060 345)", "oklch(44% 0.11988 345)", "oklch(36% 0.09620 345)",
    "oklch(28% 0.06512 345)", "oklch(21% 0.04144 345)",
    // rose 50..950
    "oklch(97% 0.01924 6)", "oklch(93% 0.04292 6)", "oklch(86% 0.08140 6)",
    "oklch(78% 0.11840 6)", "oklch(69% 0.14208 6)", "oklch(60% 0.14800 6)",
    "oklch(52% 0.14060 6)", "oklch(44% 0.11988 6)", "oklch(36% 0.09620 6)",
    "oklch(28% 0.06512 6)", "oklch(21% 0.04144 6)",
    // slate 50..950
    "oklch(97% 0.00273 239)", "oklch(93% 0.00609 239)", "oklch(86% 0.01155 239)",
    "oklch(78% 0.01680 239)", "oklch(69% 0.02016 239)", "oklch(60% 0.02100 239)",
    "oklch(52% 0.01995 239)", "oklch(44% 0.01701 239)", "oklch(36% 0.01365 239)",
    "oklch(28% 0.00924 239)", "oklch(21% 0.00588 239)",
    // gray 50..950
    "oklch(97% 0.00117 210)", "oklch(93% 0.00261 210)", "oklch(86% 0.00495 210)",
    "oklch(78% 0.00720 210)", "oklch(69% 0.00864 210)", "oklch(60% 0.00900 210)",
    "oklch(52% 0.00855 210)", "oklch(44% 0.00729 210)", "oklch(36% 0.00585 210)",
    "oklch(28% 0.00396 210)", "oklch(21% 0.00252 210)",
    // zinc 50..950
    "oklch(97% 0.00169 280)", "oklch(93% 0.00377 280)", "oklch(86% 0.00715 280)",
    "oklch(78% 0.01040 280)", "oklch(69% 0.01248 280)", "oklch(60% 0.01300 280)",
    "oklch(52% 0.01235 280)", "oklch(44% 0.01053 280)", "oklch(36% 0.00845 280)",
    "oklch(28% 0.00572 280)", "oklch(21% 0.00364 280)",
    // neutral 50..950
    "oklch(97% 0.00000 0)", "oklch(93% 0.00000 0)", "oklch(86% 0.00000 0)",
    "oklch(78% 0.00000 0)", "oklch(69% 0.00000 0)", "oklch(60% 0.00000 0)",
    "oklch(52% 0.00000 0)", "oklch(44% 0.00000 0)", "oklch(36% 0.00000 0)",
    "oklch(28% 0.00000 0)", "oklch(21% 0.00000 0)",
    // stone 50..950
    "oklch(97% 0.00260 84)", "oklch(93% 0.00580 84)", "oklch(86% 0.01100 84)",
    "oklch(78% 0.01600 84)", "oklch(69% 0.01920 84)", "oklch(60% 0.02000 84)",
    "oklch(52% 0.01900 84)", "oklch(44% 0.01620 84)", "oklch(36% 0.01300 84)",
    "oklch(28% 0.00880 84)", "oklch(21% 0.00560 84)",
    // mauve 50..950
    "oklch(97% 0.00299 319)", "oklch(93% 0.00667 319)", "oklch(86% 0.01265 319)",
    "oklch(78% 0.01840 319)", "oklch(69% 0.02208 319)", "oklch(60% 0.02300 319)",
    "oklch(52% 0.02185 319)", "oklch(44% 0.01863 319)", "oklch(36% 0.01495 319)",
    "oklch(28% 0.01012 319)", "oklch(21% 0.00644 319)",
    // olive 50..950
    "oklch(97% 0.00325 118)", "oklch(93% 0.00725 118)", "oklch(86% 0.01375 118)",
    "oklch(78% 0.02000 118)", "oklch(69% 0.02400 118)", "oklch(60% 0.02500 118)",
    "oklch(52% 0.02375 118)", "oklch(44% 0.02025 118)", "oklch(36% 0.01625 118)",
    "oklch(28% 0.01100 118)", "oklch(21% 0.00700 118)",
    // mist 50..950
    "oklch(97% 0.00234 184)", "oklch(93% 0.00522 184)", "oklch(86% 0.00990 184)",
    "oklch(78% 0.01440 184)", "oklch(69% 0.01728 184)", "oklch(60% 0.01800 184)",
    "oklch(52% 0.01710 184)", "oklch(44% 0.01458 184)", "oklch(36% 0.01170 184)",
    "oklch(28% 0.00792 184)", "oklch(21% 0.00504 184)",
    // taupe 50..950
    "oklch(97% 0.00299 55)", "oklch(93% 0.00667 55)", "oklch(86% 0.01265 55)",
    "oklch(78% 0.01840 55)", "oklch(69% 0.02208 55)", "oklch(60% 0.02300 55)",
    "oklch(52% 0.02185 55)", "oklch(44% 0.01863 55)", "oklch(36% 0.01495 55)",
    "oklch(28% 0.01012 55)", "oklch(21% 0.00644 55)",
};
static_assert(IW_COUNT(kPalette) == kFamilyCount * kShadeCount);

// Converted lazily: the first use of a palette color pays for its conversion (about 0.2 us).
// Packed RGBA u32 (0 = uncomputed; every palette color has alpha 255).
u32 g_palette_srgb[IW_COUNT(kPalette)];

// Index into kPalette, or -1. "black" and "white" are handled by the callers.
i32 palette_index(Str name) {
  isize dash = -1;
  for (usize i = name.len(); i-- > 0;)
    if (name[i] == '-') {
      dash = (isize)i;
      break;
    }
  if (dash <= 0) return -1;
  Str fam = sub(name, 0, (usize)dash), shade = sub(name, (usize)dash + 1);
  u32 sv = 0;
  if (shade.empty() || shade.len() > 3) return -1;
  for (char c : shade) {
    if (c < '0' || c > '9') return -1;
    sv = sv * 10 + (u32)(c - '0');
  }
  i32 si = -1;
  for (u32 i = 0; i < kShadeCount; i++)
    if (kShades[i] == sv) si = (i32)i;
  if (si < 0) return -1;
  for (u32 f = 0; f < kFamilyCount; f++)
    if (fam == cstr(kFamilies[f])) return (i32)(f * kShadeCount + (u32)si);
  return -1;
}

}  // namespace theme_impl

bool theme_palette(Str name, Color* out) {
  using namespace theme_impl;
  if (name == "black") return (*out = rgb(0x000000)), true;
  if (name == "white") return (*out = rgb(0xFFFFFF)), true;
  i32 i = palette_index(name);
  if (i < 0) return false;
  u32 packed = __atomic_load_n(&g_palette_srgb[i], __ATOMIC_ACQUIRE);
  if (!packed) {
    Color c;
    IW_CHECK(parse_color(cstr(kPalette[i]), &c));
    packed = ((u32)c.r << 24) | ((u32)c.g << 16) | ((u32)c.b << 8) | (u32)c.a;
    __atomic_store_n(&g_palette_srgb[i], packed, __ATOMIC_RELEASE);
  }
  *out = {(u8)(packed >> 24), (u8)(packed >> 16), (u8)(packed >> 8), (u8)packed};
  return true;
}

Str theme_palette_source(Str name) {
  using namespace theme_impl;
  if (name == "black") return "#000";
  if (name == "white") return "#fff";
  i32 i = palette_index(name);
  return i < 0 ? Str() : cstr(kPalette[i]);
}

// ---------------------------------------------------------------------------------------------
// Scales (theme.css)

namespace theme_impl {

struct NamedF32 {
  const char* name;
  f32 v;
};

bool find_named(const NamedF32* table, usize n, Str name, f32* out) {
  for (usize i = 0; i < n; i++)
    if (name == cstr(table[i].name)) return (*out = table[i].v), true;
  return false;
}

struct TextSizeDef {
  const char* name;
  f32 rem;
  f32 line_height;  // --text-*--line-height
};
constexpr TextSizeDef kTextSizes[] = {
    {"xs", 0.75f, 1 / 0.75f},         {"sm", 0.875f, 1.25f / 0.875f}, {"base", 1, 1.5f},
    {"lg", 1.125f, 1.625f / 1.125f},  {"xl", 1.25f, 1.75f / 1.25f},   {"2xl", 1.5f, 2 / 1.5f},
    {"3xl", 1.875f, 2.375f / 1.875f}, {"4xl", 2.25f, 2.5f / 2.25f},   {"5xl", 3, 1},
    {"6xl", 3.75f, 1},                {"7xl", 4.5f, 1},               {"8xl", 6, 1},
    {"9xl", 8, 1},
};
constexpr NamedF32 kFontWeights[] = {
    {"thin", 100}, {"extralight", 200}, {"light", 300}, {"normal", 400}, {"medium", 500},
    {"semibold", 600}, {"bold", 700}, {"extrabold", 800}, {"black", 900},
};
constexpr NamedF32 kTracking[] = {
    {"tighter", -0.05f}, {"tight", -0.025f}, {"normal", 0}, {"wide", 0.025f}, {"wider", 0.05f}, {"widest", 0.1f},
};
constexpr NamedF32 kLeading[] = {
    {"tight", 1.25f}, {"snug", 1.375f}, {"normal", 1.5f}, {"relaxed", 1.625f}, {"loose", 2},
};
constexpr NamedF32 kBreakpoints[] = {
    {"sm", 40}, {"md", kMdBreakpointRem}, {"lg", 64}, {"xl", 80}, {"2xl", 96},  // rem
};
constexpr NamedF32 kContainers[] = {
    {"3xs", 16}, {"2xs", 18}, {"xs", 20}, {"sm", 24}, {"md", 28}, {"lg", 32}, {"xl", 36},
    {"2xl", 42}, {"3xl", 48}, {"4xl", 56}, {"5xl", 64}, {"6xl", 72}, {"7xl", 80},  // rem
};
constexpr NamedF32 kBlur[] = {
    {"xs", 4}, {"sm", 8}, {"md", 12}, {"lg", 16}, {"xl", 24}, {"2xl", 40}, {"3xl", 64},
};

struct RadiusDef {
  const char* name;
  f32 rem;     // the compiler's default
  f32 factor;  // inkwell ui @theme inline: calc(var(--radius) * factor), 0 = keep the compiler's value
};
constexpr RadiusDef kRadius[] = {
    {"xs", 2.f / 16, 0},
    {"sm", 6.f / 16, 6.f / 10},
    {"md", 8.f / 16, 8.f / 10},
    {"lg", 10.f / 16, 1},
    {"xl", 14.f / 16, 14.f / 10},
    {"2xl", 16.f / 16, 16.f / 10},
    {"3xl", 24.f / 16, 24.f / 10},
    {"4xl", 32.f / 16, 32.f / 10},
};

struct ShadowDef {
  const char* name;
  ThemeShadow layer;
};
// --shadow-*. The bare `shadow` uses the deprecated --shadow (equal to sm).
constexpr ShadowDef kShadows[] = {
    {"2xs", {0, 1, 2, -1, {0, 0, 0, 20}, false}},
    {"xs", {0, 2, 4, -2, {0, 0, 0, 26}, false}},
    {"sm", {0, 3, 7, -3, {0, 0, 0, 32}, false}},
    {"md", {0, 5, 12, -4, {0, 0, 0, 38}, false}},
    {"lg", {0, 8, 19, -6, {0, 0, 0, 44}, false}},
    {"xl", {0, 13, 29, -9, {0, 0, 0, 50}, false}},
    {"2xl", {0, 20, 42, -12, {0, 0, 0, 58}, false}},
    {"", {0, 3, 7, -3, {0, 0, 0, 32}, false}},
    {"inner", {0, 1, 3, 0, {0, 0, 0, 26}, true}},
};
// --inset-shadow-*.
constexpr ShadowDef kInsetShadows[] = {
    {"2xs", {0, 1, 2, 0, {0, 0, 0, 18}, true}},
    {"xs", {0, 2, 4, -1, {0, 0, 0, 24}, true}},
    {"sm", {0, 3, 6, -2, {0, 0, 0, 30}, true}},
};
// --drop-shadow-*. The bare `drop-shadow` uses the deprecated --drop-shadow.
constexpr ShadowDef kDropShadows[] = {
    {"xs", {0, 2, 2, 0, {0, 0, 0, 26}, false}},
    {"sm", {0, 3, 3, 0, {0, 0, 0, 32}, false}},
    {"md", {0, 5, 6, 0, {0, 0, 0, 38}, false}},
    {"lg", {0, 8, 9, 0, {0, 0, 0, 44}, false}},
    {"xl", {0, 13, 14, 0, {0, 0, 0, 50}, false}},
    {"2xl", {0, 20, 21, 0, {0, 0, 0, 58}, false}},
    {"", {0, 2, 2, 0, {0, 0, 0, 26}, false}},
};

bool find_shadow(const ShadowDef* table, usize n, Str name, const ThemeShadow** layers, u32* count) {
  for (usize i = 0; i < n; i++)
    if (name == cstr(table[i].name)) {
      *layers = &table[i].layer;
      *count = 1;
      return true;
    }
  return false;
}

}  // namespace theme_impl

bool theme_text_size(Str name, f32* size_px, f32* line_height) {
  using namespace theme_impl;
  for (const TextSizeDef& t : kTextSizes)
    if (name == cstr(t.name)) {
      *size_px = t.rem * kRemPx;
      *line_height = t.line_height;
      return true;
    }
  return false;
}

bool theme_font_weight(Str name, u16* weight) {
  using namespace theme_impl;
  f32 v;
  if (!find_named(kFontWeights, IW_COUNT(kFontWeights), name, &v)) return false;
  *weight = (u16)v;
  return true;
}

bool theme_tracking(Str name, f32* em) { using namespace theme_impl; return find_named(kTracking, IW_COUNT(kTracking), name, em); }
bool theme_leading(Str name, f32* ratio) { using namespace theme_impl; return find_named(kLeading, IW_COUNT(kLeading), name, ratio); }

bool theme_breakpoint(Str name, f32* px) {
  using namespace theme_impl;
  if (!find_named(kBreakpoints, IW_COUNT(kBreakpoints), name, px)) return false;
  *px *= kRemPx;
  return true;
}

bool theme_container(Str name, f32* px) {
  using namespace theme_impl;
  if (!find_named(kContainers, IW_COUNT(kContainers), name, px)) return false;
  *px *= kRemPx;
  return true;
}

bool theme_blur(Str name, f32* px) { using namespace theme_impl; return find_named(kBlur, IW_COUNT(kBlur), name, px); }

bool theme_ease(Str name, Easing* out) {
  using namespace theme_impl;
  if (name == "linear") return (*out = kEaseLinear), true;
  if (name == "in") return (*out = {0.4f, 0, 1, 1}), true;
  if (name == "out") return (*out = {0, 0, 0.2f, 1}), true;
  if (name == "in-out") return (*out = {0.4f, 0, 0.2f, 1}), true;
  return false;
}

bool theme_radius(Str name, f32* px, f32* radius_factor) {
  using namespace theme_impl;
  for (const RadiusDef& r : kRadius)
    if (name == cstr(r.name)) {
      *px = r.rem * kRemPx;
      *radius_factor = r.factor;
      return true;
    }
  return false;
}

bool theme_shadow(Str name, const ThemeShadow** layers, u32* count) {
  using namespace theme_impl;
  return find_shadow(kShadows, IW_COUNT(kShadows), name, layers, count);
}
bool theme_inset_shadow(Str name, const ThemeShadow** layers, u32* count) {
  using namespace theme_impl;
  return find_shadow(kInsetShadows, IW_COUNT(kInsetShadows), name, layers, count);
}
bool theme_drop_shadow(Str name, const ThemeShadow** layers, u32* count) {
  using namespace theme_impl;
  return find_shadow(kDropShadows, IW_COUNT(kDropShadows), name, layers, count);
}

// ---------------------------------------------------------------------------------------------
// Theme variables by name

namespace theme_impl {

struct ThemeVar {
  const char* name;
  const char* value;
};
// Non-palette theme variables as CSS text (theme.css, with the component's @theme inline radius mapping).
constexpr ThemeVar kThemeVars[] = {
    {"--spacing", "0.25rem"},
    {"--font-sans", "system-ui, sans-serif"}, {"--font-serif", "ui-serif, serif"},
    {"--font-mono", "ui-monospace, monospace"},
    {"--breakpoint-sm", "40rem"}, {"--breakpoint-md", "48rem"}, {"--breakpoint-lg", "64rem"},
    {"--breakpoint-xl", "80rem"}, {"--breakpoint-2xl", "96rem"},
    {"--container-3xs", "16rem"}, {"--container-2xs", "18rem"}, {"--container-xs", "20rem"},
    {"--container-sm", "24rem"}, {"--container-md", "28rem"}, {"--container-lg", "32rem"},
    {"--container-xl", "36rem"}, {"--container-2xl", "42rem"}, {"--container-3xl", "48rem"},
    {"--container-4xl", "56rem"}, {"--container-5xl", "64rem"}, {"--container-6xl", "72rem"},
    {"--container-7xl", "80rem"},
    {"--text-xs", "0.75rem"}, {"--text-xs--line-height", "calc(1 / 0.75)"},
    {"--text-sm", "0.875rem"}, {"--text-sm--line-height", "calc(1.25 / 0.875)"},
    {"--text-base", "1rem"}, {"--text-base--line-height", "calc(1.5 / 1)"},
    {"--text-lg", "1.125rem"}, {"--text-lg--line-height", "calc(1.625 / 1.125)"},
    {"--text-xl", "1.25rem"}, {"--text-xl--line-height", "calc(1.75 / 1.25)"},
    {"--text-2xl", "1.5rem"}, {"--text-2xl--line-height", "calc(2 / 1.5)"},
    {"--text-3xl", "1.875rem"}, {"--text-3xl--line-height", "calc(2.375 / 1.875)"},
    {"--text-4xl", "2.25rem"}, {"--text-4xl--line-height", "calc(2.5 / 2.25)"},
    {"--text-5xl", "3rem"}, {"--text-5xl--line-height", "1"},
    {"--text-6xl", "3.75rem"}, {"--text-6xl--line-height", "1"},
    {"--text-7xl", "4.5rem"}, {"--text-7xl--line-height", "1"},
    {"--text-8xl", "6rem"}, {"--text-8xl--line-height", "1"},
    {"--text-9xl", "8rem"}, {"--text-9xl--line-height", "1"},
    {"--font-weight-thin", "100"}, {"--font-weight-extralight", "200"}, {"--font-weight-light", "300"},
    {"--font-weight-normal", "400"}, {"--font-weight-medium", "500"}, {"--font-weight-semibold", "600"},
    {"--font-weight-bold", "700"}, {"--font-weight-extrabold", "800"}, {"--font-weight-black", "900"},
    {"--tracking-tighter", "-0.05em"}, {"--tracking-tight", "-0.025em"}, {"--tracking-normal", "0em"},
    {"--tracking-wide", "0.025em"}, {"--tracking-wider", "0.05em"}, {"--tracking-widest", "0.1em"},
    {"--leading-tight", "1.25"}, {"--leading-snug", "1.375"}, {"--leading-normal", "1.5"},
    {"--leading-relaxed", "1.625"}, {"--leading-loose", "2"},
    {"--radius-xs", "0.125rem"}, {"--radius-sm", "calc(var(--radius) * 0.6)"},
    {"--radius-md", "calc(var(--radius) * 0.8)"}, {"--radius-lg", "var(--radius)"},
    {"--radius-xl", "calc(var(--radius) * 1.4)"}, {"--radius-2xl", "calc(var(--radius) * 1.6)"},
    {"--radius-3xl", "calc(var(--radius) * 2.4)"}, {"--radius-4xl", "calc(var(--radius) * 3.2)"},
    {"--blur-xs", "4px"}, {"--blur-sm", "8px"}, {"--blur-md", "12px"}, {"--blur-lg", "16px"},
    {"--blur-xl", "24px"}, {"--blur-2xl", "40px"}, {"--blur-3xl", "64px"},
    {"--ease-in", "cubic-bezier(0.4, 0, 1, 1)"}, {"--ease-out", "cubic-bezier(0, 0, 0.2, 1)"},
    {"--ease-in-out", "cubic-bezier(0.4, 0, 0.2, 1)"},
    {"--default-transition-duration", "150ms"},
    {"--default-transition-timing-function", "cubic-bezier(0.4, 0, 0.2, 1)"},
    {"--color-black", "#000"}, {"--color-white", "#fff"},
    // the component's @theme inline color mapping (--color-primary: var(--primary)...).
    {"--color-background", "var(--background)"}, {"--color-foreground", "var(--foreground)"},
    {"--color-card", "var(--card)"}, {"--color-card-foreground", "var(--card-foreground)"},
    {"--color-popover", "var(--popover)"}, {"--color-popover-foreground", "var(--popover-foreground)"},
    {"--color-primary", "var(--primary)"}, {"--color-primary-foreground", "var(--primary-foreground)"},
    {"--color-secondary", "var(--secondary)"}, {"--color-secondary-foreground", "var(--secondary-foreground)"},
    {"--color-muted", "var(--muted)"}, {"--color-muted-foreground", "var(--muted-foreground)"},
    {"--color-accent", "var(--accent)"}, {"--color-accent-foreground", "var(--accent-foreground)"},
    {"--color-destructive", "var(--destructive)"}, {"--color-destructive-foreground", "var(--destructive-foreground)"},
    {"--color-destructive-fill", "var(--destructive-fill)"},
    {"--color-border", "var(--border)"}, {"--color-input", "var(--input)"}, {"--color-ring", "var(--ring)"},
    {"--color-chart-1", "var(--chart-1)"}, {"--color-chart-2", "var(--chart-2)"}, {"--color-chart-3", "var(--chart-3)"},
    {"--color-chart-4", "var(--chart-4)"}, {"--color-chart-5", "var(--chart-5)"},
    {"--color-sidebar", "var(--sidebar)"}, {"--color-sidebar-foreground", "var(--sidebar-foreground)"},
    {"--color-sidebar-primary", "var(--sidebar-primary)"},
    {"--color-sidebar-primary-foreground", "var(--sidebar-primary-foreground)"},
    {"--color-sidebar-accent", "var(--sidebar-accent)"},
    {"--color-sidebar-accent-foreground", "var(--sidebar-accent-foreground)"},
    {"--color-sidebar-border", "var(--sidebar-border)"}, {"--color-sidebar-ring", "var(--sidebar-ring)"},
    {"--color-selection", "var(--selection)"}, {"--color-selection-foreground", "var(--selection-foreground)"},
    {"--color-primary-text", "var(--primary-text)"}, {"--color-code", "var(--code)"},
};

}  // namespace theme_impl

Str theme_variable(Str name) {
  using namespace theme_impl;
  for (const ThemeVar& v : kThemeVars)
    if (name == cstr(v.name)) return cstr(v.value);
  if (starts_with(name, "--color-")) return theme_palette_source(sub(name, 8));
  return {};
}

// ---------------------------------------------------------------------------------------------
// Default zinc-and-blue palette: paired semantic surfaces and inks.

namespace theme_impl {

constexpr ThemeToken kTokens[] = {
    {"radius", "0.625rem", nullptr},
    {"background", "#FAFAFA", "#09090B"},
    {"foreground", "#09090B", "#FAFAFA"},
    {"card", "#FFFFFF", "#09090B"},
    {"card-foreground", "#09090B", "#FAFAFA"},
    {"popover", "#FFFFFF", "#09090B"},
    {"popover-foreground", "#09090B", "#FAFAFA"},
    {"primary", "#2563EB", "#3B82F6"},
    {"primary-foreground", "#EFF6FF", "#EFF6FF"},
    {"secondary", "#F4F4F5", "#27272A"},
    {"secondary-foreground", "#18181B", "#FAFAFA"},
    {"muted", "#F4F4F5", "#27272A"},
    {"muted-foreground", "#71717A", "#A1A1AA"},
    {"accent", "#F4F4F5", "#27272A"},
    {"accent-foreground", "#18181B", "#FAFAFA"},
    {"destructive", "#EF4444", "#F87171"},
    {"destructive-foreground", "#FAFAFA", "#450A0A"},
    {"destructive-fill", "#EF4444", "#F87171"},
    {"border", "#E4E4E7", "#27272A"},
    {"input", "#E4E4E7", "#27272A"},
    {"ring", "#3B82F6", "#1D4ED8"},
    {"chart-1", "#E76E50", "#2662D9"},
    {"chart-2", "#2A9D90", "#2EB88A"},
    {"chart-3", "#274754", "#E88C30"},
    {"chart-4", "#E8C468", "#AF57DB"},
    {"chart-5", "#F4A462", "#E23670"},
    {"sidebar", "#FAFAFA", "#09090B"},
    {"sidebar-foreground", "#09090B", "#FAFAFA"},
    {"sidebar-primary", "#2563EB", "#3B82F6"},
    {"sidebar-primary-foreground", "#EFF6FF", "#EFF6FF"},
    {"sidebar-accent", "#F4F4F5", "#27272A"},
    {"sidebar-accent-foreground", "#18181B", "#FAFAFA"},
    {"sidebar-border", "#E4E4E7", "#27272A"},
    {"sidebar-ring", "#3B82F6", "#1D4ED8"},
    {"selection", "#BED0F6", "#11224A"},
    {"selection-foreground", "#09090B", "#FAFAFA"},
    {"primary-text", "#2563EB", "#3B82F6"},
    {"code", "#FFFFFF", "#09090B"},
};

}  // namespace theme_impl

Slice<const ThemeToken> ui_tokens() { using namespace theme_impl; return {kTokens, IW_COUNT(kTokens)}; }

// ---------------------------------------------------------------------------------------------
// Named themes. The generated table declares its own kNoPalette, so it is included in a namespace
// of its own; its rows are the public ThemeRow.

namespace themes_data {
#include "ui/themes_data.inc"
}  // namespace themes_data

static_assert(themes_data::kNoPalette == kNoPalette);
static_assert(IW_COUNT(themes_data::kThemePalettes) < kNoPalette);

namespace theme_impl {

constexpr bool cstr_equal(const char* a, const char* b) {
  while (*a && *a == *b) a++, b++;
  return *a == *b;
}

// kTokens[0] is radius, then kTokens[i + 1] is palette column i, for every column: the cascade
// reads a palette default by token index.
constexpr bool tokens_follow_palette() {
  if (IW_COUNT(kTokens) != 1 + IW_COUNT(themes_data::kThemePaletteTokens)) return false;
  for (usize i = 0; i + 1 < IW_COUNT(kTokens); i++)
    if (!cstr_equal(kTokens[i + 1].name, themes_data::kThemePaletteTokens[i])) return false;
  return cstr_equal(kTokens[0].name, "radius");
}
static_assert(tokens_follow_palette(), "kTokens[i + 1] must name palette column i of themes_data.inc");

constexpr usize kPaletteRows = IW_COUNT(themes_data::kThemePalettes);
constexpr usize kPaletteColumns = IW_COUNT(themes_data::kThemePaletteTokens);

// "#RRGGBB" for every palette color, written at compile time.
struct PaletteTexts {
  char text[kPaletteRows][kPaletteColumns][8];
};
constexpr PaletteTexts palette_texts() {
  constexpr char kHex[] = "0123456789ABCDEF";
  PaletteTexts t{};
  for (usize r = 0; r < kPaletteRows; r++)
    for (usize c = 0; c < kPaletteColumns; c++) {
      u32 v = themes_data::kThemePalettes[r][c];
      char* s = t.text[r][c];
      s[0] = '#';
      s[1] = kHex[(v >> 20) & 15];
      s[2] = kHex[(v >> 16) & 15];
      s[3] = kHex[(v >> 12) & 15];
      s[4] = kHex[(v >> 8) & 15];
      s[5] = kHex[(v >> 4) & 15];
      s[6] = kHex[v & 15];
      s[7] = 0;
    }
  return t;
}
constexpr PaletteTexts kPaletteTexts = palette_texts();
static_assert(kPaletteTexts.text[0][6][1] == '2' && kPaletteTexts.text[0][6][6] == 'B',
              "Inkwell light's primary is #2563EB");
static_assert(kPaletteTexts.text[57][6][1] == '1' && kPaletteTexts.text[57][6][6] == '7',
              "Paper & Leaf light's primary is #176557");

}  // namespace theme_impl

Slice<const ThemeRow> themes() { return {themes_data::kThemeRows, IW_COUNT(themes_data::kThemeRows)}; }

const ThemeRow* theme_find(Str id) {
  for (const ThemeRow& t : themes_data::kThemeRows)
    if (id == cstr(t.id)) return &t;
  return nullptr;
}

Slice<const u32> theme_palette(u16 row) {
  if (row >= IW_COUNT(themes_data::kThemePalettes)) return {};  // kNoPalette too
  return {themes_data::kThemePalettes[row], IW_COUNT(themes_data::kThemePaletteTokens)};
}

Slice<const char* const> theme_palette_tokens() {
  return {themes_data::kThemePaletteTokens, IW_COUNT(themes_data::kThemePaletteTokens)};
}

Str detail::theme_palette_text(u16 row, u32 column) {
  using namespace theme_impl;
  if (row >= kPaletteRows || column >= kPaletteColumns) return {};  // kNoPalette too
  return {kPaletteTexts.text[row][column], 7};
}

// ---------------------------------------------------------------------------------------------
// The native reset only supplies what an unstyled tag needs beyond an ordinary
// block. Components own their spacing, colors and decoration.
Str tag_default_classes(Tag tag) {
  switch (tag) {
    case Tag::Pre:    return "whitespace-pre font-mono";
    case Tag::Code:
    case Tag::Kbd:    return "inline font-mono";
    case Tag::Em:     return "inline italic";
    case Tag::Strong: return "inline [font-weight:bolder]";
    case Tag::Small:  return "inline text-[0.875em]";
    case Tag::Text:
    case Tag::Span:
    case Tag::Label:
    case Tag::A:      return "inline";

    case Tag::Img:    return "inline-block max-w-full align-middle";
    case Tag::Icon:   return "inline-block align-middle";
    case Tag::TextArea: return "inline-block overflow-auto wrap-break-word";
    case Tag::Input:
    case Tag::Button: return "inline-block";
    case Tag::Dialog: return "not-open:hidden";
    case Tag::Table:
      return "table border-collapse [border-spacing:2px]";
    case Tag::Caption:
      return "table-caption text-center";
    case Tag::THead:
      return "table-header-group align-middle";
    case Tag::TBody:
      return "table-row-group align-middle";
    case Tag::TFoot:
      return "table-footer-group align-middle";
    case Tag::Tr:
      return "table-row [vertical-align:inherit]";
    case Tag::Td:
      return "table-cell [vertical-align:inherit]";
    case Tag::Th:
      return "table-cell [vertical-align:inherit] font-bold text-center";
    case Tag::Hr:     return "border-t";
    // HTML's list item display with the reset's list-style: none on ol and ul: markers show with
    // list-disc, list-decimal... (<ul class="list-disc"><li>a</li></ul> draws a disc before a).
    case Tag::Ul:
    case Tag::Ol:     return "list-none";
    case Tag::Li:     return "list-item";

    default: return {};
  }
}

}  // namespace iw::ui
