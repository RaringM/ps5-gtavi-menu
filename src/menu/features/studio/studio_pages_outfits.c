// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Included by studio_pages.c, not a unit of its own: Saved Outfits shares the Wardrobe page's
// scratch rows, request state and garment labels.
//
// Character Studio > Saved Outfits. Save Outfit reads the
// played character's look at the press and keeps its garments: condition marks and body shape
// settings are not garments, and an item the wardrobe catalog names as made only for the other body
// is left out (an item whose flags have not arrived is kept: it was on this body). Wear hands the
// outfit to the worker's chain of try-on jobs and shows the count a final capture gives. An outfit
// belongs to the character it was saved on; on the other one its row is locked. Rows key on their
// ids.
#define OF_ROW_SAVE 0x0c14u
#define OF_ROW_NONE 0x0c15u
#define OF_ROW_WEAR 0x0c16u
#define OF_ROW_RENAME 0x0c17u
#define OF_ROW_SAVE_NAME 0x0c18u
#define OF_ROW_DELETE 0x0c19u
#define OF_ROW_OUTFIT 0x0c20u  // + outfit index
static uint32_t of_count(void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return (m && gtavi_prefs_of(m)->outfit_count <= GTAVI_PREFS_OUTFITS)
             ? gtavi_prefs_of(m)->outfit_count
             : 0u;
}
static const gtavi_saved_outfit* of_at(void* user, int32_t i) {
  return (i >= 0 && (uint32_t)i < of_count(user)) ? &gtavi_prefs_of(user)->outfits[i] : 0;
}
static const char* of_char_name(uint32_t c) {
  return c == GTAVI_CHAR_LUCIA ? "Lucia" : c == GTAVI_CHAR_JASON ? "Jason" : "Someone";
}
static int of_mine(const gtavi_saved_outfit* o, void* user) {
  return o && (int)o->character == gtavi_player_character((const gtavi_worker_mem*)user);
}
static int of_receipt_mine(const gtavi_saved_outfit* o, void* user) {
  return of_mine(o, user) && gtavi_cs_character(user) == o->character;
}
static const char* of_name(const gtavi_saved_outfit* o, int32_t i, char* buf, int cap) {
  if (o && o->name.text[0]) {
    return o->name.text;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  const gtavi_arg a[1] = {GTAVI_ARG_INT(i + 1)};
  gtavi_put_fmt(&w, "Outfit {0}", a, 1);
  return buf;
}
static const char* of_other_reason(const gtavi_saved_outfit* o) {
  return o->character == GTAVI_CHAR_LUCIA ? "Saved on Lucia" : "Saved on Jason";
}

// --- Wear: the worker's chain; the press knows its own by the chain count it started.
static uint32_t s_of_wear_run;  // the chain this page started (cs_wr_runs), 0 = none
static char s_of_wear_text[48];
static int of_wear_owns(void* user, int32_t i) {
  return i >= 0 && s_of_wear_run && gtavi_studio_wear_runs(user) == s_of_wear_run &&
         gtavi_outfit_index(user, GTAVI_OF_WEAR) == i;
}
static void of_wear_state(void* user, int32_t i, gtavi_op_state* out) {
  if (!of_wear_owns(user, i)) {
    return;
  }
  int32_t worn = -1;
  uint32_t total = 0;
  const int32_t r = gtavi_cs_wear_result(user, &worn, &total);
  if ((r == GTAVI_CS_WR_WORN || r == GTAVI_CS_WR_PARTIAL || r == GTAVI_CS_WR_FAILED) &&
      !of_receipt_mine(of_at(user, i), user)) {
    return;
  }
  if (r == GTAVI_CS_WR_WORN || r == GTAVI_CS_WR_PARTIAL || (r == GTAVI_CS_WR_FAILED && worn >= 0)) {
    out->count = worn;
    out->total = (int32_t)total;
    gtavi_writer w;
    gtavi_writer_init(&w, s_of_wear_text, (int)sizeof(s_of_wear_text));
    const gtavi_arg a[2] = {GTAVI_ARG_INT(worn), GTAVI_ARG_INT((int32_t)total)};
    gtavi_put_fmt(&w,
                  r == GTAVI_CS_WR_WORN     ? "Worn ({0} of {1})"
                  : r == GTAVI_CS_WR_FAILED ? "Worn {0} of {1}; a change failed"
                                            : "Worn {0} of {1}",
                  a, 2);
    out->text = s_of_wear_text;
  }
  switch (r) {
    case GTAVI_CS_WR_RUNNING:
      out->status = GTAVI_STATUS_LOADING;
      out->text = "Trying it on";
      break;
    case GTAVI_CS_WR_WORN:
      out->status = GTAVI_STATUS_DONE;
      break;
    case GTAVI_CS_WR_PARTIAL:
      out->status = GTAVI_STATUS_PARTIAL;
      break;
    case GTAVI_CS_WR_FAILED:
      out->status = GTAVI_STATUS_FAILED;
      out->text = worn >= 0 ? s_of_wear_text : "Your look could not be read";
      break;
    case GTAVI_CS_WR_CHARACTER:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Character changed";
      break;
    case GTAVI_CS_WR_STOPPED:
      out->status = GTAVI_STATUS_CANCELLED;
      out->text = "Stopped";
      break;
    default:
      break;
  }
}

// --- The outfit's page: Wear, Rename, Save Name, Delete.
static int s_of_renaming;
static char s_of_title[GTAVI_PREFS_NAME_MAX + 8];
static char s_of_confirm[GTAVI_PREFS_NAME_MAX + 16];
static char s_of_name_buf[GTAVI_PREFS_NAME_MAX + 8];
static const char* of_busy_reason(void* user);
static void of_page_title(const char* name) {
  gtavi_str_copy(s_of_title, (int)sizeof(s_of_title), name);
  gtavi_writer w;
  gtavi_writer_init(&w, s_of_confirm, (int)sizeof(s_of_confirm));
  const gtavi_arg a = gtavi_arg_raw(name, GTAVI_RAW_DISPLAY_NAME);
  gtavi_put_fmt(&w, "Delete {0}?", &a, 1);
}
static int32_t of_page_index(void* user) {
  const int32_t i = gtavi_outfit_index(user, GTAVI_OF_PAGE);
  const gtavi_saved_outfit* o = of_at(user, i);
  if (o) {
    const char* name = of_name(o, i, s_of_name_buf, (int)sizeof(s_of_name_buf));
    if (!gtavi_str_eq(name, s_of_title)) {
      if (o->name.text[0] && !s_of_renaming) {
        return -1;  // a confirmation must not silently change names under the player
      }
      of_page_title(name);
    }
  }
  if (!gtavi_outfit_busy(user)) {
    s_of_renaming = 0;
  }
  return i;
}
static const char* of_wear_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const int32_t i = of_page_index(user);
  const gtavi_saved_outfit* o = of_at(user, i);
  if (!o) {
    return "This outfit is no longer saved";
  }
  const int own = of_wear_owns(user, i);
  const char* why = of_busy_reason(user);
  why = why ? why : gtavi_cs_try_on_unavailable(user);
  why = why ? why : of_mine(o, user) ? cs_job_reason(user, own) : of_other_reason(o);
  // A wear ended on a character change locks the row for the character now played: its own
  // result is the reason shown while it is recent, not hidden behind the lock it caused.
  return why && own && gtavi_cs_wear_result(user, 0, 0) == GTAVI_CS_WR_CHARACTER
             ? "Character changed"
             : why;
}
static void of_wear_fn(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  const int32_t i = of_page_index(user);
  const gtavi_saved_outfit* o = of_at(user, i);
  if (!o || of_wear_reason(0, user) || !gtavi_cs_wear(user, o)) {
    return;
  }
  gtavi_outfit_bind(user, GTAVI_OF_WEAR, i);
  s_of_wear_run = gtavi_studio_wear_runs(user);
  s_cs_req = CS_REQ_NONE;  // a wear is shown on its own row only
}
static void of_wear_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  of_wear_state(user, of_page_index(user), out);
}
static void of_item_label(char* out, int cap, void* user, const gtavi_saved_outfit* o, uint32_t k) {
  const gtavi_name_slot* slot = gtavi_name_find(GTAVI_DCAT_WARDROBE, o->item[k]);
  if (slot && slot->state == GTAVI_NAME_NAMED) {
    char base[GTAVI_DETAIL_LABEL];
    cs_fit_label(base, (int)sizeof(base), slot->name, 1, slot->wardrobe_number);
    int nth = 1;
    for (uint32_t j = 0; j < k; ++j) {
      const gtavi_name_slot* earlier = gtavi_name_find(GTAVI_DCAT_WARDROBE, o->item[j]);
      if (earlier && earlier->state == GTAVI_NAME_NAMED) {
        char ebase[GTAVI_DETAIL_LABEL];
        cs_fit_label(ebase, (int)sizeof(ebase), earlier->name, 1, earlier->wardrobe_number);
        if (gtavi_name_same(ebase, base)) {
          ++nth;
        }
      }
    }
    cs_fit_label(out, cap, slot->name, nth, slot->wardrobe_number);
    return;
  }
  if (cs_listed_item_label(out, cap, slot, 1)) {
    return;
  }
  gtavi_cs_item info;
  const char* cat = gtavi_cs_lookup(user, o->item[k], &info) ? cs_category_name(info.category) : 0;
  if (cat) {
    int nth = 1;
    for (uint32_t j = 0; j < k; ++j) {
      gtavi_cs_item prev;
      const char* pcat =
          gtavi_cs_lookup(user, o->item[j], &prev) ? cs_category_name(prev.category) : 0;
      if (pcat && gtavi_name_same(pcat, cat)) {
        ++nth;
      }
    }
    cs_fit_label(out, cap, cs_heading_word(cat), nth, 0);
    return;
  }
  cs_wearing_item_label(out, cap, user, o->item[k], (int32_t)k + 1, 1);
}
// Wear and the list surface the last misses first. The other rows still show
// the original saved order when card paging is off.
static int of_card(const gtavi_menu_item* it, gtavi_detail* d, void* user) {
  const int is_list = it && it->id >= OF_ROW_OUTFIT && it->id < OF_ROW_OUTFIT + GTAVI_PREFS_OUTFITS;
  const int32_t i = is_list ? (int32_t)(it->id - OF_ROW_OUTFIT) : of_page_index(user);
  const gtavi_saved_outfit* o = of_at(user, i);
  if (!o) {
    return 0;
  }
  gtavi_wear_items wi = {0, 0};
  const int has_wear = (is_list || (it && it->id == OF_ROW_WEAR)) && of_wear_owns(user, i) &&
                       gtavi_cs_wear_items(user, i, &wi);
  const uint32_t miss = has_wear ? wi.missing : 0u;
  const uint32_t wrong = has_wear ? wi.wrong_state : 0u;
  const uint32_t probs = miss | wrong;
  uint8_t order[GTAVI_PREFS_OUTFIT_ITEMS];
  uint32_t n = 0;
  uint32_t prob_n = 0;
  for (int pass = 0; pass < 3; ++pass) {
    const uint32_t mask = pass == 0 ? miss : pass == 1 ? wrong : ~probs;
    if (pass == 2) prob_n = n;
    if (!mask) continue;
    for (uint32_t k = 0; k < o->count; ++k) {
      if (mask & (1u << k)) order[n++] = (uint8_t)k;
    }
  }
  const int pages = (int)((o->count + GTAVI_DETAIL_FIELDS - 1u) / GTAVI_DETAIL_FIELDS);
  const int page = gtavi_detail_pages(d, pages);
  char sub[GTAVI_DETAIL_SUBTITLE];
  gtavi_writer w;
  gtavi_writer_init(&w, sub, (int)sizeof(sub));
  if (probs) {
    const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)(o->count - prob_n)),
                            GTAVI_ARG_INT((int32_t)o->count)};
    gtavi_put_fmt(&w, "Last wear: {0} of {1} matched", a, 2);
  } else {
    const gtavi_arg a[2] = {GTAVI_ARG_WORD(of_char_name(o->character)),
                            GTAVI_ARG_INT((int32_t)o->count)};
    gtavi_put_fmt(&w, "{0}. Items: {1}", a, 2);
  }
  const char* body =
      probs      ? gtavi_tr("Wear retries saved items that did not match. Extra items may remain.")
      : has_wear ? gtavi_tr("All saved items matched at the last check. Extra items may remain.")
                 : gtavi_tr("Wear tries on each item you are not wearing now.");
  gtavi_detail_text(d, of_name(o, i, s_of_name_buf, (int)sizeof(s_of_name_buf)), sub, body);
  const uint32_t from = (uint32_t)(page < 0 ? 0 : page) * GTAVI_DETAIL_FIELDS;
  for (uint32_t pos = from; pos < o->count && pos < from + GTAVI_DETAIL_FIELDS; ++pos) {
    (void)gtavi_name_of(GTAVI_DCAT_WARDROBE, o->item[order[pos]]);
  }
  gtavi_names_service(user);
  for (uint32_t pos = from; pos < o->count && pos < from + GTAVI_DETAIL_FIELDS; ++pos) {
    const uint32_t k = order[pos];
    char label[GTAVI_DETAIL_LABEL];
    char state[16];
    int is_word = 0;
    of_item_label(label, (int)sizeof(label), user, o, k);
    const char* st = cs_ordinary_state_text(state, (int)sizeof(state), user, o->item[k],
                                            o->state[k], &is_word, 0);
    if (probs & (1u << k)) {
      char val[GTAVI_DETAIL_VALUE];
      gtavi_writer vw;
      gtavi_writer_init(&vw, val, (int)sizeof(val));
      const gtavi_arg sa =
          is_word ? (gtavi_arg)GTAVI_ARG_WORD(st) : gtavi_arg_raw(st, GTAVI_RAW_RESOLVED_TEXT);
      gtavi_put_fmt(&vw, (miss & (1u << k)) ? "Not worn ({0})" : "Wrong state ({0})", &sa, 1);
      gtavi_detail_name_add(d, label, val);
    } else {
      gtavi_detail_field* f = gtavi_detail_name_add(d, label, st);
      if (is_word) {
        gtavi_detail_word(f, st);
      }
    }
  }
  return 1;
}
static const char* of_busy_reason(void* user) {
  return gtavi_outfit_busy(user) ? "Wait until the outfits are written" : 0;
}
static void of_delete_fn(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  const int32_t i = of_page_index(user);
  if (of_at(user, i)) {
    gtavi_outfit_delete(user, i);
  }
}
static const char* of_delete_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return of_at(user, of_page_index(user)) ? of_busy_reason(user) : "This outfit is no longer saved";
}
// Rename: the controller keyboard over a draft that starts as the name; Save Name sends it.
static char s_of_draft[GTAVI_PREFS_NAME_MAX];
static uint32_t s_of_draft_n;
static const gtavi_keyboard k_of_kb = GTAVI_KEYBOARD_NAME(s_of_draft, s_of_draft_n);
static void of_save_name_fn(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  const int32_t i = of_page_index(user);
  if (i >= 0 && !gtavi_keyboard_blank(&k_of_kb) && gtavi_outfit_rename(user, i, s_of_draft)) {
    s_of_renaming = 1;
  }
}
static int of_renamed(void* user, int32_t i, const gtavi_saved_outfit* o) {
  int32_t at;
  return gtavi_outfit_result(user, &at) == GTAVI_OF_R_RENAMED && at == i &&
         of_receipt_mine(o, user);
}
static const char* of_save_name_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const int32_t i = of_page_index(user);
  const gtavi_saved_outfit* o = of_at(user, i);
  if (!o) {
    return "This outfit is no longer saved";
  }
  if (gtavi_outfit_busy(user)) {
    return s_of_renaming ? 0 : of_busy_reason(user);
  }
  return gtavi_keyboard_name_reason(&k_of_kb, o->name.text, of_renamed(user, i, o));
}
static void of_save_name_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const int32_t i = of_page_index(user);
  const gtavi_saved_outfit* o = of_at(user, i);
  if (i < 0) {
    return;
  }
  if (s_of_renaming && gtavi_outfit_busy(user)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Writing the new name";
  } else if (o && of_renamed(user, i, o) && !gtavi_keyboard_blank(&k_of_kb) &&
             gtavi_keyboard_name_reason(&k_of_kb, o->name.text, 1)) {
    out->status = GTAVI_STATUS_DONE;
    out->text = "Renamed";
  }
}
static const char* of_gone_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  return of_page_index(user) < 0 ? "This outfit is no longer saved" : of_busy_reason(user);
}
static const gtavi_menu_item k_of_page_items[] = {
    {GTAVI_ACTION_F("Wear", of_wear_fn), .id = OF_ROW_WEAR, .verb = "Try On",
     .reason = of_wear_reason, .op = of_wear_op, .detail = of_card, .flags = GTAVI_ITEM_NO_PIN,
     .desc = "Tries on unworn saved items and counts them. Keeps this character's original. Use "
             "Restore As Found before saving. Turn Off All Features can also put it back."},
    {GTAVI_KEYBOARD_ITEM_F("Rename", &k_of_kb), .id = OF_ROW_RENAME, .reason = of_gone_reason,
     .detail = of_card, .flags = GTAVI_ITEM_NO_PIN, .desc = "Type a new name. Save Name keeps it."},
    {GTAVI_ACTION_F("Save Name", of_save_name_fn), .id = OF_ROW_SAVE_NAME, .verb = "Save",
     .note = s_of_draft, .reason = of_save_name_reason, .op = of_save_name_op, .detail = of_card,
     .flags = GTAVI_ITEM_NO_PIN, .desc = "Keeps the name you typed for this outfit."},
    {GTAVI_ACTION_F("Delete Outfit", of_delete_fn), .id = OF_ROW_DELETE, .verb = "Delete",
     .reason = of_delete_reason, .detail = of_card, .confirm = s_of_confirm,
     .flags = GTAVI_ITEM_DESTRUCTIVE | GTAVI_ITEM_RETURN | GTAVI_ITEM_NO_PIN,
     .desc = "Deletes this saved outfit. What you wear is not touched."},
};
static void of_page_open(const gtavi_menu_item* from, void* user);
static gtavi_menu_page g_of_page = {
    GTAVI_PAGE_F("Outfit", k_of_page_items), .id = 0x3a60,
    .flags = GTAVI_PAGE_VERBATIM_TITLE | GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_OUTFITS),
    .on_open = of_page_open};
static void of_page_open(const gtavi_menu_item* from, void* user) {
  const int32_t i =
      (from && from->id >= OF_ROW_OUTFIT && from->id < OF_ROW_OUTFIT + GTAVI_PREFS_OUTFITS)
          ? (int32_t)(from->id - OF_ROW_OUTFIT)
          : -1;
  const gtavi_saved_outfit* o = of_at(user, i);
  if (o) {
    gtavi_menu_saved_focus(gtavi_core_of(user), from, OF_ROW_DELETE,
                           gtavi_outfit_take_shift((uint32_t)i));
  }
  gtavi_names_retry();
  gtavi_outfit_bind(user, GTAVI_OF_PAGE, i);
  gtavi_keyboard_set(&k_of_kb, o ? o->name.text : 0);
  s_of_renaming = 0;
  const char* name =
      o ? of_name(o, i, s_of_name_buf, (int)sizeof(s_of_name_buf)) : gtavi_tr("Saved Outfit");
  of_page_title(name);
  g_of_page.title = s_of_title;
  g_of_page.crumb = s_of_title;
}

// --- The list: Save Outfit.
static uint32_t s_of_cut;      // garments past the outfit's bound at the last save
static uint32_t s_of_misfit;   // items made only for the other body, left out of it
static const char* s_of_fail;  // why the last press saved nothing (0 = it was sent)
static uint32_t s_of_fail_tick;
static int s_of_fail_char;
static uint32_t s_of_fail_epoch;
// An item the wardrobe catalog names as made only for the other body (its flags known).
static int of_misfit(void* user, uint32_t item) {
  const uint32_t body = wr_body(user);
  const uint32_t f = gtavi_name_flags(GTAVI_DCAT_WARDROBE, item);
  return body && (f & (GTAVI_DCAT_F_MALE | GTAVI_DCAT_F_FEMALE)) && !(f & body);
}
static void of_save_fn(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  const int c = gtavi_player_character(m);
  if (c == GTAVI_CHAR_ANY || gtavi_outfit_busy(user) ||
      (gtavi_cs_look_flags(user) & GTAVI_CS_LOOK_F_BUSY) || of_count(user) >= GTAVI_PREFS_OUTFITS) {
    return;
  }
  s_of_fail_tick = gtavi_tick_of(m) ? gtavi_tick_of(m) : 1u;
  // Read now, after the press: an earlier reading may be another look or another character.
  const int n = gtavi_cs_outfit_rows(user, (uint32_t)c, s_wr_rows);
  s_of_fail_char = c;
  s_of_fail_epoch = gtavi_cs_outfit_epoch();
  if (n < 0) {
    s_of_fail = "Your look could not be read";
    return;
  }
  gtavi_saved_outfit o;
  for (unsigned b = 0; b < sizeof(o); ++b) {
    ((volatile uint8_t*)&o)[b] = 0;  // no memset call in the freestanding blob
  }
  o.character = (uint32_t)c;
  s_of_cut = 0;
  s_of_misfit = 0;
  for (int i = 0; i < n; ++i) {
    const uint32_t item = s_wr_rows[i].item;
    if (!item) {
      s_of_fail = "Your look could not be read";
      return;
    }
    gtavi_cs_item it;
    const uint32_t cat = gtavi_cs_lookup(user, item, &it) ? it.category : 0u;
    int seen = gtavi_cs_no_garment(cat);
    // Include the tail that will not fit in the saved record in the duplicate check.
    for (int k = 0; !seen && k < i; ++k) {
      seen = s_wr_rows[k].item == item;
      if (seen && s_wr_rows[k].state != s_wr_rows[i].state) {
        s_of_fail = "Your look could not be read";
        return;
      }
    }
    if (seen) {
      continue;
    }
    if (of_misfit(user, item)) {
      s_of_misfit++;
    } else if (o.count < GTAVI_PREFS_OUTFIT_ITEMS) {
      o.item[o.count] = item;
      o.state[o.count++] = s_wr_rows[i].state;
    } else {
      s_of_cut++;
    }
  }
  if (!o.count) {
    s_of_fail = "Nothing to save: no clothes read";
    return;
  }
  // A deletion can leave a gap, and a custom name can already use the next number.
  const uint32_t count = of_count(user);
  for (uint32_t number = 1; number <= count + 1; ++number) {
    gtavi_writer w;
    gtavi_writer_init(&w, o.name.text, GTAVI_PREFS_NAME_MAX);
    gtavi_put(&w, of_char_name(o.character));
    gtavi_put(&w, " ");
    gtavi_put_int(&w, (int32_t)number);
    uint32_t k = 0;
    while (k < count && !gtavi_str_eq(gtavi_prefs_of(m)->outfits[k].name.text, o.name.text)) {
      ++k;
    }
    if (k == count) {
      break;
    }
  }
  o.name.kind = GTAVI_PREFS_KIND_OUTFIT;
  o.name.source = GTAVI_PREFS_SRC_NONE;
  s_of_fail = gtavi_outfit_save(user, &o) ? 0 : "Not saved";
}
_Static_assert(GTAVI_PREFS_OUTFITS == 8, "the reason names the count");
static const char k_of_full[] = "Up to 8 outfits: delete one first";
static void of_save_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  int32_t at = -1;
  const int32_t r = gtavi_outfit_result(user, &at);
  if (gtavi_outfit_saving(user)) {
    out->status = GTAVI_STATUS_PENDING;
    out->text = "Saving";
  } else if (s_of_fail && gtavi_recent(m, s_of_fail_tick)) {
    // Keep the earlier successful save masked even after this failure goes stale.
    if (gtavi_player_character(m) == s_of_fail_char && gtavi_cs_outfit_epoch() == s_of_fail_epoch) {
      out->status = GTAVI_STATUS_FAILED;
      out->text = s_of_fail;
    }
  } else if (r == GTAVI_OF_R_SAVED) {
    static char s_saved[GTAVI_PREFS_NAME_MAX + 144];
    const gtavi_saved_outfit* saved = of_at(user, at);
    if (!of_receipt_mine(saved, user)) {
      return;
    }
    gtavi_writer w;
    gtavi_writer_init(&w, s_saved, (int)sizeof(s_saved));
    const gtavi_arg a[3] = {
        GTAVI_ARG_TEXT(of_name(saved, at, s_of_name_buf, (int)sizeof(s_of_name_buf))),
        GTAVI_ARG_INT((int32_t)s_of_misfit), GTAVI_ARG_INT((int32_t)s_of_cut)};
    if (gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_OUTFITS)) {
      gtavi_put_fmt(&w, "Kept this session only: {0}", a, 1);
    } else {
      gtavi_put_fmt(&w, "Added: {0}", a, 1);
    }
    if (s_of_misfit) {
      gtavi_put_fmt(&w, ". Left out, made for the other body: {0}", a + 1, 1);
    }
    if (s_of_cut) {
      _Static_assert(GTAVI_PREFS_OUTFIT_ITEMS == 32, "the text names the bound");
      gtavi_put_fmt(&w, ". Left out, past the 32 an outfit holds: {0}", a + 2, 1);
    }
    if (of_count(user) >= GTAVI_PREFS_OUTFITS) {
      gtavi_put(&w, ". ");
      gtavi_put_tr(&w, k_of_full);
    }
    out->status = (s_of_cut || s_of_misfit) ? GTAVI_STATUS_PARTIAL : GTAVI_STATUS_DONE;
    out->text = s_saved;
  } else if (r == GTAVI_OF_R_FULL) {
    out->status = GTAVI_STATUS_FAILED;
    out->text = "No room for another outfit";
  }
}
static const char* of_save_reason(const gtavi_menu_item* it, void* user) {
  const char* why = gtavi_cs_unavailable(user);
  if (why) {
    return why;
  }
  if (gtavi_player_character((const gtavi_worker_mem*)user) == GTAVI_CHAR_ANY) {
    return "Waiting for your character";
  }
  if (of_count(user) >= GTAVI_PREFS_OUTFITS) {
    // The scene shows the lock reason instead of a finished operation's description.
    gtavi_op_state receipt = {0};
    of_save_op(it, &receipt, user);
    return receipt.status == GTAVI_STATUS_DONE || receipt.status == GTAVI_STATUS_PARTIAL
               ? receipt.text
               : k_of_full;
  }
  return gtavi_outfit_busy(user) ? 0 : cs_job_reason(user, 0);
}
// The status tag alone fits in the auxiliary field; "PARTIAL 32/33" does not.
static int of_save_count(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  const uint32_t omitted = s_of_cut + s_of_misfit;
  int32_t at;
  if (!omitted || s_of_fail || gtavi_outfit_result(user, &at) != GTAVI_OF_R_SAVED) {
    return 0;
  }
  const gtavi_saved_outfit* saved = of_at(user, at);
  if (!of_receipt_mine(saved, user)) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_int(&w, (int32_t)saved->count);
  gtavi_put(&w, "/");
  gtavi_put_int(&w, (int32_t)(saved->count + omitted));
  return w.len;
}
static const gtavi_menu_item k_of_save = {
    GTAVI_ACTION_F("Save Outfit", of_save_fn),
    .id = OF_ROW_SAVE,
    .verb = "Save",
    .reason = of_save_reason,
    .op = of_save_op,
    .value_text = of_save_count,
    .flags = GTAVI_ITEM_NO_PIN,
    .desc =
        "Saves the items of What I'm Wearing that fit this character, head and eyes too: up to "
        "32, as they are at the press, not your full appearance."};
static const gtavi_menu_item k_of_heading = {GTAVI_SECTION_F("Manage")};
static const gtavi_menu_item k_of_head_jason = {GTAVI_SECTION_F("Jason's Outfits")};
static const gtavi_menu_item k_of_head_lucia = {GTAVI_SECTION_F("Lucia's Outfits")};
static const gtavi_menu_item k_of_none = {.kind = GTAVI_ITEM_INFO,
                                          .label = "No saved outfits",
                                          .flags = GTAVI_ITEM_SELECTABLE,
                                          .id = OF_ROW_NONE,
                                          .desc = "Outfits you save appear here."};
static gtavi_menu_item s_of_ring[4];
static char s_of_label[4][GTAVI_PREFS_NAME_MAX + 8];
static char s_of_note[4][16];
static uint32_t s_of_next;
static void of_row_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  of_wear_state(user, (int32_t)(it->id - OF_ROW_OUTFIT), out);
}
static const char* of_row_reason(const gtavi_menu_item* it, void* user) {
  const gtavi_saved_outfit* o = of_at(user, (int32_t)(it->id - OF_ROW_OUTFIT));
  if (o && !of_mine(o, user)) {
    return of_other_reason(o);
  }
  return of_busy_reason(user);
}
// The played character's outfits first, in saved order, then the other character's under their
// own heading (locked), then Manage over Save Outfit; with none, Save alone. A row's id is its
// outfit's saved index: after a delete the selection keeps its place, and an outfit's own page
// follows its record through the worker's compaction.
enum { OF_AT_HEAD_OTHER = -1, OF_AT_HEAD_MANAGE = -2, OF_AT_SAVE = -3 };
static int32_t of_mine_count(void* user, int* split) {
  const int c = gtavi_player_character((const gtavi_worker_mem*)user);
  const int32_t n = (int32_t)of_count(user);
  int32_t k = 0;
  for (int32_t i = 0; i < n; ++i) {
    k += (int)of_at(user, i)->character == c;
  }
  *split = c != GTAVI_CHAR_ANY && k < n;
  return *split ? k : n;
}
static int32_t of_nth(void* user, int mine, int32_t k) {
  const int c = gtavi_player_character((const gtavi_worker_mem*)user);
  for (int32_t i = 0; i < (int32_t)of_count(user); ++i) {
    if (((int)of_at(user, i)->character == c) == mine && k-- == 0) {
      return i;
    }
  }
  return -1;
}
static int32_t of_list_at(void* user, int32_t r) {
  int split = 0;
  const int32_t n = (int32_t)of_count(user);
  const int32_t mine = of_mine_count(user, &split);
  if (!split && r < n) {
    return r;
  }
  if (split && r < mine) {
    return of_nth(user, 1, r);
  }
  if (split && r == mine) {
    return OF_AT_HEAD_OTHER;
  }
  if (split && r <= n) {
    return of_nth(user, 0, r - mine - 1);
  }
  return (n && r - n - split == 0) ? OF_AT_HEAD_MANAGE : OF_AT_SAVE;
}
static int32_t of_list_count(void* user) {
  int split = 0;
  const int32_t n = (int32_t)of_count(user);
  (void)of_mine_count(user, &split);
  return n ? n + split + 2 : 1;
}
static const gtavi_menu_item* of_list_row(int32_t r, void* user) {
  const int32_t i = of_list_at(user, r);
  if (i == OF_AT_HEAD_OTHER) {
    return gtavi_player_character((const gtavi_worker_mem*)user) == GTAVI_CHAR_LUCIA
               ? &k_of_head_jason
               : &k_of_head_lucia;
  }
  if (i == OF_AT_HEAD_MANAGE) {
    return &k_of_heading;
  }
  if (i == OF_AT_SAVE) {
    return &k_of_save;
  }
  const gtavi_saved_outfit* o = of_at(user, i);
  if (!o) {
    return &k_of_none;
  }
  const uint32_t k = s_of_next++ % 4u;
  gtavi_menu_item* it = &s_of_ring[k];
  it->kind = GTAVI_ITEM_SUBMENU;
  it->label = of_name(o, i, s_of_label[k], (int)sizeof(s_of_label[k]));
  it->child = &g_of_page;
  it->id = OF_ROW_OUTFIT + (uint32_t)i;
  gtavi_writer w;
  gtavi_writer_init(&w, s_of_note[k], (int)sizeof(s_of_note[k]));
  const gtavi_arg a[1] = {GTAVI_ARG_INT((int32_t)o->count)};
  gtavi_put_fmt(&w, o->count == 1 ? "{0} item" : "{0} items", a, 1);
  it->note = s_of_note[k];
  it->op = of_row_op;
  it->reason = of_row_reason;
  it->detail = of_card;
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;
  it->desc = "Wear it, rename it or delete it.";
  return it;
}
// The "n / total" counter counts the outfits and Save, never a heading.
static int32_t of_list_ordinal(int32_t row, int32_t* total, void* user) {
  *total = (int32_t)of_count(user) + 1;
  int32_t k = 0;
  for (int32_t r = 0; r <= row; ++r) {
    const int32_t at = of_list_at(user, r);
    k += at >= 0 || at == OF_AT_SAVE;
  }
  return k;
}
static void of_list_open(const gtavi_menu_item* from, void* user) {
  (void)from;
  (void)user;
  gtavi_names_retry();
}
static gtavi_menu_page g_of_list_page = {.title = "Saved Outfits",
                                         .crumb = "Outfits",
                                         .flags = GTAVI_PAGE_SAVED_IN(GTAVI_PREFS_FILE_OUTFITS),
                                         .id = 0x3a50,
                                         .on_open = of_list_open,
                                         .count = of_list_count,
                                         .row = of_list_row,
                                         .ordinal = of_list_ordinal};
