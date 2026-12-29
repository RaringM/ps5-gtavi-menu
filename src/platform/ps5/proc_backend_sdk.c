// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// ps5-payload-sdk implementation of the process-control backend.
//
// Built only in the on-console payload build (it includes <ps5/kernel.h>).
// Foreground discovery uses system-service queries; memory transfers and protection
// changes use SDK kernel helpers. No operation can stop or elevate the target.

#include "platform/proc_backend.h"

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/sysctl.h>
#include <sys/types.h>
#include <sys/user.h>
#include <unistd.h>

#include <ps5/kernel.h>
#include <ps5/mdbg.h>

// Finding the foreground game: the system names the running game's app id and title, and the
// process in its list that has this app id is the game. _sceApplicationGetAppId is the question
// that works for it: sceKernelGetAppInfo, which others ask here, did not lead to this game.
int sceSystemServiceGetAppIdOfRunningBigApp(void);
int sceSystemServiceGetAppTitleId(int app_id, char* title_id);
int _sceApplicationGetAppId(int pid, int* app_id);

// The highest process number the system gives out: PID_MAX of the SDK's sys/proc.h. A game
// can have any of them: a console that has been on for a while gives out five digits.
#define LAST_PID 99999
// Far above any list of processes: about 7,000 records.
#define PROCESS_LIST_MAX (8u << 20)

static char g_last_error[192] = "none";

static int fail(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vsnprintf(g_last_error, sizeof(g_last_error), fmt, args);
  va_end(args);
  g_last_error[sizeof(g_last_error) - 1] = '\0';
  return -1;
}

const char* gtavi_proc_last_error(void) {
  return g_last_error;
}

int gtavi_proc_backend_init(void) {
  // The SDK CRT (__kernel_init) binds kernel R/W before main(); a zero firmware
  // version means that binding did not happen (payload not launched with a valid
  // kernel R/W context).
  if (kernel_get_fw_version() == 0) {
    return fail("kernel R/W unavailable (payload_args missing)");
  }
  return 0;
}

static int has_app_id(int pid, int appid) {
  int current = 0;
  return _sceApplicationGetAppId(pid, &current) >= 0 && current == appid;
}

// The system's list of running processes, for the caller to free, or NULL. The list can grow
// between the question for its size and the one for its records; the second round then has the new
// size.
static char* process_list(size_t* size) {
  int mib[4] = {CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0};
  for (int round = 0; round < 3; ++round) {
    size_t n = 0;
    if (sysctl(mib, 4, NULL, &n, NULL, 0) != 0 || n > PROCESS_LIST_MAX) break;
    n += 16 * sizeof(struct kinfo_proc);
    char* const list = malloc(n);
    if (!list) break;
    if (sysctl(mib, 4, list, &n, NULL, 0) == 0) {
      *size = n;
      return list;
    }
    const int err = errno;
    free(list);
    errno = err;
    if (err != ENOMEM) break;
  }
  fail("foreground: no process list (errno %d)", errno);
  return NULL;
}

// The process of a running app: the lowest number of those that have its app id, as a game's
// helpers start after the game and the list is in no useful order. A list that does not end with a
// whole record gives nothing, because the game may stand in the part that is missing. -1 with the
// error text set otherwise.
static int pid_of_app(int appid) {
  size_t size = 0;
  char* const list = process_list(&size);
  if (!list) return -1;
  int found = -1;
  unsigned seen = 0;
  // Only a record's own length and its number are read, both at the front: a system with longer or
  // shorter records is walked the same way.
  const size_t need = offsetof(struct kinfo_proc, ki_pid) + sizeof(pid_t);
  size_t at = 0;
  for (; size - at >= need; ++seen) {
    int length;
    pid_t pid;
    memcpy(&length, list + at + offsetof(struct kinfo_proc, ki_structsize), sizeof(length));
    memcpy(&pid, list + at + offsetof(struct kinfo_proc, ki_pid), sizeof(pid));
    if (length < (int)need || (size_t)length > size - at) break;
    at += (size_t)length;
    if (pid > 0 && pid <= LAST_PID && (found < 0 || pid < found) && has_app_id(pid, appid)) {
      found = pid;
    }
  }
  free(list);
  if (at != size) {
    return fail("foreground: the process list breaks off after %u processes", seen);
  }
  return found > 0 ? found
                   : fail("foreground: none of %u processes has appid 0x%x", seen, (unsigned)appid);
}

int gtavi_proc_foreground(char* title_id, size_t title_capacity, int* pid_out,
                          uint64_t* token_out) {
  char tid[128], check[128];
  int appid;
  int pid;
  if (!title_id || title_capacity < 10u || !pid_out || !token_out)
    return fail("foreground: invalid argument");
  title_id[0] = 0;
  *pid_out = -1;
  *token_out = 0;
  appid = sceSystemServiceGetAppIdOfRunningBigApp();
  if (appid <= 0) return fail("foreground: no running big app (appid=%d)", appid);
  memset(tid, 0, sizeof(tid));
  if (sceSystemServiceGetAppTitleId(appid, tid) != 0)
    return fail("foreground: title query failed appid=0x%x", appid);
  const size_t title_length = strnlen(tid, sizeof(tid));
  if (!title_length || title_length >= sizeof(tid) || title_length >= title_capacity)
    return fail("foreground: invalid title appid=0x%x", appid);
  pid = pid_of_app(appid);
  if (pid < 0) return -1;
  memset(check, 0, sizeof(check));
  if (sceSystemServiceGetAppIdOfRunningBigApp() != appid ||
      sceSystemServiceGetAppTitleId(appid, check) != 0 || memcmp(tid, check, sizeof(tid)) != 0 ||
      !has_app_id(pid, appid))
    return fail("foreground: instance changed during discovery");
  memcpy(title_id, tid, title_length + 1u);
  *pid_out = pid;
  *token_out = (uint64_t)appid;
  return 0;
}

uint64_t gtavi_proc_foreground_app_id(void) {
  const int appid = sceSystemServiceGetAppIdOfRunningBigApp();
  return appid > 0 ? (uint64_t)appid : 0;
}

uint64_t gtavi_proc_app_id(int pid) {
  // The SDK retains kernel process addresses by pid with no invalidation API. Never let a
  // second launch use a pid this payload has already admitted; restarting the loader clears
  // both tables. Keep every pid in the discovery range, not just the most recent one.
  static uint32_t first_appid[LAST_PID + 1];
  int appid = 0;
  if (pid <= 0 || pid > LAST_PID) {
    return 0;
  }
  // From a pid to its app id, which is unique per launch. No ptrace, so it is safe while the
  // process is ending or its pid is being reused. Zero or below: unknown.
  if (_sceApplicationGetAppId(pid, &appid) < 0 || appid <= 0) {
    return 0;
  }
  if (first_appid[pid] && first_appid[pid] != (uint32_t)appid) {
    fail("pid %d was reused: restart the loader before accessing this launch", pid);
    return 0;
  }
  first_appid[pid] = (uint32_t)appid;
  return (uint64_t)appid;
}

// libkernel's `syscall` instruction (NID "HoLVWNanBBc" + 0xa), for a raw syscall in the target.
// Adapted from pt_resolve and pt_syscall in pt.c of elfldr, the PS5 payload ELF loader,
// Copyright (C) 2024 John Törnblom, GPL-3.0-or-later.
static intptr_t resolve_syscall_gadget(int pid) {
  static const char* nid = "HoLVWNanBBc";
  const uint64_t appid = gtavi_proc_app_id(pid);
  if (!appid) return 0;
  intptr_t addr = kernel_dynlib_resolve(pid, 0x1, nid);
  if (addr == 0 && gtavi_proc_app_id(pid) == appid) {
    addr = kernel_dynlib_resolve(pid, 0x2001, nid);
  }
  return addr ? addr + 0xa : 0;
}

int gtavi_proc_resolve_syscall_gadget(int pid, uintptr_t* addr_out) {
  intptr_t gadget;
  if (addr_out == NULL) {
    return fail("resolve_syscall_gadget: invalid argument");
  }
  *addr_out = 0;
  gadget = resolve_syscall_gadget(pid);
  if (gadget == 0) {
    return fail("resolve_syscall_gadget: not found in pid=%d", pid);
  }
  *addr_out = (uintptr_t)gadget;
  return 0;
}

// Copies through the kernel, without ptrace: the target never stops, and page protections are
// ignored, so execute-only .text is readable and writable without a protect call.
//
// kernel_proc_copyin/copyout try the debug-memory service first and fall back to walking the
// target's page tables and copying through the kernel's direct map. Firmware 8.40 and later needs
// that fallback: its debug-memory WRITE service returns EPERM. The fallback reaches RESIDENT pages
// only. Older SDKs have only the mdbg half; GTAVI_SDK_HAS_PROC_COPYIO says which is available, so
// the loader builds against either.
#ifndef GTAVI_SDK_HAS_PROC_COPYIO
#define GTAVI_SDK_HAS_PROC_COPYIO 0
#endif

// Keep each transfer within a 4 KiB target page for older SDKs. Their kernel_proc_copyin and
// kernel_proc_copyout fallbacks capped each chunk at the original length. A catalog write across
// a page boundary copied past its end into worker memory. The pinned SDK caps at the remainder.
#define GTAVI_PROC_IO_PAGE 0x1000u

static size_t proc_io_chunk(uintptr_t addr, size_t left) {
  const size_t room = GTAVI_PROC_IO_PAGE - (size_t)(addr & (GTAVI_PROC_IO_PAGE - 1u));
  return left < room ? left : room;
}

int gtavi_proc_read_nostop(int pid, uintptr_t addr, void* buf, size_t n) {
  if (pid <= 0 || buf == NULL) {
    return fail("read_nostop: invalid argument pid=%d", pid);
  }
  const uint64_t appid = n ? gtavi_proc_app_id(pid) : 0;
  for (size_t off = 0; off < n;) {
    if (!appid || (off && gtavi_proc_app_id(pid) != appid)) {
      return fail("process changed before transfer pid=%d", pid);
    }
    const uintptr_t at = addr + off;
    const size_t c = proc_io_chunk(at, n - off);
#if GTAVI_SDK_HAS_PROC_COPYIO
    if (kernel_proc_copyout(pid, (intptr_t)at, (unsigned char*)buf + off, c) != 0) {
      return fail("read_nostop: kernel_proc_copyout failed pid=%d addr=0x%lx errno=%d", pid,
                  (unsigned long)at, errno);
    }
#else
    if (mdbg_copyout(pid, (intptr_t)at, (unsigned char*)buf + off, c) != 0) {
      return fail("read_nostop: mdbg_copyout failed pid=%d addr=0x%lx errno=%d", pid,
                  (unsigned long)at, errno);
    }
#endif
    off += c;
  }
  return 0;
}

int gtavi_proc_write_nostop(int pid, uintptr_t addr, const void* buf, size_t n) {
  if (pid <= 0 || buf == NULL) {
    return fail("write_nostop: invalid argument pid=%d", pid);
  }
  const uint64_t appid = n ? gtavi_proc_app_id(pid) : 0;
  for (size_t off = 0; off < n;) {
    if (!appid || (off && gtavi_proc_app_id(pid) != appid)) {
      return fail("process changed before transfer pid=%d", pid);
    }
    const uintptr_t at = addr + off;
    const size_t c = proc_io_chunk(at, n - off);
#if GTAVI_SDK_HAS_PROC_COPYIO
    if (kernel_proc_copyin(pid, (const unsigned char*)buf + off, (intptr_t)at, c) != 0) {
      return fail("write_nostop: kernel_proc_copyin failed pid=%d addr=0x%lx errno=%d", pid,
                  (unsigned long)at, errno);
    }
#else
    if (mdbg_copyin(pid, (const unsigned char*)buf + off, (intptr_t)at, c) != 0) {
      return fail(
          "write_nostop: mdbg_copyin failed pid=%d addr=0x%lx errno=%d (this SDK has no "
          "page-table fallback; firmware >= 8.40 refuses debug-memory writes)",
          pid, (unsigned long)at, errno);
    }
#endif
    off += c;
  }
  return 0;
}
