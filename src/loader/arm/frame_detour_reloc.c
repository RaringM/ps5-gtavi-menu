// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "frame_detour_reloc.h"

#include <string.h>

// RIP-relative instructions: those that can be rewritten, and the rest.
enum { RIP_NONE = 0, RIP_LOAD = 1, RIP_LEA = 2, RIP_OTHER = -1 };

// Decodes one stolen instruction. Returns its length, and for a RIP-relative one its kind and
// destination register (0-15); -1 for a jump, a call or an opcode not listed here.
static int decode_insn(const uint8_t* code, size_t remaining, int* rip_kind, int* dest_reg) {
  *rip_kind = RIP_NONE;
  *dest_reg = -1;
  if (!remaining) {
    return -1;
  }

  size_t i = 0;
  int rex = 0;
  if ((code[i] & 0xF0u) == 0x40u) {
    rex = code[i];
    i += 1;
    if (i >= remaining) return -1;
  }

  const uint8_t op = code[i];
  if (op >= 0x50u && op <= 0x5Fu) {  // push/pop r64
    return (int)(i + 1u);
  }

  size_t imm_bytes = 0;
  switch (op) {
    case 0x88:
    case 0x89:
    case 0x8A:
    case 0x8B:
    case 0x8D:
    case 0x01:
    case 0x03:
    case 0x09:
    case 0x0B:
    case 0x11:
    case 0x13:
    case 0x19:
    case 0x1B:
    case 0x21:
    case 0x23:
    case 0x29:
    case 0x2B:
    case 0x31:
    case 0x33:
    case 0x39:
    case 0x3B:
    case 0x84:
    case 0x85:
      imm_bytes = 0;
      break;
    case 0x83:
    case 0xC6:
      imm_bytes = 1;
      break;
    case 0x81:
    case 0xC7:
      imm_bytes = 4;
      break;
    default:
      return -1;  // relative jmp/call/Jcc and everything else: unsafe
  }

  if (i + 1u >= remaining) return -1;
  const uint8_t modrm = code[i + 1u];
  const uint8_t mod = (uint8_t)(modrm >> 6);
  const uint8_t rm = (uint8_t)(modrm & 0x07u);
  size_t len = i + 2u;

  if ((modrm & 0xC7u) == 0x05u) {  // RIP-relative: disp32 follows the ModRM byte
    if (op == 0x8B) {
      *rip_kind = RIP_LOAD;
    } else if (op == 0x8D) {
      *rip_kind = RIP_LEA;
    } else {
      *rip_kind = RIP_OTHER;
    }
    *dest_reg = ((modrm >> 3) & 0x07) | ((rex & 0x04) ? 0x08 : 0x00);  // ModRM.reg + REX.R
    len += 4u + imm_bytes;
    return len <= remaining ? (int)len : -1;
  }

  if (mod != 3u && rm == 4u) {  // SIB
    if (len >= remaining) return -1;
    const uint8_t sib = code[len];
    len += 1u;
    if (mod == 0u && (sib & 0x07u) == 5u) {
      len += 4u;
    }
  }
  if (mod == 1u) {
    len += 1u;
  } else if (mod == 2u) {
    len += 4u;
  }
  len += imm_bytes;
  return len <= remaining ? (int)len : -1;
}

// Writes `movabs dest, value`, and for a load also `mov dest, [dest]`. Returns the bytes written,
// or -1 for a load into rsp, rbp, r12 or r13, whose [reg] form is encoded differently and is not
// needed here.
static int emit_abs(uint8_t* out, size_t room, int dest, uint64_t value, int load) {
  const int high = (dest & 0x08) ? 1 : 0;
  const uint8_t lo = (uint8_t)(dest & 0x07);
  size_t n = 0;

  if (room < 10u) return -1;
  out[n++] = (uint8_t)(0x48u | (high ? 0x01u : 0x00u));  // REX.W (+B for r8-r15)
  out[n++] = (uint8_t)(0xB8u + lo);                      // mov r64, imm64
  memcpy(out + n, &value, sizeof(value));
  n += sizeof(value);

  if (load) {
    if (lo == 0x04u || lo == 0x05u) return -1;  // rsp/rbp family: needs SIB / disp
    if (room < n + 3u) return -1;
    out[n++] = (uint8_t)(0x48u | (high ? 0x05u : 0x00u));  // REX.W (+R +B for r8-r15)
    out[n++] = 0x8Bu;                                      // mov r64, r/m64
    out[n++] = (uint8_t)((lo << 3) | lo);                  // mod=00 reg=dest rm=dest
  }
  return (int)n;
}

int gtavi_detour_gateway_bytes(uint8_t* out, size_t out_len, const uint8_t* stolen,
                               size_t stolen_len, uint64_t rip_target, size_t* written) {
  if (written) {
    *written = 0;
  }
  if (!out || !stolen || !stolen_len) {
    return -1;
  }

  size_t in = 0;
  size_t w = 0;
  int relocations = 0;
  while (in < stolen_len) {
    int rip_kind = RIP_NONE;
    int dest = -1;
    int len = decode_insn(stolen + in, stolen_len - in, &rip_kind, &dest);
    if (len <= 0 || in + (size_t)len > stolen_len) {
      return -1;
    }
    if (rip_kind == RIP_NONE) {
      if (w + (size_t)len > out_len) return -1;
      memcpy(out + w, stolen + in, (size_t)len);
      w += (size_t)len;
    } else if (rip_kind == RIP_LOAD || rip_kind == RIP_LEA) {
      if (++relocations > 1) return -1;
      int emitted = emit_abs(out + w, out_len - w, dest, rip_target, rip_kind == RIP_LOAD);
      if (emitted < 0) return -1;
      w += (size_t)emitted;
    } else {
      return -1;  // a RIP-relative store or another form that is not rewritten
    }
    in += (size_t)len;
  }

  if (written) {
    *written = w;
  }
  return 0;
}
