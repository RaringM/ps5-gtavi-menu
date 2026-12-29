// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The kernel's view of a process's address map (platform.h): the walk of its entries and the two
// protection bytes of one entry. Kernel reads and writes go through the SDK's calls, declared here
// rather than by the SDK's header so that the host compiles this file over its fake console.

#include "platform/platform.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

extern intptr_t kernel_get_proc(pid_t pid);
extern int32_t kernel_copyout(intptr_t kaddr, void* udaddr, size_t len);
extern int32_t kernel_copyin(const void* udaddr, intptr_t kaddr, size_t len);
extern const off_t KERNEL_OFFSET_PROC_P_VMSPACE;
extern unsigned long KERNEL_OFFSET_VMSPACE_P_ROOT;

// The map is a binary tree of entries: left at +0x10, right at +0x18, the range at +0x20 and +0x28.
// protection is the byte at +0x64 and max_protection the byte after it. The walk is adapted from
// kernel_get_vmem_entry in crt/kernel.c of the PS5 payload SDK, Copyright (C) 2024 John Törnblom,
// GPL-3.0-or-later.
#define ENTRY_LEFT 0x10
#define ENTRY_RIGHT 0x18
#define ENTRY_START 0x20
#define ENTRY_END 0x28
#define ENTRY_PROT 0x64

// The kernel turns this tree while the game runs, and the walk holds no lock: it can lose an entry
// that is there, end at one just taken out, read a pointer that is no longer one, or go round in a
// circle. So a failed walk is tried again after a pause, and only an entry two walks in a row agree
// on is returned; a turn takes far less than the pause.
//
// Time bounds the search: FIND_US over all walks, their reads and pauses, and WALK_US for one walk,
// so that a circle leaves time for others. A caller waits FIND_US and at most the reads under way
// and one pause more. The tree may be as deep as it has entries, so the step limit is only for a
// clock that stands still: at three reads a step, WALK_US ends a walk before it unless a read takes
// less than 2.5 us.
#define FIND_US 2000000u
#define WALK_US 500000u
#define WALK_PAUSE_US 50000
#define WALKS_MAX 10
#define WALK_STEPS_MAX 65536

static const char* const k_why[] = {
    [-GTAVI_PLAT_MAP_NO_PROC] = "no process for the pid",
    [-GTAVI_PLAT_MAP_NO_SPACE] = "vmspace read failed",
    [-GTAVI_PLAT_MAP_NO_ROOT] = "vm_map root read failed",
    [-GTAVI_PLAT_MAP_NOT_FOUND] = "no entry covers it",
    [-GTAVI_PLAT_MAP_READ_FAILED] = "a read inside the tree failed",
    [-GTAVI_PLAT_MAP_ENDLESS] = "the walk did not end in time",
    [-GTAVI_PLAT_MAP_UNSETTLED] = "an entry no second walk confirmed",
};

static uint64_t now_us(void) {
  struct timespec ts = {0};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

// Keep a check between successive kernel calls as well as between walks.
static int map_read(int pid, uint64_t appid, intptr_t at, void* out, size_t n) {
  return appid && gtavi_proc_app_id(pid) == appid ? kernel_copyout(at, out, n) : -1;
}

// One walk from the root, given up at `end_us` or after WALK_US. *out is filled on success only.
static int walk_once(int pid, uint64_t appid, uint64_t addr, uint64_t end_us,
                     gtavi_plat_map_entry* out) {
  const uint64_t own_end = now_us() + WALK_US;
  const uint64_t limit = own_end < end_us ? own_end : end_us;
  intptr_t proc_addr = kernel_get_proc(pid);
  if (!proc_addr) {
    return GTAVI_PLAT_MAP_NO_PROC;
  }
  unsigned long vmspace = 0;
  if (map_read(pid, appid, proc_addr + KERNEL_OFFSET_PROC_P_VMSPACE, &vmspace, sizeof(vmspace))) {
    return GTAVI_PLAT_MAP_NO_SPACE;
  }
  unsigned long entry = 0;
  if (map_read(pid, appid, vmspace + KERNEL_OFFSET_VMSPACE_P_ROOT, &entry, sizeof(entry))) {
    return GTAVI_PLAT_MAP_NO_ROOT;
  }
  for (int steps = 0; entry; ++steps) {
    if (steps == WALK_STEPS_MAX || now_us() >= limit) {
      return GTAVI_PLAT_MAP_ENDLESS;
    }
    unsigned long start = 0, end = 0;
    if (map_read(pid, appid, entry + ENTRY_START, &start, sizeof(start)) ||
        map_read(pid, appid, entry + ENTRY_END, &end, sizeof(end))) {
      return GTAVI_PLAT_MAP_READ_FAILED;
    }
    if (addr >= start && addr < end) {
      out->kaddr = (uint64_t)entry;
      out->start = (uint64_t)start;
      out->end = (uint64_t)end;
      return 0;
    }
    if (map_read(pid, appid, entry + (addr < start ? ENTRY_LEFT : ENTRY_RIGHT), &entry,
                 sizeof(entry))) {
      return GTAVI_PLAT_MAP_READ_FAILED;
    }
  }
  return GTAVI_PLAT_MAP_NOT_FOUND;
}

int gtavi_plat_map_find(int pid, uint64_t addr, gtavi_plat_map_entry* out) {
  const uint64_t end = now_us() + FIND_US;
  const uint64_t appid = gtavi_proc_app_id(pid);
  if (!appid) return GTAVI_PLAT_MAP_NO_PROC;
  gtavi_plat_map_entry seen = {0};  // what the walk before found; zero when it failed
  int rc = GTAVI_PLAT_MAP_ENDLESS, walk = 0;
  while (walk < WALKS_MAX && now_us() < end) {
    gtavi_plat_map_entry now = {0};
    ++walk;
    // The game can close during a pause, and its map with it.
    if (gtavi_proc_app_id(pid) != appid) return GTAVI_PLAT_MAP_NO_PROC;
    rc = walk_once(pid, appid, addr, end, &now);
    if (rc == 0 && now.kaddr == seen.kaddr && now.start == seen.start && now.end == seen.end) {
      if (walk > 2) {
        printf("vm_map walk for %#llx: settled after %d walks\n", (unsigned long long)addr, walk);
      }
      *out = now;
      return 0;
    }
    const int first = rc == 0 && seen.kaddr == 0;
    seen = now;
    if (rc == 0) {
      rc = GTAVI_PLAT_MAP_UNSETTLED;
    }
    if (first) {
      continue;  // the second walk follows at once
    }
    printf("vm_map walk %d of %d for %#llx: %s\n", walk, WALKS_MAX, (unsigned long long)addr,
           k_why[-rc]);
    if (walk < WALKS_MAX) {
      usleep(WALK_PAUSE_US);
    }
  }
  printf("vm_map walk for %#llx: given up after %d walks: %s\n", (unsigned long long)addr, walk,
         k_why[-rc]);
  return rc;
}

static intptr_t prot_byte(uint64_t entry, int which) {
  return (intptr_t)(entry + ENTRY_PROT + (which == GTAVI_PLAT_MAP_MAXPROT));
}

int gtavi_plat_map_prot_read(uint64_t entry, int which, uint8_t* out) {
  return kernel_copyout(prot_byte(entry, which), out, 1) ? -1 : 0;
}

int gtavi_plat_map_prot_write(uint64_t entry, int which, uint8_t value) {
  return kernel_copyin(&value, prot_byte(entry, which), 1) ? -1 : 0;
}
