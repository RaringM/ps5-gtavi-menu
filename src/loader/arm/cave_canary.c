// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "cave_canary.h"

#include "frame_detour_reloc.h"

#include <stdint.h>
#include <string.h>

int gtavi_cave_canary_build_xo(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                               uint64_t counter_addr, uint64_t continuation_addr,
                               uint64_t global_addr, const uint8_t* stolen, size_t stolen_len) {
  if (!out || !stolen) {
    return -1;
  }

  uint8_t gateway[64];
  size_t gateway_len = 0;
  if (gtavi_detour_gateway_bytes(gateway, sizeof(gateway), stolen, stolen_len, global_addr,
                                 &gateway_len) != 0) {
    return -1;
  }

  const size_t lock_inc_len = 8;  // F0 48 FF 05 <disp32>
  const size_t jmp_len = 5;       // E9 <rel32>
  const size_t total = lock_inc_len + gateway_len + jmp_len;
  if (out_len < total) {
    return -1;
  }

  size_t p = 0;

  // lock inc qword [rip + disp32]: the counter, in read/write memory (not in the cave)
  out[p + 0] = 0xF0;  // lock
  out[p + 1] = 0x48;  // REX.W
  out[p + 2] = 0xFF;  // inc r/m64
  out[p + 3] = 0x05;  // ModRM: RIP-relative
  int64_t counter_rel = (int64_t)counter_addr - (int64_t)(thunk_addr + lock_inc_len);
  if (counter_rel < INT32_MIN || counter_rel > INT32_MAX) {
    return -1;
  }
  int32_t counter_disp = (int32_t)counter_rel;
  memcpy(out + p + 4, &counter_disp, sizeof(counter_disp));
  p += lock_inc_len;

  memcpy(out + p, gateway, gateway_len);
  p += gateway_len;

  // jmp rel32 to the rest of the hooked function (it reads no data)
  out[p + 0] = 0xE9;
  int64_t cont_rel = (int64_t)continuation_addr - (int64_t)(thunk_addr + p + jmp_len);
  if (cont_rel < INT32_MIN || cont_rel > INT32_MAX) {
    return -1;
  }
  int32_t cont_disp = (int32_t)cont_rel;
  memcpy(out + p + 1, &cont_disp, sizeof(cont_disp));
  p += jmp_len;

  return (int)total;
}

// Writes the 32-bit distance of a RIP-relative operand so that it refers to `target`. The distance
// counts from the end of the instruction, which is `field_end` bytes into the thunk. -1 when it
// does not fit.
static int put_rip_disp(uint8_t* at, uint64_t thunk_addr, size_t field_end, uint64_t target) {
  int64_t rel = (int64_t)target - (int64_t)(thunk_addr + field_end);
  if (rel < INT32_MIN || rel > INT32_MAX) {
    return -1;
  }
  int32_t disp = (int32_t)rel;
  memcpy(at, &disp, sizeof(disp));
  return 0;
}

int gtavi_frame_hook_build_draw_thunk(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                                      uint64_t frame_counter_addr, uint64_t last_frame_addr,
                                      uint64_t context_addr, uint64_t wrapper_addr,
                                      uint64_t continuation_addr, const uint8_t* stolen,
                                      size_t stolen_len) {
  if (!out || !stolen) {
    return -1;
  }

  uint8_t gateway[64];
  size_t gateway_len = 0;
  if (gtavi_detour_gateway_bytes(gateway, sizeof(gateway), stolen, stolen_len, 0, &gateway_len) !=
      0) {
    return -1;
  }

  // The nine registers a call may change. 9 * 8 = 72 bytes also align the stack to 16 at the `call`
  // (on entry rsp % 16 is 8).
  static const uint8_t kPush[] = {
      0x50, 0x51, 0x52, 0x56, 0x57, 0x41, 0x50,
      0x41, 0x51, 0x41, 0x52, 0x41, 0x53};  // rax,rcx,rdx,rsi,rdi,r8,r9,r10,r11
  static const uint8_t kPop[] = {
      0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41,
      0x58, 0x5F, 0x5E, 0x5A, 0x59, 0x58};  // r11,r10,r9,r8,rdi,rsi,rdx,rcx,rax

  const size_t total = sizeof(kPush) + 6 + 6 + 2 + 6 + 10 + 10 + 2 + sizeof(kPop) + gateway_len + 5;
  if (out_len < total) {
    return -1;
  }

  size_t p = 0;
  memcpy(out + p, kPush, sizeof(kPush));
  p += sizeof(kPush);

  // mov eax, [rip + disp] -> frame counter
  out[p] = 0x8B;
  out[p + 1] = 0x05;
  if (put_rip_disp(out + p + 2, thunk_addr, p + 6, frame_counter_addr) != 0) {
    return -1;
  }
  p += 6;

  // cmp eax, [rip + disp] -> last frame
  out[p] = 0x3B;
  out[p + 1] = 0x05;
  if (put_rip_disp(out + p + 2, thunk_addr, p + 6, last_frame_addr) != 0) {
    return -1;
  }
  p += 6;

  // je .skip (rel8); skip target is after mov(6) + movabs(10) + movabs(10) + call(2) = 28.
  out[p] = 0x74;
  out[p + 1] = 0x1C;
  p += 2;

  // mov [rip + disp], eax -> last frame
  out[p] = 0x89;
  out[p + 1] = 0x05;
  if (put_rip_disp(out + p + 2, thunk_addr, p + 6, last_frame_addr) != 0) {
    return -1;
  }
  p += 6;

  // movabs rdi, context_addr
  out[p] = 0x48;
  out[p + 1] = 0xBF;
  memcpy(out + p + 2, &context_addr, 8);
  p += 10;

  // movabs rax, wrapper_addr
  out[p] = 0x48;
  out[p + 1] = 0xB8;
  memcpy(out + p + 2, &wrapper_addr, 8);
  p += 10;

  // call rax
  out[p] = 0xFF;
  out[p + 1] = 0xD0;
  p += 2;

  // .skip:
  memcpy(out + p, kPop, sizeof(kPop));
  p += sizeof(kPop);

  memcpy(out + p, gateway, gateway_len);
  p += gateway_len;

  // jmp rel32 -> continuation
  out[p] = 0xE9;
  if (put_rip_disp(out + p + 1, thunk_addr, p + 5, continuation_addr) != 0) {
    return -1;
  }
  p += 5;

  return (int)total;
}

int gtavi_frame_hook_build_draw_thunk_abs(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                                          uint64_t frame_counter_addr, uint64_t gate_addr,
                                          uint64_t context_addr, uint64_t wrapper_addr,
                                          uint64_t continuation_addr, const uint8_t* stolen,
                                          size_t stolen_len) {
  if (!out || !stolen) {
    return -1;
  }

  uint8_t gateway[64];
  size_t gateway_len = 0;
  if (gtavi_detour_gateway_bytes(gateway, sizeof(gateway), stolen, stolen_len, 0, &gateway_len) !=
      0) {
    return -1;
  }

  // The registers as in gtavi_frame_hook_build_draw_thunk. r11 is saved with them, so it is free to
  // hold the gate's address.
  static const uint8_t kPush[] = {
      0x50, 0x51, 0x52, 0x56, 0x57, 0x41, 0x50,
      0x41, 0x51, 0x41, 0x52, 0x41, 0x53};  // rax,rcx,rdx,rsi,rdi,r8,r9,r10,r11
  static const uint8_t kPop[] = {
      0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41,
      0x58, 0x5F, 0x5E, 0x5A, 0x59, 0x58};  // r11,r10,r9,r8,rdi,rsi,rdx,rcx,rax

  // Gate sequence: movabs(10) + mov(6) + cmp(3) + je(2) + mov(3) = 24 B (the RIP-relative form is
  // 20 B), then the unchanged movabs rdi / movabs rax / call rax (22 B).
  const size_t total =
      sizeof(kPush) + 10 + 6 + 3 + 2 + 3 + 10 + 10 + 2 + sizeof(kPop) + gateway_len + 5;
  if (out_len < total) {
    return -1;
  }

  size_t p = 0;
  memcpy(out + p, kPush, sizeof(kPush));
  p += sizeof(kPush);

  // movabs r11, gate_addr (any distance)
  out[p] = 0x49;
  out[p + 1] = 0xBB;
  memcpy(out + p + 2, &gate_addr, 8);
  p += 10;

  // mov eax, [rip + disp]: the game's frame number, only read
  out[p] = 0x8B;
  out[p + 1] = 0x05;
  if (put_rip_disp(out + p + 2, thunk_addr, p + 6, frame_counter_addr) != 0) {
    return -1;
  }
  p += 6;

  // cmp eax, [r11]
  out[p] = 0x41;
  out[p + 1] = 0x3B;
  out[p + 2] = 0x03;
  p += 3;

  // je .skip (rel8); skip target is after mov [r11](3) + movabs(10) + movabs(10) + call(2) = 25.
  out[p] = 0x74;
  out[p + 1] = 0x19;
  p += 2;

  // mov [r11], eax
  out[p] = 0x41;
  out[p + 1] = 0x89;
  out[p + 2] = 0x03;
  p += 3;

  // movabs rdi, context_addr
  out[p] = 0x48;
  out[p + 1] = 0xBF;
  memcpy(out + p + 2, &context_addr, 8);
  p += 10;

  // movabs rax, wrapper_addr
  out[p] = 0x48;
  out[p + 1] = 0xB8;
  memcpy(out + p + 2, &wrapper_addr, 8);
  p += 10;

  // call rax
  out[p] = 0xFF;
  out[p + 1] = 0xD0;
  p += 2;

  // .skip:
  memcpy(out + p, kPop, sizeof(kPop));
  p += sizeof(kPop);

  memcpy(out + p, gateway, gateway_len);
  p += gateway_len;

  // jmp rel32 -> continuation
  out[p] = 0xE9;
  if (put_rip_disp(out + p + 1, thunk_addr, p + 5, continuation_addr) != 0) {
    return -1;
  }
  p += 5;

  return (int)total;
}
