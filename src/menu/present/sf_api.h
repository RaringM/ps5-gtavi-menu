// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The calls the menu draws with. The game's HUD is a Flash movie that the engine plays; its own
// code builds and changes objects in a movie through six functions, and the menu calls the same
// six. Their addresses are handed in (gtavi_sf.fn_*), so tests put a mock engine there.
//
// Everything passed in or out is one 48-byte value. A plain value (a number, a truth value, a
// string) is just its type and payload; the engine copies a string it is given. An object the
// engine hands back is different: it carries GTAVI_SF_MANAGED, holds a reference and is linked into
// a list the movie keeps, until gtavi_sf_release gives it back. Three rules follow:
//   * release every object kept, while the movie still lives. Emptying one instead leaks the
//     reference and leaves the movie's list pointing at memory the menu goes on using;
//   * a value the engine writes into has to be a valid one before the call, because the engine
//     releases a managed value it finds there: the calls below empty it first;
//   * creating reports nothing back. What its register holds afterwards is not a result, so success
//     is an object in the out value.

// What a value holds. The engine keeps kinds in the low bits and tells objects by (type & 0x8c) ==
// 8: 8 a plain object, 9 an array, 10 something on the display list, 11 a function.
enum {
  GTAVI_SF_UNDEFINED = 0,
  GTAVI_SF_BOOL = 2,
  GTAVI_SF_INT = 3,
  GTAVI_SF_UINT = 4,
  GTAVI_SF_NUMBER = 5,  // a double
  GTAVI_SF_STRING = 6,  // a const char*
  GTAVI_SF_OBJECT = 8,
  GTAVI_SF_MANAGED = 0x40,
};

typedef struct {
  uint64_t head0;  // the links of the movie's list; both ~0 while the value is in none
  uint64_t head1;
  uint64_t iface;  // which movie a managed value belongs to, 0 otherwise
  uint32_t type;
  uint32_t flags;
  uint64_t value;  // the payload: the bits of a number, a pointer, or the object to call with
  uint64_t extra;  // a function's second word
} gtavi_sf_value;

_Static_assert(sizeof(gtavi_sf_value) == 48,
               "the engine steps through arguments 48 bytes at a time");

// The six functions as the game's own code calls them. An object is passed by its payload.
typedef bool (*gtavi_sf_find_fn)(void* movie, gtavi_sf_value* out, const char* path);
typedef void (*gtavi_sf_create_fn)(void* movie, gtavi_sf_value* out, const char* cls,
                                   gtavi_sf_value* args, uint32_t argc);
typedef bool (*gtavi_sf_member_fn)(void* movie, uint64_t obj, const char* name, gtavi_sf_value* v);
typedef bool (*gtavi_sf_invoke_fn)(void* movie, uint64_t obj, gtavi_sf_value* result,
                                   const char* method, gtavi_sf_value* args, uint64_t argc);
typedef void (*gtavi_sf_release_fn)(gtavi_sf_value* v, void* payload);

typedef struct {
  uint64_t fn_create;
  uint64_t fn_set;
  uint64_t fn_get;
  uint64_t fn_invoke;
  uint64_t fn_find;
  uint64_t fn_release;
  void* movie;         // the HUD movie (validated by the presenter each tick)
  uint32_t calls;      // engine calls made (telemetry; the presenter budgets per tick)
  uint32_t failures;   // calls that failed
  uint32_t releases;   // managed handles released
  gtavi_sf_value tmp;  // scratch value for set/get (single-threaded use only)
} gtavi_sf;

// Value constructors.
void gtavi_sf_empty(gtavi_sf_value* v);
void gtavi_sf_number(gtavi_sf_value* v, double d);
void gtavi_sf_bool(gtavi_sf_value* v, int b);
void gtavi_sf_string(gtavi_sf_value* v, const char* s);
int gtavi_sf_is_object(const gtavi_sf_value* v);     // object-like: (type & 0x8c) == 8
int gtavi_sf_is_managed(const gtavi_sf_value* v);    // holds an engine reference (type & 0x40)
double gtavi_sf_as_number(const gtavi_sf_value* v);  // number/int/uint -> double, else 0

// Release a managed handle (drop the reference, unlink it) and leave `v` empty; an unmanaged value
// is just emptied. Returns 0, leaving `v` untouched, when a managed value cannot be released
// (no fn_release or no movie): a live reference is never silently emptied.
int gtavi_sf_release(gtavi_sf* sf, gtavi_sf_value* v);

// Calls (each returns nonzero on success). `obj` is an object value (its handle is passed).
int gtavi_sf_find(gtavi_sf* sf, gtavi_sf_value* out, const char* path);
int gtavi_sf_create(gtavi_sf* sf, gtavi_sf_value* out, const char* cls, gtavi_sf_value* args,
                    int argc);
int gtavi_sf_set(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, gtavi_sf_value* v);
int gtavi_sf_get(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, gtavi_sf_value* out);
int gtavi_sf_invoke(gtavi_sf* sf, const gtavi_sf_value* obj, const char* method,
                    gtavi_sf_value* args, int argc);

// Convenience setters through the scratch value.
int gtavi_sf_set_number(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, double d);
int gtavi_sf_set_bool(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, int b);
int gtavi_sf_set_string(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name, const char* s);
// Read a numeric member (e.g. textWidth); returns `fallback` when unavailable.
double gtavi_sf_get_number(gtavi_sf* sf, const gtavi_sf_value* obj, const char* name,
                           double fallback);
// obj.addChild(child) / obj.removeChild(child).
int gtavi_sf_add_child(gtavi_sf* sf, const gtavi_sf_value* parent, gtavi_sf_value* child);
int gtavi_sf_remove_child(gtavi_sf* sf, const gtavi_sf_value* parent, gtavi_sf_value* child);

#ifdef __cplusplus
}
#endif
