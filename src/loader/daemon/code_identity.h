// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>
#include <string.h>

// BLAKE2s-256 (RFC 7693), unkeyed, one known-length segment under 4 GiB.
// Both the PS5 and host fixtures are little-endian. No crypto library in the payload.
static const uint32_t code_iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

static uint32_t code_rotr(uint32_t x, unsigned n) {
  return (x >> n) | (x << (32 - n));
}

static void code_mix(uint32_t* a, uint32_t* b, uint32_t* c, uint32_t* d, uint32_t x, uint32_t y) {
  *a += *b + x;
  *d = code_rotr(*d ^ *a, 16);
  *c += *d;
  *b = code_rotr(*b ^ *c, 12);
  *a += *b + y;
  *d = code_rotr(*d ^ *a, 8);
  *c += *d;
  *b = code_rotr(*b ^ *c, 7);
}

static void code_block(uint32_t h[8], const uint8_t* bytes, uint32_t end, int last) {
  static const uint8_t order[10][16] = {{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
                                        {14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
                                        {11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
                                        {7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
                                        {9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
                                        {2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
                                        {12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
                                        {13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
                                        {6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
                                        {10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0}};
  uint32_t m[16], v[16];
  memcpy(m, bytes, sizeof(m));
  memcpy(v, h, sizeof(code_iv));
  memcpy(v + 8, code_iv, sizeof(code_iv));
  v[12] ^= end;
  if (last) {
    v[14] = ~v[14];
  }
  for (int r = 0; r < 10; ++r) {
    const uint8_t* s = order[r];
    for (int i = 0; i < 4; ++i) {
      code_mix(&v[i], &v[4 + i], &v[8 + i], &v[12 + i], m[s[2 * i]], m[s[2 * i + 1]]);
    }
    for (int i = 0; i < 4; ++i) {
      code_mix(&v[i], &v[4 + (i + 1) % 4], &v[8 + (i + 2) % 4], &v[12 + (i + 3) % 4],
               m[s[8 + 2 * i]], m[s[9 + 2 * i]]);
    }
  }
  for (int i = 0; i < 8; ++i) {
    h[i] ^= v[i] ^ v[i + 8];
  }
}

// The caller zero-pads the last block and passes its actual byte count.
static void code_page(uint32_t digest[8], const uint8_t* page, uint32_t off, uint32_t n, int last) {
  if (!off) {
    memcpy(digest, code_iv, sizeof(code_iv));
    digest[0] ^= 0x01010020u;  // sequential mode, no key, 32-byte output
  }
  for (uint32_t i = 0; i < n; i += 64u) {
    const uint32_t end = i + 64u < n ? i + 64u : n;
    code_block(digest, page + i, off + end, last && end == n);
  }
}
