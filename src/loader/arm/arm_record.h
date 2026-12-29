// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The arm record: a small text file that tells the retire payload (src/loader/retire) where the
// armed menu lies in the game. The address differs from launch to launch, because the game's mmap
// chooses the region. The daemon writes the file beside prefs.ini after every successful arm
// (GTAVI_ARM_RECORD_PATH, menu_paths.h). It is deleted after a verified retirement, or when the
// armed game exits.
//
//   version = 1
//   pid = 123
//   appid = 0x...
//   region = 0x20015c000
//   region_size = 0x100000
//   mem = 0x2001b4000
//   mem_size = 27920
//   gate = 0x...
//   input = 0x...
//   pad_ctx = 0x...
//
// A record is a hint, not proof. Before the retire payload writes anything, the worker memory's own
// retire fields and the live vm_map entry must agree with it.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define GTAVI_ARM_RECORD_VERSION 1u
#define GTAVI_ARM_RECORD_TEXT_MAX 512u

typedef struct {
  uint32_t version;
  int32_t pid;
  uint64_t appid;  // 0 = not recorded (not checked)
  uint64_t region_base;
  uint64_t region_size;
  uint64_t mem_addr;
  uint64_t mem_size;  // sizeof(gtavi_worker_mem) in the loader that wrote it
  uint64_t gate_addr;
  uint64_t input_addr;
  uint64_t pad_ctx_addr;  // 0 = pad hook not armed
} gtavi_arm_record;

// Format `r` as text into buf (NUL-terminated). Returns the length, or -1 if it does not fit.
int gtavi_arm_record_format(const gtavi_arm_record* r, char* buf, size_t cap);

// Parse the text form. Unknown keys are skipped; a missing required key (version, pid, region,
// region_size, mem, mem_size, gate, input), a malformed value or a repeated key fails. Returns 0 on
// success, -1 otherwise (out is zeroed first).
int gtavi_arm_record_parse(const char* text, size_t len, gtavi_arm_record* out);

// Compares a parsed record with the running game and this build: the version, the foreground
// process (and its app id when recorded), the size of the worker memory, and the layout: mem, gate
// and input lie inside the region, in that order. NULL when all agree, otherwise a static text with
// the reason.
const char* gtavi_arm_record_check(const gtavi_arm_record* r, int32_t pid, uint64_t appid,
                                   uint64_t mem_size);

// Whether the worker memory's own retire fields name the record's region. NULL when they do,
// otherwise a static text with the reason.
const char* gtavi_arm_record_agrees(const gtavi_arm_record* r, uint64_t retire_region_base,
                                    uint64_t retire_region_size);

#ifdef __cplusplus
}
#endif
