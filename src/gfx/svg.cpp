// SVG path data and basic shapes. The path grammar and error handling follow SVG 2 and match
// Chromium's parser where the grammar leaves room (an exponent needs digits, a comma may separate
// arguments but not follow a command letter, a closepath takes no arguments).
#include "gfx/svg.h"

namespace iw::gfx {

namespace svgp {

constexpr f64 kPi = 3.14159265358979323846;
// 4/3 tan(pi/8): the control point distance of a cubic quarter circle of radius 1.
constexpr f32 kQuarter = 0.552284749831f;

struct Cursor {
  const char* p;
  const char* end;
};

IW_INLINE bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
IW_INLINE bool is_digit(char c) { return c >= '0' && c <= '9'; }

void skip_space(Cursor& c) {
  while (c.p < c.end && is_space(*c.p)) c.p++;
}

// comma-wsp after an argument: whitespace, then at most one comma and more whitespace.
void skip_separator(Cursor& c) {
  skip_space(c);
  if (c.p < c.end && *c.p == ',') {
    c.p++;
    skip_space(c);
  }
}

// sign? (digits ("." digits?)? | "." digits) (("e" | "E") sign? digits)?, as a finite f32.
// The first 19 significant digits count (more cannot change a float).
bool number(Cursor& c, f32* out) {
  static constexpr f64 kPow10[] = {1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                   1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
  const char* p = c.p;
  const char* end = c.end;
  bool neg = false;
  if (p < end && (*p == '+' || *p == '-')) {
    neg = *p == '-';
    p++;
  }
  u64 mant = 0;
  i32 exp = 0;
  u32 significant = 0;
  bool digits = false;
  for (; p < end && is_digit(*p); p++) {
    digits = true;
    if (significant < 19) {
      mant = mant * 10 + (u64)(*p - '0');
      significant += mant != 0;
    } else {
      exp++;
    }
  }
  if (p < end && *p == '.') {
    p++;
    for (; p < end && is_digit(*p); p++) {
      digits = true;
      if (significant < 19) {
        mant = mant * 10 + (u64)(*p - '0');
        significant += mant != 0;
        exp--;
      }
    }
  }
  if (!digits) return false;
  if (p < end && (*p == 'e' || *p == 'E')) {
    const char* q = p + 1;
    bool eneg = false;
    if (q < end && (*q == '+' || *q == '-')) {
      eneg = *q == '-';
      q++;
    }
    if (q >= end || !is_digit(*q)) return false;
    i32 e = 0;
    for (; q < end && is_digit(*q); q++)
      if (e < 100000) e = e * 10 + (*q - '0');
    exp += eneg ? -e : e;
    p = q;
  }
  f64 v = (f64)mant;
  if (mant != 0 && exp != 0) {
    if (exp > 0) v = exp <= 22 ? v * kPow10[exp] : v * pow(10.0, (f64)min(exp, 400));
    else v = exp >= -22 ? v / kPow10[-exp] : v * pow(10.0, (f64)max(exp, -400));
  }
  f32 r = (f32)(neg ? -v : v);
  if (!__builtin_isfinite(r)) return false;
  *out = r;
  c.p = p;
  return true;
}

// An argument: a number and the separator after it.
bool arg(Cursor& c, f32* out) {
  if (!number(c, out)) return false;
  skip_separator(c);
  return true;
}

bool pair(Cursor& c, V2* out) { return arg(c, &out->x) && arg(c, &out->y); }

// An arc flag: a single 0 or 1, which may run into the next argument ("a1 1 0 0110 10").
bool flag(Cursor& c, bool* out) {
  if (c.p >= c.end || (*c.p != '0' && *c.p != '1')) return false;
  *out = *c.p == '1';
  c.p++;
  skip_separator(c);
  return true;
}

IW_INLINE bool is_command(char ch) {
  switch (ch) {
    case 'M': case 'm': case 'Z': case 'z': case 'L': case 'l': case 'H': case 'h': case 'V': case 'v':
    case 'C': case 'c': case 'S': case 's': case 'Q': case 'q': case 'T': case 't': case 'A': case 'a':
      return true;
    default:
      return false;
  }
}

IW_INLINE bool finite(V2 p) { return __builtin_isfinite(p.x) && __builtin_isfinite(p.y); }

struct State {
  V2 cur, start;
  V2 ctrl;            // last control point of the previous curve (S and T reflect it)
  char prev = 0;      // previous command, upper case
  bool need_move = false;  // after a closepath: the next drawing command starts a subpath at start
};

// Parses the arguments of one command and appends it. Nothing is appended when an argument is
// malformed.
bool command(Cursor& c, char cmd, State& s, Path* out) {
  bool rel = cmd >= 'a';
  char up = rel ? (char)(cmd - 'a' + 'A') : cmd;
  V2 base = rel ? s.cur : V2{};
  auto begin = [&] {
    if (s.need_move) {
      out->move_to(s.start);
      s.need_move = false;
    }
  };
  switch (up) {
    case 'M': {
      V2 p;
      if (!pair(c, &p)) return false;
      p += base;
      if (!finite(p)) return false;
      out->move_to(p);
      s.cur = s.start = p;
      s.need_move = false;
      break;
    }
    case 'L': {
      V2 p;
      if (!pair(c, &p)) return false;
      p += base;
      if (!finite(p)) return false;
      begin();
      s.cur = p;
      out->line_to(s.cur);
      break;
    }
    case 'H': {
      f32 x;
      if (!arg(c, &x)) return false;
      x += base.x;
      if (!__builtin_isfinite(x)) return false;
      begin();
      s.cur.x = x;
      out->line_to(s.cur);
      break;
    }
    case 'V': {
      f32 y;
      if (!arg(c, &y)) return false;
      y += base.y;
      if (!__builtin_isfinite(y)) return false;
      begin();
      s.cur.y = y;
      out->line_to(s.cur);
      break;
    }
    case 'C': {
      V2 c1, c2, p;
      if (!pair(c, &c1) || !pair(c, &c2) || !pair(c, &p)) return false;
      c1 += base;
      c2 += base;
      p += base;
      if (!finite(c1) || !finite(c2) || !finite(p)) return false;
      begin();
      s.ctrl = c2;
      s.cur = p;
      out->cubic_to(c1, s.ctrl, s.cur);
      break;
    }
    case 'S': {
      V2 c2, p;
      if (!pair(c, &c2) || !pair(c, &p)) return false;
      V2 c1 = s.prev == 'C' || s.prev == 'S' ? s.cur * 2 - s.ctrl : s.cur;
      c2 += base;
      p += base;
      if (!finite(c1) || !finite(c2) || !finite(p)) return false;
      begin();
      s.ctrl = c2;
      s.cur = p;
      out->cubic_to(c1, s.ctrl, s.cur);
      break;
    }
    case 'Q': {
      V2 c1, p;
      if (!pair(c, &c1) || !pair(c, &p)) return false;
      c1 += base;
      p += base;
      if (!finite(c1) || !finite(p)) return false;
      begin();
      s.ctrl = c1;
      s.cur = p;
      out->quad_to(s.ctrl, s.cur);
      break;
    }
    case 'T': {
      V2 p;
      if (!pair(c, &p)) return false;
      V2 c1 = s.prev == 'Q' || s.prev == 'T' ? s.cur * 2 - s.ctrl : s.cur;
      p += base;
      if (!finite(c1) || !finite(p)) return false;
      begin();
      s.ctrl = c1;
      s.cur = p;
      out->quad_to(s.ctrl, s.cur);
      break;
    }
    case 'A': {
      f32 rx, ry, rot;
      bool large, sweep;
      V2 p;
      if (!arg(c, &rx) || !arg(c, &ry) || !arg(c, &rot) || !flag(c, &large) || !flag(c, &sweep) || !pair(c, &p)) return false;
      p += base;
      if (!finite(p)) return false;
      begin();
      svg_arc(s.cur, rx, ry, rot, large, sweep, p, out);
      s.cur = p;
      break;
    }
    case 'Z':
      if (!s.need_move) out->close();
      s.cur = s.start;
      s.need_move = true;
      break;
  }
  s.prev = up;
  return true;
}

}  // namespace svgp

bool svg_path(Str d, Path* out) {
  using namespace svgp;
  Cursor c = {d.ptr, d.ptr + d.len()};
  skip_space(c);
  if (c.p >= c.end) return true;  // empty path data is valid and draws nothing
  if (*c.p != 'M' && *c.p != 'm') return false;
  State s;
  char cmd = 0;
  for (;;) {
    skip_space(c);
    if (c.p >= c.end) return true;
    char ch = *c.p;
    if (is_command(ch)) {
      cmd = ch;
      c.p++;
      skip_space(c);
    } else if (cmd == 0 || cmd == 'Z' || cmd == 'z') {
      return false;  // arguments where a command letter must be
    } else if (cmd == 'M' || cmd == 'm') {
      cmd = cmd == 'M' ? 'L' : 'l';  // coordinates after a moveto's first pair are linetos
    }
    if (!command(c, cmd, s, out)) return false;
  }
}

void svg_arc(V2 p0, f32 rx_in, f32 ry_in, f32 x_axis_rotation_deg, bool large_arc, bool sweep, V2 p1, Path* out) {
  using svgp::kPi;
  if (!svgp::finite(p0) || !svgp::finite(p1) || p0 == p1) return;
  f64 rx = fabs((f64)rx_in), ry = fabs((f64)ry_in);
  if (!(rx > 0 && ry > 0 && rx < 1e30 && ry < 1e30)) {
    out->line_to(p1);
    return;
  }
  f64 phi = fmod((f64)x_axis_rotation_deg, 360.0) * (kPi / 180);
  if (!__builtin_isfinite(phi)) phi = 0;
  f64 cs = cos(phi), sn = sin(phi);
  // F.6.5 step 1: the midpoint in the ellipse's frame.
  f64 hx = ((f64)p0.x - p1.x) * 0.5, hy = ((f64)p0.y - p1.y) * 0.5;
  f64 x1 = cs * hx + sn * hy, y1 = -sn * hx + cs * hy;
  // F.6.6: radii too small to reach p1 scale up.
  f64 lambda = x1 * x1 / (rx * rx) + y1 * y1 / (ry * ry);
  if (lambda > 1) {
    f64 k = sqrt(lambda);
    rx *= k;
    ry *= k;
  }
  if (!(rx > 0 && ry > 0 && rx < 1e30 && ry < 1e30)) {
    out->line_to(p1);
    return;
  }
  // Step 2: the center in the ellipse's frame.
  f64 rx2 = rx * rx, ry2 = ry * ry;
  f64 den = rx2 * y1 * y1 + ry2 * x1 * x1;
  f64 coef = den > 0 ? sqrt(max((rx2 * ry2 - den) / den, 0.0)) : 0;
  if (large_arc == sweep) coef = -coef;
  f64 cxp = coef * rx * y1 / ry, cyp = -coef * ry * x1 / rx;
  // Step 3: the center.
  f64 cx = cs * cxp - sn * cyp + ((f64)p0.x + p1.x) * 0.5;
  f64 cy = sn * cxp + cs * cyp + ((f64)p0.y + p1.y) * 0.5;
  // Steps 5 and 6: the start angle and the sweep.
  f64 ux = (x1 - cxp) / rx, uy = (y1 - cyp) / ry;
  f64 vx = (-x1 - cxp) / rx, vy = (-y1 - cyp) / ry;
  f64 theta = atan2(uy, ux);
  f64 delta = atan2(ux * vy - uy * vx, ux * vx + uy * vy);
  if (!sweep && delta > 0) delta -= 2 * kPi;
  else if (sweep && delta < 0) delta += 2 * kPi;
  if (!__builtin_isfinite(cx) || !__builtin_isfinite(cy) || !__builtin_isfinite(theta) || !__builtin_isfinite(delta)) {
    out->line_to(p1);
    return;
  }
  // Cubic segments of at most 90 degrees.
  u32 n = (u32)clamp(ceil(fabs(delta) / (kPi / 2) - 1e-7), 1.0, 4.0);
  f64 step = delta / n;
  f64 k = 4.0 / 3.0 * tan(step / 4);
  auto map = [&](f64 x, f64 y) { return V2{(f32)(cx + rx * x * cs - ry * y * sn), (f32)(cy + rx * x * sn + ry * y * cs)}; };
  f64 c0 = cos(theta), s0 = sin(theta);
  for (u32 i = 0; i < n; i++) {
    f64 t1 = theta + step * (i + 1);
    f64 c1 = cos(t1), s1 = sin(t1);
    V2 end = i + 1 == n ? p1 : map(c1, s1);
    out->cubic_to(map(c0 - k * s0, s0 + k * c0), map(c1 + k * s1, s1 - k * c1), end);
    c0 = c1;
    s0 = s1;
  }
}

void svg_ellipse(f32 cx, f32 cy, f32 rx, f32 ry, Path* out) {
  if (!(rx >= 0)) rx = ry;
  if (!(ry >= 0)) ry = rx;
  if (!(rx > 0 && ry > 0)) return;  // also NaN
  f32 kx = rx * svgp::kQuarter, ky = ry * svgp::kQuarter;
  out->move_to({cx + rx, cy});
  out->cubic_to({cx + rx, cy + ky}, {cx + kx, cy + ry}, {cx, cy + ry});
  out->cubic_to({cx - kx, cy + ry}, {cx - rx, cy + ky}, {cx - rx, cy});
  out->cubic_to({cx - rx, cy - ky}, {cx - kx, cy - ry}, {cx, cy - ry});
  out->cubic_to({cx + kx, cy - ry}, {cx + rx, cy - ky}, {cx + rx, cy});
  out->close();
}

void svg_circle(f32 cx, f32 cy, f32 r, Path* out) {
  if (r > 0) svg_ellipse(cx, cy, r, r, out);
}

void svg_rect(f32 x, f32 y, f32 w, f32 h, f32 rx, f32 ry, Path* out) {
  if (!(w > 0 && h > 0)) return;  // also NaN
  if (!(rx >= 0)) rx = ry;
  if (!(ry >= 0)) ry = rx;
  if (!(rx >= 0)) rx = ry = 0;
  rx = min(rx, w * 0.5f);
  ry = min(ry, h * 0.5f);
  if (!(rx > 0 && ry > 0)) {
    out->move_to({x, y});
    out->line_to({x + w, y});
    out->line_to({x + w, y + h});
    out->line_to({x, y + h});
    out->close();
    return;
  }
  // SVG 2's rect path: top edge, then clockwise with an elliptical arc at each corner. Edges of
  // zero length (fully rounded sides) are left out.
  f32 kx = rx * svgp::kQuarter, ky = ry * svgp::kQuarter, x1 = x + w, y1 = y + h;
  out->move_to({x + rx, y});
  if (x + rx < x1 - rx) out->line_to({x1 - rx, y});
  out->cubic_to({x1 - rx + kx, y}, {x1, y + ry - ky}, {x1, y + ry});
  if (y + ry < y1 - ry) out->line_to({x1, y1 - ry});
  out->cubic_to({x1, y1 - ry + ky}, {x1 - rx + kx, y1}, {x1 - rx, y1});
  if (x + rx < x1 - rx) out->line_to({x + rx, y1});
  out->cubic_to({x + rx - kx, y1}, {x, y1 - ry + ky}, {x, y1 - ry});
  if (y + ry < y1 - ry) out->line_to({x, y + ry});
  out->cubic_to({x, y + ry - ky}, {x + rx - kx, y}, {x + rx, y});
  out->close();
}

void svg_line(f32 x1, f32 y1, f32 x2, f32 y2, Path* out) {
  out->move_to({x1, y1});
  out->line_to({x2, y2});
}

bool svg_polyline(Str points, bool closed, Path* out) {
  using namespace svgp;
  Cursor c = {points.ptr, points.ptr + points.len()};
  bool first = true, ok = true;
  for (;;) {
    skip_space(c);
    if (c.p >= c.end) break;
    V2 p;
    if (!pair(c, &p)) {
      ok = false;
      break;
    }
    if (first) out->move_to(p);
    else out->line_to(p);
    first = false;
  }
  if (closed && !first) out->close();
  return ok;
}

bool svg_number(Str* s, f32* out) {
  using namespace svgp;
  Cursor c = {s->ptr, s->ptr + s->len()};
  skip_separator(c);
  if (!number(c, out)) return false;
  *s = Str(c.p, (usize)(c.end - c.p));
  return true;
}

}  // namespace iw::gfx
