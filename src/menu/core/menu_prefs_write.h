// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The writing half of menu_prefs.c, which includes it once. It uses the vocabulary and the walk
// over kept lines of the reading half, so a rewrite carries the records this version does not
// understand.
#ifndef GTAVI_MENU_PREFS_WRITE_H
#define GTAVI_MENU_PREFS_WRITE_H

typedef struct {
  char* out;
  size_t cap;
  size_t n;
  int failed;   // the block's own text did not fit
  int section;  // the section the last line was written in
  int marked;   // the comment above kept lines is written in that section
  const char* old;
  size_t old_len;
  size_t block_left;  // bytes of the block's own text still to come
  int kept;
  int lost;
  int heads;  // section headers are written (prefs.ini, state.ini), not in a list file
  int stay;   // the file written, when its lines of other files stay in it; else -1
} writer;

__attribute__((format(printf, 2, 3))) static void put(writer* w, const char* fmt, ...) {
  if (w->failed) {
    return;
  }
  const size_t room = w->cap - w->n;
  va_list ap;
  va_start(ap, fmt);
  const int k = vsnprintf(w->out + w->n, room, fmt, ap);
  va_end(ap);
  if (k < 0 || (size_t)k >= room) {
    w->failed = 1;
    return;
  }
  w->n += (size_t)k;
}

// Ends the record line that started at `from`: its note in a column of its own, if it has one.
#define NOTE_COLUMN 35
static void put_end(writer* w, size_t from, const char* note) {
  if (note && *note && !w->failed) {
    const size_t len = w->n - from;
    put(w, "%*s; %s", len + 1 < NOTE_COLUMN ? (int)(NOTE_COLUMN - len) : 1, "", note);
  }
  put(w, "\n");
}

static void put_section(writer* w, int section) {
  if (w->section != section) {
    if (w->heads) {
      put(w, "\n[%s]\n", k_section_names[section]);
    } else if (w->section == SEC_NONE) {
      put(w, "\n");  // a list file: one blank line below the version, no header
    }
    w->section = section;
    w->marked = 0;
  }
}

static void put_name(writer* w, const gtavi_prefs_name* n) {
  put(w, "name = %s %s 0x%08x%s%s\n", k_kind_words[n->kind], k_source_words[n->source], n->hash,
      n->text[0] ? " " : "", n->text);
}

static void put_loadout(writer* w, const gtavi_saved_loadout* l) {
  put(w, "loadout = %s 0x%08x", k_loadout_chars[l->character], l->hand);
  for (uint32_t k = 0; k < l->count; ++k) {
    put(w, " 0x%08x", l->spec[k]);
  }
  put(w, "\n");
}

// A missing pair gives these settings their default: the ranges of the worker's settings tables
// (worker_settings.c k_setting_tables), which a restore fills with their defaults first. So a pair
// at its default is written as a '#' line. Appearance stores a value only while it differs from the
// look's captured default (a preset or menu-theme.ini may set another), so there a pair at the
// built-in default is still a choice and is written as one.
static int absent_is_default(uint32_t id) {
  return (id >= GTAVI_PREFS_VEHICLE_FIRST && id <= 0x93ffu) ||
         (id >= GTAVI_PREFS_UI_INPUT_FIRST && id <= GTAVI_PREFS_WEAPONS_LAST);
}

static int pair_at(const gtavi_prefs* p, uint32_t count, uint32_t id) {
  for (uint32_t i = 0; i < count; ++i) {
    if (p->settings[i].id == id) {
      return (int)i;
    }
  }
  return -1;
}

// Setting `k`'s value `v` as the file writes it into `out`: its word, a colour, or a number inside
// its range. 0 when it has no such form (the pair is then written by its id).
static int key_text(const gtavi_prefs_key* k, int32_t v, char* out, size_t cap) {
  if (k->kind == GTAVI_PREFS_KEY_RGB) {
    return v >= 0 && v <= 0xffffff && snprintf(out, cap, "#%06x", (unsigned)v) > 0;
  }
  for (int i = 0; i < k->words_n; ++i) {
    if (k->words[i].value == v) {
      return snprintf(out, cap, "%s", k->words[i].word) > 0;
    }
  }
  return v >= k->lo && v <= k->hi && snprintf(out, cap, "%d", (int)v) > 0;
}

// Setting `k`'s line: its value into `value` and 1 when the block holds a pair the line can
// show, marking the pairs it shows in `used` and the custom colours' bits in `mask`.
static int key_line(const gtavi_prefs* p, uint32_t count, const gtavi_prefs_key* k, char* value,
                    size_t cap, uint8_t* used, int32_t* mask, uint32_t* mask_id) {
  const int at = pair_at(p, count, k->id);
  int active = at >= 0;
  int extra_at = -1;
  if (active && k->kind == GTAVI_PREFS_KEY_RGB) {
    *mask_id = k->extra_id;
    active = (setting_or(p, k->extra_id, 0) >> k->extra) & 1;
  }
  if (active && k->kind == GTAVI_PREFS_KEY_ACCENT && p->settings[at].value == k->extra) {
    extra_at = pair_at(p, count, k->extra_id);
    const int32_t rgb = extra_at >= 0 ? p->settings[extra_at].value : -1;
    if (rgb >= 0 && rgb <= 0xffffff) {
      snprintf(value, cap, "#%06x", (unsigned)rgb);
    } else {
      extra_at = -1;
    }
  }
  if (active && extra_at < 0) {
    active = key_text(k, p->settings[at].value, value, cap);
  }
  if (!active) {
    return 0;
  }
  used[at] = 1;
  if (extra_at >= 0) {
    used[extra_at] = 1;
  }
  if (k->kind == GTAVI_PREFS_KEY_RGB) {
    *mask |= 1 << k->extra;
  }
  return !(absent_is_default(k->id) && p->settings[at].value == k->def);
}

// [settings]: first the pairs no name can show, by id; then every setting of the vocabulary under
// its page's heading, as a value line when the block holds a pair for it and as a '#' line showing
// the default when it does not. The id lines come first because the later line wins: a named line
// the user edits must not be undone by a leftover id line below it (an old custom accent colour,
// a value outside its range). The colour mask's id line, when written, holds every bit the named
// colour lines below add again.
static void put_settings(writer* w, const gtavi_prefs* p) {
  uint8_t used[GTAVI_PREFS_SETTINGS];
  memset(used, 0, sizeof(used));
  const uint32_t count =
      p->setting_count < GTAVI_PREFS_SETTINGS ? p->setting_count : GTAVI_PREFS_SETTINGS;
  int32_t mask = 0;  // the custom colours' bits the lines give
  uint32_t mask_id = 0;
  char value[24];
  for (size_t i = 0; i < PREFS_N(k_prefs_keys); ++i) {
    key_line(p, count, &k_prefs_keys[i], value, sizeof(value), used, &mask, &mask_id);
  }
  const int mask_at = mask_id ? pair_at(p, count, mask_id) : -1;
  if (mask_at >= 0 && p->settings[mask_at].value == mask) {
    used[mask_at] = 1;
  }
  put_section(w, SEC_SETTINGS);
  int heading = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t id = p->settings[i].id;
    // Kept features are [features]' lines; their switch is one of these when no word shows it.
    if (used[i] || id == 0 || (feature_pair(id) && id != GTAVI_PREFS_FEATURES_FIRST)) {
      continue;
    }
    if (!heading) {
      put(w, "\n# Kept by number (a line further down for the same setting wins)\n");
      heading = 1;
    }
    const size_t from = w->n;
    put(w, "0x%04x = %d", id, (int)p->settings[i].value);
    put_end(w, from, s_setting_note ? s_setting_note(id) : 0);
  }
  const char* page = 0;
  for (size_t i = 0; i < PREFS_N(k_prefs_keys); ++i) {
    const gtavi_prefs_key* k = &k_prefs_keys[i];
    if (!page || strcmp(page, k->page) != 0) {
      put(w, "\n# %s\n", k->page);
      page = k->page;
    }
    const int active = key_line(p, count, k, value, sizeof(value), used, &mask, &mask_id);
    if (!active) {
      // Show Vice's accent-bar (3) on the commented line without changing the file vocabulary.
      const int32_t example = k->id == 0x9103u ? 3 : k->def;
      if (!key_text(k, example, value, sizeof(value))) {
        snprintf(value, sizeof(value), "%d", (int)example);
      }
    }
    char note[512];
    snprintf(note, sizeof(note), "%s: %s", k->label, k->choices);
    const size_t from = w->n;
    put(w, "%s%s = %s", active ? "" : "# ", k->key, value);
    put_end(w, from, note);
  }
}

// An imported float can be inside the map but round to an excluded endpoint on disk.
static void put_coordinate(writer* w, float value, double limit, int decimals) {
  const double edge = limit - (decimals == 1 ? 0.05 : 0.0005);
  if (value <= -edge || value >= edge) {
    put(w, " %.9g", (double)value);
  } else {
    put(w, " %.*f", decimals, (double)value);
  }
}

// The block's lines of one section, under its header; a section with nothing in it is not written.
// A record the parser would refuse is never written.
static void put_block(writer* w, const gtavi_prefs* p, int section) {
  if (section == SEC_SETTINGS) {
    put_settings(w, p);
  }
  for (uint32_t i = 0; section == SEC_FEATURES && i < p->setting_count && i < GTAVI_PREFS_SETTINGS;
       ++i) {
    const uint32_t id = p->settings[i].id;
    if (id == GTAVI_PREFS_FEATURES_FIRST || !feature_pair(id)) {
      continue;  // the switch is keep_features_on in [settings]
    }
    put_section(w, section);
    const size_t from = w->n;
    const uint32_t row = id - GTAVI_PREFS_FEATURES_FIRST;
    const int32_t v = p->settings[i].value;
    if (s_toggle && s_toggle(row) && (v == 0 || v == 1)) {
      put(w, "0x%04x = %s", row, v ? "on" : "off");
    } else {
      put(w, "0x%04x = %d", row, (int)v);
    }
    put_end(w, from, s_setting_note ? s_setting_note(id) : 0);
  }
  for (uint32_t i = 0;
       section == SEC_FAVORITES && i < p->favorite_count && i < GTAVI_PREFS_FAVORITES; ++i) {
    const uint32_t id = p->favorites[i];
    const uint32_t k = id & ~GTAVI_PREFS_ENTRY_BIT;
    if ((id & GTAVI_PREFS_ENTRY_BIT) && k >= GTAVI_PREFS_ENTRY_FAVORITES) {
      continue;
    }
    put_section(w, section);
    const size_t from = w->n;
    const char* note = 0;
    if (!(id & GTAVI_PREFS_ENTRY_BIT)) {
      put(w, "favorite = 0x%04x", id);
      note = s_row_note ? s_row_note(id) : 0;
    } else if (p->entry_catalog[k] & GTAVI_PREFS_ENTRY_DCAT) {
      put(w, "favorite = dcat 0x%04x 0x%016llx", p->entry_catalog[k] & ~GTAVI_PREFS_ENTRY_DCAT,
          (unsigned long long)p->entry_hi[k] << 32 | p->entry_id[k]);
    } else {
      put(w, "favorite = entry 0x%04x 0x%08x", p->entry_catalog[k], p->entry_id[k]);
    }
    put_end(w, from, note);
  }
  for (uint32_t i = 0; section == SEC_RECENT && i < p->recent_count && i < GTAVI_PREFS_RECENT;
       ++i) {
    put_section(w, section);
    put(w, "recent = 0x%04x 0x%08x\n", p->recent_catalog[i], p->recent_id[i]);
  }
  for (uint32_t i = 0; section == SEC_PLACES && i < p->location_count && i < GTAVI_PREFS_LOCATIONS;
       ++i) {
    const gtavi_saved_location* l = &p->locations[i];
    put_section(w, section);
    put(w, "location =");
    put_coordinate(w, l->x, GTAVI_PREFS_XY_LIMIT, 3);
    put_coordinate(w, l->y, GTAVI_PREFS_XY_LIMIT, 3);
    put_coordinate(w, l->z, GTAVI_PREFS_Z_LIMIT, 3);
    put_coordinate(w, l->heading, GTAVI_PREFS_HEADING_LIMIT, 1);
    put(w, "\n");
    if (l->name.kind == GTAVI_PREFS_KIND_LOCATION &&
        name_valid(&l->name, GTAVI_PREFS_KIND_LOCATION)) {
      put_name(w, &l->name);
    }
  }
  for (uint32_t i = 0; section == SEC_BUILDS && i < p->build_count && i < GTAVI_PREFS_BUILDS; ++i) {
    const gtavi_saved_build* b = &p->builds[i];
    if (!gtavi_prefs_build_valid(p, b)) {
      continue;
    }
    put_section(w, section);
    put(w, "vehicle = 0x%016llx %d %d\n", (unsigned long long)b->model, (int)b->paint[0],
        (int)b->paint[1]);
    if (b->name.kind == GTAVI_PREFS_KIND_VEHICLE) {
      put_name(w, &b->name);
    }
    for (uint32_t k = 0; k < b->part_count; ++k) {
      const uint32_t cat = gtavi_prefs_build_cat(p, b, k);
      const uint32_t tok = gtavi_prefs_build_token(p, b, k);
      if (tok == GTAVI_PREFS_TOKEN_EMPTY) {
        put(w, "part = 0x%08x none\n", cat);
      } else {
        put(w, "part = 0x%08x 0x%08x\n", cat, tok);
      }
    }
    if (gtavi_prefs_build_incomplete(b)) {
      put(w, "slots = %u ; incomplete: some of this build's lines could not be read\n",
          GTAVI_PREFS_SLOTS_UNREAD);
    }
    if (gtavi_prefs_build_slots(b)) {
      put(w, "slots = %u\n", (unsigned)gtavi_prefs_build_slots(b));
    }
  }
  for (uint32_t i = 0; section == SEC_LOADOUTS && i < p->loadout_count && i < GTAVI_PREFS_LOADOUTS;
       ++i) {
    const gtavi_saved_loadout* l = &p->loadouts[i];
    if (!gtavi_prefs_loadout_valid(l)) {
      continue;
    }
    put_section(w, section);
    put_loadout(w, l);
    if (l->name.kind == GTAVI_PREFS_KIND_LOADOUT) {
      put_name(w, &l->name);
    }
  }
  for (uint32_t i = 0; section == SEC_OUTFITS && i < p->outfit_count && i < GTAVI_PREFS_OUTFITS;
       ++i) {
    const gtavi_saved_outfit* o = &p->outfits[i];
    if (!gtavi_prefs_outfit_valid(o)) {
      continue;
    }
    put_section(w, section);
    put(w, "outfit = %s", k_loadout_chars[o->character]);
    for (uint32_t k = 0; k < o->count; ++k) {
      put(w, " 0x%08x:0x%08x", o->item[k], o->state[k]);
    }
    put(w, "\n");
    if (o->name.kind == GTAVI_PREFS_KIND_OUTFIT) {
      put_name(w, &o->name);
    }
  }
}

// The comment above kept lines, which belong to no record above it (part_lost).
#define KEPT_NOTE \
  "# Not used by this version of the menu (a newer menu's, or a word it does not know):"

// The previous file's kept groups of one section (SEC_UNKNOWN: its unknown sections), after what
// is written there so far. A group that does not fit is left out whole and counted.
static void put_kept(writer* w, int section) {
  static const char kept[] = KEPT_NOTE "\n";
  if (!w->old || w->failed) {
    return;
  }
  old_walk it;
  old_begin(&it, w->old, w->old_len, w->stay);
  const char *a, *b;
  int where, first, take = 0;
  while (old_next(&it, &a, &b, &where, &first)) {
    if (where != section) {
      continue;
    }
    if (first) {
      old_walk rest = it;
      const char *x, *y;
      int rest_where, rest_first, lines = 1;
      size_t need = (size_t)(b - a) + 1;
      while (old_next(&rest, &x, &y, &rest_where, &rest_first) && !rest_first) {
        need += (size_t)(y - x) + 1;
        lines++;
      }
      const int header = section != SEC_UNKNOWN && w->section != section;
      const int marked = w->marked && !header;
      need += section == SEC_UNKNOWN ? 1 : header ? strlen(k_section_names[section]) + 4 : 0;
      need += marked ? 0 : strlen(kept);
      take = w->n + need + w->block_left < w->cap;
      if (!take) {
        w->lost += lines;
        continue;
      }
      if (section == SEC_UNKNOWN) {
        put(w, "\n");
      } else {
        put_section(w, section);
      }
      if (!w->marked) {
        put(w, "%s", kept);
        w->marked = 1;
      }
    }
    if (take) {
      memcpy(w->out + w->n, a, (size_t)(b - a));
      w->n += (size_t)(b - a);
      w->out[w->n++] = '\n';
      w->out[w->n] = 0;
      w->kept++;
    }
  }
}

// Another file's lines in a split layout, after this file's own, in the order they were and each
// under the header of the section it sat in (a record above the first header: under its own
// file's first section), in a list file too: read again, every line is where it was read, and a
// line of [settings] is still one. A group that does not fit is left out whole and counted.
static void put_stayed(writer* w) {
  static const char k_stayed[] = "# Kept in this file:\n";
  if (!w->old || w->failed || w->stay < 0) {
    return;
  }
  old_walk it;
  old_begin(&it, w->old, w->old_len, w->stay);
  const char *a, *b;
  int where, first, said = 0;
  int emitted = w->heads ? w->section : SEC_NONE;
  const char* start = w->old + bom_length(w->old, w->old_len);
  while (old_next(&it, &a, &b, &where, &first)) {
    if (where != SEC_STAYED || !first) {
      continue;
    }
    int section = it.section;
    for (int s = SEC_SETTINGS; section == SEC_NONE && s < SEC_UNKNOWN; ++s) {
      section = file_holds(it.parent, s) ? s : SEC_NONE;
    }
    // Keep the original span, including indentation, CRLF and comments between children.
    while (a > start && a[-1] != '\n') {
      --a;
    }
    old_walk rest = it;
    const char *x, *y;
    int rest_where, rest_first, lines = 1;
    while (old_next(&rest, &x, &y, &rest_where, &rest_first) && rest_where == SEC_STAYED &&
           !rest_first) {
      it = rest;
      lines++;
    }
    const int header = emitted != section;
    const size_t bytes = (size_t)(it.s - a);
    const int newline = it.s[-1] != '\n';
    size_t need = bytes + newline + (header ? strlen(k_section_names[section]) + 4 : 0);
    need += header || !said ? strlen(k_stayed) : 0;
    if (w->n + need + w->block_left >= w->cap) {
      w->lost += lines;
      continue;
    }
    if (header) {
      put(w, "\n[%s]\n", k_section_names[section]);
      emitted = section;
      said = 0;
    }
    if (!said) {
      put(w, "%s", k_stayed);
      said = 1;
    }
    memcpy(w->out + w->n, a, bytes);
    w->n += bytes;
    if (newline) {
      w->out[w->n++] = '\n';
    }
    w->out[w->n] = 0;
    w->kept += lines;
  }
}

// What each file says of itself above its version line; the last is the one text of every section
// (gtavi_prefs_format).
static const char* const k_file_heads[GTAVI_PREFS_FILE_COUNT + 1] = {
    "# GTAVIMenu settings, kept features and favourites. Saved places, builds, loadouts and "
    "outfits "
    "are in\n"
    "# files of their own beside this one; recent lists in state.ini.\n"
    "# The menu writes this file again a moment after you change something in the menu. Edit it "
    "only while the\n"
    "# game is closed: the menu would write over your edit. Your own comments are not kept.\n"
    "#\n"
    "# Every setting is listed. A line starting with '#' is a setting you have not changed: it "
    "shows the\n"
    "# default and, after ';', the menu's name for it and the choices. To change a setting, remove "
    "the '#' and\n"
    "# edit the value; to go back to the default, put the '#' back or delete the line. The look of "
    "the menu\n"
    "# has the same names in menu-theme.ini: a line set here wins over that file, and a '#' line "
    "means\n"
    "# menu-theme.ini (or the built-in look shown) decides.\n"
    "#\n"
    "# A line the menu cannot read is skipped and kept in prefs.rejected.ini, and the menu tells "
    "you "
    "when the\n"
    "# game starts. Lines from a newer menu are kept as they are, and so is a setting with a word "
    "this menu\n"
    "# does not know (it may be a typo: the menu names it too).\n",
    "# What GTAVIMenu remembers for itself: recent lists and the like. Not meant to be edited or "
    "shared; deleting\n"
    "# this file only forgets them.\n",
    "# GTAVIMenu saved places. The menu writes this file again when you save, rename or delete one "
    "in the menu.\n"
    "# Edit it only while the game is closed. To share your places, send this file. To add someone "
    "else's, paste\n"
    "# their lines at the end of this file. A line the menu cannot read is skipped and kept in "
    "places.rejected.ini.\n",
    "# GTAVIMenu saved builds. The menu writes this file again when you save, rename or delete one "
    "in the menu.\n"
    "# Edit it only while the game is closed. To share your builds, send this file. To add someone "
    "else's, paste\n"
    "# their lines at the end of this file. A line the menu cannot read is skipped and kept in "
    "builds.rejected.ini.\n",
    "# GTAVIMenu saved loadouts. The menu writes this file again when you save, rename or delete "
    "one in the menu.\n"
    "# Edit it only while the game is closed. To share your loadouts, send this file. To add "
    "someone else's, paste\n"
    "# their lines at the end of this file. A line the menu cannot read is skipped and kept in "
    "loadouts.rejected.ini.\n",
    "# GTAVIMenu saved outfits. The menu writes this file again when you save, rename or delete "
    "one "
    "in the menu.\n"
    "# Edit it only while the game is closed. To share your outfits, send this file. To add "
    "someone else's, paste\n"
    "# their lines at the end of this file. A line the menu cannot read is skipped and kept in "
    "outfits.rejected.ini.\n",
    "# GTAVIMenu settings and saved lists in one text. The menu writes them as prefs.ini and the "
    "files\n"
    "# beside it; this text reads the same.\n",
};

#endif
