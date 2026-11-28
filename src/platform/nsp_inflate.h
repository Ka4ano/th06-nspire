#pragma once

#include <cstddef>

/* Minimal zlib/DEFLATE decompressor (stored + fixed + dynamic Huffman).
 * Self contained on purpose: the Ndless SDK does not ship zlib. */

bool NspZlibDecompress(const unsigned char *src, std::size_t srcLen, unsigned char *dst, std::size_t dstCap,
                       std::size_t *dstLen);
