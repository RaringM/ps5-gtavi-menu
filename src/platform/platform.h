// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// What loader code asks of the console. The process group is proc_backend.h, included here
// unchanged; the groups below are the kernel's view of the game's address map, a module's exported
// symbol and the console's notification popup. Files, time and output are POSIX and are called
// directly.
//
// The files under ps5/ that implement these groups declare the SDK's few kernel calls themselves
// and include no SDK header, so the host suite compiles them over its fake console (platform/host).

#include "platform/proc_backend.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- The address map ----

// One entry of a process's address map: its kernel address and the range [start, end) it covers.
typedef struct {
  uint64_t kaddr, start, end;
} gtavi_plat_map_entry;

// Why gtavi_plat_map_find failed: what its last walk of the map ended with.
enum {
  GTAVI_PLAT_MAP_NO_PROC = -1,      // the kernel has no process for the pid
  GTAVI_PLAT_MAP_NO_SPACE = -2,     // its address space could not be read
  GTAVI_PLAT_MAP_NO_ROOT = -3,      // the map's root could not be read
  GTAVI_PLAT_MAP_NOT_FOUND = -4,    // no entry covers the address
  GTAVI_PLAT_MAP_READ_FAILED = -5,  // a read inside the walk failed
  GTAVI_PLAT_MAP_ENDLESS = -6,      // the walk went in a circle or took too long
  GTAVI_PLAT_MAP_UNSETTLED = -7,    // an entry was found, but no second walk found the same one
};

// The entry of pid's address map that covers addr: 0 and *out filled, or one of the codes above.
// The map is read while the kernel changes it, so the entry is one two walks in a row agreed on,
// and a walk that fails is repeated, for about two seconds at most; each failed walk prints its
// reason. Nothing keeps the entry in place after the return: check its range and use it at once.
int gtavi_plat_map_find(int pid, uint64_t addr, gtavi_plat_map_entry* out);

// An entry's protection and maximum protection bytes, by the entry's kernel address.
enum { GTAVI_PLAT_MAP_PROT, GTAVI_PLAT_MAP_MAXPROT };
int gtavi_plat_map_prot_read(uint64_t entry, int which, uint8_t* out);
int gtavi_plat_map_prot_write(uint64_t entry, int which, uint8_t value);

// ---- Loaded modules ----

// Base of this launch's main executable, or zero if unknown. Read-only.
uint64_t gtavi_plat_game_base(int pid, uint64_t appid);

// The address of `sym` in the module named `module` (without its extension) that pid has loaded:
// the .sprx file is tried first, then the .prx; 0 when neither is loaded or exports it. No other
// library is tried.
uint64_t gtavi_plat_module_sym(int pid, const char* module, const char* sym);

// ---- The notification popup ----

// Show `text` (at most 3,074 bytes are kept) in the console's notification popup. Returns the
// system's result: 0 when the request was accepted.
int gtavi_plat_notify(const char* text);

#ifdef __cplusplus
}
#endif
