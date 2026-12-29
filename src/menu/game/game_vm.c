// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The game's script virtual machine (VM). Some creators return a script object (a Task) that its
// garbage collector may move or free, so the worker roots the object until it has read the result.
// Also here: the token a script would use to name a type.

#include "menu/core/worker_internal.h"

// --- Roots (the gc_* fields of worker_core.h). The VM runs in domains, each with its own collector
// and its own ring of root slots. Returns the entry of the calling thread's domain; NULL when
// rooting is unbound, the entry does not look like one, or this thread does not hold the domain's
// reader lock.
static const uint8_t* gtavi_gc_entry(gtavi_worker_mem* m) {
  m->gc_domain = -1;
  if (!m->gc_roots || !m->gc_pin_fn || !m->gc_release_fn) {
    return 0;
  }
  int32_t d;
  if (m->gc_domain_test) {
    d = (int32_t)m->gc_domain_test - 1;
  } else {
    if (!m->gc_domain_tls) {
      return 0;
    }
    const uint64_t tcb = gtavi_thread_base();
    d = *(const int32_t*)(uintptr_t)(tcb - m->gc_domain_tls);
  }
  if (d < 0 || (uint32_t)d >= GTAVI_GC_DOMAINS_MAX) {
    return 0;
  }
  const uint64_t e = m->gc_roots + (uint64_t)d * GTAVI_GC_DOMAIN_SIZE;
  const uint32_t cap = *(const volatile uint32_t*)(uintptr_t)(e + 4u);
  const uint64_t slots = *(const volatile uint64_t*)(uintptr_t)(e + 8u);
  const uint32_t ring = *(const volatile uint32_t*)(uintptr_t)(e + 0x10u);
  if (!cap || cap > GTAVI_GC_CAPACITY_MAX || !gtavi_rd_range(slots, (uint64_t)cap * 8u) ||
      (slots & 7u) || !ring || (ring & (ring - 1u))) {
    return 0;
  }
  // This thread must hold the domain's reader lock, or a collection may run while we read.
  int32_t depth = 0;
  if (m->gc_domain_test) {
    depth = (int32_t)m->gc_depth_test - 1;
  } else {
    const uint64_t tcb = gtavi_thread_base();
    const uint64_t dom = *(const uint64_t*)(uintptr_t)(tcb - GTAVI_GC_DOMAIN_OBJ_TLS);
    if (gtavi_rd_range(dom, GTAVI_GC_DOMAIN_SLOT_OFF + 4u)) {
      const uint32_t slot = *(const volatile uint32_t*)(uintptr_t)(dom + GTAVI_GC_DOMAIN_SLOT_OFF);
      if (slot < GTAVI_GC_SLOT_MAX) {
        depth = *(const volatile int32_t*)(uintptr_t)(tcb + (uint64_t)slot * 4u -
                                                      GTAVI_GC_READER_DEPTH_TLS);
      }
    }
  }
  m->gc_reader_depth = depth;
  if (depth <= 0) {
    m->gc_unlocked++;
    m->gc_domain = GTAVI_GC_DOMAIN_UNLOCKED;  // a root waits for a tick that holds the lock
    return 0;
  }
  m->gc_domain = d;
  m->gc_domains_seen |= 1u << d;
  return (const uint8_t*)(uintptr_t)e;
}

// Whether one more root fits, with a margin: pinning traps when the ring is empty. Asked before a
// creator is called, so that a Task is only created when it can be rooted.
GTAVI_SHARED int gtavi_gc_room(gtavi_worker_mem* m) {
  const uint8_t* e = gtavi_gc_entry(m);
  if (!e) {
    m->gc_refused++;
    return 0;
  }
  const uint32_t free =
      *(const volatile uint32_t*)(e + 0x18u) - *(const volatile uint32_t*)(e + 0x14u);
  if (free < GTAVI_GC_FREE_MIN) {
    m->gc_refused++;
    return 0;
  }
  return 1;
}

// Whether a root can be used from this tick: only in a tick of the domain it was pinned in. The
// hooked tick holds the reader lock of its own domain only. Under another domain it must neither
// read the slot (that domain's collector may be moving the object) nor release it (the game's
// release frees in the caller's ring).
GTAVI_SHARED int gtavi_gc_where(gtavi_worker_mem* m, uint32_t root) {
  if (!root) {
    return GTAVI_GC_UNUSABLE;
  }
  if (!gtavi_gc_entry(m)) {
    if (m->gc_domain == GTAVI_GC_DOMAIN_UNLOCKED) {
      // treated like a tick of another domain: kept, neither read nor released
      m->gc_domain_waits++;
      return GTAVI_GC_ELSEWHERE;
    }
    return GTAVI_GC_UNUSABLE;
  }
  if (m->gc_domain != GTAVI_GC_ROOT_DOMAIN(root)) {
    m->gc_domain_waits++;
    return GTAVI_GC_ELSEWHERE;
  }
  return GTAVI_GC_HERE;
}

// Roots `obj`, in the same tick as the call that returned it. Returns the root value
// (GTAVI_GC_ROOT_*), 0 when it could not be rooted.
GTAVI_SHARED uint32_t gtavi_gc_pin(gtavi_worker_mem* m, uint64_t obj) {
  if (!obj || !gtavi_gc_room(m)) {
    return 0;
  }
  const uint8_t* e = gtavi_gc_entry(m);
  const int32_t s = gtavi_game_gc_pin(m->gc_pin_fn, obj);
  if (s < 0) {
    m->gc_refused++;
    return 0;
  }
  m->gc_pins++;
  if ((uint32_t)s >= *(const volatile uint32_t*)(e + 4u)) {  // not a slot we can read: hand it back
    gtavi_game_gc_release(m->gc_release_fn, s);
    m->gc_releases++;
    m->gc_refused++;
    return 0;
  }
  return ((uint32_t)(m->gc_domain + 1) << 24) | ((uint32_t)s + 1u);
}

// The rooted object's address now: the collector updates the slot when it moves the object. 0
// unless this tick is in the root's domain (gtavi_gc_where).
GTAVI_SHARED uint64_t gtavi_gc_get(gtavi_worker_mem* m, uint32_t root) {
  if (gtavi_gc_where(m, root) != GTAVI_GC_HERE) {
    return 0;
  }
  const uint64_t e = m->gc_roots + (uint64_t)m->gc_domain * GTAVI_GC_DOMAIN_SIZE;
  const uint64_t slots = *(const volatile uint64_t*)(uintptr_t)(e + 8u);
  const uint64_t at = slots + (uint64_t)(GTAVI_GC_ROOT_SLOT(root) - 1u) * 8u;
  return *(const volatile uint64_t*)(uintptr_t)at;
}

// Releases the root in a tick of its domain; otherwise it is kept (GTAVI_HELD2_GC_ROOT, so
// retirement waits) and the creators' step retries it on later ticks.
GTAVI_SHARED void gtavi_gc_release(gtavi_worker_mem* m, uint32_t* root) {
  if (!*root || !m->gc_release_fn || gtavi_gc_where(m, *root) != GTAVI_GC_HERE) {
    return;
  }
  gtavi_game_gc_release(m->gc_release_fn, (int32_t)(GTAVI_GC_ROOT_SLOT(*root) - 1u));
  m->gc_releases++;
  *root = 0;
}

static uint64_t gtavi_tex_type_hash(uint64_t module, uint32_t index) {
  const uint64_t descs = *(const volatile uint64_t*)(uintptr_t)(module + GTAVI_VM_MODULE_TYPES_OFF);
  const uint64_t d = descs + (uint64_t)index * GTAVI_VM_TYPE_SIZE + GTAVI_VM_TYPE_HASH_OFF;
  if (!gtavi_rd_range(descs, 8) || !gtavi_rd_range(d, 8) || (d & 7u)) {
    return 0;
  }
  return *(const volatile uint64_t*)(uintptr_t)d;
}

// Whether this module is the game's native program: its type table has 4,028 types and both check
// hashes match.
static int gtavi_tex_is_native(uint64_t module) {
  if (!gtavi_rd_range(module + GTAVI_VM_MODULE_TYPES_N_OFF, 4)) {
    return 0;
  }
  const uint32_t n = *(const volatile uint32_t*)(uintptr_t)(module + GTAVI_VM_MODULE_TYPES_N_OFF);
  return n == GTAVI_TEX_TOKEN_NATIVE_TYPES &&
         gtavi_tex_type_hash(module, GTAVI_TEX_TOKEN_CHECK_A) == GTAVI_TEX_TOKEN_CHECK_A_HASH &&
         gtavi_tex_type_hash(module, GTAVI_TEX_TOKEN_CHECK_B) == GTAVI_TEX_TOKEN_CHECK_B_HASH;
}

// The token by which the calling script frame names a type of the native program (the walk the
// game's code does at 0x3bfaea0).
GTAVI_SHARED uint32_t gtavi_vm_type_token(gtavi_worker_mem* m, uint32_t index, uint32_t* fail) {
  *fail = GTAVI_TEX2_F_FRAME;
  const uint64_t* holder = gtavi_script_holder(m);
  if (!holder || !gtavi_rd_range((uint64_t)(uintptr_t)holder, GTAVI_VM_TOP_FRAME_OFF + 8u)) {
    *fail = GTAVI_TEX2_F_UNBOUND;
    return 0;
  }
  // From the top frame down to the first frame with locals.
  uint64_t f = *(const volatile uint64_t*)((uintptr_t)holder + GTAVI_VM_TOP_FRAME_OFF);
  uint32_t steps = 0;
  for (;; ++steps) {
    if (steps >= GTAVI_TEX2_FRAMES_MAX || !gtavi_rd_range(f, GTAVI_VM_FRAME_SIZE) || (f & 7u)) {
      return 0;
    }
    if (*(const volatile uint64_t*)(uintptr_t)(f + GTAVI_VM_FRAME_LOCALS_OFF)) {
      break;
    }
    f -= GTAVI_VM_FRAME_SIZE;
  }
  const uint64_t module = *(const volatile uint64_t*)(uintptr_t)(f + GTAVI_VM_FRAME_MODULE_OFF);
  if (!gtavi_rd_range(module, GTAVI_VM_MODULE_IMPORTS_OFF + 8u) || (module & 7u)) {
    return 0;
  }
  m->tex2_frame = f;
  m->tex2_module = module;
  m->tex2_frames = steps;
  const uint32_t n = *(const volatile uint32_t*)(uintptr_t)(module + GTAVI_VM_MODULE_IMPORTS_N_OFF);
  const uint64_t imp = *(const volatile uint64_t*)(uintptr_t)(module + GTAVI_VM_MODULE_IMPORTS_OFF);
  m->tex2_imports = n;
  if (gtavi_tex_is_native(module)) {
    m->tex2_start = 0;
    m->tex2_end = GTAVI_TEX_TOKEN_NATIVE_TYPES;
    m->tex2_type_hash = gtavi_tex_type_hash(module, index);
    *fail = GTAVI_TEX2_F_NONE;
    return index;  // the native program itself
  }
  *fail = GTAVI_TEX2_F_IMPORT;
  if (n == 0 || n > 4096u || !gtavi_rd_range(imp, (uint64_t)n * GTAVI_VM_IMPORT_SIZE) ||
      (imp & 7u)) {
    return 0;
  }
  for (uint32_t k = 0; k < n; ++k) {
    const uint64_t e = imp + (uint64_t)k * GTAVI_VM_IMPORT_SIZE;
    const uint32_t start = *(const volatile uint32_t*)(uintptr_t)(e + 0x10u);
    const uint32_t end = *(const volatile uint32_t*)(uintptr_t)(e + 0x14u);
    if (end <= start || end - start != GTAVI_TEX_TOKEN_NATIVE_TYPES) {
      continue;
    }
    const uint64_t im = *(const volatile uint64_t*)(uintptr_t)e;
    if (!gtavi_rd_range(im, GTAVI_VM_MODULE_TYPES_OFF + 8u) || (im & 7u)) {
      continue;
    }
    if (!gtavi_tex_is_native(im)) {
      *fail = GTAVI_TEX2_F_CHECK;
      continue;
    }
    // The engine finds the import by the first end above the token. Ranges are ascending, so it
    // picks this entry when no earlier entry's end is above the token.
    const uint32_t token = start + index;
    for (uint32_t q = 0; q < k; ++q) {
      const uint32_t qe =
          *(const volatile uint32_t*)(uintptr_t)(imp + (uint64_t)q * GTAVI_VM_IMPORT_SIZE + 0x14u);
      if (qe > token) {
        *fail = GTAVI_TEX2_F_IMPORT;
        return 0;
      }
    }
    m->tex2_start = start;
    m->tex2_end = end;
    m->tex2_type_hash = gtavi_tex_type_hash(im, index);
    *fail = GTAVI_TEX2_F_NONE;
    return token;
  }
  return 0;
}
