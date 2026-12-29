// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "cave_worker_reloc.h"

// Fixed limits instead of allocation; an object beyond one of them is refused with
// GTAVI_CWR_ETOOMANY.
#define CWR_MAX_SECTIONS \
  12288  // One section per function and object; a host gcc build of the worker has passed 8,192.
#define CWR_MAX_SYMBOLS 16384  // A host build of the worker in separate units has passed 8,000.
// Only a build in separate units needs GOT slots; it has passed 500. The worker for the console is
// one unit and needs none.
#define CWR_MAX_GOT 2048

// --- ELF64 constants ---
#define ET_REL 1
#define EM_X86_64 62
#define SHT_SYMTAB 2
#define SHT_RELA 4
#define SHT_NOBITS 8
#define SHF_ALLOC 0x2
#define SHF_EXECINSTR 0x4
#define SHN_UNDEF 0
#define STB_WEAK 2
#define SHN_ABS 0xfff1

#define R_X86_64_64 1
#define R_X86_64_PC32 2
#define R_X86_64_PLT32 4
#define R_X86_64_GOTPCREL 9
#define R_X86_64_32 10
#define R_X86_64_32S 11
#define R_X86_64_GOTPCRELX 41
#define R_X86_64_REX_GOTPCRELX 42

// --- little-endian readers (the object is always LE on x86-64) ---
static uint16_t rd16(const uint8_t* p) {
  return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static uint32_t rd32(const uint8_t* p) {
  return (uint32_t)(p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24));
}
static uint64_t rd64(const uint8_t* p) {
  return (uint64_t)rd32(p) | ((uint64_t)rd32(p + 4) << 32);
}
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}
static void wr64(uint8_t* p, uint64_t v) {
  wr32(p, (uint32_t)v);
  wr32(p + 4, (uint32_t)(v >> 32));
}

static uint64_t align_up(uint64_t v, uint64_t a) {
  if (a <= 1) {
    return v;
  }
  return (v + (a - 1)) & ~(a - 1);
}

static int cwr_streq(const char* a, const char* b) {
  while (*a && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}

int gtavi_cave_worker_relocate(const uint8_t* obj, size_t obj_len, uint64_t code_base,
                               uint64_t data_base, uint8_t* code_out, size_t code_cap,
                               uint8_t* data_out, size_t data_cap, const char* const* names,
                               uint64_t* addrs, int n_names, gtavi_cave_worker_image* out) {
  if (!obj || obj_len < 64 || !code_out || !data_out || !out) {
    return GTAVI_CWR_EBADELF;
  }
  if (n_names > 0 && (!names || !addrs)) {
    return GTAVI_CWR_EBADELF;
  }
  // ELF identity: magic, 64-bit, little-endian, ET_REL, x86-64.
  if (obj[0] != 0x7f || obj[1] != 'E' || obj[2] != 'L' || obj[3] != 'F') {
    return GTAVI_CWR_EBADELF;
  }
  if (obj[4] != 2 /*ELFCLASS64*/ || obj[5] != 1 /*ELFDATA2LSB*/) {
    return GTAVI_CWR_EBADELF;
  }
  if (rd16(obj + 16) != ET_REL || rd16(obj + 18) != EM_X86_64) {
    return GTAVI_CWR_EBADELF;
  }

  const uint64_t shoff = rd64(obj + 40);
  const uint16_t shentsize = rd16(obj + 58);
  const uint16_t shnum = rd16(obj + 60);
  if (shentsize != 64 || shnum == 0 || shnum > CWR_MAX_SECTIONS) {
    return (shnum > CWR_MAX_SECTIONS) ? GTAVI_CWR_ETOOMANY : GTAVI_CWR_EBADELF;
  }
  if (shoff + (uint64_t)shnum * 64 > obj_len) {
    return GTAVI_CWR_EBADELF;
  }

  // Where each section goes: its final address, and whether it is code or data. The tables sized by
  // the limits above are static, about 280 KB together, because the size of the payload's stack is
  // not documented. The loader relocates once per arm on one thread, so nothing calls this twice at
  // a time.
  static uint64_t sec_addr[CWR_MAX_SECTIONS];
  static uint8_t sec_region[CWR_MAX_SECTIONS];  // 0 code, 1 data, 2 non-alloc
  for (uint16_t i = 0; i < shnum; i++) {
    sec_addr[i] = 0;
    sec_region[i] = 2;
  }

  uint64_t code_cur = 0;  // bytes consumed from code_base
  uint64_t data_cur = 0;  // bytes consumed from data_base

  // Pass 1: place every allocatable section, honoring absolute alignment.
  int symtab_idx = -1;
  for (uint16_t i = 0; i < shnum; i++) {
    const uint8_t* sh = obj + shoff + (uint64_t)i * 64;
    const uint32_t sh_type = rd32(sh + 4);
    const uint64_t sh_flags = rd64(sh + 8);
    const uint64_t sh_size = rd64(sh + 32);
    const uint64_t sh_align = rd64(sh + 48);
    if (sh_type == SHT_SYMTAB) {
      symtab_idx = (int)i;
    }
    if (!(sh_flags & SHF_ALLOC)) {
      continue;
    }
    const int is_code = (sh_flags & SHF_EXECINSTR) != 0;
    const uint64_t base = is_code ? code_base : data_base;
    uint64_t* cur = is_code ? &code_cur : &data_cur;
    // The final address is aligned, not the offset, so the base may have any alignment; an
    // unaligned one wastes a few bytes at the start.
    const uint64_t addr = align_up(base + *cur, sh_align ? sh_align : 1);
    sec_addr[i] = addr;
    sec_region[i] = is_code ? 0 : 1;
    *cur = (addr - base) + sh_size;
    // A NOBITS section (.bss) has no contents in the file and stays zero, as the buffer was.
    const uint64_t out_off = addr - base;
    if (sh_type != SHT_NOBITS && sh_size) {
      const uint64_t sh_offset = rd64(sh + 24);
      if (sh_offset + sh_size > obj_len) {
        return GTAVI_CWR_EBADELF;
      }
      uint8_t* dst = (is_code ? code_out : data_out) + out_off;
      const size_t cap = is_code ? code_cap : data_cap;
      if (out_off + sh_size > cap) {
        return GTAVI_CWR_ECAP;
      }
      for (uint64_t k = 0; k < sh_size; k++) {
        dst[k] = obj[sh_offset + k];
      }
    } else if (out_off + sh_size > (uint64_t)(is_code ? code_cap : data_cap)) {
      return GTAVI_CWR_ECAP;
    }
  }

  if (symtab_idx < 0) {
    return GTAVI_CWR_EBADELF;
  }
  const uint8_t* symsh = obj + shoff + (uint64_t)symtab_idx * 64;
  const uint64_t symoff = rd64(symsh + 24);
  const uint64_t symsz = rd64(symsh + 32);
  const uint64_t syment = rd64(symsh + 56);
  const uint32_t strtab_idx = rd32(symsh + 40);
  if (syment != 24 || symoff + symsz > obj_len || strtab_idx >= shnum) {
    return GTAVI_CWR_EBADELF;
  }
  const uint64_t nsyms = symsz / 24;
  if (nsyms > CWR_MAX_SYMBOLS) {
    return GTAVI_CWR_ETOOMANY;
  }
  const uint8_t* strsh = obj + shoff + (uint64_t)strtab_idx * 64;
  const uint64_t stroff = rd64(strsh + 24);
  const uint64_t strsz = rd64(strsh + 32);
  if (stroff + strsz > obj_len) {
    return GTAVI_CWR_EBADELF;
  }

  // The final address of each symbol. An undefined one becomes 0, which is allowed only for a WEAK
  // symbol: the worker's `#pragma weak` tables compare their address with 0. A strong undefined
  // symbol, or one without a section (COMMON), is marked, and a reference to it fails with
  // GTAVI_CWR_EUNDEF instead of pointing at 0 + addend.
  static uint64_t sym_addr[CWR_MAX_SYMBOLS];
  static uint8_t sym_undef[CWR_MAX_SYMBOLS];
  for (uint64_t s = 0; s < nsyms; s++) {
    const uint8_t* sy = obj + symoff + s * 24;
    const uint8_t bind = (uint8_t)(sy[4] >> 4);
    const uint16_t shndx = rd16(sy + 6);
    const uint64_t value = rd64(sy + 8);
    sym_undef[s] = 0;
    if (shndx == SHN_ABS) {
      sym_addr[s] = value;
    } else if (shndx == SHN_UNDEF || shndx >= shnum) {
      sym_addr[s] = 0;
      sym_undef[s] = (s != 0 && bind != STB_WEAK) ? 1 : 0;  // index 0 is the null symbol
    } else {
      sym_addr[s] = sec_addr[shndx] + value;
    }
  }

  // The GOT, if anything refers to it: one 8-byte slot for each distinct symbol, after the data.
  // This pass collects the symbols.
  static uint64_t got_sym[CWR_MAX_GOT];  // static for the same reason as sec_addr
  static uint64_t got_addr[CWR_MAX_GOT];
  int got_n = 0;
  for (uint16_t i = 0; i < shnum; i++) {
    const uint8_t* sh = obj + shoff + (uint64_t)i * 64;
    if (rd32(sh + 4) != SHT_RELA) {
      continue;
    }
    const uint64_t roff = rd64(sh + 24);
    const uint64_t rsz = rd64(sh + 32);
    if (roff + rsz > obj_len) {
      return GTAVI_CWR_EBADELF;
    }
    for (uint64_t r = 0; r + 24 <= rsz; r += 24) {
      const uint64_t info = rd64(obj + roff + r + 8);
      const uint32_t type = (uint32_t)(info & 0xffffffffu);
      const uint32_t symi = (uint32_t)(info >> 32);
      if (type != R_X86_64_GOTPCREL && type != R_X86_64_GOTPCRELX &&
          type != R_X86_64_REX_GOTPCRELX) {
        continue;
      }
      int found = 0;
      for (int g = 0; g < got_n; g++) {
        if (got_sym[g] == symi) {
          found = 1;
          break;
        }
      }
      if (!found) {
        if (got_n >= CWR_MAX_GOT) {
          return GTAVI_CWR_ETOOMANY;
        }
        got_sym[got_n++] = symi;
      }
    }
  }
  if (got_n) {
    const uint64_t got_start = align_up(data_base + data_cur, 8);
    if (data_base & 7u) {
      return GTAVI_CWR_EALIGN;
    }
    for (int g = 0; g < got_n; g++) {
      got_addr[g] = got_start + (uint64_t)g * 8;
      const uint64_t off = got_addr[g] - data_base;
      if (off + 8 > data_cap) {
        return GTAVI_CWR_ECAP;
      }
      wr64(data_out + off, sym_addr[got_sym[g]]);
    }
    data_cur = (got_start - data_base) + (uint64_t)got_n * 8;
  }

  // Pass 2: apply relocations.
  int applied = 0;
  for (uint16_t i = 0; i < shnum; i++) {
    const uint8_t* sh = obj + shoff + (uint64_t)i * 64;
    if (rd32(sh + 4) != SHT_RELA) {
      continue;
    }
    const uint32_t target = rd32(sh + 44);  // sh_info: section the relocs apply to
    if (target >= shnum || sec_region[target] == 2) {
      continue;  // relocs for a non-allocated section (e.g. debug) are ignored
    }
    const uint64_t roff = rd64(sh + 24);
    const uint64_t rsz = rd64(sh + 32);
    const uint8_t region = sec_region[target];
    const uint64_t tbase = (region == 0) ? code_base : data_base;
    uint8_t* tbuf = (region == 0) ? code_out : data_out;
    for (uint64_t r = 0; r + 24 <= rsz; r += 24) {
      const uint64_t r_offset = rd64(obj + roff + r + 0);
      const uint64_t info = rd64(obj + roff + r + 8);
      const int64_t addend = (int64_t)rd64(obj + roff + r + 16);
      const uint32_t type = (uint32_t)(info & 0xffffffffu);
      const uint32_t symi = (uint32_t)(info >> 32);
      if (symi >= nsyms) {
        return GTAVI_CWR_EBADELF;
      }
      const uint64_t P = sec_addr[target] + r_offset;  // runtime addr of the patch site
      uint8_t* site = tbuf + (P - tbase);
      if (sym_undef[symi]) {
        return GTAVI_CWR_EUNDEF;  // a strong undefined symbol
      }
      const uint64_t S = sym_addr[symi];

      switch (type) {
        case R_X86_64_PC32:
        case R_X86_64_PLT32: {
          const int64_t v = (int64_t)S + addend - (int64_t)P;
          if (v < -2147483648LL || v > 2147483647LL) {
            return GTAVI_CWR_ERANGE;
          }
          wr32(site, (uint32_t)(int32_t)v);
          break;
        }
        case R_X86_64_64: {
          wr64(site, S + (uint64_t)addend);
          break;
        }
        case R_X86_64_32: {
          const uint64_t v = S + (uint64_t)addend;
          if (v > 0xffffffffULL) {
            return GTAVI_CWR_ERANGE;
          }
          wr32(site, (uint32_t)v);
          break;
        }
        case R_X86_64_32S: {
          const int64_t v = (int64_t)S + addend;
          if (v < -2147483648LL || v > 2147483647LL) {
            return GTAVI_CWR_ERANGE;
          }
          wr32(site, (uint32_t)(int32_t)v);
          break;
        }
        case R_X86_64_GOTPCREL:
        case R_X86_64_GOTPCRELX:
        case R_X86_64_REX_GOTPCRELX: {
          uint64_t G = 0;
          int ok = 0;
          for (int g = 0; g < got_n; g++) {
            if (got_sym[g] == symi) {
              G = got_addr[g];
              ok = 1;
              break;
            }
          }
          if (!ok) {
            return GTAVI_CWR_ERELOC;
          }
          const int64_t v = (int64_t)G + addend - (int64_t)P;
          if (v < -2147483648LL || v > 2147483647LL) {
            return GTAVI_CWR_ERANGE;
          }
          wr32(site, (uint32_t)(int32_t)v);
          break;
        }
        default:
          return GTAVI_CWR_ERELOC;
      }
      applied++;
    }
  }

  // The final address of each symbol asked for by name.
  for (int q = 0; q < n_names; q++) {
    int found = 0;
    for (uint64_t s = 0; s < nsyms; s++) {
      const uint8_t* sy = obj + symoff + s * 24;
      const uint32_t name_off = rd32(sy + 0);
      const uint16_t shndx = rd16(sy + 6);
      if (shndx == SHN_UNDEF || shndx >= shnum || name_off >= strsz) {
        continue;
      }
      if (cwr_streq((const char*)(obj + stroff + name_off), names[q])) {
        addrs[q] = sym_addr[s];
        found = 1;
        break;
      }
    }
    if (!found) {
      return GTAVI_CWR_ENOENTRY;
    }
  }

  out->code_len = (size_t)code_cur;
  out->data_len = (size_t)data_cur;
  out->relocs_applied = applied;
  out->got_slots = got_n;
  return GTAVI_CWR_OK;
}
