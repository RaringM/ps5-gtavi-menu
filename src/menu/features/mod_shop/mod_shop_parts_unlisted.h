// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/worker_internal.h"
#include "menu/features/mod_shop/mod_shop.h"

#ifdef __cplusplus
extern "C" {
#endif

// The categories only the as-found record knows (gtavi_vparts_next_unlisted): the car's lists can
// stop naming one, with another kit for example, while its part stays on the car or goes with the
// change. They are no slots and get no place in the parts list. A save reads them at the end of
// capture's pass and decides from that reading alone.

// Reads them within what is left of the tick's budget after the readbacks since `before` and
// `started`. 1 when each has been read.
GTAVI_SHARED int gtavi_vp_read_unlisted(gtavi_worker_mem* m, uint32_t before, uint64_t started);
// How many of them a save takes: each that holds a part, held one as found, or could not be read.
GTAVI_SHARED uint32_t gtavi_vp_unlisted_taken(gtavi_worker_mem* m);
// Adds those to a capture of n slots. The new count, at most max.
GTAVI_SHARED int gtavi_vp_capture_unlisted(gtavi_worker_mem* m, gtavi_vparts_choice* out, int n,
                                           int max);

#ifdef __cplusplus
}
#endif
