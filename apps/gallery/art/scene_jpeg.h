#pragma once
#include "scene_transform.h"

namespace gallery::art {
#include "scene_presets.inc"

struct SceneHuffman {
  u16 code[256]{};
  u8 length[256]{};
  void define(const u8* counts) {
    const u8* symbol = counts+16;
    int next = 0;
    for (int n = 1; n <= 16; ++n) {
      next *= 2;
      for (int j = 0; j < counts[n-1]; ++j, ++symbol) {
        code[*symbol] = (u16)next++; length[*symbol] = (u8)n;
      }
    }
  }
};

struct SceneBits {
  Array<u8>& out;
  u32 bits = 0;
  int count = 0;
  void put(int value, int n) {
    bits = (bits << n) | ((u32)value & ((1u<<n)-1));
    count += n;
    while (count >= 8) {
      count -= 8;
      u8 b = (u8)(bits >> count);
      out.push(b);
      if (b == 255) out.push(0);
    }
  }
  void symbol(const SceneHuffman& h, int s) {
    IW_ASSERT(h.length[s] > 0);
    put(h.code[s],h.length[s]);
  }
  void finish() { put(-1,(8-count)%8); }
};

inline int scene_bits(int magnitude) {
  return magnitude ? 32-__builtin_clz((u32)magnitude) : 0;
}

inline void scene_dc_scan(SceneBits& b, ScenePlane (&p)[3], const SceneHuffman (&dc)[2], int al, bool refine,
                          const SceneCancel& cancel) {
  int previous[3]{};
  for (int y = 0; y < p[1].rows && !cancel.requested(); ++y) for (int x = 0; x < p[1].cols; ++x) {
    for (int ch = 0; ch < 3; ++ch) {
      int side = ch == 0 ? 2 : 1;
      for (int j = 0; j < side; ++j) for (int i = 0; i < side; ++i) {
        int by = y*side+j, bx = x*side+i;
        // The extra luma blocks of a partial MCU repeat its last real DC, including refinements.
        if (by >= p[ch].rows) { by = p[ch].rows-1; bx = x*side+side-1; }
        int v = p[ch].at(bx,by).coeff[0];
        if (refine) b.put(v>>al,1);
        else {
          v >>= al;
          int d = v-previous[ch], n = scene_bits(abs(d));
          b.symbol(dc[ch != 0], n);
          b.put(d < 0 ? d-1 : d,n);
          previous[ch] = v;
        }
      }
    }
  }
}

inline void scene_ac_scan(SceneBits& b, const ScenePlane& p, const SceneHuffman& ac,
                          int start, int end, int al, bool refine, const SceneCancel& cancel) {
  int run = 0, pending = 0;
  u8 corrections[1000];
  auto flush = [&] {
    if (!run) return;
    int n = scene_bits(run)-1;
    b.symbol(ac,n<<4); b.put(run,n);
    for (int i = 0; i < pending; ++i) b.put(corrections[i],1);
    run = pending = 0;
  };
  u64 band = (~0ull << start) & (~0ull >> (63-end));
  for (u32 id : p.order) {
    if (cancel.requested()) return;
    const SceneBlock& block = p.blocks[id];
    u64 significant = block.significant[al] & band;
    u64 fresh = refine ? significant & ~block.significant[al+1] : significant;
    int last = fresh ? 63-__builtin_clzll(fresh) : start-1;
    if (last >= start) flush();
    if (!refine) {
      int next = start;
      for (u64 hits = significant; hits; hits &= hits-1) {
        int i = (int)ctz64(hits), zeros = i-next;
        while (zeros >= 16) { b.symbol(ac,0xf0); zeros -= 16; }
        int v = block.coeff[i], m = abs(v)>>al, n = scene_bits(m);
        b.symbol(ac,(zeros<<4)+n); b.put(v < 0 ? -m-1 : m,n);
        next = i+1;
      }
    } else {
      int zeros = 0;
      for (int i = start; i <= last; ++i) {
        int v = block.coeff[i], m = abs(v)>>al;
        if (!m) {
          if (++zeros != 16) continue;
          b.symbol(ac,0xf0);
        } else if (m > 1) {
          corrections[pending++] = (u8)(m&1);
          continue;
        } else {
          b.symbol(ac,(zeros<<4)+1); b.put(v > 0,1);
        }
        for (int j = 0; j < pending; ++j) b.put(corrections[j],1);
        zeros = pending = 0;
      }
    }
    if (last != end) {
      ++run;
      if (refine) for (u64 tail = significant & (~0ull << (last+1)); tail; tail &= tail-1) {
        int m = abs((int)block.coeff[ctz64(tail)]) >> al;
        corrections[pending++] = (u8)(m&1);
      }
      if (run == 32767 || pending > 937) flush();
    }
  }
  flush();
}

enum class Scene { Coast, Headland };

inline Array<u8> scene_jpeg(Scene scene, const SceneCancel& cancel = {}) {
  if (cancel.requested()) return {};
  bool portrait = scene == Scene::Headland;
  Slice<const u8> params = portrait ? Slice<const u8>(headland_preset,sizeof headland_preset)
                                    : Slice<const u8>(coast_preset,sizeof coast_preset);
  ScenePlane planes[3]{};
  const u8* quant[2]{};
  SceneHuffman dc[2]{}, ac[2]{};
  Array<u8> out;
  out.reserve(192*1024); out.push(255); out.push(216);
  for (usize i = 0; i < params.len;) {
    if (cancel.requested()) return {};
    const u8* m = params.data+i;
    u32 len = 2u+((u32)m[2]<<8)+m[3];
    out.append(m,len);
    const u8* d = m+4;
    switch (m[1]) {
      case 0xdb: quant[d[0]] = d+1; break;
      case 0xc2: {
        int h = d[1]*256+d[2], w = d[3]*256+d[4];
        Array<u8> pixels;
        SceneCanvas c{pixels.push_uninit(3*w*h),w,h,cancel};
        landscape(c,portrait);
        if (cancel.requested()) return {};
        scene_blocks(c,planes,quant);
        break;
      }
      case 0xc4: (d[0] < 16 ? dc : ac)[d[0]&15].define(d+1); break;
      case 0xda: {
        SceneBits b{out};
        const u8* scan = d+1+2*d[0];
        int al = scan[2]&15;
        bool refine = scan[2] >= 16;
        if (d[0] == 3) scene_dc_scan(b,planes,dc,al,refine,cancel);
        else scene_ac_scan(b,planes[d[1]-1],ac[d[2]&15],scan[0],scan[1],al,refine,cancel);
        b.finish();
        break;
      }
    }
    i += len;
  }
  if (cancel.requested()) return {};
  out.push(255); out.push(217);
  return out;
}
}  // namespace gallery::art
