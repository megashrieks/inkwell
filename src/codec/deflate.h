#pragma once
// DEFLATE (RFC 1951) compression: the encoder matching codec/inflate.h. LZ77 over a 32 KB window
// with hash chains (lazy matching from level 4), then per block the smallest of a dynamic Huffman,
// fixed Huffman or stored block. Output is a raw stream (no zlib header) that inflate() reads.
//
//   Array<u8> packed;
//   deflate(Slice<const u8>(data, size), &packed, 6);
//   Array<u8> back;
//   InflateError e = inflate(packed.slice(), &back, size);  // back holds the original bytes
#include "base/base.h"

namespace iw::codec {

// Compresses in, appending a complete raw DEFLATE stream to out. level 0 only stores; 1 to 9
// search longer match chains, trading speed for size (6 is a good default).
void deflate(Slice<const u8> in, Array<u8>* out, u32 level = 6);

}  // namespace iw::codec
