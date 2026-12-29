// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Places the worker in the game's memory. The worker is an object file (ET_REL, x86-64) without a
// system loader to link it, so this does the linker's last step: it gives every section its address
// and patches the references between them. Code goes to one base address; the other loaded
// sections, and a small table of addresses (GOT) if the object needs one, go to a second. The
// results are written into the caller's buffers, and the caller copies those to the two addresses.
//
// Relocation types: R_X86_64_PC32 and R_X86_64_PLT32 (both S+A-P), R_X86_64_64, R_X86_64_32,
// R_X86_64_32S, and the GOTPCREL family (R_X86_64_GOTPCREL, GOTPCRELX, REX_GOTPCRELX) through the
// GOT. Any other type is refused. So is a reference to an undefined symbol: the worker calls the
// game through addresses in its memory, never by name.

typedef struct {
  size_t code_len;     // bytes used at code_base
  size_t data_len;     // bytes used at data_base (loaded sections, .bss and the GOT)
  int relocs_applied;  // total relocation entries processed
  int got_slots;       // GOT entries built (0 when the worker is compiled as one unit)
} gtavi_cave_worker_image;

// Negative error codes (returned as the function result).
enum {
  GTAVI_CWR_OK = 0,
  GTAVI_CWR_EBADELF = -1,   // not a little-endian ET_REL x86-64 ELF64
  GTAVI_CWR_ETOOMANY = -2,  // more sections/symbols/GOT slots than the fixed caps
  GTAVI_CWR_ECAP = -3,      // code_out/data_out too small for the laid-out image
  GTAVI_CWR_EUNDEF = -4,    // an undefined or unsupported symbol binding
  GTAVI_CWR_ERELOC = -5,    // unsupported relocation type
  GTAVI_CWR_ERANGE = -6,    // a 32-bit relocation value did not fit
  GTAVI_CWR_ENOENTRY = -7,  // entry symbol not found
  GTAVI_CWR_EALIGN = -8,    // a base address is less aligned than a section requires
};

// Relocates `obj`. code_out and data_out must be zeroed; they hold what belongs at code_base and
// data_base. `names` are symbols whose final addresses are written to `addrs` (the worker's entry,
// the pad hook, the pad settings); n_names may be 0. Returns 0 with *out filled, or a negative
// code; ENOENTRY when a name is not found.
int gtavi_cave_worker_relocate(const uint8_t* obj, size_t obj_len, uint64_t code_base,
                               uint64_t data_base, uint8_t* code_out, size_t code_cap,
                               uint8_t* data_out, size_t data_cap, const char* const* names,
                               uint64_t* addrs, int n_names, gtavi_cave_worker_image* out);

#ifdef __cplusplus
}
#endif
