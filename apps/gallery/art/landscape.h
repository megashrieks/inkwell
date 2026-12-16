#pragma once
// Native scene construction. All coordinates in the original scenes are integer pixel centers.
#include "base/core.h"

namespace gallery::art {
using namespace iw;

struct Color { u8 r, g, b; };
struct Point { int x, y; };
constexpr int scene_max_width = 1600;
constexpr int scene_polygon_capacity = scene_max_width/3+5;

class SceneCancel {
  bool stop = false;
 public:
  void request() { __atomic_store_n(&stop, true, __ATOMIC_RELEASE); }
  bool requested() const { return __atomic_load_n(&stop, __ATOMIC_ACQUIRE); }
};

// The two seeds and the sampling convention are part of the artwork.
class SceneRandom {
  u32 words[624];
  int cursor = 624;
public:
  explicit SceneRandom(u32 seed) {
    words[0] = 19650218;
    for (u32 i = 1; i < 624; ++i) {
      u32 x = words[i - 1];
      words[i] = 1812433253u * (x ^ (x >> 30)) + i;
    }
    int i = 1;
    for (int pass = 0; pass < 2; ++pass) {
      for (int n = 0; n < 624 - pass; ++n) {
        u32 x = words[i - 1];
        u32 mix = (x ^ (x >> 30)) * (pass ? 1566083941u : 1664525u);
        words[i] = (words[i] ^ mix) + (pass ? 0u - (u32)i : seed);
        if (++i == 624) { words[0] = words[623]; i = 1; }
      }
    }
    words[0] = 0x80000000u;
  }
  u32 next() {
    if (cursor == 624) {
      for (int i = 0; i < 624; ++i) {
        u32 pair = (words[i] & 0x80000000u) | (words[(i + 1) % 624] & 0x7fffffffu);
        words[i] = words[(i + 397) % 624] ^ (pair >> 1) ^ ((pair & 1) ? 0x9908b0dfu : 0u);
      }
      cursor = 0;
    }
    u32 x = words[cursor++];
    x ^= x >> 11;
    x ^= (x << 7) & 0x9d2c5680u;
    x ^= (x << 15) & 0xefc60000u;
    return x ^ (x >> 18);
  }
  int range(int lo, int end) {
    u32 n = (u32)(end - lo);
    int shift = __builtin_clz(n);
    for (;;) {
      u32 v = next() >> shift;
      if (v < n) return lo + (int)v;
    }
  }
  double unit() {
    u32 high = next() >> 5;
    return (high * 67108864.0 + (next() >> 6)) / 9007199254740992.0;
  }
};

inline Color blend(Color a, Color b, double t) {
#pragma clang fp contract(off)
  auto channel = [t](int x, int y) {
    double v = x + (y-x)*t;
    int lo = (int)v;
    return (u8)(lo + (v-lo > 0.5 || (v-lo == 0.5 && (lo&1))));
  };
  return {channel(a.r,b.r), channel(a.g,b.g), channel(a.b,b.b)};
}

// Reduce these bounded ridge angles to [-pi/4, pi/4]. Use the same polynomial on every
// target rather than depending on a platform trig library near an integer pixel boundary.
constexpr double scene_pi = 3.14159265358979323846;
inline double scene_sin(double angle) {
#pragma clang fp contract(off)
  int quadrant = (int)(angle/(scene_pi/2) + (angle < 0 ? -0.5 : 0.5));
  double x = angle - quadrant*(scene_pi/2), z = x*x;
  double value;
  if (quadrant & 1) {
    value = 1 + z*(-1.0/2 + z*(1.0/24 + z*(-1.0/720 + z*(1.0/40320 +
            z*(-1.0/3628800 + z*(1.0/479001600 + z*(-1.0/87178291200)))))));
  } else {
    value = x*(1 + z*(-1.0/6 + z*(1.0/120 + z*(-1.0/5040 + z*(1.0/362880 +
            z*(-1.0/39916800 + z*(1.0/6227020800 + z*(-1.0/1307674368000))))))));
  }
  return (quadrant & 2) ? -value : value;
}

template<class Canvas> void landscape(Canvas& c, bool portrait) {
#pragma clang fp contract(off)
  const int w = portrait ? 1280 : 1600, h = portrait ? 2304 : 1000;
  SceneRandom r(74183 + (u32)portrait);
  auto line = [&](int x, int y, int xx, int yy, Color color, int width = 1) {
    c.line({x,y}, {xx,yy}, color, width);
  };
  auto triangle = [&](Point a, Point b, Point d, Color color) {
    Point p[] = {a,b,d}; c.polygon(p, 3, color);
  };
  auto quad = [&](Point a, Point b, Point d, Point e, Color color) {
    Point p[] = {a,b,d,e}; c.polygon(p, 4, color);
  };
  // The opaque water covers every lower sky and mountain pixel.
  int water = (int)(0.64*h);
  for (int y = 0; y < water; ++y) {
    if (c.cancel.requested()) return;
    line(0, y, w, y, blend({65,110,145}, {251,211,160}, min(1.0, y / (h * 0.7))));
  }
  int sx = (int)(w * 0.57), sy = (int)(h * 0.27), radius = (int)(min(w,h) * 0.079);
  c.ellipse({sx-radius,sy-radius}, {sx+radius,sy+radius}, {255,238,186});
  for (int i = 0; i < 36; ++i) {
    int x = r.range(0,w), y = r.range((int)(h * 0.12),(int)(h * 0.34));
    line(x, y, x + r.range(w/90, w/18+1), y-1, {225,213,191}, 2);
  }
  auto ridge = [&](int x, double level, double scale, double seed) {
    constexpr double pi = scene_pi;
    double t = (double)x / w;
    return (int)(h * (level + scale * (0.55*scene_sin(2*pi*t+seed) + 0.22*scene_sin(5*pi*t-seed)
                  + 0.14*scene_sin(pi/2+11*pi*t+seed) + 0.08*scene_sin(29*pi*t))));
  };
  auto fill_ridge = [&](auto horizon, int step, Color color, int end) {
    Point p[scene_polygon_capacity];
    int count = 0;
    for (int x = 0; x < w+step+1; x += step) p[count++] = {x,horizon(x)};
    int bottom = 0;
    for (int i = 0; i < count; ++i) bottom = max(bottom,p[i].y);
    // Below the ridge's lowest point each scanline is a solid fill.
    p[count++] = {w,bottom+1}; p[count++] = {0,bottom+1};
    c.polygon(p, count, color);
    c.rect({0,bottom+1},{w,end-1},color);
  };
  constexpr Color colors[] = {{137,156,165},{112,141,151},{81,120,127},{57,99,108}};
  constexpr double levels[] = {0.45,0.50,0.56,0.61}, scales[] = {0.12,0.09,0.08,0.07};
  for (int layer = 0; layer < 4; ++layer) {
    auto horizon = [&](int x) { return ridge(x,levels[layer],scales[layer],1.2*layer); };
    fill_ridge(horizon, 4, colors[layer],water);
    if (layer < 2) for (int i = 0; i < w/2; ++i) {
      if (c.cancel.requested()) return;
      int x = r.range(0,w), y = horizon(x) + r.range(2,19);
      line(x,y,x-7,y+8,blend(colors[layer],{229,218,193},0.1+(0.46-0.1)*r.unit()));
    }
  }
  int shoreline[scene_max_width+5], last_water = water;
  for (int x = 0; x < w+4; ++x) {
    if (c.cancel.requested()) return;
    shoreline[x] = ridge(x,0.84,0.14,2.1);
    last_water = max(last_water,shoreline[x]);
  }
  for (int y = water; y <= last_water; ++y) {
    if (c.cancel.requested()) return;
    line(0,y,w,y,blend({153,188,182},{56,108,122},(double)(y-water)/(h-water)));
  }
  for (int i = 0; i < w*2; ++i) {
    if (c.cancel.requested()) return;
    int y = r.range(water,h), x = r.range(0,w);
    int span = r.range(2,22);
    if (y <= last_water) line(x,y,x+span,y,{177,203,186});
  }
  auto coast = [&](int x) { return shoreline[x]; };
  fill_ridge(coast, 3, {34,68,70},h);
  for (int i = 0; i < w/2; ++i) {
    if (c.cancel.requested()) return;
    int x = r.range(0,w);
    if (0.30 < (double)x/w && (double)x/w < 0.76 && r.unit() < 0.88) continue;
    int y = coast(x) + r.range(2,max(3,h/15)), tree = r.range(h/80,h/10);
    for (int n = 0; n < 3; ++n) {
      int top = (int)(y-tree*(1-n*0.20)), span = max(2,(int)(tree*(0.09+0.04*n)));
      int base = (int)(y-tree*(0.53-0.21*n));
      triangle({x,top},{x-span,base},{x+span,base},{29,(u8)(59+4*n),(u8)(62+3*n)});
    }
  }
  constexpr Color grasses[] = {{50,85,78},{73,95,78},{91,100,77}};
  for (int i = 0; i < w*3; ++i) {
    if (c.cancel.requested()) return;
    int x = r.range(0,w), y = r.range(coast(x)+1,h+1), span = r.range(1,5);
    line(x,y,x+span,y-2,grasses[r.range(0,3)]);
  }
  int x = (int)(w*0.52), y = coast(x), tower = (int)(min(w,h)*0.16), half = tower/7;
  quad({x-half,y},{x+half,y},{x+half/2,y-tower},{x-half/2,y-tower},{241,222,182});
  quad({x+2,y},{x+half,y},{x+half/2,y-tower},{x+2,y-tower},{189,164,137});
  c.rect({x-half/2,y-tower-tower/9},{x+half/2,y-tower},{255,212,117});
  triangle({x-half,y-tower-tower/9},{x,y-tower-tower/5},{x+half,y-tower-tower/9},{129,63,49});
  c.rect({x-half,y-tower},{x+half,y-tower+3},{49,72,77});
  c.rect({x-3,y-tower/2},{x+2,y-tower/2+9},{48,73,79});
  constexpr double shifts[] = {-0.14,-0.11,-0.075};
  for (double shift : shifts) {
    int xx = sx+(int)(w*shift), yy = sy-(int)(h*(0.055+shift/5));
    line(xx-11,yy-4,xx,yy,{63,83,95},2);
    line(xx,yy,xx+10,yy-5,{63,83,95},2);
  }
}
}  // namespace gallery::art
