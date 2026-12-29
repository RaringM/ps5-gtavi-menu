// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The frame hook overwrites the first instructions of a game function with a jump. Those "stolen"
// instructions have to run somewhere else before the function continues, and this rewrites them for
// that. An instruction that addresses memory relative to its own position (RIP-relative) would read
// the wrong place after the move, so it is replaced by one with the absolute address:
//
//   mov  reg, [rip+disp]   ->   movabs reg, rip_target ; mov reg, [reg]
//   lea  reg, [rip+disp]   ->   movabs reg, rip_target
//
// The instruction's own destination holds the address, so no other register changes. All other
// instructions are copied as they are. The bytes end at the last stolen instruction: the caller
// adds the jump back to target + stolen_len (GTAVI_FRAME_HOOK_GATEWAY_BYTES has them for this
// build).
//
// `rip_target` is the address the RIP-relative instruction refers to in the running game. Returns 0
// with the length in `*written`. Returns a negative value and must not be used when the stolen
// bytes hold a jump or call, more than one RIP-relative instruction, a RIP-relative form other than
// a `mov` load or `lea`, or a destination of rsp, rbp, r12 or r13 (their encoding differs, and this
// prologue does not need it), or when `out` is too short.
int gtavi_detour_gateway_bytes(uint8_t* out, size_t out_len, const uint8_t* stolen,
                               size_t stolen_len, uint64_t rip_target, size_t* written);

#ifdef __cplusplus
}
#endif
