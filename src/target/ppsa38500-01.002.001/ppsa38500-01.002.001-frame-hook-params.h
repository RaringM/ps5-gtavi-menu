// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// GTA VI (PPSA38500 01.002.001) frame-hook parameters: where the loader's detour is
// installed, the bytes it replaces and where the game's function resumes.
//
// Derived from normalized ELF c249426d...1503 at the confirmed live bias 0x400000:
//   PLAYER_PED_ID wrapper      linked 0x06c7c1d0  -> live 0x0707c1d0  (TARGET)
//   resume after the prologue  live 0x0707c1d0+20 -> 0x0707c1e4
//   mov r15,[rip+0x376ddc4]    reads linked 0x0a3e9fa8 -> live 0x0a7e9fa8
// The 20-byte window is the whole-instruction span covering a 14-byte absolute jump.
// GATEWAY_BYTES re-encodes the one RIP-relative load position-independently
// (movabs r15, 0x0a7e9fa8; mov r15,[r15]); see frame_detour_reloc.c. The loader computes
// the gateway from the stolen bytes; GATEWAY_BYTES and GATEWAY_RIP_TARGET are the known
// answer a host test holds that relocator to.

#define GTAVI_FRAME_HOOK_TARGET 0x0707c1d0ull
#define GTAVI_FRAME_HOOK_STOLEN_LEN 20u

#define GTAVI_FRAME_HOOK_STOLEN_BYTES                                                             \
  0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x48, 0x83, 0xec, 0x18, 0x4c, 0x8b, 0x3d, \
      0xc4, 0xdd, 0x76, 0x03

#define GTAVI_FRAME_HOOK_GATEWAY_BYTES                                                            \
  0x55, 0x48, 0x89, 0xe5, 0x41, 0x57, 0x41, 0x56, 0x53, 0x48, 0x83, 0xec, 0x18, 0x49, 0xbf, 0xa8, \
      0x9f, 0x7e, 0x0a, 0x00, 0x00, 0x00, 0x00, 0x4d, 0x8b, 0x3f

// The absolute (live) address the relocated load must read.
#define GTAVI_FRAME_HOOK_GATEWAY_RIP_TARGET 0x0a7e9fa8ull

// Phase A scratch of the default (mmap) arm: the 24-byte gate / result / done block the game-thread
// mmap thunk reaches RIP-relatively, before any menu-owned memory exists. It lives in the tail of
// the last RW page past PT_LOAD[7]'s p_memsz (live 0x0ebc54e8; the page ends at live 0x0ebc8000):
// 11,032 bytes that belong to no program object, with no RIP-relative reference or relocation into
// them in the executable, mapped RW by the anonymous BSS mapping [0x0afe0000, 0x0ebc8000) of the
// process map (Hardware observation of the map only; the contents were never read). The arm uses
// the last 64 bytes of the page, requires all 64 to read zero BEFORE it writes, and zeroes the 24
// again once Phase A is done.
#define GTAVI_ARM_SCRATCH_TAIL_START_LIVE 0x0ebc54e8ull  // first byte past p_memsz
#define GTAVI_ARM_SCRATCH_TAIL_END_LIVE 0x0ebc8000ull    // end of the last RW page
#define GTAVI_ARM_SCRATCH_LIVE 0x0ebc7fc0ull             // the checked 64-byte window
#define GTAVI_ARM_SCRATCH_CHECK_LEN 64u
#define GTAVI_ARM_SCRATCH_GATE_LIVE 0x0ebc7fc0ull    // Phase A gate (lock bts)
#define GTAVI_ARM_SCRATCH_RESULT_LIVE 0x0ebc7fc8ull  // mmap result
#define GTAVI_ARM_SCRATCH_DONE_LIVE 0x0ebc7fd0ull    // done flag
#define GTAVI_ARM_SCRATCH_LEN 24u
