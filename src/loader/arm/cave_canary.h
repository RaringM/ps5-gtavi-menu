// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Machine code for the frame hook's thunks. The hook makes the game jump to a thunk in a code cave
// (unused space in the game's code). On PS5 that memory can be executed but not read: a data access
// there raises SYSTEM_XO_VIOLATION. So a thunk keeps no data beside itself; its counters and
// pointers lie in separate read/write memory. Its distances are computed for one `thunk_addr`,
// which is safe because the game always loads at the same address (no ASLR).
//
// The canary: it only counts how often the hook runs, to show that the hook works. The loader reads
// the count at `counter_addr`.
//
//   lock inc qword [rip+disp]   ; the counter, in read/write memory
//   <stolen instructions>       ; rewritten for their new place (frame_detour_reloc.h); a
//                               ;   RIP-relative load reads `global_addr`
//   jmp rel32                   ; to `continuation_addr` (the hooked function + stolen_len)
//
// Returns the thunk's length, or -1 on bad input, stolen instructions that cannot be rewritten, a
// distance that does not fit 32 bits, or a short buffer.
int gtavi_cave_canary_build_xo(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                               uint64_t counter_addr, uint64_t continuation_addr,
                               uint64_t global_addr, const uint8_t* stolen, size_t stolen_len);

// The thunk that runs the worker: once per game frame it calls `wrapper_addr` with `context_addr`
// as its argument, the way the game calls a native, and then goes on with the hooked function.
//
//   push rax/rcx/rdx/rsi/rdi/r8/r9/r10/r11    ; the hooked function's inputs (it reads its
//                                             ;   context from rdi); nine pushes also align
//                                             ;   the stack to 16 for the call
//   mov  eax, [rip -> frame_counter_addr]     ; the game's frame number
//   cmp  eax, [rip -> last_frame_addr]        ; the last frame this ran in
//   je   .skip                                ; already ran in this frame
//   mov  [rip -> last_frame_addr], eax
//   movabs rdi, context_addr
//   movabs rax, wrapper_addr
//   call rax
//  .skip:
//   pop  r11/r10/r9/r8/rdi/rsi/rdx/rcx/rax
//   <stolen instructions>
//   jmp  rel32 -> continuation_addr           ; the hooked function + stolen_len
//
// The hook fires many times per frame; without the comparison every run would draw again and flood
// the game's draw buffer. All addresses are those of the running game. Returns the thunk's length,
// or -1 on bad input, a distance that does not fit 32 bits, or a short buffer.
int gtavi_frame_hook_build_draw_thunk(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                                      uint64_t frame_counter_addr, uint64_t last_frame_addr,
                                      uint64_t context_addr, uint64_t wrapper_addr,
                                      uint64_t continuation_addr, const uint8_t* stolen,
                                      size_t stolen_len);

// The same thunk for a last-frame cell at any distance (`gate_addr`), so that the cell can lie in
// the menu's own region. The arm uses this one. The comparison becomes
//
//   movabs r11, gate_addr                     ; r11 is saved above
//   mov  eax, [rip -> frame_counter_addr]     ; only read
//   cmp  eax, [r11]
//   je   .skip
//   mov  [r11], eax
//
// which is 4 bytes longer. Only the frame number and the final jump still have to be within 32-bit
// reach. Returns the thunk's length, or -1.
int gtavi_frame_hook_build_draw_thunk_abs(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                                          uint64_t frame_counter_addr, uint64_t gate_addr,
                                          uint64_t context_addr, uint64_t wrapper_addr,
                                          uint64_t continuation_addr, const uint8_t* stolen,
                                          size_t stolen_len);

#ifdef __cplusplus
}
#endif
