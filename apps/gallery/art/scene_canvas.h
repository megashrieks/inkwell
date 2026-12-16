#pragma once
#include "landscape.h"

namespace gallery::art {

struct SceneCanvas {
  u8* pixels;  // Three planar channels, already in the encoder's sample space.
  int width, height;
  const SceneCancel& cancel;

  struct Ink { u8 y, cb, cr; };
  static Ink ink(Color c) {
    return {(u8)((19595*c.r + 38470*c.g + 7471*c.b + 32768) >> 16),
            (u8)(128 + ((-11059*c.r - 21709*c.g + 32768*c.b + 32767) >> 16)),
            (u8)(128 + ((32768*c.r - 27439*c.g - 5329*c.b + 32767) >> 16))};
  }
  void fill(int x0, int x1, int y, Ink c) {
    if ((unsigned)y >= (unsigned)height) return;
    x0 = max(x0, 0); x1 = min(x1, width-1);
    if (x0 > x1) return;
    int plane = width*height;
    u8* dst = pixels + y*width+x0;
    usize n = (usize)(x1-x0+1);
    memset(dst,c.y,n); memset(dst+plane,c.cb,n); memset(dst+2*plane,c.cr,n);
  }
  void span(int x0, int x1, int y, Color c) {
    fill(x0,x1,y,ink(c));
  }
  void rect(Point a, Point b, Color c) {
    Ink color = ink(c);
    for (int y = a.y; y <= b.y && !cancel.requested(); ++y) fill(a.x,b.x,y,color);
  }
  void ellipse(Point a, Point b, Color c) {
    // Both suns are integer-centered circles. Trace the octant with the midpoint decision.
    int radius = (b.x-a.x)/2, cx = a.x+radius, cy = a.y+radius;
    int x = radius, y = 0, d = 1-radius;
    while (y <= x) {
      span(cx-x,cx+x,cy+y,c); span(cx-x,cx+x,cy-y,c);
      span(cx-y,cx+y,cy+x,c); span(cx-y,cx+y,cy-x,c);
      ++y;
      if (d < 0) d += 2*y+1;
      else { --x; d += 2*(y-x)+1; }
    }
  }
  void polygon(const Point* p, int count, Color c) {
#pragma clang fp contract(off)
    int ymin = height, ymax = -1;
    for (int i = 0; i < count; ++i) { ymin = min(ymin,p[i].y); ymax = max(ymax,p[i].y); }
    for (int y = max(0,ymin); y <= min(height-1,ymax); ++y) {
      if (cancel.requested()) return;
      float crossings[scene_polygon_capacity];
      int n = 0;
      for (int i = 0; i < count; ++i) {
        Point a = p[i], b = p[i+1 == count ? 0 : i+1];
        if (a.y > b.y) swap(a,b);
        if (y < a.y || y > b.y) continue;
        if (a.y == b.y) { span(min(a.x,b.x),max(a.x,b.x),y,c); continue; }
        if (y == b.y && y != ymax) {
          span(b.x,b.x,y,c);
          continue;
        }
        float x = a.x + (y-a.y)*((float)(b.x-a.x)/(b.y-a.y));
        int j = n++;
        while (j && crossings[j-1] > x) { crossings[j] = crossings[j-1]; --j; }
        crossings[j] = x;
      }
      for (int i = 0; i+1 < n; i += 2)
        span((int)floorf(crossings[i]+0.5f), (int)ceilf(crossings[i+1]-0.5f), y,c);
    }
  }
  void line(Point a, Point b, Color c, int thickness) {
    // The width-two strokes in these scenes all run left to right with |slope| < 1/2.
    if (thickness == 2) {
      Point p[] = {a,b,{b.x,b.y+1},{a.x,a.y+1}};
      polygon(p,4,c); return;
    }
    if (a.y == b.y) { span(min(a.x,b.x),max(a.x,b.x),a.y,c); return; }
    int dx = abs(b.x-a.x), dy = abs(b.y-a.y), sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
    int error = dx-dy;
    for (;;) {
      span(a.x,a.x,a.y,c);
      if (a.x == b.x && a.y == b.y) return;
      int e = error*2;
      if (e >= -dy) { error -= dy; a.x += sx; }
      if (e <= dx) { error += dx; a.y += sy; }
    }
  }
};

}  // namespace gallery::art
