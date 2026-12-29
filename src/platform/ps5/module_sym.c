// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// A symbol exported by a module loaded in a process (platform.h), found through the SDK's kernel
// walk of the process's module list. The SDK's calls are declared here rather than by its header so
// that the host compiles this file over its fake console.

#include "platform/platform.h"

#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

extern int kernel_dynlib_handle(pid_t pid, const char* basename, uint32_t* handle);
extern intptr_t kernel_dynlib_mapbase_addr(pid_t pid, uint32_t handle);
extern intptr_t kernel_dynlib_dlsym(pid_t pid, uint32_t handle, const char* sym);

uint64_t gtavi_plat_game_base(int pid, uint64_t appid) {
  uint32_t handle = 0;
  if (!appid || gtavi_proc_app_id(pid) != appid ||
      kernel_dynlib_handle(pid, "eboot.bin", &handle) != 0 || gtavi_proc_app_id(pid) != appid) {
    return 0;
  }
  const intptr_t base = kernel_dynlib_mapbase_addr(pid, handle);
  return base > 0 && gtavi_proc_app_id(pid) == appid ? (uint64_t)base : 0;
}

uint64_t gtavi_plat_module_sym(int pid, const char* module, const char* sym) {
  static const char* const k_ext[2] = {".sprx", ".prx"};
  const uint64_t appid = gtavi_proc_app_id(pid);
  if (!appid) return 0;
  uint64_t addr = 0;
  for (int e = 0; e < 2 && !addr; ++e) {
    char name[48];
    snprintf(name, sizeof(name), "%s%s", module, k_ext[e]);
    uint32_t handle = 0;
    if (gtavi_proc_app_id(pid) != appid) return 0;
    if (kernel_dynlib_handle(pid, name, &handle) == 0) {
      if (gtavi_proc_app_id(pid) != appid) return 0;
      addr = (uint64_t)kernel_dynlib_dlsym(pid, handle, sym);
    }
  }
  return addr;
}
