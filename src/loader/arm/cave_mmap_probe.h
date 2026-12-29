// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The thunk that makes the game map the menu's region. The menu's code needs memory of its own in
// the game's process, so the game is made to ask for it. Before the real frame hook, this
// thunk is placed behind the hook's jump. It runs on the game thread and calls, exactly once,
//
//     mmap(NULL, size, PROT_READ|PROT_WRITE|PROT_EXEC, MAP_ANON|MAP_PRIVATE, -1, 0)
//
// through the `syscall; ret` instructions in libkernel, because PS5 rejects a `syscall` from
// anywhere else. It touches every page so that all are present, then writes the result and a `done`
// flag for the loader. The flag, the result and the one-shot gate lie in read/write memory outside
// the cave, which can only be executed.
//
//   lock bts dword [rip+gate],0     ; claims the one run; the bit was 0 only the first time
//   jc  .prologue                   ; already claimed: skip the rest
//   push 9 registers (72 B)         ; also aligns the stack for the call (a misaligned one faults)
//   <mmap arguments>                ; rdi=0 rsi=size rdx=7 r10=0x1002 r8=-1 r9=0
//   mov eax, 477                    ; SYS_mmap
//   mov r11, gadget; call r11       ; `syscall; ret` in libkernel
//   <check>                         ; rax is not an address: touch nothing
//   <touch each 4 KiB page>
//   mov [rip+result], rax
//   pop 9 registers
//   mov byte [rip+done], 1          ; last, after the registers are restored
//  .prologue:
//   <stolen instructions>           ; frame_detour_reloc.h
//   jmp rel32 -> continuation
//
// The release thunk has the same shape with munmap(region, size) as its call and no check or
// touching. The arm uses it to give the region back when it refuses after the mapping.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GTAVI_MMAP_PROBE_SYS_MMAP 477u
#define GTAVI_MMAP_PROBE_SYS_MUNMAP 73u
#define GTAVI_MMAP_PROBE_PROT_RW 0x3u
#define GTAVI_MMAP_PROBE_PROT_RWX 0x7u
#define GTAVI_MMAP_PROBE_MAP_ANON_PRIVATE 0x1002u

// Builds the mapping thunk. `gate_addr`, `result_addr` and `done_addr` are read/write memory
// outside the cave. `continuation_addr` is the hooked function + stolen_len (0x0707c1d6). `gadget`
// is the address of `syscall; ret` in libkernel. `alloc_size` is a multiple of 0x1000, not 0.
// Returns the length, or -1.
int gtavi_cave_mmap_probe_build_xo(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                                   uint64_t gate_addr, uint64_t result_addr, uint64_t done_addr,
                                   uint64_t continuation_addr, uint64_t gadget, uint32_t alloc_size,
                                   uint64_t global_addr, const uint8_t* stolen, size_t stolen_len);

// Builds the release thunk, with a gate, result and done of its own. `region` is page aligned,
// `size` a multiple of 0x1000 and not 0. Returns the length, or -1.
int gtavi_cave_munmap_build_xo(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                               uint64_t gate_addr, uint64_t result_addr, uint64_t done_addr,
                               uint64_t continuation_addr, uint64_t gadget, uint64_t region,
                               uint32_t size, uint64_t global_addr, const uint8_t* stolen,
                               size_t stolen_len);

static inline int gtavi_mmap_probe_result_plausible(uint64_t result) {
  return result > 0xFFFFull && result <= (uint64_t)INT64_MAX && (result & 0xFFFull) == 0;
}

#ifdef __cplusplus
}
#endif
