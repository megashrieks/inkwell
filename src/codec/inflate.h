#pragma once
// DEFLATE (RFC 1951) and zlib (RFC 1950) decompression, for PNG and other formats. Built for
// untrusted input: every read is bounds-checked, malformed streams fail with an error instead of
// reading or writing out of bounds, and the output never grows past the caller's limit.
//
//   Array<u8> out;
//   InflateError e = zlib_inflate(Slice<const u8>(data, size), &out, 64 << 20);
//   if (e != InflateError::None) log_info("bad stream: %s", inflate_error_name(e));
#include "base/base.h"

namespace iw::codec {

enum class InflateError : u8 {
  None,
  Truncated,        // the input ended inside the stream
  BadHeader,        // zlib header: not deflate, bad check bits, or a preset dictionary
  BadBlockType,     // block type 3
  BadStoredLength,  // a stored block's length and its complement disagree
  BadCodeLengths,   // a Huffman code is over-subscribed or (where not allowed) incomplete
  BadSymbol,        // a code with no symbol, or a length or distance symbol out of range
  BadDistance,      // a match reaches back before the start of the output
  TooLarge,         // the output would exceed max_out
  BadChecksum,      // zlib's Adler-32 does not match the data
};
const char* inflate_error_name(InflateError e);

// Decompresses a raw DEFLATE stream from in, appending to out (out's earlier bytes are not part of
// the window). Fails when out would grow past max_out bytes in total. *used: the input bytes the
// stream took (the last one possibly partly).
InflateError inflate(Slice<const u8> in, Array<u8>* out, usize max_out, usize* used = nullptr);

// Decompresses a zlib stream (header, DEFLATE data, Adler-32 of the data), appending to out.
InflateError zlib_inflate(Slice<const u8> in, Array<u8>* out, usize max_out);

u32 adler32(u32 adler, const u8* p, usize n);  // start with 1

}  // namespace iw::codec
