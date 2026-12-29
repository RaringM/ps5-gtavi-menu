// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "cave_mmap_probe.h"

#include "frame_detour_reloc.h"

#include <stdint.h>
#include <string.h>

static int put_rip_disp(uint8_t* at, uint64_t thunk_addr, size_t field_end, uint64_t target) {
  int64_t rel = (int64_t)target - (int64_t)(thunk_addr + field_end);
  if (rel < INT32_MIN || rel > INT32_MAX) {
    return -1;
  }
  int32_t disp = (int32_t)rel;
  memcpy(at, &disp, sizeof(disp));
  return 0;
}

// rax,rcx,rdx,rsi,rdi,r8,r9,r10,r11: 72 bytes, which also align the stack to 16 at the call.
static const uint8_t kPush[] = {0x50, 0x51, 0x52, 0x56, 0x57, 0x41, 0x50,
                                0x41, 0x51, 0x41, 0x52, 0x41, 0x53};
static const uint8_t kPop[] = {0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41,
                               0x58, 0x5F, 0x5E, 0x5A, 0x59, 0x58};

// What the mapping and the release thunk share (cave_mmap_probe.h has the listing). `args` loads
// the registers of the call. `after` runs between the call and the writing of the result; its jumps
// must stay inside it.
static int build_one_shot(uint8_t* out, size_t out_len, uint64_t thunk_addr, uint64_t gate_addr,
                          uint64_t result_addr, uint64_t done_addr, uint64_t continuation_addr,
                          uint64_t gadget, uint64_t global_addr, const uint8_t* stolen,
                          size_t stolen_len, const uint8_t* args, size_t args_len,
                          const uint8_t* after, size_t after_len) {
  if (!out || !stolen || gadget == 0) {
    return -1;
  }
  uint8_t gateway[64];
  size_t gateway_len = 0;
  if (gtavi_detour_gateway_bytes(gateway, sizeof(gateway), stolen, stolen_len, global_addr,
                                 &gateway_len) != 0) {
    return -1;
  }
  const size_t need = 9 + 6 + sizeof(kPush) + args_len + 10 + 3 + after_len + 7 + sizeof(kPop) + 7 +
                      gateway_len + 5;
  if (out_len < need) {
    return -1;
  }

  size_t p = 0;
  // lock bts dword [rip+gate],0
  out[p++] = 0xF0;
  out[p++] = 0x0F;
  out[p++] = 0xBA;
  out[p++] = 0x2D;
  if (put_rip_disp(out + p, thunk_addr, p + 4 + 1, gate_addr) != 0) {
    return -1;
  }
  p += 4;
  out[p++] = 0x00;

  // jc .prologue (0F 82 rel32)
  out[p++] = 0x0F;
  out[p++] = 0x82;
  const size_t jc_fix = p;
  p += 4;

  memcpy(out + p, kPush, sizeof(kPush));
  p += sizeof(kPush);
  memcpy(out + p, args, args_len);
  p += args_len;
  // mov r11, gadget
  out[p++] = 0x49;
  out[p++] = 0xBB;
  memcpy(out + p, &gadget, 8);
  p += 8;
  // call r11
  out[p++] = 0x41;
  out[p++] = 0xFF;
  out[p++] = 0xD3;
  if (after_len) {
    memcpy(out + p, after, after_len);
    p += after_len;
  }

  // mov [rip+result], rax
  out[p++] = 0x48;
  out[p++] = 0x89;
  out[p++] = 0x05;
  if (put_rip_disp(out + p, thunk_addr, p + 4, result_addr) != 0) {
    return -1;
  }
  p += 4;

  memcpy(out + p, kPop, sizeof(kPop));
  p += sizeof(kPop);

  // mov byte [rip+done], 1
  out[p++] = 0xC6;
  out[p++] = 0x05;
  if (put_rip_disp(out + p, thunk_addr, p + 4 + 1, done_addr) != 0) {
    return -1;
  }
  p += 4;
  out[p++] = 0x01;

  // .prologue: the target of the jc above is known now
  {
    int32_t rel = (int32_t)((int64_t)p - (int64_t)(jc_fix + 4));
    memcpy(out + jc_fix, &rel, sizeof(rel));
  }

  // The stolen instructions, then jmp rel32 to the rest of the hooked function.
  memcpy(out + p, gateway, gateway_len);
  p += gateway_len;
  out[p++] = 0xE9;
  if (put_rip_disp(out + p, thunk_addr, p + 4, continuation_addr) != 0) {
    return -1;
  }
  p += 4;
  return (int)p;
}

static void put32(uint8_t* at, uint32_t v) {
  memcpy(at, &v, 4);
}

int gtavi_cave_mmap_probe_build_xo(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                                   uint64_t gate_addr, uint64_t result_addr, uint64_t done_addr,
                                   uint64_t continuation_addr, uint64_t gadget, uint32_t alloc_size,
                                   uint64_t global_addr, const uint8_t* stolen, size_t stolen_len) {
  if (alloc_size == 0 || (alloc_size & 0xFFFu) != 0) {
    return -1;
  }
  // xor edi,edi; mov esi,size; mov edx,PROT_RWX; mov r10d,MAP_ANON_PRIVATE; mov r8d,-1; xor
  // r9d,r9d; mov eax,SYS_mmap
  //
  // The region is mapped executable at once. Mapping it read/write and adding execute later with
  // kernel_set_vmem_protection silently fails on some boots, and the game then crashes (SIGSEGV) at
  // the first entry into pad_hook.
  uint8_t args[] = {0x31, 0xFF, 0xBE, 0,    0,    0,    0, 0xBA, 0,    0,    0,
                    0,    0x41, 0xBA, 0,    0,    0,    0, 0x41, 0xB8, 0xFF, 0xFF,
                    0xFF, 0xFF, 0x45, 0x31, 0xC9, 0xB8, 0, 0,    0,    0};
  put32(args + 3, alloc_size);
  put32(args + 8, GTAVI_MMAP_PROBE_PROT_RWX);
  put32(args + 14, GTAVI_MMAP_PROBE_MAP_ANON_PRIVATE);
  put32(args + 28, GTAVI_MMAP_PROBE_SYS_MMAP);

  // The check (rax does not look like an address: go to .pub, the end of this block), then one
  // write to each 4 KiB page.
  uint8_t after[] = {
      0x48, 0x85, 0xC0,                          // test rax,rax
      0x78, 0x2A,                                // js .pub
      0x48, 0x3D, 0xFF, 0xFF, 0x00, 0x00,        // cmp rax,0xFFFF
      0x76, 0x22,                                // jbe .pub
      0x48, 0xA9, 0xFF, 0x0F, 0x00, 0x00,        // test rax,0xFFF
      0x75, 0x1A,                                // jnz .pub
      0x48, 0x89, 0xC1,                          // mov rcx,rax
      0xBA, 0,    0,    0,    0,                 // mov edx,size
      0xC6, 0x01, 0x00,                          // .touch: mov byte [rcx],0
      0x48, 0x81, 0xC1, 0x00, 0x10, 0x00, 0x00,  // add rcx,0x1000
      0x81, 0xEA, 0x00, 0x10, 0x00, 0x00,        // sub edx,0x1000
      0x75, 0xEE,                                // jnz .touch
  };
  put32(after + 25, alloc_size);
  _Static_assert(sizeof(after) == 47, "the guards' displacements assume this length");
  return build_one_shot(out, out_len, thunk_addr, gate_addr, result_addr, done_addr,
                        continuation_addr, gadget, global_addr, stolen, stolen_len, args,
                        sizeof(args), after, sizeof(after));
}

int gtavi_cave_munmap_build_xo(uint8_t* out, size_t out_len, uint64_t thunk_addr,
                               uint64_t gate_addr, uint64_t result_addr, uint64_t done_addr,
                               uint64_t continuation_addr, uint64_t gadget, uint64_t region,
                               uint32_t size, uint64_t global_addr, const uint8_t* stolen,
                               size_t stolen_len) {
  if (region == 0 || (region & 0xFFFu) != 0 || size == 0 || (size & 0xFFFu) != 0) {
    return -1;
  }
  // movabs rdi,region; mov esi,size; mov eax,SYS_munmap
  uint8_t args[] = {0x48, 0xBF, 0, 0, 0, 0, 0, 0, 0, 0, 0xBE, 0, 0, 0, 0, 0xB8, 0, 0, 0, 0};
  memcpy(args + 2, &region, 8);
  put32(args + 11, size);
  put32(args + 16, GTAVI_MMAP_PROBE_SYS_MUNMAP);
  return build_one_shot(out, out_len, thunk_addr, gate_addr, result_addr, done_addr,
                        continuation_addr, gadget, global_addr, stolen, stolen_len, args,
                        sizeof(args), NULL, 0);
}
