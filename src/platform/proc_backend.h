// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// How the loader reaches the running game: which game is in the foreground, and reading and writing
// its memory. Nothing here stops the game or changes its credentials.
//
// ps5/proc_backend_sdk.c implements this with the payload SDK alone: ps5/kernel.h, ps5/mdbg.h and
// the system functions it links. A second implementation only has to provide these functions.
//
// Errors: 0 on success, -1 on failure; gtavi_proc_last_error() then says what failed.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// ---- Backend operations (implemented by the SDK backend) ----------------------

// Bind kernel R/W from the payload_args handed to _start(). Must be called once
// before any other backend op. Returns -1 if the payload was not launched with a
// valid kernel R/W context.
int gtavi_proc_backend_init(void);

// Reads the title id, pid and app id of the foreground game as one consistent set. They are read
// again after the enumeration; when the game was started or changed meanwhile, the call fails
// instead of returning a mix.
int gtavi_proc_foreground(char* title_id, size_t title_capacity, int* pid_out, uint64_t* token_out);

// The running big app's id (unique per launch), 0 when there is none. One system-service call with
// no pid scan: cheap enough to poll every few milliseconds for a launch or an exit.
uint64_t gtavi_proc_foreground_app_id(void);

// The system app id of `pid`, unique per launch: it tells a new game process from an old one even
// when the pid was reused. Returns the app id (>0), or 0 when it is unknown: the pid is not a
// running app, the query failed, or the SDK may hold an earlier launch for this pid. Callers must
// not touch the process on a 0. A reused pid needs a fresh loader process.
uint64_t gtavi_proc_app_id(int pid);

// Finds libkernel's `syscall; ret` in the target. The PS5 rejects a system call made from anywhere
// else, so code put into the game must jump through this address. The search reads the kernel's
// list of loaded modules and uses no ptrace, so it is safe while the game runs. Returns 0 and
// writes *addr_out, or -1 when it cannot be found.
int gtavi_proc_resolve_syscall_gadget(int pid, uintptr_t* addr_out);

// Read or write the target's memory WITHOUT stopping it, copied through the kernel (mdbg). ptrace
// is not used on purpose: a handful of PT_ATTACH/PT_DETACH cycles against a live GTA permanently
// jams its streaming I/O ring (reads stay submitted, completions never arrive), while hundreds of
// mdbg reads disturb nothing. Page protections are ignored, so execute-only code can be read as it
// is. Returns 0 on success, -1 when the path is unavailable or the transfer failed; nothing falls
// back to stopping the game.
int gtavi_proc_read_nostop(int pid, uintptr_t addr, void* buf, size_t n);
int gtavi_proc_write_nostop(int pid, uintptr_t addr, const void* buf, size_t n);

// Human-readable description of the most recent failure ("none" before any).
const char* gtavi_proc_last_error(void);

#ifdef __cplusplus
}
#endif
