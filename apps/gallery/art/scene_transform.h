#pragma once
#include "scene_canvas.h"
#include "base/array.h"

namespace gallery::art {

// T is one row's scalar samples, or four independent columns transformed together.
template<bool vertical, class T> inline void scene_dct(const T* src, T* dst, int stride) {
  T sums[4], diffs[4];
  for (int i = 0; i < 4; ++i) {
    sums[i] = src[i*stride] + src[(7-i)*stride];
    diffs[i] = src[i*stride] - src[(7-i)*stride];
  }
  constexpr int basis[][4] = {
    {11363,9633,6437,2260}, {10703,4433,-4433,-10703}, {9633,-2259,-11362,-6436},
    {8192,-8192,-8192,8192}, {6437,-11362,2261,9633}, {4433,-10704,10704,-4433},
    {2260,-6436,9633,-11363}
  };
  const int shift = vertical ? 15 : 11;
  T dc = sums[0]+sums[1]+sums[2]+sums[3];
  dst[0] = vertical ? (dc+2)>>2 : dc*4;
  for (int k = 1; k < 8; ++k) {
    const T* v = k%2 ? diffs : sums;
    T total = (1 << (shift-1)) + basis[k-1][0]*v[0];
    for (int i = 1; i < 4; ++i) total += basis[k-1][i]*v[i];
    dst[k*stride] = total >> shift;
  }
}

constexpr int scene_zigzag[64] = {
  0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,
  35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63
};

struct SceneBlock {
  i16 coeff[64];  // Scan order.
  u64 significant[3];  // Coefficients present at each AC scan's bit plane.
};
struct ScenePlane {
  Array<SceneBlock> blocks;
  Array<u32> order;
  int cols, rows;
  const SceneBlock& at(int x, int y) const { return blocks[order[y*cols+x]]; }
};

inline u32 scene_slot(u64 key) { return (u32)((key * 0x9e3779b97f4a7c15ull) >> 55); }

struct SceneRowCache {
  struct Entry { u64 key; int dct[8]; };
  Entry entries[512]{};
  void transform(const u8* row, int* dst) {
    u64 key;
    memcpy(&key,row,8);
    if (key == (u64)row[0]*0x0101010101010101ull) {
      dst[0] = ((int)row[0]-128)*32;
      memset(dst+1,0,7*sizeof(int));
      return;
    }
    Entry& e = entries[scene_slot(key)];
    if (e.key != key) {
      e.key = key;
      int samples[8];
      for (int i = 0; i < 8; ++i) samples[i] = (int)row[i]-128;
      scene_dct<false>(samples,e.dct,1);
    }
    memcpy(dst,e.dct,sizeof e.dct);
  }
};

inline void scene_blocks(SceneCanvas c, ScenePlane (&planes)[3], const u8* const quant[2]) {
  SceneRowCache rows;
  for (int ch = 0; ch < 3; ++ch) {
    ScenePlane& p = planes[ch];
    int step = ch == 0 ? 1 : 2;
    p.cols = c.width / (8*step); p.rows = (c.height+8*step-1) / (8*step);
    u32* order = p.order.push_uninit(p.cols*p.rows);
    // Smooth regions share an index. Reserve a fraction of the dense grid up front;
    // grow normally if a later scene contains more detail.
    p.blocks.reserve((u32)(p.cols*p.rows)/(ch ? 2 : 3));
    struct Entry { u64 key[8]; u32 id; };
    Entry cache[512]{};
    u32 reciprocal[64];
    for (int k = 0; k < 64; ++k) {
      u32 d = 8*quant[ch != 0][k];
      reciprocal[k] = (u32)(((1ull<<32)+d-1)/d);
    }
    for (int by = 0; by < p.rows; ++by) {
#ifdef IW_TEST_ART_BLOCK_ROW
      IW_TEST_ART_BLOCK_ROW(c.cancel);
#endif
      if (c.cancel.requested()) return;
      u8 stripe[8][scene_max_width/2];
      const u8* samples[8];
      for (int j = 0; j < 8; ++j) {
        int y = min(c.height-step,(by*8+j)*step);
        const u8* row = c.pixels + (ch*c.height+y)*c.width;
        samples[j] = row;
        if (ch) {
          samples[j] = stripe[j];
          for (int x = 0; x < c.width/2; ++x) {
            int i = 2*x;
            stripe[j][x] = (u8)((row[i]+row[i+1]+row[c.width+i]+row[c.width+i+1]+1+(x&1))>>2);
          }
        }
      }
      for (int bx = 0; bx < p.cols; ++bx) {
        u64 key[8];
        for (int j = 0; j < 8; ++j) memcpy(key+j,samples[j]+8*bx,8);
        u64 hash = key[0]+3*key[2]+5*key[4]+7*key[6];
        hash ^= (key[1]+3*key[3]+5*key[5]+7*key[7])*0xd6e8feb86659fd93ull;
        Entry& e = cache[scene_slot(hash)];
        if (e.id && !memcmp(key,e.key,sizeof key)) {
          *order++ = e.id-1;
          continue;
        }
        memcpy(e.key,key,sizeof key);
        *order++ = p.blocks.len;
        e.id = p.blocks.len+1;
        SceneBlock& b = *p.blocks.push_uninit(1);
        using Four = int __attribute__((vector_size(16)));
        Four horizontal[16], transformed[16];
        for (int j = 0; j < 8; ++j) {
          int row[8]; rows.transform(samples[j]+8*bx,row);
          memcpy(horizontal+2*j,row,sizeof row);
        }
        for (int half = 0; half < 2; ++half) {
          Four v = horizontal[half], changed{};
          for (int j = 1; j < 8; ++j) changed |= horizontal[2*j+half] ^ v;
          if (__builtin_reduce_or(changed)) scene_dct<true>(horizontal+half,transformed+half,2);
          else {
            transformed[half] = 2*v;
            for (int j = 1; j < 8; ++j) transformed[2*j+half] = Four{};
          }
        }
        u64 masks[3]{};
        for (int k = 0; k < 64; ++k) {
          int index = scene_zigzag[k], v = transformed[index/4][index%4];
          // Exact for these bounded DCT magnitudes: upper reciprocal error < 1/divisor.
          u32 biased = (u32)(abs(v)+4*quant[ch != 0][k]);
          int q = (int)(((u64)biased*reciprocal[k])>>32);
          b.coeff[k] = (i16)(v < 0 ? -q : q);
          for (int al = 0; al < 3; ++al) masks[al] |= (u64)(q >= (1<<al)) << k;
        }
        memcpy(b.significant,masks,sizeof masks);
      }
    }
  }
}
}  // namespace gallery::art
