// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The preferences block and its text files: the operations on the block, reading the files, and (in
// menu_prefs_write.h, included below) writing them. A file can come from an older or newer menu or
// be edited by hand, so nothing that is not understood is dropped silently.

#include "menu_prefs.h"

#include "generated/menu_prefs_words.h"

#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void gtavi_prefs_init(gtavi_prefs* p) {
  memset(p, 0, sizeof(*p));
  p->magic = GTAVI_PREFS_MAGIC;
  p->version = GTAVI_PREFS_VERSION;
}

static int finite_in(float v, float limit) {
  return v == v && v > -limit && v < limit;  // v == v rejects NaN
}

static int location_valid(const gtavi_saved_location* l) {
  return finite_in(l->x, GTAVI_PREFS_XY_LIMIT) && finite_in(l->y, GTAVI_PREFS_XY_LIMIT) &&
         finite_in(l->z, GTAVI_PREFS_Z_LIMIT) && finite_in(l->heading, GTAVI_PREFS_HEADING_LIMIT);
}

static const char* const k_kind_words[GTAVI_PREFS_KIND_COUNT] = {"none", "location", "vehicle",
                                                                 "outfit", "loadout"};
static const char* const k_loadout_chars[3] = {0, "lucia", "jason"};
static const char* const k_source_words[GTAVI_PREFS_SRC_COUNT] = {"none", "place", "street",
                                                                  "zone", "label", "user"};

// A name's text is terminated inside its buffer and has no control characters (it becomes part of
// one file line).
static int text_valid(const char* n) {
  for (int i = 0; i < GTAVI_PREFS_NAME_MAX; ++i) {
    const unsigned char c = (unsigned char)n[i];
    if (c == 0) {
      return 1;
    }
    if (c < 0x20 || c == 0x7f) {
      return 0;
    }
  }
  return 0;
}

// A name: unnamed (all zero), or of `kind` with a known source, clean text, and text or a hash.
static int name_valid(const gtavi_prefs_name* n, uint32_t kind) {
  if (n->kind == GTAVI_PREFS_KIND_NONE) {
    return n->source == 0 && n->hash == 0 && n->text[0] == 0;
  }
  return n->kind == kind && n->source < GTAVI_PREFS_SRC_COUNT && text_valid(n->text) &&
         (n->text[0] || n->hash);
}

int gtavi_prefs_build_valid(const gtavi_prefs* p, const gtavi_saved_build* b) {
  if (!p || !b || b->model == 0 || !gtavi_prefs_build_slice_ok(b) ||
      !name_valid(&b->name, GTAVI_PREFS_KIND_VEHICLE) ||
      b->slot_total >= 2 * GTAVI_PREFS_SLOTS_UNREAD ||
      (gtavi_prefs_build_slots(b) && gtavi_prefs_build_slots(b) <= b->part_count)) {
    return 0;
  }
  for (int z = 0; z < 2; ++z) {
    if (b->paint[z] < GTAVI_PREFS_PAINT_NONE || b->paint[z] > GTAVI_PREFS_PAINT_MAX) {
      return 0;
    }
  }
  const uint32_t* cat = &p->pool_cat[b->part_first];
  const uint32_t* tok = &p->pool_token[b->part_first];
  for (uint32_t i = 0; i < b->part_count; ++i) {
    if (cat[i] == 0 || tok[i] == GTAVI_PREFS_TOKEN_BAD) {
      return 0;
    }
    for (uint32_t k = 0; k < i; ++k) {
      if (cat[k] == cat[i]) {
        return 0;
      }
    }
  }
  return 1;
}

int gtavi_prefs_loadout_valid(const gtavi_saved_loadout* l) {
  if (!l || (l->character != 1u && l->character != 2u) || l->count == 0 ||
      l->count > GTAVI_PREFS_LOADOUT_WEAPONS || !name_valid(&l->name, GTAVI_PREFS_KIND_LOADOUT)) {
    return 0;
  }
  for (uint32_t i = 0; i < l->count; ++i) {
    if (l->spec[i] == 0) {
      return 0;
    }
    for (uint32_t k = 0; k < i; ++k) {
      if (l->spec[k] == l->spec[i]) {
        return 0;
      }
    }
  }
  return 1;
}

int gtavi_prefs_outfit_valid(const gtavi_saved_outfit* o) {
  if (!o || (o->character != 1u && o->character != 2u) || o->count == 0 ||
      o->count > GTAVI_PREFS_OUTFIT_ITEMS || !name_valid(&o->name, GTAVI_PREFS_KIND_OUTFIT)) {
    return 0;
  }
  for (uint32_t i = 0; i < o->count; ++i) {
    if (o->item[i] == 0) {
      return 0;
    }
    for (uint32_t k = 0; k < i; ++k) {
      if (o->item[k] == o->item[i]) {
        return 0;
      }
    }
  }
  return 1;
}

// Two builds' parts never share entries of the store.
static int builds_disjoint(const gtavi_prefs* p) {
  for (uint32_t i = 0; i < p->build_count; ++i) {
    const gtavi_saved_build* a = &p->builds[i];
    for (uint32_t j = 0; a->part_count && j < i; ++j) {
      const gtavi_saved_build* b = &p->builds[j];
      if (b->part_count && a->part_first < b->part_first + b->part_count &&
          b->part_first < a->part_first + a->part_count) {
        return 0;
      }
    }
  }
  return 1;
}

int gtavi_prefs_valid(const gtavi_prefs* p) {
  if (!p || p->magic != GTAVI_PREFS_MAGIC || p->version != GTAVI_PREFS_VERSION ||
      p->location_count > GTAVI_PREFS_LOCATIONS || p->favorite_count > GTAVI_PREFS_FAVORITES ||
      p->setting_count > GTAVI_PREFS_SETTINGS || p->build_count > GTAVI_PREFS_BUILDS ||
      p->recent_count > GTAVI_PREFS_RECENT || p->loadout_count > GTAVI_PREFS_LOADOUTS ||
      p->outfit_count > GTAVI_PREFS_OUTFITS) {
    return 0;
  }
  for (uint32_t i = 0; i < p->loadout_count; ++i) {
    if (!gtavi_prefs_loadout_valid(&p->loadouts[i])) {
      return 0;
    }
  }
  for (uint32_t i = 0; i < p->outfit_count; ++i) {
    if (!gtavi_prefs_outfit_valid(&p->outfits[i])) {
      return 0;
    }
  }
  for (uint32_t i = 0; i < p->recent_count; ++i) {
    if (p->recent_catalog[i] == 0) {
      return 0;
    }
  }
  for (uint32_t i = 0; i < p->build_count; ++i) {
    if (!gtavi_prefs_build_valid(p, &p->builds[i])) {
      return 0;
    }
  }
  if (!builds_disjoint(p)) {
    return 0;
  }
  for (uint32_t i = 0; i < p->setting_count; ++i) {
    if (p->settings[i].id == 0) {
      return 0;
    }
    for (uint32_t k = 0; k < i; ++k) {
      if (p->settings[k].id == p->settings[i].id) {
        return 0;
      }
    }
  }
  for (uint32_t i = 0; i < p->location_count; ++i) {
    if (!location_valid(&p->locations[i]) ||
        !name_valid(&p->locations[i].name, GTAVI_PREFS_KIND_LOCATION)) {
      return 0;
    }
  }
  for (uint32_t i = 0; i < p->favorite_count; ++i) {
    const uint32_t id = p->favorites[i];
    if ((id & GTAVI_PREFS_ENTRY_BIT) &&
        ((id & ~GTAVI_PREFS_ENTRY_BIT) >= GTAVI_PREFS_ENTRY_FAVORITES ||
         p->entry_catalog[id & ~GTAVI_PREFS_ENTRY_BIT] == 0)) {
      return 0;  // a pinned entry must name a filled slot
    }
  }
  return 1;
}

// The file's sections in the order they are written. SEC_NONE is the lines above the first header,
// SEC_UNKNOWN a header this build does not know.
enum {
  SEC_NONE = 0,
  SEC_SETTINGS,
  SEC_FEATURES,
  SEC_FAVORITES,
  SEC_RECENT,
  SEC_PLACES,
  SEC_BUILDS,
  SEC_LOADOUTS,
  SEC_OUTFITS,
  SEC_STATE,
  SEC_UNKNOWN
};
// Not a section: where old_next puts another file's line in a split layout (OLD_STAYED).
#define SEC_STAYED (SEC_UNKNOWN + 1)
static const char* const k_section_names[SEC_UNKNOWN] = {
    "",       "settings", "features", "favorites", "recent",
    "places", "builds",   "loadouts", "outfits",   "state"};

// "[name]" in [a, a + n), already trimmed, as a SEC_* value; SEC_UNKNOWN for any other name or
// shape.
static int section_of(const char* a, size_t n) {
  if (n < 2 || a[n - 1] != ']') {
    return SEC_UNKNOWN;
  }
  for (int i = SEC_SETTINGS; i < SEC_UNKNOWN; ++i) {
    if (strlen(k_section_names[i]) == n - 2 && strncmp(k_section_names[i], a + 1, n - 2) == 0) {
      return i;
    }
  }
  return SEC_UNKNOWN;
}

static int is_blank(char c) {
  return c == ' ' || c == '\t';
}

static int key_is(const char* k, size_t n, const char* word) {
  return strlen(word) == n && strncmp(word, k, n) == 0;
}

// In [settings], names and words from menu_prefs_words.h compare without case,
// as menu-theme.ini's do, so a line moves between the two files as it is.
static int same_word(const char* a, size_t n, const char* word) {
  size_t i = 0;
  for (; i < n && word[i]; ++i) {
    const char c = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] - 'A' + 'a') : a[i];
    if (c != word[i]) {
      return 0;
    }
  }
  return i == n && !word[i];
}

#define PREFS_N(a) (sizeof(a) / sizeof((a)[0]))

// The setting `name` (n bytes) names, as its own name or an alias; *times is what the alias's value
// is multiplied by (1 for a name). NULL for a name this build does not know.
static const gtavi_prefs_key* key_named(const char* name, size_t n, int* times) {
  *times = 1;
  for (size_t i = 0; i < PREFS_N(k_prefs_keys); ++i) {
    if (same_word(name, n, k_prefs_keys[i].key)) {
      return &k_prefs_keys[i];
    }
  }
  for (size_t i = 0; i < PREFS_N(k_prefs_key_aliases); ++i) {
    if (same_word(name, n, k_prefs_key_aliases[i].name)) {
      *times = k_prefs_key_aliases[i].times;
      return &k_prefs_keys[k_prefs_key_aliases[i].key];
    }
  }
  return 0;
}

// The value a word gives setting `k`: one of its words, a word alias, or for on/off also true and
// false, yes and no. 0 when it is none of them.
static int word_value(const gtavi_prefs_key* k, const char* w, size_t n, int32_t* out) {
  for (int i = 0; i < k->words_n; ++i) {
    if (same_word(w, n, k->words[i].word)) {
      *out = k->words[i].value;
      return 1;
    }
  }
  for (size_t i = 0; i < PREFS_N(k_prefs_word_aliases); ++i) {
    if (&k_prefs_keys[k_prefs_word_aliases[i].key] == k &&
        same_word(w, n, k_prefs_word_aliases[i].word)) {
      *out = k_prefs_word_aliases[i].value;
      return 1;
    }
  }
  if (k->kind == GTAVI_PREFS_KEY_ONOFF) {
    const int on = same_word(w, n, "true") || same_word(w, n, "yes");
    if (on || same_word(w, n, "false") || same_word(w, n, "no")) {
      *out = on;
      return 1;
    }
  }
  return 0;
}

// "#rrggbb" into *rgb.
static int parse_rgb(const char* w, size_t n, int32_t* rgb) {
  int32_t v = 0;
  for (size_t i = 1; n == 7 && w[0] == '#' && i < 7; ++i) {
    const char c = w[i];
    const int d = c >= '0' && c <= '9'   ? c - '0'
                  : c >= 'a' && c <= 'f' ? c - 'a' + 10
                  : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                         : -1;
    if (d < 0) {
      return 0;
    }
    v = v << 4 | d;
  }
  *rgb = v;
  return n == 7 && w[0] == '#';
}

// A number: a decimal integer, or with an alias that multiplies a decimal fraction ("1.10" read
// as 110). Rounded, and clamped by the caller.
static int parse_number(const char* w, size_t n, int times, long* out) {
  char buf[24];
  if (n == 0 || n >= sizeof(buf)) {
    return 0;
  }
  memcpy(buf, w, n);
  buf[n] = 0;
  char* end = 0;
  if (times == 1) {
    *out = strtol(buf, &end, 10);
    return end == buf + n && (buf[0] == '-' || (buf[0] >= '0' && buf[0] <= '9'));
  }
  const double d = strtod(buf, &end) * times;
  if (end != buf + n || !(buf[0] == '-' || buf[0] == '.' || (buf[0] >= '0' && buf[0] <= '9')) ||
      d != d || d < -2.0e9 || d > 2.0e9) {
    return 0;
  }
  *out = (long)(d < 0 ? d - 0.5 : d + 0.5);
  return 1;
}

// Setting `k`'s value text [v, v + n) as this build reads it into *out: a word, a colour, or a
// number clamped into the range. 0 when it is none of these: a later menu's word, kept as it is.
static int named_value(const gtavi_prefs_key* k, int times, const char* v, size_t n, int32_t* out) {
  if (k->kind == GTAVI_PREFS_KEY_RGB || (k->kind == GTAVI_PREFS_KEY_ACCENT && n && v[0] == '#')) {
    return parse_rgb(v, n, out);
  }
  long number;
  if (word_value(k, v, n, out)) {
    return 1;
  }
  if (!parse_number(v, n, times, &number)) {
    return 0;
  }
  *out = number < k->lo ? k->lo : number > k->hi ? k->hi : (int32_t)number;
  return 1;
}

static int32_t setting_or(const gtavi_prefs* p, uint32_t id, int32_t none) {
  for (uint32_t k = 0; k < p->setting_count && k < GTAVI_PREFS_SETTINGS; ++k) {
    if (p->settings[k].id == id) {
      return p->settings[k].value;
    }
  }
  return none;
}

static int feature_pair(uint32_t id) {
  return id >= GTAVI_PREFS_FEATURES_FIRST &&
         id <= GTAVI_PREFS_FEATURES_FIRST + GTAVI_PREFS_FEATURES_ROW_MAX;
}

static gtavi_prefs_note_fn s_setting_note;
static gtavi_prefs_note_fn s_row_note;

static gtavi_prefs_toggle_fn s_toggle;

void gtavi_prefs_use_notes(gtavi_prefs_note_fn setting, gtavi_prefs_note_fn row) {
  s_setting_note = setting;
  s_row_note = row;
}

void gtavi_prefs_use_toggles(gtavi_prefs_toggle_fn toggle) {
  s_toggle = toggle;
}

// A UTF-8 byte-order mark at the start of a file is not part of its first line.
static size_t bom_length(const char* text, size_t len) {
  return (len >= 3 && memcmp(text, "\xef\xbb\xbf", 3) == 0) ? 3 : 0;
}

// The next line of [*s, end) that is not blank, trimmed into [*a, *b). Returns 0 at the end.
static int next_line(const char** s, const char* end, const char** a, const char** b) {
  while (*s < end) {
    const char* nl = memchr(*s, '\n', (size_t)(end - *s));
    const char* x = *s;
    const char* y = nl ? nl : end;
    *s = nl ? nl + 1 : end;
    while (x < y && is_blank(*x)) {
      ++x;
    }
    while (y > x && (is_blank(y[-1]) || y[-1] == '\r')) {
      --y;
    }
    if (x != y) {
      *a = x;
      *b = y;
      return 1;
    }
  }
  return 0;
}

static int file_holds(int file, int section);

// The file that holds `section` (SEC_SETTINGS to SEC_STATE).
static int section_file(int section) {
  for (int file = 0; file < GTAVI_PREFS_FILE_COUNT; ++file) {
    if (file_holds(file, section)) {
      return file;
    }
  }
  return -1;
}

// The file (GTAVI_PREFS_FILE_*) that a record's key belongs to wherever it sits (`key`, klen bytes,
// the text before "="); -1 for any other key.
static int record_owner(const char* key, size_t klen) {
  static const struct {
    const char* key;
    int file;
  } k_owners[] = {
      {"location", GTAVI_PREFS_FILE_PLACES},  {"vehicle", GTAVI_PREFS_FILE_BUILDS},
      {"loadout", GTAVI_PREFS_FILE_LOADOUTS}, {"outfit", GTAVI_PREFS_FILE_OUTFITS},
      {"favorite", GTAVI_PREFS_FILE_PREFS},   {"setting", GTAVI_PREFS_FILE_PREFS},
      {"recent", GTAVI_PREFS_FILE_STATE},
  };
  for (size_t i = 0; i < sizeof(k_owners) / sizeof(k_owners[0]); ++i) {
    if (key_is(key, klen, k_owners[i].key)) {
      return k_owners[i].file;
    }
  }
  return -1;
}

// The file (GTAVI_PREFS_FILE_*) a line belongs to when that is another one than `stay`; -1 when it
// is `stay`'s own.
// - A record belongs to its key's file, in whatever section it sits, as the parser reads it there.
// - Its "name", "part" and "slots" lines belong to the record's file (*parent: the file of the
//   record just above, -1 for none, carried from line to line).
// - Any other line belongs to its section's file.
//
// With split files (stay >= 0) such lines are skipped when read and kept when rewritten. A combined
// file (stay < 0) owns all records.
static int foreign(int stay, int section, const char* key, size_t klen, int* parent) {
  int owner = record_owner(key, klen);
  if (owner >= 0) {
    *parent = owner;
  } else if (key_is(key, klen, "name") || key_is(key, klen, "part") || key_is(key, klen, "slots")) {
    owner = *parent;
  } else {
    *parent = -1;
  }
  if (stay < 0 || section == SEC_UNKNOWN || key_is(key, klen, "version")) {
    return -1;  // the version is the file's own, in whatever section it sits: a newer one is seen
  }
  if (owner < 0 && section != SEC_NONE && !file_holds(stay, section)) {
    owner = section_file(section);
  }
  return owner >= 0 && owner != stay ? owner : -1;
}

// What a rewrite does with a line of the previous file. It reads the line as the parser does, so
// what is kept is exactly what this build did not read.
enum {
  OLD_DROP = 0,  // a comment, a record of the block, a damaged line or a child with no parent
  OLD_UNKNOWN,   // a record whose key this build does not know: starts a kept group
  OLD_WORD,      // a setting's known name with a word this build does not read: kept the same way
  OLD_CHILD,     // "name", "part" or "slots": kept under the unknown record right above it
  OLD_SECTION,   // the header of a section this build does not know
  OLD_OPAQUE,    // a line of such a section
  OLD_STAYED     // split layout: another file's line, kept where it is (foreign)
};

static int old_line(const char* a, const char* b, int* section, int* parent, int stay) {
  static const char* const records[] = {"version", "location", "favorite", "setting",
                                        "vehicle", "recent",   "loadout",  "outfit"};
  const size_t len = (size_t)(b - a);
  const int opaque = *section == SEC_UNKNOWN;
  if (*a == '#' || *a == ';' ||
      (len >= GTAVI_PREFS_LINE_MAX && (stay < 0 || opaque || *a == '['))) {
    return opaque ? OLD_OPAQUE : OLD_DROP;
  }
  const char* eq = memchr(a, '=', len);
  const char* k_end = eq;
  while (k_end && k_end > a && is_blank(k_end[-1])) {
    --k_end;
  }
  const size_t klen = eq ? (size_t)(k_end - a) : 0;
  const char* e = b;
  const char* note = memchr(a, ';', len);
  if (note && !(eq && key_is(a, klen, "name"))) {
    e = note;
    while (e > a && is_blank(e[-1])) {
      --e;
    }
    eq = eq && eq < e ? eq : 0;
  }
  if (*a == '[') {
    *section = section_of(a, (size_t)(e - a));
    *parent = -1;
    return *section == SEC_UNKNOWN ? OLD_SECTION : OLD_DROP;
  }
  if (opaque) {
    return OLD_OPAQUE;
  }
  if (foreign(stay, *section, a, klen, parent) >= 0) {
    return OLD_STAYED;  // another file's line, left where it is
  }
  if (!eq || len >= GTAVI_PREFS_LINE_MAX) {
    return OLD_DROP;
  }
  if (key_is(a, klen, "name") || key_is(a, klen, "part") || key_is(a, klen, "slots")) {
    return OLD_CHILD;
  }
  for (size_t i = 0; i < sizeof(records) / sizeof(records[0]); ++i) {
    if (key_is(a, klen, records[i])) {
      return OLD_DROP;
    }
  }
  // An id key, a setting's name with a value it can have, or the switch of [features]: a pair the
  // block holds, or a damaged one. A name this build does not know comes from a newer menu and is
  // kept. So is a value it does not know for a name it does: a newer word, or a typo (OLD_WORD).
  int times;
  const gtavi_prefs_key* k =
      *section == SEC_SETTINGS && !(*a >= '0' && *a <= '9') ? key_named(a, klen, &times) : 0;
  if (k) {
    const char* v = eq + 1;
    while (v < e && is_blank(*v)) {
      ++v;
    }
    int32_t value;
    return named_value(k, times, v, (size_t)(e - v), &value) ? OLD_DROP : OLD_WORD;
  }
  if ((*section == SEC_SETTINGS || *section == SEC_FEATURES) &&
      ((*a >= '0' && *a <= '9') || (*section == SEC_FEATURES && key_is(a, klen, "enabled")))) {
    return OLD_DROP;
  }
  return OLD_UNKNOWN;
}

// The lines of a previous file that a rewrite keeps, in order. A group is an unknown record with
// the child lines right below it, or an unknown section from its header to the next header.
typedef struct {
  const char* s;
  const char* end;
  int section;
  int group;   // inside an unknown record's group
  int word;    // the line last returned is an OLD_WORD
  int stay;    // the file the text is, in a split layout (foreign), or -1 for combined text
  int parent;  // the file of the record just above (see foreign)
} old_walk;

static void old_begin(old_walk* w, const char* text, size_t len, int stay) {
  w->s = text + bom_length(text, len);
  w->end = text + len;
  w->section = SEC_NONE;
  w->group = 0;
  w->word = 0;
  w->stay = stay;
  w->parent = -1;
}

// Whether the trimmed line [a, b) is a "name", "part" or "slots" line: one of a record's own.
static int is_child(const char* a, const char* b) {
  const char* eq = memchr(a, '=', (size_t)(b - a));
  const char* k = eq;
  while (k && k > a && is_blank(k[-1])) {
    --k;
  }
  const size_t n = k ? (size_t)(k - a) : 0;
  return key_is(a, n, "name") || key_is(a, n, "part") || key_is(a, n, "slots");
}

// The next kept line, trimmed into [*a, *b). *where is the section it is kept in: SEC_UNKNOWN for
// the lines of an unknown section, SEC_STAYED for another file's line kept where it is (w->section
// is then the section it sits in). *first is 1 on the line that starts a group.
static int old_next(old_walk* w, const char** a, const char** b, int* where, int* first) {
  while (next_line(&w->s, w->end, a, b)) {
    const int comment = **a == '#' || **a == ';';
    const int stayed = w->group == OLD_STAYED;
    const int kind = old_line(*a, *b, &w->section, &w->parent, w->stay);
    w->word = kind == OLD_WORD;
    if (kind == OLD_SECTION || kind == OLD_OPAQUE) {
      w->group = 0;
      *where = SEC_UNKNOWN;
      *first = kind == OLD_SECTION;
      return 1;
    }
    if (kind == OLD_STAYED) {
      // A record and the lines that belong to it are one group; a line of a section is its own.
      *where = SEC_STAYED;
      *first = !(stayed && is_child(*a, *b));
      w->group = OLD_STAYED;
      return 1;
    }
    if (kind == OLD_UNKNOWN || kind == OLD_WORD || (kind == OLD_CHILD && w->group)) {
      w->group = 1;
      *where = w->section;
      *first = kind != OLD_CHILD;
      return 1;
    }
    if (!comment) {
      w->group = 0;  // a comment between a record and its child lines does not part them
    }
  }
  return 0;
}

#include "menu_prefs_write.h"

static int file_holds(int file, int section) {
  switch (file) {
    case GTAVI_PREFS_FILE_PREFS:
      return section == SEC_SETTINGS || section == SEC_FEATURES || section == SEC_FAVORITES;
    case GTAVI_PREFS_FILE_STATE:
      return section == SEC_RECENT || section == SEC_STATE;
    case GTAVI_PREFS_FILE_PLACES:
      return section == SEC_PLACES;
    case GTAVI_PREFS_FILE_BUILDS:
      return section == SEC_BUILDS;
    case GTAVI_PREFS_FILE_LOADOUTS:
      return section == SEC_LOADOUTS;
    case GTAVI_PREFS_FILE_OUTFITS:
      return section == SEC_OUTFITS;
    default:
      return 1;
  }
}

// The whole text of `file` (GTAVI_PREFS_FILE_COUNT: every section in one). `plain` is the length of
// the block's own text, 0 when not known yet: kept groups are taken only while the rest of the
// block still fits after them. `own`: GTAVI_PREFS_OLD_* (menu_prefs.h).
static int write_text(const gtavi_prefs* p, int file, const char* old, size_t old_len, int own,
                      char* out, size_t cap, size_t plain, int* carried, int* dropped) {
  writer w;
  memset(&w, 0, sizeof(w));
  w.out = out;
  w.cap = cap;
  w.old = old;
  w.old_len = old_len;
  w.block_left = plain;
  w.heads = file <= GTAVI_PREFS_FILE_STATE || file >= GTAVI_PREFS_FILE_COUNT;
  w.stay = own == GTAVI_PREFS_OLD_OWN_STAY ? file : -1;
  w.failed = !p || !out || cap == 0 || file < 0 || file > GTAVI_PREFS_FILE_COUNT;
  if (!w.failed) {
    put(&w, "%sversion = %u\n", k_file_heads[file], GTAVI_PREFS_FILE_VERSION);
  }
  w.block_left -= w.block_left < w.n ? w.block_left : w.n;
  put_kept(&w, SEC_NONE);
  for (int section = SEC_SETTINGS; section < SEC_UNKNOWN; ++section) {
    if (!file_holds(file, section)) {
      continue;
    }
    const size_t from = w.n;
    put_block(&w, p, section);
    w.block_left -= w.block_left < w.n - from ? w.block_left : w.n - from;
    put_kept(&w, section);
  }
  for (int section = SEC_SETTINGS; section < SEC_UNKNOWN; ++section) {
    if (!file_holds(file, section)) {
      put_kept(&w, section);  // a section pasted from another file: its newer lines stay here
    }
  }
  put_stayed(&w);
  w.section = SEC_UNKNOWN;
  w.marked = 0;
  put_kept(&w, SEC_UNKNOWN);
  if (carried) {
    *carried = w.kept;
  }
  if (dropped) {
    *dropped = w.lost;
  }
  return w.failed ? -1 : (int)w.n;
}

int gtavi_prefs_format_file(const gtavi_prefs* p, int file, const char* old, size_t old_len,
                            int own, char* out, size_t cap, int* carried, int* dropped) {
  const int plain = write_text(p, file, 0, 0, 1, out, cap, 0, 0, 0);
  if (plain < 0 || !old) {
    if (carried) {
      *carried = 0;
    }
    if (dropped) {
      *dropped = 0;
    }
    return plain;
  }
  return write_text(p, file, old, old_len, own, out, cap, (size_t)plain, carried, dropped);
}

int gtavi_prefs_format(const gtavi_prefs* p, char* out, size_t cap) {
  return gtavi_prefs_format_file(p, GTAVI_PREFS_FILE_COUNT, 0, 0, 1, out, cap, 0, 0);
}

int gtavi_prefs_format_preserving(const gtavi_prefs* p, const char* old, size_t old_len, char* out,
                                  size_t cap, int* carried, int* dropped) {
  return gtavi_prefs_format_file(p, GTAVI_PREFS_FILE_COUNT, old, old_len, 1, out, cap, carried,
                                 dropped);
}

// A foreign section may contain future keys. Only a known record or a setting holds the file.
// Use the preservation walk so even a malformed or overlong value has a source and line.
static void misplaced(const old_walk* it, const char* text, const char* a, const char* b,
                      gtavi_prefs_report* r) {
  const char* eq = memchr(a, '=', (size_t)(b - a));
  if (!eq) {
    return;
  }
  while (eq > a && is_blank(eq[-1])) {
    --eq;
  }
  const size_t n = (size_t)(eq - a);
  int times;
  const int setting =
      key_is(a, n, "setting") ||
      (it->parent < 0 &&
       ((it->section == SEC_SETTINGS && key_named(a, n, &times)) ||
        (it->section == SEC_FEATURES && key_is(a, n, "enabled")) ||
        ((it->section == SEC_SETTINGS || it->section == SEC_FEATURES) && *a >= '0' && *a <= '9')));
  if (!setting && it->parent < 0) {
    return;
  }
  r->misplaced_setting = setting;
  r->misplaced_owner = setting ? GTAVI_PREFS_FILE_PREFS : it->parent;
  r->misplaced_line = 1;
  while (text < a) {
    r->misplaced_line += *text++ == '\n';
  }
}

// How many lines a rewrite keeps; r->unread and r->first_unread get the OLD_WORD lines among them.
static int kept_lines(const char* text, size_t len, int stay, gtavi_prefs_report* r) {
  old_walk it;
  old_begin(&it, text, len, stay);
  const char *a, *b;
  int where, first, n = 0;
  while (old_next(&it, &a, &b, &where, &first)) {
    n += *a != '#' && *a != ';';
    if (where == SEC_STAYED && first && !r->misplaced_line) {
      misplaced(&it, text, a, b, r);
    }
    if (it.word && r->unread++ == 0) {
      const char* note = memchr(a, ';', (size_t)(b - a));
      b = note ? note : b;
      while (b > a && is_blank(b[-1])) {
        --b;
      }
      size_t k = 0;
      for (; a < b && k < sizeof(r->first_unread) - 1; ++a) {
        r->first_unread[k++] = (*a >= 0x20 && *a < 0x7f) ? *a : '?';
      }
      r->first_unread[k] = 0;
    }
  }
  return n;
}

static int word_index(const char* const* words, uint32_t n, const char* w, size_t len) {
  for (uint32_t i = 0; i < n; ++i) {
    if (strlen(words[i]) == len && strncmp(words[i], w, len) == 0) {
      return (int)i;
    }
  }
  return -1;
}

// "name = <kind> <source> 0x<hash> [text]" into *out (expecting `kind`); 1 when it is well formed.
static int parse_name(const char* value, uint32_t kind, gtavi_prefs_name* out) {
  const char* cur = value;
  int idx[2];
  const char* const* words[2] = {k_kind_words, k_source_words};
  const uint32_t counts[2] = {GTAVI_PREFS_KIND_COUNT, GTAVI_PREFS_SRC_COUNT};
  for (int f = 0; f < 2; ++f) {
    while (*cur == ' ' || *cur == '\t') {
      ++cur;
    }
    const char* w = cur;
    while (*cur && *cur != ' ' && *cur != '\t') {
      ++cur;
    }
    idx[f] = word_index(words[f], counts[f], w, (size_t)(cur - w));
    if (idx[f] < 0) {
      return 0;
    }
  }
  char* end = 0;
  const unsigned long hash = strtoul(cur, &end, 16);
  if (end == cur || (*end && *end != ' ' && *end != '\t') || hash > 0xffffffffu) {
    return 0;
  }
  const char* text = end;
  while (*text == ' ' || *text == '\t') {
    ++text;
  }
  gtavi_prefs_name n;
  memset(&n, 0, sizeof(n));
  n.kind = (uint32_t)idx[0];
  n.source = (uint32_t)idx[1];
  n.hash = (uint32_t)hash;
  if (n.kind != kind || strlen(text) >= sizeof(n.text) ||
      gtavi_prefs_name_copy(n.text, text) != (int)strlen(text) || strcmp(n.text, text) != 0 ||
      (!n.text[0] && !n.hash)) {
    return 0;  // another kind's name, too long, not clean, or empty
  }
  *out = n;
  return 1;
}

// Parse state carried from line to line.
//  - named: the name a following "name" line fills, with its kind (NULL = none). Set by an accepted
//    record line, cleared by every other line, so a name never lands on the wrong record.
//  - build: the saved build that following "part" lines belong to (-1 = none, BUILD_DROPPED = one
//    a damaged part line removed, whose remaining part lines are skipped). Set by an accepted
//    "vehicle" line, kept across its name and part lines, cleared by every other line.
//  - open: the build whose parts list is not known to be over (-1 = none), so a line that is not
//    understood may be one of its parts (part_lost). Closed by the next build, a section, and in a
//    split file by its slot count, which is written after its parts.
//  - noted: the note above kept lines (KEPT_NOTE) came since the last line that is no comment.
//  - build_lines: lines the current build took (its vehicle, name and parts), recounted as skipped
//    when it is dropped.
//  - section: where the line is (SEC_*). An id key is read only in [settings] and [features]; the
//    lines of a section this build does not know are not read at all.
//  - stay: the split file being read, whose lines of other files are skipped (foreign); -1 for
//    none.
//  - parent: the file of the record just above (foreign).
//  - full: the record just above was refused for want of room, so its own lines are conflicts too.
#define BUILD_DROPPED (-2)
typedef struct {
  gtavi_prefs_name* named;
  uint32_t named_kind;
  int build;
  int open;
  int noted;
  int build_lines;
  int section;
  int stay;
  int parent;
  int full;
} parse_state;

// One {id, value} pair into the table: 0 for an id of 0 or past 32 bits, a value past 32 bits or a
// full table. A repeated id takes the later value, so a line pasted at the end of the file wins.
static int store_setting(gtavi_prefs* p, unsigned long id, long v) {
  if (id == 0 || id > 0xffffffffu || v < INT32_MIN || v > INT32_MAX) {
    return 0;
  }
  for (uint32_t k = 0; k < p->setting_count; ++k) {
    if (p->settings[k].id == id) {
      p->settings[k].value = (int32_t)v;
      return 1;
    }
  }
  if (p->setting_count >= GTAVI_PREFS_SETTINGS) {
    return 0;
  }
  p->settings[p->setting_count].id = (uint32_t)id;
  p->settings[p->setting_count].value = (int32_t)v;
  p->setting_count++;
  return 1;
}

// "<name> = <value>" in [settings]: 1 when stored, 0 when the table is full, -1 for a name or a
// value this build does not know (kept by a rewrite: a later menu's setting, or a later word for
// one this build has, which an older build must not destroy).
static int store_named(gtavi_prefs* p, const parse_state* st, const char* name, size_t name_n,
                       const char* v, size_t n) {
  int times;
  const gtavi_prefs_key* k = key_named(name, name_n, &times);
  int32_t value;
  if (!k || !named_value(k, times, v, n, &value)) {
    return -1;
  }
  if (st->stay >= 0 &&
      (k->kind == GTAVI_PREFS_KEY_RGB || (k->kind == GTAVI_PREFS_KEY_ACCENT && v[0] == '#'))) {
    const uint32_t missing =
        (pair_at(p, p->setting_count, k->id) < 0) + (pair_at(p, p->setting_count, k->extra_id) < 0);
    if (p->setting_count + missing > GTAVI_PREFS_SETTINGS) {
      return 0;
    }
  }
  if (k->kind == GTAVI_PREFS_KEY_RGB) {
    return store_setting(p, k->id, value) &&
           store_setting(p, k->extra_id, setting_or(p, k->extra_id, 0) | 1 << k->extra);
  }
  if (k->kind == GTAVI_PREFS_KEY_ACCENT && v[0] == '#') {
    return store_setting(p, k->id, k->extra) && store_setting(p, k->extra_id, value);
  }
  return store_setting(p, k->id, value);
}

// A kept feature's value in [features]: on and off (and true, false, yes, no) or a number.
static int feature_value(const char* v, size_t n, long* out) {
  const int on = same_word(v, n, "on") || same_word(v, n, "true") || same_word(v, n, "yes");
  if (on || same_word(v, n, "off") || same_word(v, n, "false") || same_word(v, n, "no")) {
    *out = on;
    return 1;
  }
  char buf[24];
  if (n == 0 || n >= sizeof(buf) || !(v[0] == '-' || v[0] == '+' || (v[0] >= '0' && v[0] <= '9'))) {
    return 0;
  }
  memcpy(buf, v, n);
  buf[n] = 0;
  char* end = 0;
  *out = strtol(buf, &end, 0);
  return end == buf + n;
}

// "part = 0x<category> 0x<token> | none" into the current build (the newest: its slice is the
// end of the store); 0 when malformed, a repeated slot, over the per-build cap or the store full.
static int parse_part(gtavi_prefs* p, gtavi_saved_build* b, const char* value) {
  char* end = 0;
  const unsigned long cat = strtoul(value, &end, 16);
  if (end == value || cat == 0 || cat > 0xffffffffu) {
    return 0;
  }
  const char* cur = end;
  while (*cur == ' ' || *cur == '\t') {
    ++cur;
  }
  unsigned long token = GTAVI_PREFS_TOKEN_EMPTY;
  if (strncmp(cur, "none", 4) == 0) {
    end = (char*)cur + 4;
  } else {
    token = strtoul(cur, &end, 16);
    if (end == cur || token == GTAVI_PREFS_TOKEN_EMPTY || token >= GTAVI_PREFS_TOKEN_BAD) {
      return 0;  // "none" is the only spelling of empty; the failed-readback value never loads
    }
  }
  while (*end == ' ' || *end == '\t') {
    ++end;
  }
  if (*end || b->part_count >= GTAVI_PREFS_BUILD_PARTS ||
      b->part_first + b->part_count >= GTAVI_PREFS_BUILD_POOL) {
    return 0;
  }
  for (uint32_t k = 0; k < b->part_count; ++k) {
    if (p->pool_cat[b->part_first + k] == cat) {
      return 0;  // one choice per slot
    }
  }
  p->pool_cat[b->part_first + b->part_count] = (uint32_t)cat;
  p->pool_token[b->part_first + b->part_count] = (uint32_t)token;
  b->part_count++;
  return 1;
}

// One line [s, e): "key = value" with optional spaces; '#' or ';' starts a comment line.
// strtoul/strtoull skip any white space, accept a sign and saturate on overflow: a number token
// here starts with a digit after spaces or tabs and is at most "0x" and 16 digits, so none of that
// can turn a malformed line into a valid key.
static int prefs_unsigned_token(const char* start, const char* end) {
  while (start < end && (*start == ' ' || *start == '\t')) {
    ++start;
  }
  return start < end && *start >= '0' && *start <= '9' && end - start <= 18;
}

static char* skip_blanks(char* s) {
  return s + strspn(s, " \t");
}

// The four saved records' values, each into `out` with no name: 1 when every token read and the
// record is valid.

// The character a value starts with, 0 for none, and *cur behind the word and its blanks.
static uint32_t read_character(char** cur) {
  *cur = skip_blanks(*cur);
  for (uint32_t c = 1; c <= 2u; ++c) {
    const size_t w = strlen(k_loadout_chars[c]);
    if (strncmp(*cur, k_loadout_chars[c], w) == 0 && ((*cur)[w] == ' ' || (*cur)[w] == '\t')) {
      *cur = skip_blanks(*cur + w);
      return c;
    }
  }
  return 0;
}

// "<lucia|jason> 0x<hand> 0x<spec> ..."
static int parse_loadout_value(char* value, gtavi_saved_loadout* out) {
  char* cur = value;
  char* end = 0;
  gtavi_saved_loadout l;
  memset(&l, 0, sizeof(l));
  l.character = read_character(&cur);
  const unsigned long hand = strtoul(cur, &end, 16);
  int ok = l.character && end != cur && hand <= 0xffffffffu;
  l.hand = (uint32_t)hand;
  cur = end;
  while (ok && *cur) {
    const unsigned long spec = strtoul(cur, &end, 16);
    ok = end != cur && spec <= 0xffffffffu && l.count < GTAVI_PREFS_LOADOUT_WEAPONS;
    if (ok) {
      l.spec[l.count++] = (uint32_t)spec;
    }
    cur = end;
    while (ok && (*cur == ' ' || *cur == '\t')) {
      ++cur;
    }
  }
  *out = l;
  return ok && gtavi_prefs_loadout_valid(out);
}

// "<x> <y> <z> <heading>"
static int parse_location_value(char* value, gtavi_saved_location* out) {
  memset(out, 0, sizeof(*out));
  float* const f[4] = {&out->x, &out->y, &out->z, &out->heading};
  char* cur = value;
  for (int i = 0; i < 4; ++i) {
    char* end = 0;
    *f[i] = strtof(cur, &end);
    if (end == cur) {
      return 0;
    }
    cur = end;
  }
  cur = skip_blanks(cur);
  return !*cur && location_valid(out);
}

// "0x<model> <paint> <paint>"
static int parse_vehicle_value(char* value, gtavi_saved_build* out) {
  memset(out, 0, sizeof(*out));
  char* cur = 0;
  out->model = strtoull(value, &cur, 16);
  if (cur == value || out->model == 0) {
    return 0;
  }
  for (int z = 0; z < 2; ++z) {
    char* end = 0;
    const long paint = strtol(cur, &end, 10);
    if (end == cur || paint < GTAVI_PREFS_PAINT_NONE || paint > GTAVI_PREFS_PAINT_MAX) {
      return 0;
    }
    out->paint[z] = (int32_t)paint;
    cur = end;
  }
  cur = skip_blanks(cur);
  return !*cur;
}

// "<lucia|jason> 0x<item>:0x<state> ...": nothing between the parts of a pair, blanks between
// pairs. Anything else refuses the whole line, never a shorter outfit.
static int parse_outfit_value(char* value, gtavi_saved_outfit* out) {
  char* cur = value;
  char* end = 0;
  gtavi_saved_outfit o;
  memset(&o, 0, sizeof(o));
  o.character = read_character(&cur);
  int ok = o.character != 0;
  while (ok && *cur) {
    const unsigned long item = strtoul(cur, &end, 16);
    ok = end != cur && prefs_unsigned_token(cur, end) && item <= 0xffffffffu && *end == ':' &&
         o.count < GTAVI_PREFS_OUTFIT_ITEMS;
    cur = end + 1;
    const unsigned long state = ok ? strtoul(cur, &end, 16) : 0;
    ok = ok && end != cur && *cur != ' ' && *cur != '\t' && prefs_unsigned_token(cur, end) &&
         state <= 0xffffffffu && (*end == 0 || *end == ' ' || *end == '\t');
    if (ok) {
      o.item[o.count] = (uint32_t)item;
      o.state[o.count++] = (uint32_t)state;
    }
    cur = end;
    while (ok && (*cur == ' ' || *cur == '\t')) {
      ++cur;
    }
  }
  *out = o;
  return ok && gtavi_prefs_outfit_valid(out);
}

// Ends the open parts list at a line that may have been one of its parts, or at a part that another
// line cut off from it: the build is incomplete, unless put_kept wrote the line (`kept`).
static void part_lost(gtavi_prefs* p, parse_state* st, int kept) {
  if (st->open >= 0 && !kept) {
    p->builds[st->open].slot_total |= GTAVI_PREFS_SLOTS_UNREAD;
  }
  st->open = -1;
}

// A pinned catalog entry, in its place in the order.
static void pin_entry(gtavi_prefs* p, gtavi_prefs_report* rep, uint32_t key, uint64_t ent,
                      int bad) {
  uint32_t k = 0;
  int dup = 0;
  for (uint32_t s = 0; s < GTAVI_PREFS_ENTRY_FAVORITES; ++s) {
    dup |= p->entry_catalog[s] != 0 && p->entry_catalog[s] == key &&
           p->entry_id[s] == (uint32_t)ent && p->entry_hi[s] == (uint32_t)(ent >> 32);
  }
  while (k < GTAVI_PREFS_ENTRY_FAVORITES && p->entry_catalog[k] != 0) {
    ++k;
  }
  if (bad || dup || k >= GTAVI_PREFS_ENTRY_FAVORITES ||
      p->favorite_count >= GTAVI_PREFS_FAVORITES) {
    rep->conflict += !bad;
    rep->skipped++;
    return;
  }
  p->entry_catalog[k] = key;
  p->entry_id[k] = (uint32_t)ent;
  p->entry_hi[k] = (uint32_t)(ent >> 32);
  p->favorites[p->favorite_count++] = GTAVI_PREFS_ENTRY_BIT | k;
  rep->applied++;
}

// One line's key and value, and what the lines above it left.
typedef struct {
  char* key;
  char* key_end;
  char* value;
  int whole;          // no zero byte in it
  parse_state above;  // before this line
} pref_line;

static void read_version(gtavi_prefs_report* rep, const pref_line* l) {
  char* end = 0;
  const unsigned long v = strtoul(l->value, &end, 10);
  if (end == l->value || v < 1 || v > GTAVI_PREFS_FILE_VERSION) {
    rep->skipped++;  // an unknown version: its entries are still read where they parse
    rep->newer |= end != l->value && v > GTAVI_PREFS_FILE_VERSION;
  }
  if (end != l->value && v <= INT_MAX && (int)v > rep->version) {
    rep->version = (int)v;
  }
}

// A record's line: refused when it did not read (`ok` = 0) or there is no room for it.
static void record_refused(gtavi_prefs_report* rep, parse_state* st, int ok) {
  st->full = ok;
  rep->conflict += st->full;
  rep->skipped++;
}

static void record_read(gtavi_prefs_report* rep, parse_state* st, gtavi_prefs_name* name,
                        uint32_t kind) {
  st->named = name;
  st->named_kind = kind;
  rep->applied++;
}

static void read_location(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                          const pref_line* l) {
  gtavi_saved_location read;
  const int ok = parse_location_value(l->value, &read);
  if (!ok || p->location_count >= GTAVI_PREFS_LOCATIONS) {
    record_refused(rep, st, ok);
    return;
  }
  gtavi_saved_location* const kept = &p->locations[p->location_count++];
  *kept = read;
  record_read(rep, st, &kept->name, GTAVI_PREFS_KIND_LOCATION);
}

static void read_loadout(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                         const pref_line* l) {
  gtavi_saved_loadout read;
  const int ok = parse_loadout_value(l->value, &read);
  if (!ok || p->loadout_count >= GTAVI_PREFS_LOADOUTS) {
    record_refused(rep, st, ok);
    return;
  }
  gtavi_saved_loadout* const kept = &p->loadouts[p->loadout_count++];
  *kept = read;
  record_read(rep, st, &kept->name, GTAVI_PREFS_KIND_LOADOUT);
}

static void read_outfit(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                        const pref_line* l) {
  gtavi_saved_outfit read;
  const int ok = parse_outfit_value(l->value, &read);
  if (!ok || p->outfit_count >= GTAVI_PREFS_OUTFITS) {
    record_refused(rep, st, ok);
    return;
  }
  gtavi_saved_outfit* const kept = &p->outfits[p->outfit_count++];
  *kept = read;
  record_read(rep, st, &kept->name, GTAVI_PREFS_KIND_OUTFIT);
}

// A saved build; its name and parts follow.
static void read_vehicle(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                         const pref_line* l) {
  st->open = -1;
  gtavi_saved_build read;
  const int ok = l->whole && parse_vehicle_value(l->value, &read);
  if (!ok || p->build_count >= GTAVI_PREFS_BUILDS) {
    record_refused(rep, st, ok);  // its part and name lines too: no build above
    return;
  }
  gtavi_saved_build* b = &p->builds[p->build_count];
  *b = read;
  b->part_first = gtavi_prefs_build_parts_used(p, -1);  // after the builds read so far
  st->build = (int)p->build_count;
  st->open = st->build;
  st->build_lines = 1;
  p->build_count++;
  record_read(rep, st, &b->name, GTAVI_PREFS_KIND_VEHICLE);
}

// Names the record line just above.
static void read_name(gtavi_prefs_report* rep, parse_state* st, const pref_line* l) {
  st->build = l->above.build;  // a build's part lines follow its name
  if (!l->above.named || !parse_name(l->value, l->above.named_kind, l->above.named)) {
    st->full = !l->above.named && l->above.full;  // the name of a record that did not fit
    rep->conflict += st->full;
    rep->skipped++;  // no record just above (or one this build skipped), or malformed
    return;
  }
  st->build_lines += st->build >= 0;
  rep->applied++;
}

// The slot count of the build above, after its parts.
static void read_slots(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                       const pref_line* l) {
  const int build = l->above.build;
  char* cur = l->value;
  char* end = 0;
  const unsigned long v = strtoul(cur, &end, 10);
  while (end != cur && (*end == ' ' || *end == '\t')) {
    ++end;
  }
  if (build < 0 || end == cur || *end || v <= p->builds[build].part_count ||
      v > GTAVI_PREFS_SLOTS_MAX) {
    st->full = build < 0 && l->above.full;
    rep->conflict += st->full;
    rep->skipped++;  // no build just above, or not more slots than it kept
    return;
  }
  // The count and the mark are two lines, so that neither replaces the other.
  uint32_t* const total = &p->builds[build].slot_total;
  *total = v == GTAVI_PREFS_SLOTS_UNREAD ? *total | GTAVI_PREFS_SLOTS_UNREAD
                                         : (*total & GTAVI_PREFS_SLOTS_UNREAD) | (uint32_t)v;
  st->open = st->stay >= 0 ? -1 : st->open;  // a combined file may still hold parts below it
  st->build = build;
  st->build_lines++;
  rep->applied++;
}

// One slot of the build above.
static void read_part(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                      const pref_line* l) {
  const int build = l->above.build;
  if (build == BUILD_DROPPED) {
    st->build = BUILD_DROPPED;  // the rest of a dropped build
  }
  if (build < 0) {
    st->full = l->above.full;  // a part of a build that did not fit
    rep->conflict += st->full;
    rep->skipped++;  // no build above, or one that was refused or dropped
    return;
  }
  st->build = build;
  const gtavi_saved_build* b = &p->builds[build];
  const int pool_full = b->part_first + b->part_count >= GTAVI_PREFS_BUILD_POOL;
  // A zero byte would end the value early, and a shortened token can still look valid.
  if ((st->stay >= 0 && b->slot_total) || !l->whole ||
      !parse_part(p, &p->builds[build], l->value)) {
    rep->conflict += pool_full;
    // The whole build goes, never a partial one. It is the last build (part lines follow only
    // the newest), so its slot is free again for the builds below it.
    memset(&p->builds[build], 0, sizeof(p->builds[build]));
    p->build_count--;
    st->build = BUILD_DROPPED;
    st->open = -1;
    rep->applied -= st->build_lines;
    rep->skipped += st->build_lines + 1;
    return;
  }
  st->build_lines++;
  rep->applied++;
}

static void read_favorite(gtavi_prefs* p, gtavi_prefs_report* rep, const pref_line* l) {
  char* const value = skip_blanks(l->value);
  char* end = 0;
  // A pinned catalog entry, in its place in the order; "dcat": a daemon catalog view's entry
  // (page_id and a 64-bit id).
  const int dcat = strncmp(value, "dcat", 4) == 0;
  if (dcat || strncmp(value, "entry", 5) == 0) {
    char* cur = value + (dcat ? 4 : 5);
    const unsigned long cat = strtoul(cur, &end, 0);
    const int got_cat = end != cur && prefs_unsigned_token(cur, end);
    cur = end;
    const unsigned long long ent = got_cat ? strtoull(cur, &end, 0) : 0;
    const int got_ent = got_cat && end != cur && prefs_unsigned_token(cur, end);
    end = skip_blanks(end);
    const uint32_t key = (uint32_t)cat | (dcat ? GTAVI_PREFS_ENTRY_DCAT : 0u);
    const int bad = !got_ent || *end || cat == 0 || cat >= GTAVI_PREFS_ENTRY_DCAT ||
                    (dcat ? ent == 0 : ent > 0xffffffffu);
    pin_entry(p, rep, key, ent, bad);
    return;
  }
  const unsigned long id = strtoul(value, &end, 0);
  end = skip_blanks(end);
  const int bad =
      end == value || *end || id == 0 || id > 0xffffffffu || (id & GTAVI_PREFS_ENTRY_BIT);
  if (bad || p->favorite_count >= GTAVI_PREFS_FAVORITES) {
    rep->conflict += !bad;
    rep->skipped++;
    return;
  }
  p->favorites[p->favorite_count++] = (uint32_t)id;
  rep->applied++;
}

// A catalog Recent entry, in its place in the order.
static void read_recent(gtavi_prefs* p, gtavi_prefs_report* rep, const pref_line* l) {
  char* end = 0;
  const unsigned long cat = strtoul(l->value, &end, 0);
  char* cur = end;
  const unsigned long ent = (end == l->value) ? 0 : strtoul(cur, &end, 0);
  const int parsed = cur != l->value && end != cur;
  end = skip_blanks(end);
  const int bad = !parsed || *end || cat == 0 || cat > 0xffffffffu || ent > 0xffffffffu;
  if (bad || p->recent_count >= GTAVI_PREFS_RECENT) {
    rep->conflict += !bad;
    rep->skipped++;
    return;
  }
  p->recent_catalog[p->recent_count] = (uint32_t)cat;
  p->recent_id[p->recent_count++] = (uint32_t)ent;
  rep->applied++;
}

static void read_setting(gtavi_prefs* p, gtavi_prefs_report* rep, const pref_line* l) {
  char* end = 0;
  const unsigned long id = strtoul(l->value, &end, 0);
  char* cur = end;
  const long v = (end == l->value) ? 0 : strtol(cur, &end, 0);
  const int parsed = cur != l->value && end != cur;
  end = skip_blanks(end);
  if (!parsed || *end || !store_setting(p, id, v)) {
    rep->skipped++;
    return;
  }
  rep->applied++;
}

// A line of [settings] or [features]. The key is a setting's name (version 7), or the id: a
// setting's, or in [features] a row's ("enabled" is the switch).
static void read_section_pair(gtavi_prefs* p, gtavi_prefs_report* rep, parse_state* st,
                              const pref_line* l) {
  const int features = st->section == SEC_FEATURES;
  const int enabled = features && strcmp(l->key, "enabled") == 0;
  char* const value = skip_blanks(l->value);
  char* end = 0;
  const size_t value_n = strlen(value);
  if (!features && !prefs_unsigned_token(l->key, l->key_end)) {
    const int stored = store_named(p, st, l->key, (size_t)(l->key_end - l->key), value, value_n);
    if (stored != 1) {
      part_lost(p, st, l->above.noted);
      rep->skipped++;
      return;
    }
    rep->applied++;
    return;
  }
  unsigned long id = 0;
  int ok = enabled;
  if (!enabled && prefs_unsigned_token(l->key, l->key_end)) {
    id = strtoul(l->key, &end, 0);
    ok = end == l->key_end && id != 0 && (!features || id <= GTAVI_PREFS_FEATURES_ROW_MAX);
  }
  long v = 0;
  if (features) {
    ok = ok && feature_value(value, value_n, &v);
  } else {
    v = ok ? strtol(value, &end, 0) : 0;
    ok = ok && end != value && !*end;
  }
  const uint32_t pair = (features ? GTAVI_PREFS_FEATURES_FIRST : 0u) + (uint32_t)id;
  if (!ok || !store_setting(p, pair, v)) {
    part_lost(p, st, l->above.noted);
    rep->skipped++;
    return;
  }
  rep->applied++;
}

static void parse_line(gtavi_prefs* p, const char* s, const char* e, gtavi_prefs_report* rep,
                       parse_state* st) {
  while (s < e && (*s == ' ' || *s == '\t')) {
    ++s;
  }
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) {
    --e;
  }
  if (s == e || *s == '#' || *s == ';') {
    if ((size_t)(e - s) == sizeof(KEPT_NOTE) - 1 && !memcmp(s, KEPT_NOTE, sizeof(KEPT_NOTE) - 1)) {
      st->noted = 1;
    }
    return;
  }
  const parse_state above = *st;
  st->noted = 0;
  st->named = 0;
  st->named_kind = GTAVI_PREFS_KIND_NONE;
  st->build = -1;
  st->full = 0;
  char line[GTAVI_PREFS_LINE_MAX];  // an outfit line with 32 items is about 720 bytes
  const size_t len = (size_t)(e - s);
  if (len >= sizeof(line)) {
    part_lost(p, st, 0);
    rep->skipped++;
    return;
  }
  memcpy(line, s, len);
  line[len] = 0;
  char* eq = strchr(line, '=');
  char* key_end = eq;
  while (key_end && key_end > line && (key_end[-1] == ' ' || key_end[-1] == '\t')) {
    --key_end;
  }
  // A note: the first ';' and what follows, on every line but a name (its text may hold one).
  char* note = strchr(line, ';');
  if (note && !(key_end && key_end - line == 4 && strncmp(line, "name", 4) == 0)) {
    while (note > line && (note[-1] == ' ' || note[-1] == '\t')) {
      --note;
    }
    *note = 0;
    eq = eq && eq < note ? eq : 0;
  }
  if (line[0] == '[') {
    if (!strchr(line, ']')) {
      part_lost(p, st, above.noted);  // no heading: a damaged line
    }
    st->open = -1;
    st->section = section_of(line, strlen(line));
    st->parent = -1;
    rep->skipped += st->section == SEC_UNKNOWN;
    return;
  }
  const size_t klen = key_end ? (size_t)(key_end - line) : 0;
  const int other = foreign(st->stay, st->section, line, klen, &st->parent);
  if ((other >= 0 && st->parent < 0) || (above.build < 0 && key_is(line, klen, "part"))) {
    part_lost(p, st, 0);  // no record's line in another file's section, or a part cut off
  }
  if (other >= 0) {
    rep->skipped++;  // kept where it is by the rewrite: never damaged
    return;
  }
  if (!eq || st->section == SEC_UNKNOWN) {
    part_lost(p, st, 0);
    rep->skipped++;
    return;
  }
  *key_end = 0;
  const pref_line l = {line, key_end, eq + 1, !memchr(s, 0, len), above};
  if (strcmp(line, "version") == 0) {
    read_version(rep, &l);
  } else if (strcmp(line, "location") == 0) {
    read_location(p, rep, st, &l);
  } else if (strcmp(line, "name") == 0) {
    read_name(rep, st, &l);
  } else if (strcmp(line, "vehicle") == 0) {
    read_vehicle(p, rep, st, &l);
  } else if (strcmp(line, "loadout") == 0) {
    read_loadout(p, rep, st, &l);
  } else if (strcmp(line, "outfit") == 0) {
    read_outfit(p, rep, st, &l);
  } else if (strcmp(line, "slots") == 0) {
    read_slots(p, rep, st, &l);
  } else if (strcmp(line, "part") == 0) {
    read_part(p, rep, st, &l);
  } else if (strcmp(line, "favorite") == 0) {
    read_favorite(p, rep, &l);
  } else if (strcmp(line, "recent") == 0) {
    read_recent(p, rep, &l);
  } else if (strcmp(line, "setting") == 0) {
    read_setting(p, rep, &l);
  } else if (st->section == SEC_SETTINGS || st->section == SEC_FEATURES) {
    read_section_pair(p, rep, st, &l);
  } else {
    part_lost(p, st, above.noted);
    rep->skipped++;
  }
}

// The key of line [s, e) for the report: its text before "=" (the whole line when there is none),
// trimmed, cut to the buffer, anything but printable ASCII shown as '?'.
static void report_key(char out[32], const char* s, const char* e) {
  const char* eq = memchr(s, '=', (size_t)(e - s));
  if (eq) {
    e = eq;
  }
  while (s < e && (*s == ' ' || *s == '\t')) {
    ++s;
  }
  while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r')) {
    --e;
  }
  size_t n = 0;
  for (; s < e && n < 31; ++s) {
    out[n++] = (*s >= 0x20 && *s < 0x7f) ? *s : '?';
  }
  out[n] = 0;
}

void gtavi_prefs_parse(gtavi_prefs* p, const char* text, size_t len, gtavi_prefs_report* rep) {
  gtavi_prefs_init(p);
  gtavi_prefs_parse_more(p, text, len, rep);
}

const char* const gtavi_prefs_file_stems[GTAVI_PREFS_FILE_COUNT] = {
    "prefs", "state", "places", "builds", "loadouts", "outfits"};

static void parse_text(gtavi_prefs* p, int stay, const char* text, size_t len,
                       gtavi_prefs_report* rep) {
  gtavi_prefs_report local;
  gtavi_prefs_report* r = rep ? rep : &local;
  memset(r, 0, sizeof(*r));
  const char* s = text + bom_length(text, len);
  const char* end = text + len;
  parse_state st;
  memset(&st, 0, sizeof(st));
  st.build = -1;
  st.open = -1;
  st.parent = -1;
  st.stay = stay;
  int line_no = 0;
  while (s < end) {
    const char* nl = memchr(s, '\n', (size_t)(end - s));
    const char* e = nl ? nl : end;
    const int skipped = r->skipped;
    ++line_no;
    parse_line(p, s, e, r, &st);
    if (r->skipped > skipped && !r->first_bad_line) {
      r->first_bad_line = line_no;
      report_key(r->first_bad_key, s, e);
    }
    s = nl ? nl + 1 : end;
  }
  r->last_build = st.build >= 0 ? st.open + 1 : 0;
  r->unknown = kept_lines(text, len, stay, r);
  r->unknown = r->unknown < r->skipped ? r->unknown : r->skipped;
  r->unread = r->unread < r->unknown ? r->unread : r->unknown;
  r->damaged = r->skipped - r->unknown;
}

void gtavi_prefs_parse_more(gtavi_prefs* p, const char* text, size_t len, gtavi_prefs_report* rep) {
  parse_text(p, -1, text, len, rep);
}

void gtavi_prefs_parse_own(gtavi_prefs* p, int file, const char* text, size_t len,
                           gtavi_prefs_report* rep) {
  parse_text(p, file, text, len, rep);
}

typedef struct {
  char* out;
  size_t cap;
  size_t n;
  int lines;
  int lost;
  // The walk of the lines a rewrite keeps, advanced with the lines asked about: they come in order,
  // except a dropped build's, which starts the walk again.
  old_walk it;
  const char* kept;  // the walk's current line (NULL: no more)
  const char* asked;
  int stay;
} rejects;

// Whether the line starting at `a` (trimmed) is one a rewrite keeps.
static int line_kept(rejects* r, const char* text, size_t len, const char* a) {
  const char* b;
  int where, first;
  if (!r->asked || a < r->asked) {
    old_begin(&r->it, text, len, r->stay);
    r->kept = old_next(&r->it, &r->kept, &b, &where, &first) ? r->kept : 0;
  }
  r->asked = a;
  while (r->kept && r->kept < a) {
    r->kept = old_next(&r->it, &r->kept, &b, &where, &first) ? r->kept : 0;
  }
  return r->kept == a;
}

// The lines of [from, to) the parser skipped that a rewrite does not keep, each into r. A NUL byte
// is copied as '?', so the copy reads as text to its end.
static void copy_rejected(rejects* r, const char* text, size_t len, const char* from,
                          const char* to) {
  const char *a, *b;
  while (from < to && next_line(&from, to, &a, &b)) {
    if (*a == '#' || *a == ';' || line_kept(r, text, len, a)) {
      continue;
    }
    const size_t n = (size_t)(b - a);
    if (r->n + n + 1 >= r->cap) {
      r->lost++;
      continue;
    }
    for (size_t i = 0; i < n; ++i) {
      r->out[r->n + i] = a[i] ? a[i] : '?';
    }
    r->n += n;
    r->out[r->n++] = '\n';
    r->out[r->n] = 0;
    r->lines++;
  }
}

int gtavi_prefs_rejected_own(const char* text, size_t len, int file, char* out, size_t cap,
                             int* lost) {
  gtavi_prefs_report rep;
  memset(&rep, 0, sizeof(rep));
  static gtavi_prefs s_parse_scratch;
  gtavi_prefs_init(&s_parse_scratch);
  rejects r;
  memset(&r, 0, sizeof(r));
  r.out = out;
  r.stay = file;
  r.cap = cap;
  if (out && cap) {
    out[0] = 0;
  }
  const char* s = text + bom_length(text, len);
  const char* end = text + len;
  parse_state st;
  memset(&st, 0, sizeof(st));
  st.build = -1;
  st.open = -1;
  st.parent = -1;
  st.stay = file;
  const char* build_start = 0;  // the line of the latest build, which a bad part drops whole
  while (s < end && out && cap) {
    const char* nl = memchr(s, '\n', (size_t)(end - s));
    const char* e = nl ? nl : end;
    const char* t = s;
    while (t < e && is_blank(*t)) {
      ++t;
    }
    if ((size_t)(e - t) >= 7 && strncmp(t, "vehicle", 7) == 0) {
      build_start = s;
    }
    const int before = rep.skipped;
    parse_line(&s_parse_scratch, s, e, &rep, &st);
    const int jump = rep.skipped - before;
    if (jump > 1 && build_start) {
      copy_rejected(&r, text, len, build_start, e);  // a build dropped whole
    } else if (jump == 1) {
      copy_rejected(&r, text, len, s, e);
    }
    s = nl ? nl + 1 : end;
  }
  if (lost) {
    *lost = r.lost;
  }
  return r.lines;
}

void gtavi_prefs_sync_begin(gtavi_prefs_sync* s, uint64_t instance, uint64_t now_ms) {
  memset(s, 0, sizeof(*s));
  s->instance = instance;
  s->seen_ms = now_ms;
}

int gtavi_prefs_sync_step(gtavi_prefs_sync* s, uint64_t instance, uint32_t seq, uint64_t now_ms) {
  if (instance != s->instance || instance == 0) {
    return 0;  // not the instance we armed: never write its block over ours
  }
  if (seq != s->seen_seq) {
    s->seen_seq = seq;
    s->seen_ms = now_ms;
    return 0;
  }
  if (seq == s->written_seq || (s->refused_seq && seq == s->refused_seq) || now_ms < s->retry_ms) {
    return 0;
  }
  return now_ms - s->seen_ms >= GTAVI_PREFS_SETTLE_MS;
}

void gtavi_prefs_sync_written(gtavi_prefs_sync* s, uint32_t seq) {
  s->written_seq = seq;
  s->writes++;
  s->refused_seq = 0;
  s->retry_ms = 0;
  s->state = GTAVI_PREFS_SYNC_OK;
  s->state_seq = seq;
}

void gtavi_prefs_sync_failed(gtavi_prefs_sync* s, uint32_t seq, uint32_t state, uint64_t now_ms) {
  s->failures++;
  s->state = state;
  s->state_seq = seq;
  if (state == GTAVI_PREFS_SYNC_IO) {
    s->retry_ms = now_ms + GTAVI_PREFS_RETRY_MS;
  } else {
    s->refused_seq = seq;  // the same value would fail the same way
  }
}
