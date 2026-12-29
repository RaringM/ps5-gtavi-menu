// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "loader/prefs/menu_prefs_file.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What gtavi_arm_menu did, for the daemon's log and the arm record.
typedef struct {
  int pid;
  int armed;            // 1 when every hook is in place
  uint64_t mem_addr;    // gtavi_worker_mem live address (for read_gtavi_god / disarm tool)
  uint64_t mem_size;    // sizeof(gtavi_worker_mem) the loader was built with
  int partial_start;    // refused with a hook tried, or a jump not seen gone: the game must be closed
  uint64_t gate_addr;   // per-frame gate (the thunk's last-drawn frame slot)
  uint64_t input_addr;  // published button slot (pad hook -> worker)
  // The region the arm mapped: the worker's code and data, and the worker memory at its top.
  uint64_t region_base;
  uint64_t region_size;
  uint64_t pad_ctx_addr;  // pad-hook context live address (GOT restore reads ctx.orig)
  uint64_t hud_ctx_addr;  // gtavi_hud_hook_ctx_g live address
  uint64_t hud_hook_entry;  // relocated gtavi_hud_hook
  uint64_t hud_object;      // the movie the HUD's window held at the start
  int prefs_damaged;  // lines of the preferences files that could not be read and are not kept
  int prefs_newer;    // a preferences file is of a newer version (the daemon will not write)
  int prefs_unread;   // setting lines with a word this build does not read, kept in their file
  // Whole lines another took the place of (gtavi_prefs_report.conflict), not in prefs_damaged.
  int prefs_conflict;
  char prefs_unread_first[64];  // the first of them, "<file>.ini: <name> = <word>"
  gtavi_prefs_hold prefs_hold;  // the files that could not be read: not written this session
  int prefs_language;           // the Language setting's stored code as loaded (-1: none)
  int theme_state;              // GTAVI_THEME_*
  int theme_err;                // the errno of GTAVI_THEME_UNREADABLE
} gtavi_arm_result;

// What became of menu-theme.ini at load. The menu never writes it, so none of these holds a save.
enum {
  GTAVI_THEME_READ = 0,    // read whole and applied
  GTAVI_THEME_MISSING,     // not there: the built-in theme
  GTAVI_THEME_UNREADABLE,  // there, but it could not be opened or read: the built-in theme
  GTAVI_THEME_TOO_LARGE,   // larger than GTAVI_THEME_TEXT_MAX: the built-in theme
};
#define GTAVI_THEME_TEXT_MAX 8192

// Put the menu into the game process `pid` after gtavi_proc_backend_init() succeeds. The scratch
// words and the place of the entry code must read zero. The process must keep the app id `appid`:
// once it has another, nothing more is touched. A failure can leave memory mapped, so never retry
// in that process. Returns 0 on success and fills res if supplied.
int gtavi_arm_menu(int pid, uint64_t appid, gtavi_arm_result* res);

// The kernel map entry found for the region may have its protection bytes rewritten only when it
// spans exactly [base, base + size): a larger entry (the kernel merged the region with a neighbour)
// would make the neighbour executable too. Retirement checks the same bounds.
static inline int gtavi_arm_entry_is_region(uint64_t start, uint64_t end, uint64_t base,
                                            uint64_t size) {
  return size && start == base && end == base + size && end > start;
}

#ifdef __cplusplus
}
#endif
