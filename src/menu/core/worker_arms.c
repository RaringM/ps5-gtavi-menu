// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "menu/core/worker_internal.h"

// Whether this artifact armed `arm` (core/arms.def): the enable the loader set, read only. NULL,
// GTAVI_ARM_NEVER and a value the table does not hold read 0.
int gtavi_arm_has(const void* user, uint32_t arm) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m) {
    return 0;
  }
  switch (arm) {
#define GTAVI_ARM(name, armed) \
  case GTAVI_ARM_##name:       \
    return (armed) != 0;
#include "menu/core/arms.def"
    default:
      return 0;
  }
}
