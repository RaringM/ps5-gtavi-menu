// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Small number helpers of the worker. The blob is linked without the C library, so square root and
// sine are here.

#include "menu/core/worker_internal.h"

GTAVI_SHARED uint32_t f32_bits(float f) {
  union {
    float f;
    uint32_t u;
  } v;
  v.f = f;
  return v.u;
}
GTAVI_SHARED float bits_f32(uint32_t u) {
  union {
    float f;
    uint32_t u;
  } v;
  v.u = u;
  return v.f;
}

GTAVI_SHARED uint64_t vec_xy(float x, float y) {
  return (uint64_t)f32_bits(x) | ((uint64_t)f32_bits(y) << 32);
}

// Freestanding (no libm in the worker blob): one SSE square root.
GTAVI_SHARED float gtavi_icon_sqrt(float v) {
  float r;
  __asm__("sqrtss %1, %0" : "=x"(r) : "x"(v));
  return r;
}

GTAVI_SHARED float gtavi_dist3_sq(const float a[3], const float b[3]) {
  const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
  return dx * dx + dy * dy + dz * dz;
}

GTAVI_SHARED float gtavi_dist3(const float a[3], const float b[3]) {
  return gtavi_icon_sqrt(gtavi_dist3_sq(a, b));
}

// A 0..1 fraction (NaN and out-of-range clamped) as 0-100.
GTAVI_SHARED int32_t gtavi_fraction_pct(float f) {
  if (!(f > 0.0f)) {
    return 0;  // also NaN
  }
  return f >= 1.0f ? 100 : (int32_t)(f * 100.0f + 0.5f);
}

GTAVI_SHARED uint32_t gtavi_bits(uint32_t x) {
  uint32_t n = 0;
  for (; x; x &= x - 1u) {
    ++n;
  }
  return n;
}

GTAVI_SHARED void gtavi_zero_u32(volatile uint32_t* p, unsigned n) {
  for (unsigned i = 0; i < n; ++i) {
    p[i] = 0;  // volatile: no memset call in the freestanding blob
  }
}

GTAVI_SHARED uint64_t gtavi_ptr_cell(const void* p) {
  return (uint64_t)(uintptr_t)p;
}

// sin / cos without libm: reduce to [-pi/4, pi/4] by quadrant (as the stock code does), then short
// polynomials (error below 1e-6 there), so the entity's rotation rows stay orthonormal.
GTAVI_SHARED void gtavi_psp_sincos(float rad, float* sin_out, float* cos_out) {
  const float half_pi = 1.57079632679f;
  const float q = rad / half_pi;
  const int32_t k = (int32_t)(q < 0.0f ? q - 0.5f : q + 0.5f);
  const float x = rad - (float)k * half_pi;
  const float x2 = x * x;
  const float s = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f)));
  const float co =
      1.0f - x2 / 2.0f * (1.0f - x2 / 12.0f * (1.0f - x2 / 30.0f * (1.0f - x2 / 56.0f)));
  switch (k & 3) {
    case 0:
      *sin_out = s;
      *cos_out = co;
      break;
    case 1:
      *sin_out = co;
      *cos_out = -s;
      break;
    case 2:
      *sin_out = -s;
      *cos_out = -co;
      break;
    default:
      *sin_out = -co;
      *cos_out = s;
      break;
  }
}

uint32_t gtavi_joaat(const char* s, uint32_t n) {
  uint32_t h = 0;
  for (uint32_t i = 0; i < n && s[i]; ++i) {
    uint32_t c = (uint8_t)s[i];
    if (c >= 'A' && c <= 'Z') {
      c += 'a' - 'A';
    }
    h += c;
    h += h << 10;
    h ^= h >> 6;
  }
  h += h << 3;
  h ^= h >> 11;
  h += h << 15;
  return h;
}

GTAVI_SHARED void gtavi_put_u32(uint8_t* b, uint32_t off, uint32_t v) {
  *(uint32_t*)(b + off) = v;
}
GTAVI_SHARED void gtavi_put_f32(uint8_t* b, uint32_t off, float v) {
  *(float*)(b + off) = v;
}

GTAVI_SHARED float gtavi_absf(float v) {
  return v < 0.0f ? -v : v;
}

// sin of x radians without libm: reduced to [-pi/2, pi/2], then a Taylor series to x^9 (error below
// 4e-6 there, plenty for a direction).
GTAVI_SHARED float gtavi_mv_sin(float x) {
  const float pi = 3.14159265f;
  if (!(x == x) || x > 1.0e6f || x < -1.0e6f) {
    return 0.0f;
  }
  const float k = x / (2.0f * pi);
  const int32_t n = (int32_t)(k >= 0.0f ? k + 0.5f : k - 0.5f);
  x -= (float)n * (2.0f * pi);
  if (x > 0.5f * pi) {
    x = pi - x;
  } else if (x < -0.5f * pi) {
    x = -pi - x;
  }
  const float x2 = x * x;
  return x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f))));
}
