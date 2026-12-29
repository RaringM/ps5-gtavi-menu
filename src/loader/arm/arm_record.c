// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The text of the arm record and its checks (arm_record.h). No SDK call, so host tests run it.

#include "arm_record.h"

#include <stdio.h>
#include <string.h>

int gtavi_arm_record_format(const gtavi_arm_record* r, char* buf, size_t cap) {
  if (!r || !buf || cap == 0) {
    return -1;
  }
  const int n =
      snprintf(buf, cap,
               "version = %u\npid = %d\nappid = %#llx\nregion = %#llx\nregion_size = %#llx\n"
               "mem = %#llx\nmem_size = %llu\ngate = %#llx\ninput = %#llx\npad_ctx = %#llx\n",
               (unsigned)r->version, (int)r->pid, (unsigned long long)r->appid,
               (unsigned long long)r->region_base, (unsigned long long)r->region_size,
               (unsigned long long)r->mem_addr, (unsigned long long)r->mem_size,
               (unsigned long long)r->gate_addr, (unsigned long long)r->input_addr,
               (unsigned long long)r->pad_ctx_addr);
  return n < 0 || (size_t)n >= cap ? -1 : n;
}

// Unsigned integer: decimal, or hex with a 0x prefix. Returns 0 and the value, -1 if malformed or
// overflowing.
static int parse_u64(const char* s, size_t n, uint64_t* out) {
  if (n == 0) {
    return -1;
  }
  uint64_t v = 0;
  size_t i = 0;
  unsigned base = 10;
  if (n > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
    base = 16;
    i = 2;
  }
  for (; i < n; ++i) {
    const char c = s[i];
    unsigned d;
    if (c >= '0' && c <= '9') {
      d = (unsigned)(c - '0');
    } else if (base == 16 && c >= 'a' && c <= 'f') {
      d = (unsigned)(c - 'a' + 10);
    } else if (base == 16 && c >= 'A' && c <= 'F') {
      d = (unsigned)(c - 'A' + 10);
    } else {
      return -1;
    }
    if (v > (UINT64_MAX - d) / base) {
      return -1;
    }
    v = v * base + d;
  }
  *out = v;
  return 0;
}

static int is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r';
}

enum {
  K_VERSION,
  K_PID,
  K_APPID,
  K_REGION,
  K_REGION_SIZE,
  K_MEM,
  K_MEM_SIZE,
  K_GATE,
  K_INPUT,
  K_PAD
};
static const char* const kKeys[] = {"version", "pid",      "appid", "region", "region_size",
                                    "mem",     "mem_size", "gate",  "input",  "pad_ctx"};
#define KEY_COUNT (sizeof(kKeys) / sizeof(kKeys[0]))
#define REQUIRED_MASK                                                                             \
  ((1u << K_VERSION) | (1u << K_PID) | (1u << K_REGION) | (1u << K_REGION_SIZE) | (1u << K_MEM) | \
   (1u << K_MEM_SIZE) | (1u << K_GATE) | (1u << K_INPUT))

int gtavi_arm_record_parse(const char* text, size_t len, gtavi_arm_record* out) {
  if (!out) {
    return -1;
  }
  memset(out, 0, sizeof(*out));
  if (!text) {
    return -1;
  }
  unsigned seen = 0;
  size_t pos = 0;
  while (pos < len) {
    size_t end = pos;
    while (end < len && text[end] != '\n') {
      ++end;
    }
    size_t a = pos, b = end;
    pos = end + 1;
    while (a < b && is_space(text[a])) {
      ++a;
    }
    while (b > a && is_space(text[b - 1])) {
      --b;
    }
    if (a == b || text[a] == '#') {
      continue;
    }
    size_t eq = a;
    while (eq < b && text[eq] != '=') {
      ++eq;
    }
    if (eq == b) {
      return -1;
    }
    size_t ke = eq, vs = eq + 1;
    while (ke > a && is_space(text[ke - 1])) {
      --ke;
    }
    while (vs < b && is_space(text[vs])) {
      ++vs;
    }
    int key = -1;
    for (size_t k = 0; k < KEY_COUNT; ++k) {
      if (strlen(kKeys[k]) == ke - a && memcmp(kKeys[k], text + a, ke - a) == 0) {
        key = (int)k;
        break;
      }
    }
    if (key < 0) {
      continue;  // unknown key: a newer writer's field
    }
    if (seen & (1u << key)) {
      return -1;
    }
    seen |= 1u << key;
    uint64_t v = 0;
    if (parse_u64(text + vs, b - vs, &v) != 0) {
      return -1;
    }
    switch (key) {
      case K_VERSION:
        if (v > UINT32_MAX) {
          return -1;
        }
        out->version = (uint32_t)v;
        break;
      case K_PID:
        if (v > INT32_MAX) {
          return -1;
        }
        out->pid = (int32_t)v;
        break;
      case K_APPID:
        out->appid = v;
        break;
      case K_REGION:
        out->region_base = v;
        break;
      case K_REGION_SIZE:
        out->region_size = v;
        break;
      case K_MEM:
        out->mem_addr = v;
        break;
      case K_MEM_SIZE:
        out->mem_size = v;
        break;
      case K_GATE:
        out->gate_addr = v;
        break;
      case K_INPUT:
        out->input_addr = v;
        break;
      default:
        out->pad_ctx_addr = v;
        break;
    }
  }
  if ((seen & REQUIRED_MASK) != REQUIRED_MASK) {
    memset(out, 0, sizeof(*out));
    return -1;
  }
  return 0;
}

const char* gtavi_arm_record_check(const gtavi_arm_record* r, int32_t pid, uint64_t appid,
                                   uint64_t mem_size) {
  if (r->version != GTAVI_ARM_RECORD_VERSION) {
    return "arm record version is not the one this build reads";
  }
  if (r->pid != pid) {
    return "arm record names another process (pid differs from the foreground)";
  }
  if (r->appid != 0 && r->appid != appid) {
    return "arm record names another app instance (app id differs from the foreground)";
  }
  if (r->mem_size != mem_size) {
    return "arm record mem_size differs from this build's sizeof(gtavi_worker_mem)";
  }
  const uint64_t end = r->region_base + r->region_size;
  if (r->region_base == 0 || r->region_size == 0 || end < r->region_base) {
    return "arm record region is empty or wraps";
  }
  if ((r->mem_addr & 7u) != 0 || r->mem_addr < r->region_base || r->mem_addr > end ||
      r->mem_size > end - r->mem_addr) {
    return "arm record mem does not lie inside its region";
  }
  if (r->gate_addr < r->mem_addr + r->mem_size || r->input_addr < r->gate_addr + 8 ||
      r->input_addr > end - 4) {
    return "arm record gate/input do not follow the mem inside the region";
  }
  return NULL;
}

const char* gtavi_arm_record_agrees(const gtavi_arm_record* r, uint64_t retire_region_base,
                                    uint64_t retire_region_size) {
  if (retire_region_base != r->region_base || retire_region_size != r->region_size) {
    return "the worker mem's retire fields name another region than the arm record";
  }
  return NULL;
}
