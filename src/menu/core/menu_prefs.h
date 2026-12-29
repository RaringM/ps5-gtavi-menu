// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "generated/menu_settings_tables.h"
#include "menu/core/blob_linkage.h"
#include "menu/core/menu_setting.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// What outlives a game session: settings, favourites, saved places, builds, loadouts and outfits.
// One block of plain data in the worker's memory (gtavi_worker_mem.prefs). The loader fills it from
// the files before the first tick, the worker is its only writer during play and bumps `seq` after
// a change, and the daemon then reads it from the game and writes the files (gtavi_prefs_sync
// below). The worker never touches a file.

#define GTAVI_PREFS_MAGIC 0x46505647u  // "GVPF"
// The version of the block.
#define GTAVI_PREFS_VERSION 5u
// The version of the text the files hold. Files of version 1 up to this one are read. A new key,
// section or id does not raise it.
#define GTAVI_PREFS_FILE_VERSION 7u
// A line's bytes, its terminator included: a longer line is skipped and counted. The longest line
// written is an outfit of 32 items, about 720 bytes.
#define GTAVI_PREFS_LINE_MAX 1024
#define GTAVI_PREFS_LOCATIONS 32
// The number as text, so a message cannot state another limit than the store has.
#define GTAVI_PREFS_XSTR(x) #x
#define GTAVI_PREFS_STR(x) GTAVI_PREFS_XSTR(x)
#define GTAVI_PREFS_LOCATIONS_TEXT GTAVI_PREFS_STR(GTAVI_PREFS_LOCATIONS)
#define GTAVI_PREFS_FAVORITES 64
// A record (a saved place, build...) can have a name: its text and where it came from. In the file
// the name is a line of its own under the record's.
#define GTAVI_PREFS_NAME_MAX 32  // text bytes including the NUL (UTF-8, no control characters)
// What a name belongs to.
#define GTAVI_PREFS_KIND_NONE 0u
#define GTAVI_PREFS_KIND_LOCATION 1u  // gtavi_saved_location (the "location" line)
#define GTAVI_PREFS_KIND_VEHICLE 2u   // gtavi_saved_build (the "vehicle" line)
#define GTAVI_PREFS_KIND_OUTFIT 3u    // gtavi_saved_outfit (the "outfit" line)
#define GTAVI_PREFS_KIND_LOADOUT 4u   // gtavi_saved_loadout (the "loadout" line)
#define GTAVI_PREFS_KIND_COUNT 5u
// Where a name came from, and so what its hash is the key of.
#define GTAVI_PREFS_SRC_NONE 0u    // no source (text only, or unnamed)
#define GTAVI_PREFS_SRC_PLACE 1u   // a Places catalog entry (hash = its label hash / entry id)
#define GTAVI_PREFS_SRC_STREET 2u  // the game's street name at a spot (hash = street label hash)
#define GTAVI_PREFS_SRC_ZONE 3u    // a zone name (hash = zone label hash)
#define GTAVI_PREFS_SRC_LABEL 4u   // any game text label, e.g. a model's name (hash = label hash)
#define GTAVI_PREFS_SRC_USER 5u    // typed or edited by the player (hash 0)
#define GTAVI_PREFS_SRC_COUNT 6u

typedef struct {
  uint32_t kind;                    // GTAVI_PREFS_KIND_* of the record (0 = unnamed)
  uint32_t source;                  // GTAVI_PREFS_SRC_*
  uint32_t hash;                    // the source's key (0 = none): resolve again if text is ""
  char text[GTAVI_PREFS_NAME_MAX];  // resolved text, "" = none (show the hash or a number)
} gtavi_prefs_name;
#define GTAVI_PREFS_SETTINGS 256
// Pinned catalog entries (menu_favorites.h). The favourite id GTAVI_PREFS_ENTRY_BIT | k names slot
// k of entry_catalog / entry_id, so pinned rows and pinned entries share one ordered list. An entry
// of a daemon catalog has a 64-bit id: GTAVI_PREFS_ENTRY_DCAT is then set in entry_catalog, and
// entry_hi holds the high word.
#define GTAVI_PREFS_ENTRY_FAVORITES 32
#define GTAVI_PREFS_ENTRY_BIT 0x80000000u
#define GTAVI_PREFS_ENTRY_DCAT 0x80000000u  // in entry_catalog (= GTAVI_FAV_CAT_DCAT)
// Saved vehicle builds (mod_shop_pages_builds.h): the model, a palette colour per paint zone, and
// the part of every slot as (category hash, part token). Only a complete reading of a car is
// stored.
#define GTAVI_PREFS_BUILDS 8
// The most parts of one build (as many as the worker lists slots, GTAVI_VPARTS_MAX_SLOTS), and the
// store all builds share. A build that does not fit is refused whole.
#define GTAVI_PREFS_BUILD_PARTS 320
#define GTAVI_PREFS_BUILD_POOL 1400
#define GTAVI_PREFS_PAINT_NONE (-1)  // the zone's colour was not saved: apply leaves it
#define GTAVI_PREFS_PAINT_MAX 1023   // the page checks the live palette before using one
#define GTAVI_PREFS_TOKEN_EMPTY 0u         // nothing fitted in the slot (written "none")
#define GTAVI_PREFS_TOKEN_BAD 0xffffffffu  // the worker's failed-readback value: never stored
// Recent entries of the catalogs (menu_catalog.h) as (page_id, entry id) pairs: the catalog used
// last first, each list most recent first.
#define GTAVI_PREFS_RECENT 128  // = GTAVI_CATALOG_RECENT_TOTAL
// Allow room for a full block plus lines kept from a newer file. Only the loader and daemon
// need this buffer.
#define GTAVI_PREFS_TEXT_MAX 131072

// Settings are {id, value} pairs in one table. Each owner has an id range, checks its own values
// when restoring them and replaces only its range. Loading a setting never runs an action.
//   0x9100..0x91ff  appearance (settings_pages_appearance.h)
//   0x9200..0x92ff  vehicle spawn options (GTAVI_PREFS_SPAWN_*)
//   0x9300..0x93ff  movement (GTAVI_PREFS_NOCLIP_SPEED) and People's Keep Up
//   0x9400..0x94ff  catalog Browse By choices (menu_catalog.h, GTAVI_CATALOG_VIEW_SETTING_FIRST)
//   0x9500..0x95ff  menu input and language (UI: controller keyboard layout, display language)
//   0x9600..0x96ff  weapons
//   0x960000..0x96ffff  Keep Features On (settings_pages_keep.h)
//   other ids       kept and written back unchanged
// generated/menu_settings_tables.h defines each table setting's GTAVI_PREFS_<KEY> id
// alongside the row that uses it.
#define GTAVI_PREFS_APPEARANCE_FIRST 0x9100u
#define GTAVI_PREFS_APPEARANCE_LAST 0x91ffu
#define GTAVI_PREFS_VEHICLE_FIRST 0x9200u
#define GTAVI_PREFS_VEHICLE_LAST 0x92ffu
#define GTAVI_PREFS_UI_INPUT_FIRST 0x9500u
#define GTAVI_PREFS_UI_INPUT_LAST 0x95ffu
#define GTAVI_PREFS_WEAPONS_FIRST 0x9600u
#define GTAVI_PREFS_WEAPONS_LAST 0x96ffu
// The pairs behind the file's [features] section (settings_pages_keep.h): "enabled" is the first
// id, and a row's line is the first id plus the row's id.
#define GTAVI_PREFS_FEATURES_FIRST 0x960000u
#define GTAVI_PREFS_FEATURES_ROW_MAX 0xffffu

typedef struct {
  float x, y, z;          // world position (game units)
  float heading;          // radians, as GET_ENTITY_HEADING reports it; no trip uses it
  gtavi_prefs_name name;  // kind LOCATION, or 0 = unnamed
} gtavi_saved_location;

// Exclusive map bounds. New saves must also fit after the file's %.3f / %.1f rounding.
#define GTAVI_PREFS_XY_LIMIT 32768.0
#define GTAVI_PREFS_Z_LIMIT 2700.0
#define GTAVI_PREFS_HEADING_LIMIT 1000.0
static inline int gtavi_prefs_location_fits(float x, float y, float z, float heading) {
  return x > -GTAVI_PREFS_XY_LIMIT + 0.0005 && x < GTAVI_PREFS_XY_LIMIT - 0.0005 &&
         y > -GTAVI_PREFS_XY_LIMIT + 0.0005 && y < GTAVI_PREFS_XY_LIMIT - 0.0005 &&
         z > -GTAVI_PREFS_Z_LIMIT + 0.0005 && z < GTAVI_PREFS_Z_LIMIT - 0.0005 &&
         heading > -GTAVI_PREFS_HEADING_LIMIT + 0.05 && heading < GTAVI_PREFS_HEADING_LIMIT - 0.05;
}

typedef gtavi_setting gtavi_prefs_setting;  // nonzero id, unique in the table

typedef struct {
  uint64_t model;       // the vehicle model (64-bit on this build), nonzero
  int32_t paint[2];     // palette index per zone (primary, secondary), GTAVI_PREFS_PAINT_NONE
  uint32_t part_count;  // <= GTAVI_PREFS_BUILD_PARTS
  // Its parts are part_count entries of the shared store from part_first (pool_cat: the slot's
  // category hash, unique in the build; pool_token: its part, or GTAVI_PREFS_TOKEN_EMPTY). Use the
  // gtavi_prefs_build_* functions below, never an index.
  uint32_t part_first;
  gtavi_prefs_name name;  // kind VEHICLE, or 0 = unnamed
  // How many slots the car had when only part_count of them were saved ("64 of 90 slots
  // saved"), else 0: this menu saves a car whole or not at all.
  uint32_t slot_total;
} gtavi_saved_build;
#define GTAVI_PREFS_SLOTS_MAX 1024u  // a sane bound for slot_total
// Added to slot_total when some of the build's lines could not be read, so parts may be missing.
// Such a build is listed, renamed and deleted like any other, and never put on a car.
#define GTAVI_PREFS_SLOTS_UNREAD GTAVI_PREFS_SLOTS_MAX
static inline int gtavi_prefs_build_incomplete(const gtavi_saved_build* b) {
  return (b->slot_total & GTAVI_PREFS_SLOTS_UNREAD) != 0;
}
static inline uint32_t gtavi_prefs_build_slots(const gtavi_saved_build* b) {
  return b->slot_total & ~GTAVI_PREFS_SLOTS_UNREAD;
}

// Saved weapon loadouts: the weapons one story character had with them, by spec hash.
#define GTAVI_PREFS_LOADOUTS 8
#define GTAVI_PREFS_LOADOUT_WEAPONS 16
typedef struct {
  uint32_t character;                          // GTAVI_CHAR_LUCIA (1) or GTAVI_CHAR_JASON (2)
  uint32_t hand;                               // the spec that was in their hands, 0 = none
  uint32_t count;                              // 1 to GTAVI_PREFS_LOADOUT_WEAPONS
  uint32_t spec[GTAVI_PREFS_LOADOUT_WEAPONS];  // nonzero and distinct, in saved order
  gtavi_prefs_name name;                       // kind LOADOUT or unnamed
} gtavi_saved_loadout;

// Saved outfits: the {item, state} pairs one story character wore.
#define GTAVI_PREFS_OUTFITS 8
#define GTAVI_PREFS_OUTFIT_ITEMS 32
typedef struct {
  uint32_t character;                        // GTAVI_CHAR_LUCIA (1) or GTAVI_CHAR_JASON (2)
  uint32_t count;                            // 1..GTAVI_PREFS_OUTFIT_ITEMS
  uint32_t item[GTAVI_PREFS_OUTFIT_ITEMS];   // nonzero and distinct, in captured order
  uint32_t state[GTAVI_PREFS_OUTFIT_ITEMS];  // each item's state
  gtavi_prefs_name name;                     // kind OUTFIT or unnamed
} gtavi_saved_outfit;

typedef struct {
  uint32_t magic;    // GTAVI_PREFS_MAGIC once filled, by the loader or the worker's first change
  uint32_t version;  // GTAVI_PREFS_VERSION
  uint32_t seq;      // bumped by the worker after every change; 0 = as loaded
  uint32_t location_count;
  gtavi_saved_location locations[GTAVI_PREFS_LOCATIONS];
  uint32_t favorite_count;  // the favourites' item ids
  uint32_t favorites[GTAVI_PREFS_FAVORITES];
  uint32_t setting_count;  // settings (ids unique and nonzero)
  gtavi_prefs_setting settings[GTAVI_PREFS_SETTINGS];
  uint32_t entry_catalog[GTAVI_PREFS_ENTRY_FAVORITES];  // the pinned entries' catalog page_id
  uint32_t entry_id[GTAVI_PREFS_ENTRY_FAVORITES];       // and entry id, by slot
  uint32_t build_count;                                 // saved vehicle builds, in order
  gtavi_saved_build builds[GTAVI_PREFS_BUILDS];
  uint32_t pool_cat[GTAVI_PREFS_BUILD_POOL];    // the builds' parts (each build's slice); a slice
  uint32_t pool_token[GTAVI_PREFS_BUILD_POOL];  // left by a deleted build is reclaimed on a write
  uint32_t recent_count;                        // the catalogs' Recent entries, in order
  uint32_t recent_catalog[GTAVI_PREFS_RECENT];  // page_id, nonzero
  uint32_t recent_id[GTAVI_PREFS_RECENT];       // entry id
  uint32_t loadout_count;                       // saved weapon loadouts, in order
  gtavi_saved_loadout loadouts[GTAVI_PREFS_LOADOUTS];
  uint32_t entry_hi[GTAVI_PREFS_ENTRY_FAVORITES];  // the high word of a pinned entry's id
                                                   // (GTAVI_PREFS_ENTRY_DCAT)
  uint32_t outfit_count;                           // saved outfits, in order
  gtavi_saved_outfit outfits[GTAVI_PREFS_OUTFITS];
} gtavi_prefs;

// An empty, valid block.
void gtavi_prefs_init(gtavi_prefs* p);

// Whether a block read back from the game is well formed: counts in range, coordinates finite and
// on the map, every record valid, every name terminated. The daemon writes nothing otherwise.
int gtavi_prefs_valid(const gtavi_prefs* p);
int gtavi_prefs_build_valid(const gtavi_prefs* p, const gtavi_saved_build* b);
int gtavi_prefs_loadout_valid(const gtavi_saved_loadout* l);
int gtavi_prefs_outfit_valid(const gtavi_saved_outfit* o);
// A build's parts, k from 0 to part_count - 1; out of range reads 0. Inline because the worker does
// not link menu_prefs.c.
static inline int gtavi_prefs_build_slice_ok(const gtavi_saved_build* b) {
  return b->part_count <= GTAVI_PREFS_BUILD_PARTS && b->part_first <= GTAVI_PREFS_BUILD_POOL &&
         b->part_count <= GTAVI_PREFS_BUILD_POOL - b->part_first;
}
static inline uint32_t gtavi_prefs_build_cat(const gtavi_prefs* p, const gtavi_saved_build* b,
                                             uint32_t k) {
  return (k < b->part_count && gtavi_prefs_build_slice_ok(b)) ? p->pool_cat[b->part_first + k] : 0u;
}
static inline uint32_t gtavi_prefs_build_token(const gtavi_prefs* p, const gtavi_saved_build* b,
                                               uint32_t k) {
  return (k < b->part_count && gtavi_prefs_build_slice_ok(b)) ? p->pool_token[b->part_first + k]
                                                              : 0u;
}
// The parts of all builds but `build` (-1 = of all).
static inline uint32_t gtavi_prefs_build_parts_used(const gtavi_prefs* p, int32_t build) {
  uint32_t n = 0;
  for (uint32_t i = 0; i < p->build_count && i < GTAVI_PREFS_BUILDS; ++i) {
    n += (int32_t)i == build ? 0u : p->builds[i].part_count;
  }
  return n;
}
// How many parts `build` can hold if written now (-1 = a new build).
static inline uint32_t gtavi_prefs_build_parts_room(const gtavi_prefs* p, int32_t build) {
  const uint32_t used = gtavi_prefs_build_parts_used(p, build);
  const uint32_t room = used < GTAVI_PREFS_BUILD_POOL ? GTAVI_PREFS_BUILD_POOL - used : 0u;
  return room < GTAVI_PREFS_BUILD_PARTS ? room : GTAVI_PREFS_BUILD_PARTS;
}
// Move the slices of every build but `skip` to the front of the store, in store order, and return
// where the free room starts. Store order matters: each slice moves only towards the front, so
// copying forwards is safe even when the source and destination overlap.
static inline uint32_t gtavi_prefs_pool_pack(gtavi_prefs* p, int32_t skip) {
  uint32_t at = 0;
  uint32_t done = 0;  // bit i: build i placed
  for (;;) {
    int32_t next = -1;  // the unplaced slice that starts lowest
    for (uint32_t i = 0; i < p->build_count && i < GTAVI_PREFS_BUILDS; ++i) {
      if ((int32_t)i != skip && !(done >> i & 1u) && p->builds[i].part_count &&
          (next < 0 || p->builds[i].part_first < p->builds[next].part_first)) {
        next = (int32_t)i;
      }
    }
    if (next < 0) {
      return at;
    }
    gtavi_saved_build* b = &p->builds[next];
    for (uint32_t k = 0; k < b->part_count; ++k) {
      p->pool_cat[at + k] = p->pool_cat[b->part_first + k];
      p->pool_token[at + k] = p->pool_token[b->part_first + k];
    }
    b->part_first = at;
    at += b->part_count;
    done |= 1u << next;
  }
}
// Replace the parts of `build` by n (category, token) pairs: 1, or 0 with nothing changed when they
// do not fit. Packing moves other builds' slices, so the inputs must be outside the pool.
static inline int gtavi_prefs_build_set_parts(gtavi_prefs* p, int32_t build, const uint32_t* cats,
                                              const uint32_t* tokens, uint32_t n) {
  if (!p || build < 0 || (uint32_t)build >= GTAVI_PREFS_BUILDS || n > GTAVI_PREFS_BUILD_PARTS ||
      (n && (!cats || !tokens)) || n > gtavi_prefs_build_parts_room(p, build)) {
    return 0;
  }
  const uint32_t at = gtavi_prefs_pool_pack(p, build);
  gtavi_saved_build* b = &p->builds[build];
  for (uint32_t k = 0; k < n; ++k) {
    p->pool_cat[at + k] = cats[k];
    p->pool_token[at + k] = tokens[k];
  }
  b->part_first = n ? at : 0;
  b->part_count = n;
  return 1;
}

// The text the files hold (edit while the game is closed). Section names below identify the
// records. The four list files omit section headers. prefs.ini and state.ini keep them.
//   version = 7                           above every section
//   [settings]                            a section, up to the next one; it may appear again
//   0x<setting id> = <value>              or the name and word from menu_prefs_words.h
//   [features]                            what Keep Features On keeps
//   enabled = <value>                     the setting GTAVI_PREFS_FEATURES_FIRST
//   0x<row id> = <value>                  the setting GTAVI_PREFS_FEATURES_FIRST + the row's id
//   favorite = 0x<id>                     [favorites], in list order; also
//   favorite = entry 0x<catalog> 0x<entry> and favorite = dcat 0x<page> 0x<16 hex>
//   recent = 0x<catalog> 0x<entry>        [recent]
//   location = <x> <y> <z> <heading>      [places]
//   name = <kind> <source> 0x<hash> [text] optional, directly after the record it names
//                                         kind = location | vehicle | outfit | loadout
//                                         source = none | place | street | zone | label | user
//   vehicle = 0x<model, 16 hex> <paint 1> <paint 2>   [builds] (paint -1 = not saved)
//   part = 0x<category> 0x<token> | none  one per slot after the vehicle and its optional name
//   slots = 1024                          if parts may be missing (GTAVI_PREFS_SLOTS_UNREAD)
//   slots = <count>                       if the original slot count exceeds the parts saved
//   loadout = <lucia|jason> 0x<hand> 0x<spec> ...     [loadouts]
//   outfit = <lucia|jason> 0x<item>:0x<state> ...     [outfits]
//   <record>   ; a note                   ignored from the ";", except on a "name" line
// A line that starts with "#" or ";" is a comment. A byte-order mark and CR LF are accepted.
//
// Reading is wider than writing: a record key works in every known section and outside any, and
// "setting = 0x<id> <value>" is read like the line in [settings]. Lines of an unknown
// section are not read. An unknown or malformed line, or one past a capacity, is skipped and
// counted. A malformed part line drops its whole build, so that a build with a part missing never
// looks complete; when only a line's key cannot be told, the build stays, marked incomplete
// (gtavi_prefs_build_incomplete).
//
// format returns the length written without the NUL, or -1 when `cap` is too small.
int gtavi_prefs_format(const gtavi_prefs* p, char* out, size_t cap);

// The same, keeping what the previous text `old` holds that this build does not know, so a newer
// menu's data survives a rewrite: a record with an unknown key (and the "name", "part" and "slots"
// lines under it) stays in its section after this build's lines, a setting whose word is unknown
// too, and an unknown section is kept whole at the end. Damaged lines of known keys and other
// comments are not kept. A group that does not fit in `cap` is left out whole and its lines counted
// in *dropped; the daemon then does not replace the file. *carried (may be NULL) counts the lines
// kept.
int gtavi_prefs_format_preserving(const gtavi_prefs* p, const char* old, size_t old_len, char* out,
                                  size_t cap, int* carried, int* dropped);

// Where the writer gets the note for a setting's line and for a menu row's: NULL for an id with no
// name. Only the daemon links the names, and sets these once at start.
typedef const char* (*gtavi_prefs_note_fn)(uint32_t id);
void gtavi_prefs_use_notes(gtavi_prefs_note_fn setting, gtavi_prefs_note_fn row);
// Whether a row Keep Features On keeps is a toggle, written on and off instead of a number.
typedef int (*gtavi_prefs_toggle_fn)(uint32_t row);
void gtavi_prefs_use_toggles(gtavi_prefs_toggle_fn toggle);

// The text of one file (GTAVI_PREFS_FILE_*; GTAVI_PREFS_FILE_COUNT = everything in one text). `old`
// (may be NULL) is the text to keep unknown groups from, and `own` says what it is:
enum {
  GTAVI_PREFS_OLD_OWN = 1,      // this file's previous text
  GTAVI_PREFS_OLD_OWN_STAY = 2  // OWN for a split file: misplaced groups stay where they are
};
int gtavi_prefs_format_file(const gtavi_prefs* p, int file, const char* old, size_t old_len,
                            int own, char* out, size_t cap, int* carried, int* dropped);

typedef struct {
  int applied;  // entries taken
  int skipped;  // malformed or unknown lines, and entries past the capacity
  // The first skipped line, 1-based (0 = none), and its key as printable ASCII. For a build dropped
  // whole, the line that dropped it.
  int first_bad_line;
  char first_bad_key[32];
  // The file declares a version above GTAVI_PREFS_FILE_VERSION. What parses is loaded, but the file
  // must not be replaced.
  int newer;
  // The highest version the file declares (0 = none that reads as a number).
  int version;
  // Of the skipped lines, those a rewrite keeps (unknown keys and sections) and those it does not.
  int unknown;
  int damaged;
  // Of `damaged`: lines refused for lack of room, and a repeated catalog favourite.
  int conflict;
  // Of `unknown`: known settings with a word this build does not read, and the first of them as
  // "name = word". A newer menu's word and a typing error look the same, so the load report names
  // it.
  int unread;
  char first_unread[48];
  // The first line of a split file that belongs to another file, even when its value is malformed.
  int misplaced_line;  // 1-based, zero if none
  int misplaced_owner;
  int misplaced_setting;
  // The build whose parts the text ends in, from 1 (0 = none): in a text cut short more may follow.
  int last_build;
} gtavi_prefs_report;
void gtavi_prefs_parse(gtavi_prefs* p, const char* text, size_t len, gtavi_prefs_report* rep);
// The same into a block that holds what earlier files gave: a setting read again takes the later
// value and a list grows. `rep` is this text's alone.
void gtavi_prefs_parse_more(gtavi_prefs* p, const char* text, size_t len, gtavi_prefs_report* rep);
// The same for file `file` of the split layout: a line that belongs to another file is skipped and
// counted unknown, since GTAVI_PREFS_OLD_OWN_STAY keeps it.
void gtavi_prefs_parse_own(gtavi_prefs* p, int file, const char* text, size_t len,
                           gtavi_prefs_report* rep);
// The lines a rewrite would lose: the damaged ones, and every line of a build dropped whole.
// Returns how many were written to `out`, one a line; *lost (may be NULL) counts those that did not
// fit. The daemon keeps them in <stem>.rejected.ini.
int gtavi_prefs_rejected_own(const char* text, size_t len, int file, char* out, size_t cap,
                             int* lost);
// The files that make up the block, in the order they are read.
enum {
  GTAVI_PREFS_FILE_PREFS,
  GTAVI_PREFS_FILE_STATE,
  GTAVI_PREFS_FILE_PLACES,
  GTAVI_PREFS_FILE_BUILDS,
  GTAVI_PREFS_FILE_LOADOUTS,
  GTAVI_PREFS_FILE_OUTFITS,
  GTAVI_PREFS_FILE_COUNT
};
// Each file's name without ".ini": "prefs", "state", "places", ...
extern const char* const gtavi_prefs_file_stems[GTAVI_PREFS_FILE_COUNT];

// The notes gtavi_prefs_use_notes sets (menu_prefs_names.c). Only in the daemon.
const char* gtavi_prefs_setting_note(uint32_t id);
const char* gtavi_prefs_row_note(uint32_t id);
int gtavi_prefs_row_is_toggle(uint32_t id);

// How the daemon's last attempt to write the block ended (gtavi_worker_mem.prefs_sync_word, written
// only by the daemon). A failure can follow the writing of other files.
#define GTAVI_PREFS_SYNC_NONE 0u      // nothing attempted yet for this instance
#define GTAVI_PREFS_SYNC_OK 1u        // the file holds the block's seq
#define GTAVI_PREFS_SYNC_CAPACITY 2u  // refused: the block plus the newer records do not fit
#define GTAVI_PREFS_SYNC_IO 3u        // the read, write, flush, close or rename failed (retried)
#define GTAVI_PREFS_SYNC_INVALID 4u   // the block read from the game failed validation
#define GTAVI_PREFS_SYNC_NEWER 5u     // refused: the file is of a newer version of the grammar
// Changes to files held for this session could not be saved (gtavi_worker_mem.prefs_held).
#define GTAVI_PREFS_SYNC_HELD 6u
// The status word: seq in the high half, state in the low.
#define GTAVI_PREFS_SYNC_WORD(seq, state) (((uint64_t)(seq) << 32) | (uint64_t)(state))

// When the daemon writes the block: once a new `seq` has been stable for GTAVI_PREFS_SETTLE_MS, so
// a burst of edits writes once. An I/O failure is retried after GTAVI_PREFS_RETRY_MS; a block that
// does not fit or is not valid only when `seq` changes again.
typedef struct {
  uint64_t instance;     // pid of the game process this state follows (0 = none)
  uint32_t written_seq;  // last seq persisted (or loaded) for this instance
  uint32_t seen_seq;     // the last seq seen
  uint64_t seen_ms;      // when seen_seq was first seen
  uint32_t writes;       // successful saves, each of which can write several files
  uint32_t refused_seq;  // a seq refused without retry (0 = none)
  uint64_t retry_ms;     // no new attempt before this time (I/O failure back-off)
  uint32_t failures;     // failed attempts for this instance
  uint32_t state;        // GTAVI_PREFS_SYNC_* of the last attempt
  uint32_t state_seq;    // the seq that attempt was for
} gtavi_prefs_sync;

#define GTAVI_PREFS_SETTLE_MS 1500u
#define GTAVI_PREFS_RETRY_MS 2000u

// Start following a process whose block was loaded with seq 0.
void gtavi_prefs_sync_begin(gtavi_prefs_sync* s, uint64_t instance, uint64_t now_ms);
// One reading of the block's seq: 1 when the caller should read, check and write the block now, and
// then report the outcome below.
int gtavi_prefs_sync_step(gtavi_prefs_sync* s, uint64_t instance, uint32_t seq, uint64_t now_ms);
void gtavi_prefs_sync_written(gtavi_prefs_sync* s, uint32_t seq);
// A failed attempt (state = one of GTAVI_PREFS_SYNC_CAPACITY to _HELD).
void gtavi_prefs_sync_failed(gtavi_prefs_sync* s, uint32_t seq, uint32_t state, uint64_t now_ms);

// Replace the settings of [first, last] by `in` (n pairs; ids outside the range are skipped),
// keeping the others in order. Returns the pairs stored, or -1 with nothing changed when they do
// not fit.
static inline int gtavi_prefs_settings_replace(gtavi_prefs* p, uint32_t first, uint32_t last,
                                               const gtavi_prefs_setting* in, int n) {
  uint32_t kept = 0;
  const uint32_t count =
      p->setting_count > GTAVI_PREFS_SETTINGS ? GTAVI_PREFS_SETTINGS : p->setting_count;
  if (n < 0 || (n && !in)) {
    return -1;
  }
  if ((uint32_t)n > GTAVI_PREFS_SETTINGS - count) {
    int room = GTAVI_PREFS_SETTINGS - count;
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t id = p->settings[i].id;
      room += id >= first && id <= last;
    }
    if (n > room) {
      return -1;
    }
  }
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t id = p->settings[i].id;
    if (id < first || id > last) {
      p->settings[kept++] = p->settings[i];
    }
  }
  int stored = 0;
  for (int i = 0; i < n; ++i) {
    const uint32_t id = in[i].id;
    int dup = id == 0 || id < first || id > last;
    for (uint32_t k = 0; !dup && k < kept; ++k) {
      dup = p->settings[k].id == id;
    }
    if (!dup) {
      p->settings[kept].id = id;
      p->settings[kept].value = in[i].value;
      kept++;
      stored++;
    }
  }
  p->setting_count = kept;
  return stored;
}

// Copy a name's text: at most GTAVI_PREFS_NAME_MAX - 1 bytes, control characters become spaces,
// outer spaces go, and a cut never splits a UTF-8 character. Returns the length. Inline because the
// worker names its saves with it.
static inline GTAVI_OUTLINE int gtavi_prefs_name_copy(char dst[GTAVI_PREFS_NAME_MAX],
                                                      const char* src) {
  int n = 0;
  while (src && (*src == ' ' || *src == '\t')) {
    ++src;
  }
  for (; src && src[n] && n < GTAVI_PREFS_NAME_MAX - 1; ++n) {
    const unsigned char c = (unsigned char)src[n];
    dst[n] = (char)((c < 0x20 || c == 0x7f) ? ' ' : c);
  }
  if (src && src[n]) {
    while (n > 0 && ((unsigned char)src[n] & 0xc0) == 0x80) {
      --n;  // cut inside a multi-byte character: drop its leading bytes too
    }
  }
  while (n > 0 && dst[n - 1] == ' ') {
    --n;
  }
  for (int i = n; i < GTAVI_PREFS_NAME_MAX; ++i) {
    dst[i] = 0;
  }
  return n;
}

#ifdef __cplusplus
}
#endif
