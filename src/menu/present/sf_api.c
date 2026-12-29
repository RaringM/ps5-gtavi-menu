// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The engine's six calls for objects in a movie, with the rules for its values (sf_api.h).

#include "sf_api.h"

void gtavi_sf_empty(gtavi_sf_value* v) {
  v->head0 = ~(uint64_t)0;
  v->head1 = ~(uint64_t)0;
  v->iface = 0;
  v->type = GTAVI_SF_UNDEFINED;
  v->flags = 0;
  v->value = 0;
  v->extra = 0;
}

static void scalar(gtavi_sf_value* v, uint32_t type, uint64_t bits) {
  gtavi_sf_empty(v);
  v->type = type;
  v->value = bits;
}

void gtavi_sf_number(gtavi_sf_value* v, double d) {
  union {
    double d;
    uint64_t u;
  } b;
  b.d = d;
  scalar(v, GTAVI_SF_NUMBER, b.u);
}

void gtavi_sf_bool(gtavi_sf_value* v, int b) {
  scalar(v, GTAVI_SF_BOOL, b ? 1u : 0u);
}

void gtavi_sf_string(gtavi_sf_value* v, const char* s) {
  scalar(v, GTAVI_SF_STRING, (uint64_t)(uintptr_t)(s ? s : ""));
}

int gtavi_sf_is_object(const gtavi_sf_value* v) {
  return v && (v->type & 0x8cu) == GTAVI_SF_OBJECT;
}

int gtavi_sf_is_managed(const gtavi_sf_value* v) {
  // The movie destructor can be on another thread. Its last store after unlinking is the type.
  return v && (__atomic_load_n(&v->type, __ATOMIC_ACQUIRE) & GTAVI_SF_MANAGED) != 0;
}

double gtavi_sf_as_number(const gtavi_sf_value* v) {
  union {
    double d;
    uint64_t u;
  } b;
  switch (v->type) {
    case GTAVI_SF_NUMBER:
      b.u = v->value;
      return b.d;
    case GTAVI_SF_INT:
      return (double)(int32_t)(uint32_t)v->value;
    case GTAVI_SF_UINT:
      return (double)(uint32_t)v->value;
    default:
      return 0.0;
  }
}

static int track(gtavi_sf* sf, int ok) {
  sf->calls++;
  if (!ok) {
    sf->failures++;
  }
  return ok;
}

int gtavi_sf_release(gtavi_sf* sf, gtavi_sf_value* v) {
  if (!v) {
    return 0;
  }
  if (gtavi_sf_is_managed(v)) {
    if (!sf->fn_release || !sf->movie) {
      return 0;
    }
    ((gtavi_sf_release_fn)(uintptr_t)sf->fn_release)(v, (void*)(uintptr_t)v->value);
    sf->releases++;
  }
  gtavi_sf_empty(v);
  return 1;
}

int gtavi_sf_find(gtavi_sf* sf, gtavi_sf_value* out, const char* path) {
  if (!sf->fn_find || !sf->movie || !gtavi_sf_release(sf, out)) {
    return 0;
  }
  ((gtavi_sf_find_fn)(uintptr_t)sf->fn_find)(sf->movie, out, path);
  return track(sf, gtavi_sf_is_object(out));
}

int gtavi_sf_create(gtavi_sf* sf, gtavi_sf_value* out, const char* cls, gtavi_sf_value* args,
                    int argc) {
  if (!sf->fn_create || !sf->movie || !gtavi_sf_release(sf, out)) {
    return 0;
  }
  ((gtavi_sf_create_fn)(uintptr_t)sf->fn_create)(sf->movie, out, cls, args, (uint32_t)argc);
  return track(sf, gtavi_sf_is_object(out));
}

int gtavi_sf_set(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, gtavi_sf_value* v) {
  if (!sf->fn_set || !sf->movie || !gtavi_sf_is_object(obj)) {
    return 0;
  }
  return track(sf, ((gtavi_sf_member_fn)(uintptr_t)sf->fn_set)(sf->movie, obj->value, name, v));
}

int gtavi_sf_get(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, gtavi_sf_value* out) {
  if (!sf->fn_get || !sf->movie || !gtavi_sf_is_object(obj) || !gtavi_sf_release(sf, out)) {
    return 0;
  }
  return track(sf, ((gtavi_sf_member_fn)(uintptr_t)sf->fn_get)(sf->movie, obj->value, name, out));
}

int gtavi_sf_invoke(gtavi_sf* sf, const gtavi_sf_value* obj, const char* method,
                    gtavi_sf_value* args, int argc) {
  if (!sf->fn_invoke || !sf->movie || !gtavi_sf_is_object(obj)) {
    return 0;
  }
  return track(sf, ((gtavi_sf_invoke_fn)(uintptr_t)sf->fn_invoke)(sf->movie, obj->value, 0, method,
                                                                  args, (uint64_t)argc));
}

__attribute__((noinline)) int gtavi_sf_set_number(gtavi_sf* sf, const gtavi_sf_value* obj,
                                                  const char* name, double d) {
  gtavi_sf_number(&sf->tmp, d);
  return gtavi_sf_set(sf, obj, name, &sf->tmp);
}

int gtavi_sf_set_bool(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, int b) {
  gtavi_sf_bool(&sf->tmp, b);
  return gtavi_sf_set(sf, obj, name, &sf->tmp);
}

int gtavi_sf_set_string(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, const char* s) {
  gtavi_sf_string(&sf->tmp, s);
  return gtavi_sf_set(sf, obj, name, &sf->tmp);
}

double gtavi_sf_get_number(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name,
                           double fallback) {
  double r = fallback;
  if (gtavi_sf_get(sf, obj, name, &sf->tmp)) {
    const uint32_t t = sf->tmp.type & 0x3fu;
    if (t == GTAVI_SF_NUMBER || t == GTAVI_SF_INT || t == GTAVI_SF_UINT) {
      r = gtavi_sf_as_number(&sf->tmp);
    }
  }
  gtavi_sf_release(sf, &sf->tmp);  // a managed result must not linger in the scratch value
  return r;
}

int gtavi_sf_add_child(gtavi_sf* sf, const gtavi_sf_value* parent, gtavi_sf_value* child) {
  return gtavi_sf_invoke(sf, parent, "addChild", child, 1);
}

int gtavi_sf_remove_child(gtavi_sf* sf, const gtavi_sf_value* parent, gtavi_sf_value* child) {
  return gtavi_sf_invoke(sf, parent, "removeChild", child, 1);
}
