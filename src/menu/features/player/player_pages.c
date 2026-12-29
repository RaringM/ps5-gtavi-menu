// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Player page and its subpages: Status, Focus, Movement, Animations, Money and Capacity Levels.

#include "menu/features/player/player_pages.h"
#include "menu/features/menu_pages.h"
#include "menu/features/people/people_pages_animations.h"
#include "menu/features/studio/studio.h"
#include "menu/ui/menu_catalog.h"
#include "menu/ui/menu_slots.h"

// --- The rows' values: what the player asked for. Only the menu writes them. ---
// They start at zero (god off, hour 0, weather 0), except the proposed wanted level.
static int32_t g_set_wanted = 1;  // proposed level (Cross sets it)
// See-Through (visuals_ghost.c): one stepper for your character, one for the
// vehicle you are in. The worker's line for what it last read or did replaces the description.
int32_t gtavi_menu_ghost_player;  // step: Off, A Little, Half, Mostly (the worker zeroes it)
static const char* ghost_player_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_ghost_text(user, GTAVI_GHOST_PLAYER);
}
// Telekinesis (player_telekinesis.c): the power and its throw strength.
int32_t gtavi_menu_telekinesis;  // the row (the worker zeroes it on Circle, a character change)
static int32_t g_tk_strength = GTAVI_TK_STRENGTH_DEFAULT;
static const char* const k_tk_strengths[GTAVI_TK_STRENGTHS] = {"Light", "Strong", "Mighty"};
static const char* tk_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_tk_text(user);
}
static int32_t g_infinite_focus;
// Movement (Player page).
int32_t gtavi_menu_noclip;        // exposed: the worker clears it when Circle exits No-Clip
int32_t gtavi_menu_health_regen;  // exposed: the worker resets it to Normal when it drops
int32_t gtavi_menu_stay_on_bike;  // exposed: the worker clears it when the setter is not bound
int32_t gtavi_menu_noclip_speed;  // the row's; a load shows the stored speed (gtavi_setting_show)
// No-Clip Speed in the worker's encoding (0 Slow, 1 Normal, 2 Fast; reordered before any release).
static const char* const k_noclip_speeds[] = {"Slow", "Normal", "Fast"};
#define AP_NC_SPEEDS 3
static const char* need_reading(void* user) {
  (void)user;
  return gtavi_menu_readings.valid ? 0 : "No reading yet";
}
// Settings submenu.
static const char* need_focus_reading(void* user) {
  (void)user;
  return gtavi_menu_readings.focus_valid ? 0 : "No Focus reading";
}
// "73%" once a full charge has been seen; before that the raw charge over an unknown maximum ("4.2
// / ?"), so that a partial meter never reads as a share of a guess. The short form fits the value
// at every text size; the description says what the "?" means.
static int focus_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  gtavi_format_opts plain = {0};
  if (value >= 0) {
    return gtavi_format_number(buf, cap, value, GTAVI_FMT_PERCENT, 0, 0, &plain);
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_fixed(&w, gtavi_menu_readings.focus_tenths, 1);
  gtavi_put(&w, " / ?");
  return w.len;
}
// Breath: the share left while underwater. "Not underwater" is shown only for a reading at the
// surface. One that could not be taken is unknown: a dash and no bar, never the surface and never 0
// %. This is not the state of Infinite Breath: that feature changes the limit, this only shows what
// is left.
static int breath_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  gtavi_format_opts plain = {0};
  if ((uint32_t)gtavi_menu_readings.breath_valid == GTAVI_BREATH_SURFACED) {
    return gtavi_tr_copy(buf, cap, "Not underwater");
  }
  if ((uint32_t)gtavi_menu_readings.breath_valid != GTAVI_BREATH_UNDER) {
    return gtavi_str_copy(buf, cap, "\xe2\x80\x94");
  }
  return gtavi_format_number(buf, cap, value, GTAVI_FMT_PERCENT, 0, 0, &plain);
}
static int focus_state_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  return gtavi_tr_copy(buf, cap, value ? "Active" : "Not active");
}
static int wanted_stars_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  const gtavi_arg a = GTAVI_ARG_INT(value);
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_fmt(&w, value == 1 ? "{0} star" : "{0} stars", &a, 1);
  return w.len;
}
// Player > Wanted State: the worker's state code as its name.
static int wanted_state_text(int32_t value, char* buf, int cap, void* user) {
  (void)user;
  return gtavi_wanted_state_text(value, buf, cap);
}
// Player > Money. The worker reads the balances while this page is on top (gtavi_worker_money) and
// the rows only format them. A balance that could not be read shows a dash and the reason as its
// description. The note about the frozen bank is listed only while that account holds money. Below
// are the Change Pocket Cash rows (left out where money_edit_enabled is 0).
static const gtavi_money_balance* money_balance(void* user, int k) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  return m ? gtavi_money_of(user, k) : 0;
}
static const char* money_reason(void* user, int k) {
  const gtavi_money_balance* b = money_balance(user, k);
  switch (b ? b->status : GTAVI_MONEY_S_NONE) {
    case GTAVI_MONEY_S_OK:
      return 0;
    case GTAVI_MONEY_S_NO_PLAYER:
      return "Waiting for your character";
    case GTAVI_MONEY_S_UNBOUND:
      return "Not in this build";
    case GTAVI_MONEY_S_NOT_OWN:
      return "Not while a mission inventory is in use";
    case GTAVI_MONEY_S_NOT_FOUND:
      return k == GTAVI_MONEY_POCKET ? "No wallet found" : "No account found";
    case GTAVI_MONEY_S_LAYOUT:
    case GTAVI_MONEY_S_QTY:
      return "Could not be read";
    default:
      return "No reading yet";
  }
}
static const char* need_pocket(void* user) {
  return money_reason(user, GTAVI_MONEY_POCKET);
}
static const char* need_checking(void* user) {
  return money_reason(user, GTAVI_MONEY_CHECKING);
}
static const char* need_savings(void* user) {
  return money_reason(user, GTAVI_MONEY_SAVINGS);
}
static const char* need_frozen(void* user) {
  return money_reason(user, GTAVI_MONEY_FROZEN);
}
// A capacity, shortened only when nothing is lost (a full figure can cut both label and value):
// "$100K" for an exact thousand from $10,000 up to a million, "$1.5M" / "$2M" for an exact hundred
// thousand from $1,000,000; anything else in full ("$12,345", "$1,050,000").
static void money_capacity(gtavi_writer* w, int64_t v) {
  if (v >= 1000000 && v <= 2000000000 && v % 100000 == 0) {
    const int32_t tenths = (int32_t)(v / 100000);
    gtavi_put(w, "$");
    if (tenths % 10) {
      gtavi_put_fixed(w, tenths, 1);
    } else {
      gtavi_put_uint(w, (uint32_t)tenths / 10u, 0);  // "$2M", not "$2.0M"
    }
    gtavi_put(w, "M");
  } else if (v >= 10000 && v < 1000000 && v % 1000 == 0) {
    gtavi_put(w, "$");
    gtavi_put_uint(w, (uint32_t)(v / 1000), 0);
    gtavi_put(w, "K");
  } else {
    gtavi_put_money(w, (int32_t)v);
  }
}
// "$1,250 / $20K": the balance and its capacity ("no limit" for an unlimited slot, a dash when
// the capacity is unknown). An unread balance writes nothing: its row shows the dash.
static int money_text(void* user, int k, char* buf, int cap) {
  const gtavi_money_balance* b = money_balance(user, k);
  if (!b || b->status != GTAVI_MONEY_S_OK || cap < 2) {
    buf[0] = 0;
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_money(&w, (int32_t)b->balance);
  gtavi_put(&w, " / ");
  if (b->capacity > 0) {
    money_capacity(&w, b->capacity);
  } else if (b->capacity < 0) {
    gtavi_put_tr(&w, "no limit");
  } else {
    gtavi_put(&w, "\xe2\x80\x94");
  }
  return w.len;
}
static int pocket_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return money_text(user, GTAVI_MONEY_POCKET, buf, cap);
}
static int checking_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return money_text(user, GTAVI_MONEY_CHECKING, buf, cap);
}
static int savings_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return money_text(user, GTAVI_MONEY_SAVINGS, buf, cap);
}
// "$1,250 held": what the frozen account holds.
static int frozen_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  const gtavi_money_balance* b = money_balance(user, GTAVI_MONEY_FROZEN);
  if (!b || b->status != GTAVI_MONEY_S_OK || cap < 2) {
    buf[0] = 0;
    return 0;
  }
  const gtavi_format_opts o = {0};
  char amt[24];
  gtavi_format_number(amt, (int)sizeof(amt), (int32_t)b->balance, GTAVI_FMT_CURRENCY, 0, 0, &o);
  const gtavi_arg a = gtavi_arg_raw(amt, GTAVI_RAW_NUMBER_TEXT);
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  gtavi_put_fmt(&w, "{0} held", &a, 1);
  return w.len;
}
// Change Pocket Cash (money_edit_enabled). Add and Set To share one Amount, a preset or Custom.
// Cross on either asks first, naming the exact amount, then hands the worker one request
// (gtavi_cash_request). The row shows the worker's result. The amount is not a setting.
#define CASH_PRESETS 5
static const int32_t k_cash_presets[CASH_PRESETS] = {1, 100, 1000, 10000, 100000};
static const char* const k_cash_amounts[CASH_PRESETS + 1] = {"$1",      "$100",     "$1,000",
                                                             "$10,000", "$100,000", "Custom"};
static int32_t g_cash_choice;      // index into k_cash_amounts ($1 first: the smallest test)
static int32_t g_cash_custom = 1;  // the Custom amount
#define CASH_CUSTOM_MAX 100000
// Custom Amount is typed on the digit pad (for long values and quick entry): the digits as typed,
// parsed into g_cash_custom after every edit, which also picks Custom in Amount.
static char g_cash_typed[8];
static uint32_t g_cash_typed_len;
static void cash_typed_changed(void* user) {
  (void)user;
  int64_t v = 0;
  for (uint32_t i = 0; i < g_cash_typed_len; ++i) {
    v = v * 10 + (g_cash_typed[i] - '0');
  }
  g_cash_custom = (int32_t)(v < 1 ? 1 : v > CASH_CUSTOM_MAX ? CASH_CUSTOM_MAX : v);
  if (g_cash_typed_len) {
    g_cash_choice = CASH_PRESETS;  // typing an amount means Custom
  }
}
static void cash_money(gtavi_writer* w, int64_t v);
static char g_cash_typed_note[32];
static const char* cash_typed_status(void* user) {
  (void)user;
  char amt[16];
  gtavi_writer mw;
  gtavi_writer_init(&mw, amt, (int)sizeof(amt));
  cash_money(&mw, g_cash_custom);
  const gtavi_arg a = gtavi_arg_raw(amt, GTAVI_RAW_NUMBER_TEXT);
  gtavi_writer w;
  gtavi_writer_init(&w, g_cash_typed_note, (int)sizeof(g_cash_typed_note));
  gtavi_put_fmt(&w, "Uses {0}", &a, 1);
  return g_cash_typed_note;
}
static gtavi_keyboard g_cash_kb = {
    .text = g_cash_typed,
    .len = &g_cash_typed_len,
    .cap = 7,  // six digits: up to $100,000 (more is held at the top)
    .changed = cash_typed_changed,
    .status = cash_typed_status,
    .desc = "The Custom amount, in dollars, from $1 to $100,000. Back when you are done.",
    .digits = 1};
static int cash_custom_text(int32_t v, char* buf, int cap, void* user);
static int32_t cash_amount(void) {
  return (g_cash_choice >= 0 && g_cash_choice < CASH_PRESETS) ? k_cash_presets[g_cash_choice]
                                                              : g_cash_custom;
}
static int32_t cash_kind(const gtavi_menu_item* it) {
  return it && it->id == 0x1108 ? GTAVI_CASH_SET : GTAVI_CASH_ADD;
}
static const char* need_cash_build(void* user) {
  return gtavi_arm_has(user, GTAVI_ARM_MONEY) ? 0 : "Not in this build";
}
static const char* cash_reason(const gtavi_menu_item* it, void* user) {
  return gtavi_cash_unavailable((const gtavi_worker_mem*)user, cash_kind(it));
}
static void cash_add(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  (void)gtavi_cash_request((gtavi_worker_mem*)user, GTAVI_CASH_ADD, cash_amount());
}
static void cash_set(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  (void)gtavi_cash_request((gtavi_worker_mem*)user, GTAVI_CASH_SET, cash_amount());
}
// "$1,250" (or "-$1,250"): a dollar amount, signed.
static void cash_money(gtavi_writer* w, int64_t v) {
  gtavi_put_money(w, v > GTAVI_MONEY_QTY_MAX    ? GTAVI_MONEY_QTY_MAX
                     : v < -GTAVI_MONEY_QTY_MAX ? -GTAVI_MONEY_QTY_MAX
                                                : v);
}
static void cash_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  gtavi_cash_op((const gtavi_worker_mem*)user, cash_kind(it), out);
}
// The confirmation names the exact amount ("Add $1,000 to Pocket Cash? ..."). The rows point at
// these buffers; the page's row() rewrites a row's question each time it is fetched (the scene
// reads it every frame), so it always names the amount chosen now.
static char g_cash_ask[2][96];
static const gtavi_menu_item* cash_row_ask(const gtavi_menu_item* it) {
  const int k = cash_kind(it) == GTAVI_CASH_SET;
  char amount[9];
  gtavi_writer w;
  gtavi_writer_init(&w, amount, sizeof(amount));
  cash_money(&w, cash_amount());
  const gtavi_arg dollars = gtavi_arg_raw(amount, GTAVI_RAW_NUMBER_TEXT);
  gtavi_writer_init(&w, g_cash_ask[k], sizeof(g_cash_ask[k]));
  gtavi_put_fmt(&w,
                k ? "Set Pocket Cash to {0}? The difference is added. The game keeps it when it saves."
                  : "Add {0} to Pocket Cash? The game keeps it when it saves.",
                &dollars, 1);
  return it;
}
#define CASH_FLAGS GTAVI_ITEM_NO_PIN
static int cash_custom_text(int32_t v, char* buf, int cap, void* user) {
  (void)v;
  (void)user;
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap);
  cash_money(&w, g_cash_custom);
  return w.len;
}

#define MONEY_ROW(lbl, idn, need, text, tag, d)                    \
  {GTAVI_INFO_F(lbl, 0, text), .id = (idn), .unavailable = (need), \
   .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN | (tag), .desc = (d)}
static const gtavi_menu_item k_money_items[] = {
    MONEY_ROW("Pocket Cash", 0x1101, need_pocket, pocket_text, 0,
              "Cash the character you are playing carries, out of the most the wallet holds. Each "
              "character has their own."),
    MONEY_ROW("Checking", 0x1102, need_checking, checking_text, 0,
              "BuckMe Checking balance, out of what its accounts can hold. Shared by both "
              "characters."),
    MONEY_ROW("Savings", 0x1103, need_savings, savings_text, 0,
              "BuckMe Family Savings balance, out of what it can hold. Shared by both characters."),
    MONEY_ROW("Bank Frozen", 0x1104, need_frozen, frozen_text, GTAVI_ITEM_EXPERIMENTAL,
              "The bank is locked for now: the game holds your checking money until the story "
              "unlocks it."),
    {GTAVI_SECTION_F("Change Pocket Cash"), .needs = GTAVI_ARM_MONEY},
    {GTAVI_STEPPER_F("Amount", &g_cash_choice, k_cash_amounts, CASH_PRESETS + 1, 0), .id = 0x1105,
     .needs = GTAVI_ARM_MONEY, .unavailable = need_cash_build,
     .flags = GTAVI_ITEM_CHOICE | CASH_FLAGS | GTAVI_ITEM_NO_WRAP,
     .desc = "How much to add, or the Pocket Cash to set. Custom uses the amount below."},
    {GTAVI_KEYBOARD_ITEM_F("Custom Amount", &g_cash_kb), .id = 0x1106, .needs = GTAVI_ARM_MONEY,
     .value_text = cash_custom_text, .unavailable = need_cash_build, .flags = CASH_FLAGS,
     .desc = "Type the amount on a number pad; Amount switches to Custom as you type."},
    {GTAVI_ACTION_F("Add to Pocket Cash", cash_add), .id = 0x1107, .needs = GTAVI_ARM_MONEY,
     .verb = "Add", .confirm = g_cash_ask[0], .unavailable = need_cash_build, .reason = cash_reason,
     .op = cash_op, .flags = CASH_FLAGS,
     .desc = "Adds the amount to this character's cash, then checks it and both accounts."},
    {GTAVI_ACTION_F("Set Pocket Cash To", cash_set), .id = 0x1108, .needs = GTAVI_ARM_MONEY,
     .verb = "Set", .confirm = g_cash_ask[1], .unavailable = need_cash_build, .reason = cash_reason,
     .op = cash_op, .flags = CASH_FLAGS,
     .desc = "Raises this character's cash to the amount by adding the difference. Lowering is not "
             "available."},
};
#undef MONEY_ROW
// The places of the rows in k_money_items, which the slots below list by name.
enum {
  MONEY_POCKET,
  MONEY_CHECKING,
  MONEY_SAVINGS,
  MONEY_FROZEN,  // the note, listed only while the bank holds money
  MONEY_CASH_HEADING,
  MONEY_AMOUNT,
  MONEY_CUSTOM,
  MONEY_ADD,
  MONEY_SET,
  MONEY_ROWS
};
_Static_assert(MONEY_ROWS == sizeof(k_money_items) / sizeof(k_money_items[0]),
               "every Money row has its name and its slot");
static int money_frozen_shown(void* user) {
  const gtavi_money_balance* f = money_balance(user, GTAVI_MONEY_FROZEN);
  return f && f->status == GTAVI_MONEY_S_OK && f->balance > 0;
}
static const gtavi_menu_item* money_add_row(int32_t k, void* user) {
  (void)k;
  (void)user;
  return cash_row_ask(&k_money_items[MONEY_ADD]);
}
static const gtavi_menu_item* money_set_row(int32_t k, void* user) {
  (void)k;
  (void)user;
  return cash_row_ask(&k_money_items[MONEY_SET]);
}
// The Change Pocket Cash group (its heading, Amount, Custom Amount, Add, Set) needs the money arm
// on each row, so a build that does not offer it lists the readout alone.
static const gtavi_slot k_money_slots[] = {
    {.item = &k_money_items[MONEY_POCKET]},
    {.item = &k_money_items[MONEY_CHECKING]},
    {.item = &k_money_items[MONEY_SAVINGS]},
    {.item = &k_money_items[MONEY_FROZEN], .offered = money_frozen_shown},
    {.item = &k_money_items[MONEY_CASH_HEADING]},
    {.item = &k_money_items[MONEY_AMOUNT]},
    {.item = &k_money_items[MONEY_CUSTOM]},
    {.item = &k_money_items[MONEY_ADD], .row = money_add_row},
    {.item = &k_money_items[MONEY_SET], .row = money_set_row},
};
static int32_t money_count(void* user) {
  return gtavi_slots_count(k_money_slots, GTAVI_SLOT_N(k_money_slots), user);
}
static const gtavi_menu_item* money_row(int32_t r, void* user) {
  return gtavi_slots_row(k_money_slots, GTAVI_SLOT_N(k_money_slots), r, user);
}
static const gtavi_menu_page g_money_page = {GTAVI_PAGE_F("Balances", k_money_items),
                                             .id = GTAVI_MONEY_PAGE_ID, .crumb = "Balances",
                                             .count = money_count, .row = money_row};

// Player > Capacity Levels. Three rows that only read, in every build, and with stats_edit_enabled
// one Raise row per capacity: Cross asks first, then hands the worker one request
// (gtavi_stats_request).
static int32_t stats_index(const gtavi_menu_item* it) {  // GTAVI_STATS_HEALTH.. of a row
  return !it ? 0 : (int32_t)(it->id >= 0x1114u ? it->id - 0x1114u : it->id - 0x1111u);
}
static const char* need_stats_reading(void* user) {
  return gtavi_stats_reading_unavailable((const gtavi_worker_mem*)user);
}
// "Level 3": a level number, not a bar. Without a reading the row is unavailable and the shared row
// shows a dash with the reason ("Unknown" here is only a fallback): unknown is never 0. The getter
// also answers 0 when the game has no record for the character, so a 0 says so.
static int stats_level_text(int k, char* buf, int cap, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  if (!m || gtavi_stats_status(user) != GTAVI_STATS_S_OK || k < 0 || k >= GTAVI_STATS_COUNT) {
    return gtavi_str_copy(buf, cap, "Unknown");
  }
  const int32_t level = gtavi_stats_level(user, k);
  if (!level) {
    return gtavi_tr_copy(buf, cap, "Level 0 (or no record)");
  }
  const gtavi_format_opts o = {0};
  const int n = gtavi_tr_copy(buf, cap, "Level ");
  return n + gtavi_format_number(buf + n, cap - n, level, GTAVI_FMT_INT, 0, 0, &o);
}
static int stats_health_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return stats_level_text(GTAVI_STATS_HEALTH, buf, cap, user);
}
static int stats_stamina_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return stats_level_text(GTAVI_STATS_STAMINA, buf, cap, user);
}
static int stats_focus_text(int32_t value, char* buf, int cap, void* user) {
  (void)value;
  return stats_level_text(GTAVI_STATS_FOCUS, buf, cap, user);
}
static const char* need_stats_build(void* user) {
  return gtavi_arm_has(user, GTAVI_ARM_STATS) ? 0 : "Not in this build";
}
static void stats_raise_health(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  (void)gtavi_stats_request((gtavi_worker_mem*)user, GTAVI_STATS_RAISE_HEALTH);
}
static void stats_raise_stamina(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  (void)gtavi_stats_request((gtavi_worker_mem*)user, GTAVI_STATS_RAISE_STAMINA);
}
static void stats_raise_focus(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  (void)gtavi_stats_request((gtavi_worker_mem*)user, GTAVI_STATS_RAISE_FOCUS);
}
// DONE names the verified before and after; OTHER names what the level reads. One buffer: only the
// row of the last request shows a result.
static char g_stats_result[80];
static void stats_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  const gtavi_worker_mem* m = (const gtavi_worker_mem*)user;
  gtavi_stats_op(m, stats_index(it) + 1, out);
  if (!m || (out->status != GTAVI_STATUS_DONE && out->status != GTAVI_STATUS_PARTIAL) ||
      out->text) {
    return;
  }
  const int done = out->status == GTAVI_STATUS_DONE;  // otherwise GTAVI_STATS_R_OTHER
  const gtavi_arg a[2] = {
      GTAVI_ARG_INT(done ? gtavi_stats_cap_before(user) : gtavi_stats_cap_after(user)),
      GTAVI_ARG_INT(done ? gtavi_stats_cap_after(user) : gtavi_stats_cap_target(user))};
  gtavi_writer w;
  gtavi_writer_init(&w, g_stats_result, (int)sizeof(g_stats_result));
  gtavi_put_fmt(&w, done ? "Went from Level {0} to {1}" : "Reads Level {0}, expected {1}", a, 2);
  out->text = g_stats_result;
}
// A row that cannot act says why, but first what its own last request did, while that shows: the
// raise to 100 locks the row it was asked on.
static const char* stats_reason(const gtavi_menu_item* it, void* user) {
  const char* why = gtavi_stats_unavailable((const gtavi_worker_mem*)user, stats_index(it) + 1);
  gtavi_op_state op = {0};
  if (why) {
    stats_op(it, &op, user);
  }
  return op.text ? op.text : why;
}
#define STATS_LEVEL_ROW(lbl, idn, text, d)                                     \
  {GTAVI_INFO_F(lbl, 0, text), .id = (idn), .unavailable = need_stats_reading, \
   .flags = GTAVI_ITEM_SELECTABLE | GTAVI_ITEM_NO_PIN, .desc = (d)}
static const char k_stats_raise_desc[] =
    "One level up for the character you are playing, the way the game raises it, then checked. "
    "No undo.";
#define STATS_RAISE_ROW(lbl, idn, fn, ask)               \
  {GTAVI_ACTION_F(lbl, fn),                              \
   .id = (idn),                                          \
   .needs = GTAVI_ARM_STATS,                             \
   .verb = "Raise",                                      \
   .confirm = (ask),                                     \
   .unavailable = need_stats_build,                      \
   .reason = stats_reason,                               \
   .op = stats_op,                                       \
   .flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_LOCK_RECEIPT, \
   .desc = k_stats_raise_desc}
static const gtavi_menu_item k_stats_items[] = {
    STATS_LEVEL_ROW("Maximum Health", 0x1111, stats_health_text,
                    "Lasting health capacity level for the character you are playing, as the game "
                    "stores it. Each character has their own."),
    STATS_LEVEL_ROW("Maximum Stamina", 0x1112, stats_stamina_text,
                    "Lasting stamina capacity level for the character you are playing, as the "
                    "game stores it. Each character has their own."),
    STATS_LEVEL_ROW("Maximum Focus", 0x1113, stats_focus_text,
                    "Lasting Focus capacity level for the character you are playing, as the game "
                    "stores it. Each character has their own."),
    GTAVI_SECTION("Raise a Level"),
    STATS_RAISE_ROW("Raise Maximum Health", 0x1114, stats_raise_health,
                    "Raise Maximum Health by one level for this character? This is permanent: it "
                    "cannot be undone, and the game keeps it when it saves."),
    STATS_RAISE_ROW("Raise Maximum Stamina", 0x1115, stats_raise_stamina,
                    "Raise Maximum Stamina by one level for this character? This is permanent: it "
                    "cannot be undone, and the game keeps it when it saves."),
    STATS_RAISE_ROW("Raise Maximum Focus", 0x1116, stats_raise_focus,
                    "Raise Maximum Focus by one level for this character? This is permanent: it "
                    "cannot be undone, and the game keeps it when it saves."),
};
#undef STATS_LEVEL_ROW
#undef STATS_RAISE_ROW
static const gtavi_menu_page g_stats_page = {GTAVI_PAGE_F("Capacity Levels", k_stats_items),
                                             .id = GTAVI_STATS_PAGE_ID, .crumb = "Capacity Levels",
                                             .hidden = gtavi_rows_hidden};

// Player: features on the player's character, in groups. Set Wanted Level offers up to 5, the
// highest the game reports when it starts; the feature still refuses anything above the current
// maximum, which a script can lower.
#define GTAVI_WANTED_MAX 5
static const char* perf_row_prepare(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  perf_init();  // the table, before the browser reads it
  return 0;
}
static const char* scen_row_prepare(const gtavi_menu_item* it, void* user) {
  (void)it;
  (void)user;
  scen_init();  // the table is built before the catalog is entered or a pin resolves
  return 0;
}

// Player > Status: readings only, sampled while the menu is open.
static const gtavi_menu_item k_player_status_items[] = {
    GTAVI_SECTION("Health"),
    {GTAVI_INFO_F("Health", &gtavi_menu_readings.health_pct, 0), .id = 0x010a,
     .unavailable = need_reading, .flags = GTAVI_ITEM_METER, .min = 0, .max = 100,
     .fmt = GTAVI_FMT_PERCENT, .tone = GTAVI_TONE_HEALTH},
    GTAVI_SECTION("Wanted"),
    {GTAVI_INFO_F("Wanted Level", &gtavi_menu_readings.wanted, wanted_stars_text), .id = 0x010b,
     .unavailable = need_reading},
    {GTAVI_INFO_F("Wanted State", &gtavi_menu_readings.wanted_state, wanted_state_text),
     .id = 0x0113, .unavailable = need_reading},
    GTAVI_SECTION("Focus"),
    {GTAVI_INFO_F("Focus", &gtavi_menu_readings.focus_pct, focus_text), .id = 0x011d,
     .unavailable = need_focus_reading, .flags = GTAVI_ITEM_METER, .min = 0, .max = 100,
     .fmt = GTAVI_FMT_PERCENT},
    {GTAVI_INFO_F("Focus State", &gtavi_menu_readings.focus_active, focus_state_text), .id = 0x011e,
     .unavailable = need_focus_reading},
    GTAVI_SECTION("Breath"),
    {GTAVI_INFO_F("Breath", &gtavi_menu_readings.breath_pct, breath_text), .id = 0x0125,
     .unavailable = need_reading, .flags = GTAVI_ITEM_METER, .min = 0, .max = 100,
     .fmt = GTAVI_FMT_PERCENT},
};
// Read-only: nothing is highlighted, Up/Down scroll, and the page text explains the readings
// that need it (the rows' own descriptions could never be shown without a selection).
static const gtavi_menu_page g_player_status_page = {
    GTAVI_PAGE_F("Status", k_player_status_items), .id = GTAVI_FOCUS_PAGE_ID, .crumb = "Status",
    .desc =
        "Updated while the menu is open. Focus shows \"?\" as its maximum until the menu has seen "
        "it full; Breath is what is left underwater; Heat: the police know you."};

// Stay On Bike: the worker's op reads PENDING until it is set on the character, DONE after Off.
static const char* const k_regen_rates[GTAVI_REGEN_RATES] = {"x1", "x2", "x5", "x10"};
// Drunk: the game's own drunkenness, on you (Player > Movement) or on a person with you (People).
// Left/Right picks a stage and Cross sets it once. The game wears it off at its own rate, and Sober
// ends only ours. Never turned on by a load. Whether a stage shows in how they walk is not known,
// so the text does not promise it (stage 3 and up changes ladders and stumbling).
GTAVI_SHARED const char* const k_drunk_opts[GTAVI_DRUNK_STAGES] = {
    "Sober", "Tipsy", "Slightly Drunk", "Drunk", "Smashed"};
static int32_t g_drunk_sel;
static void player_drunk_set(int row, int32_t v, void* user) {
  (void)row;
  (void)gtavi_drunk_set(user, GTAVI_DRUNK_PLAYER, v);
}
static void player_drunk_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  gtavi_drunk_op(user, GTAVI_DRUNK_PLAYER, out);
}
static const char* player_drunk_reason(const gtavi_menu_item* it, void* user) {
  gtavi_op_state o = {GTAVI_STATUS_NONE, -1, 0, 0, 0, 0};
  player_drunk_op(it, &o, user);
  return gtavi_op_busy(o.status) ? 0 : gtavi_drunk_unavailable(user, GTAVI_DRUNK_PLAYER);
}
// What the game reads now, from the committed reading (asking for it), or NULL before one arrives,
// so the row's own text shows. Only the player's stage is read: a person's row keeps its own text.
static const char* player_drunk_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  static char desc[GTAVI_SCENE_DESC];
  const char* name = gtavi_drunk_name(gtavi_drunk_stage(user, GTAVI_DRUNK_PLAYER));
  if (!name) {
    return 0;
  }
  const gtavi_arg stage = GTAVI_ARG_WORD(name);
  gtavi_writer w;
  gtavi_writer_init(&w, desc, (int)sizeof(desc));
  gtavi_put_fmt(&w, "Right now: {0}. It wears off over time; Sober ends what the menu set.", &stage,
                1);
  return desc;
}
// Player > Money and Stats and Player > Animations: grouping pages of the menu tree.
static const gtavi_menu_item k_money_stats_items[] = {
    {GTAVI_SUBMENU_F("Balances", &g_money_page), .id = 0x0120,
     .desc = "Check Pocket Cash, BuckMe Checking and Family Savings. Add cash to your pocket."},
    {GTAVI_SUBMENU_F("Capacity Levels", &g_stats_page), .id = 0x0122,
     .desc = "Check and raise this character's maximum health, stamina and Focus. Each character "
             "has their own levels."},
};
static const gtavi_menu_page g_money_stats_page = {
    GTAVI_PAGE_F("Money and Stats", k_money_stats_items), .id = 0x2c00, .crumb = "Money and Stats"};
static const gtavi_menu_item k_player_anim_items[] = {
    {GTAVI_CATALOG_ITEM_F("Performances", &k_perf_catalog), .id = 0x0117,
     .describe = perf_row_prepare,
     .desc = "Stock animations on your character, on foot. Cross plays one; Cross again stops it. "
             "May disturb a mission."},
    {GTAVI_CATALOG_ITEM_F("Scenarios", &k_scen_catalog), .id = 0x0119, .describe = scen_row_prepare,
     .desc = "The game's own ambient activities: smoke, dance, guard, sit, lean. Cross starts one "
             "where you stand; Cross again stops it."},
    {GTAVI_SUBMENU_F("All Animations", &gtavi_browser_groups_page), .data = &k_anim_view,
     .id = 0x011b, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Every animation dictionary in the game (about 55,000), by path, with search. Open "
             "one to play its clips on you. May disturb a mission."},
    {GTAVI_SUBMENU_F("Animations in Memory", &g_areg_page), .id = 0x0118,
     .needs = GTAVI_ARM_ANIMREG, .flags = GTAVI_ITEM_EXPERIMENTAL,
     .unavailable = gtavi_anim_reg_unavailable,
     .desc = "Every animation the game has in memory now, by dictionary. Play any clip on your "
             "character. Experimental. May disturb a mission."},
};
static const gtavi_menu_page g_player_anim_page = {GTAVI_PAGE_F("Animations", k_player_anim_items),
                                                   .id = 0x2d00, .crumb = "Animations",
                                                   .hidden = gtavi_rows_hidden};

// A setting: kept between sessions, or only for this session while prefs.ini cannot be written
// safely.
static const char* noclip_speed_describe(const gtavi_menu_item* it, void* user) {
  (void)it;
  return gtavi_prefs_file_held(user, GTAVI_PREFS_FILE_PREFS)
             ? "The speed No-Clip flies at. Holding L3 goes faster still. Lasts this session only."
             : 0;
}

#define SELF_OUTCOME_TICK(action) GTAVI_BIND_AT(self_outcomes[GTAVI_BIT32_(action)].tick)
static void refill_armour_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  out->status = gtavi_status_armour(user);
  if (out->status == GTAVI_STATUS_FAILED) {
    const int32_t result = gtavi_self_outcome(user, GTAVI_SELF_REQ_ARMOUR);
    out->text = result == GTAVI_SELF_R_NO_ARMOUR ? "No armor to refill"
                : result == GTAVI_SELF_R_UNBOUND ? "Not in this build"
                                                 : "Waiting for your character";
  }
}

static const gtavi_menu_item k_player_items[] = {
    // Readings live in Status (status-only rows clutter the controls; the game's own HUD shows most
    // of them), so every row here does something.
    {GTAVI_TOGGLE_BOUND_F("God Mode", god_requested), .id = 0x0101,
     .holds = GTAVI_HOLDS(GTAVI_HELD_GOD), .target = GTAVI_TARGET_PLAYER, .op = gtavi_hold_op,
     .desc = "Gunfire and impacts do not lower your health. Fire, explosions, long falls and "
             "drowning are not confirmed."},
    {GTAVI_ACTION_F("Heal", gtavi_feature_heal), .id = 0x0104, .verb = "Heal",
     .status = gtavi_status_heal, .op = gtavi_op_heal, .flags = GTAVI_ITEM_WHEEL_REPORT,
     .outcome_tick = SELF_OUTCOME_TICK(GTAVI_SELF_REQ_HEAL),
     .desc = "Restores your health to full. If damage you just took undoes it, it heals again as "
             "soon as the game allows."},
    {GTAVI_TOGGLE_BOUND_F("Never Wanted", nw_requested), .id = 0x0102,
     .holds = GTAVI_HOLDS(GTAVI_HELD_WANTED), .target = GTAVI_TARGET_PLAYER, .op = gtavi_hold_op,
     .unavailable = gtavi_need_no_lock, .desc = "Police stop pursuing you while on."},
    {GTAVI_ACTION_F("Clear Wanted Level", gtavi_feature_clear_wanted), .id = 0x010c,
     .op = gtavi_clear_wanted_op, .verb = "Clear", .unavailable = gtavi_need_no_lock_stars,
     .flags = GTAVI_ITEM_LOCK_RECEIPT,
     .desc =
         "Clears your wanted level and ends the police search, so you are no longer recognized."},
    GTAVI_SECTION("Wanted"),
    {GTAVI_PARAM_F("Set Wanted Level", &g_set_wanted, 0, GTAVI_WANTED_MAX, 1,
                   gtavi_feature_set_wanted),
     .id = 0x010e, .verb = "Set", .value_text = wanted_stars_text,
     .unavailable = gtavi_need_wanted_free, .op = gtavi_set_wanted_op,
     .flags = GTAVI_ITEM_NO_WRAP | GTAVI_ITEM_LOCK_RECEIPT,
     .desc = "Sets your wanted level. Raising it reports a crime, so police respond. Levels above "
             "the game's current maximum are refused."},
    {GTAVI_TOGGLE_BOUND_F("Lock Wanted Level", wlock_requested), .id = 0x010f,
     .holds = GTAVI_HOLDS(GTAVI_HELD_WANTED_LOCK), .target = GTAVI_TARGET_PLAYER,
     .unavailable = gtavi_need_no_never_wanted, .op = gtavi_wanted_lock_op,
     .desc = "Holds your current star count, including zero. Police can still lose your trail or "
             "stop chasing you."},
    // Clear Heat Only (0x0114) was withdrawn: on the console the police still recognized the
    // player in a pursuit, and out of one no effect was seen. Clear Wanted Level is the tool. Its
    // id stays retired.
    GTAVI_SECTION("Health"),
    {GTAVI_STEPPER_F("Health Regeneration", &gtavi_menu_health_regen, k_regen_rates,
                     GTAVI_REGEN_RATES, gtavi_feature_health_regen),
     .id = 0x0124, .op = gtavi_health_regen_op, .holds = GTAVI_HOLDS2(GTAVI_HELD2_REGEN),
     .target = GTAVI_TARGET_PLAYER, .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP,
     .desc = "Speeds up how fast your health refills. A story mission may set its own rate; yours "
             "is sent again when it ends."},
    {GTAVI_ACTION_F("Refill Armor", gtavi_feature_refill_armour), .id = 0x0106, .verb = "Refill",
     .status = gtavi_status_armour, .op = refill_armour_op,
     .outcome_tick = SELF_OUTCOME_TICK(GTAVI_SELF_REQ_ARMOUR), .flags = GTAVI_ITEM_WHEEL_REPORT,
     .desc = "Refills the armor you are wearing."},
    {GTAVI_TOGGLE_BOUND_F("Infinite Stamina", stamina_requested), .holds = GTAVI_HOLDS_NOTHING,
     .target = GTAVI_TARGET_PLAYER,  // topped up every frame
     .id = 0x0107, .desc = "Keeps your stamina full while on."},
    {GTAVI_TOGGLE_BOUND_F("Infinite Breath", breath_requested),
     .holds = GTAVI_HOLDS(GTAVI_HELD_BREATH), .target = GTAVI_TARGET_PLAYER, .id = 0x0108,
     .op = gtavi_hold_op, .desc = "Lets you stay underwater while on."},
    {GTAVI_TOGGLE_BOUND_F("No Ragdoll", ragdoll_off_requested), .id = 0x0109,
     .holds = GTAVI_HOLDS(GTAVI_HELD_RAGDOLL), .target = GTAVI_TARGET_PLAYER, .op = gtavi_hold_op,
     .desc = "Keeps you on your feet when hit or falling."},
    // Movement: stock velocity, freeze and collision natives,
    // each changed property restored on release.
    GTAVI_SECTION("Movement"),
    {GTAVI_TOGGLE_BOUND_F("Super Jump", sj_requested), .id = 0x0111,
     .holds = GTAVI_HOLDS(GTAVI_HELD_SUPER_JUMP), .target = GTAVI_TARGET_PLAYER,
     .desc = "Only running jumps send you much higher. Fall protection is held while on and may "
             "not cover every fall."},
    {GTAVI_TOGGLE_F("No-Clip", &gtavi_menu_noclip, 0), GTAVI_BIND_BOOL(nc_requested), .id = 0x0112,
     .holds = GTAVI_HOLDS(GTAVI_HELD_NOCLIP), .target = GTAVI_TARGET_PLAYER,
     .unavailable = gtavi_need_noclip, .op = gtavi_owed_restore_op,
     .flags = GTAVI_ITEM_WHEEL_VEHICLE,
     .desc = "On foot: float through walls. The left stick flies the way the camera looks, R2 and "
             "L2 rise and sink, hold L3 to go faster. Menu closed, Circle stops; in the air you "
             "drop."},
    {GTAVI_STEPPER_F("No-Clip Speed", &gtavi_menu_noclip_speed, k_noclip_speeds, AP_NC_SPEEDS,
                     gtavi_feature_noclip_speed),
     .id = 0x0115, .flags = GTAVI_ITEM_CHOICE, .describe = noclip_speed_describe,
     .desc = "The speed No-Clip flies at. Holding L3 goes faster still. Kept between sessions."},
    {GTAVI_TOGGLE_F("Stay On Bike", &gtavi_menu_stay_on_bike, gtavi_feature_stay_on_bike),
     .id = 0x0123, .op = gtavi_stay_on_bike_op,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_BIKE), .target = GTAVI_TARGET_PLAYER,
     .desc = "Keeps you on motorcycles and bicycles when you crash or are hit."},
    // Powers (gameplay-params "Telekinesis"): rows only
    // in a build that arms GTAVI_ARM_DIAG_TK (`.needs`).
    GTAVI_SECTION("Powers"),
    {GTAVI_TOGGLE_F("Telekinesis", &gtavi_menu_telekinesis, 0), GTAVI_BIND_BOOL(tk.req),
     .id = 0x0128, .needs = GTAVI_ARM_TK, .unavailable = gtavi_tk_unavailable,
     .describe = tk_describe, .op = gtavi_tk_op, .holds = GTAVI_HOLDS_NOTHING,
     .target = GTAVI_TARGET_PLAYER,  // the object is let go; nothing of its own state was changed
     .flags = GTAVI_ITEM_EXPERIMENTAL,
     .desc = "Grab a car or object you look at, float it with the camera and throw it. On foot; "
             "while on, the aim and fire buttons are its own."},
    {GTAVI_STEPPER_F("Throw Strength", &g_tk_strength, k_tk_strengths, GTAVI_TK_STRENGTHS,
                     gtavi_feature_tk_strength),
     .id = 0x0129, .needs = GTAVI_ARM_TK, .unavailable = gtavi_tk_unavailable,
     .flags = GTAVI_ITEM_CHOICE | GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_WRAP,
     .desc = "How hard Telekinesis throws what it holds."},
    // Focus: slot 0 of the player's special
    // ability, the slot stock fills. Refill is DONE only on a later reading that rose.
    GTAVI_SECTION("Focus"),
    {GTAVI_ACTION_F("Refill Focus", gtavi_feature_focus_refill), .id = 0x011f, .verb = "Refill",
     .unavailable = gtavi_focus_unavailable, .op = gtavi_focus_refill_op,
     .desc = "Fills your ability meter the way the game does."},
    {GTAVI_TOGGLE_F("Infinite Focus", &g_infinite_focus, gtavi_feature_infinite_focus),
     .id = 0x0121, .op = gtavi_infinite_focus_op, .holds = GTAVI_HOLDS_NOTHING,
     .target = GTAVI_TARGET_PLAYER,  // topped up while on
     .desc = "Refills your ability meter whenever it runs low. Off leaves the meter as it is. "
             "If it stalls, switch it off and on."},
    GTAVI_SECTION("Looks and Effects"),
    {GTAVI_SUBMENU_F("Character Studio", &g_cs_page), .id = 0x011a,
     .unavailable = gtavi_cs_unavailable,
     .desc = "Try on clothes, save and wear outfits, or restore your original look."},
    {GTAVI_TOGGLE_BOUND_F("Invisible", invis_requested), .id = 0x0110,
     .holds = GTAVI_HOLDS(GTAVI_HELD_INVISIBLE), .target = GTAVI_TARGET_PLAYER,
     .op = gtavi_owed_restore_op,
     .desc = "Hides your character's model. People may still notice you."},
    {GTAVI_STEPPER_F("See-Through", &gtavi_menu_ghost_player, k_ghost_steps, GTAVI_GHOST_STEPS,
                     gtavi_feature_ghost_player),
     .id = 0x0127, .unavailable = ghost_reason, .describe = ghost_player_describe,
     .holds = GTAVI_HOLDS2(GTAVI_HELD2_GHOST), .target = GTAVI_TARGET_PLAYER,
     .flags = GTAVI_ITEM_HOLDS | GTAVI_ITEM_NO_WRAP,
     .desc = "Makes your character see-through, a little or a lot. Off puts your look back. It can "
             "end when you switch character. Then turn it off and choose it again."},
    {GTAVI_PARAM_OPTIONS_F("Drunk", &g_drunk_sel, k_drunk_opts, GTAVI_DRUNK_STAGES,
                           player_drunk_set),
     .id = 0x0126, .verb = "Set", .reason = player_drunk_reason, .op = player_drunk_op,
     .describe = player_drunk_describe,
     .desc = "Uses the game's own drunkenness. How it shows is up to the game; it wears off over "
             "time. Sober ends only what the menu set."},
    {GTAVI_ACTION_F("Clean Character", gtavi_feature_clean_player), .id = 0x010d, .verb = "Clean",
     .op = gtavi_clean_player_op, .outcome_tick = SELF_OUTCOME_TICK(GTAVI_SELF_REQ_CLEAN),
     .flags = GTAVI_ITEM_WHEEL_REPORT, .desc = "Removes blood and dries you off."},
    GTAVI_SECTION("More"),
    {GTAVI_SUBMENU_F("Money and Stats", &g_money_stats_page), .id = 0x012a,
     .desc = "Check balances, add cash and raise your character's capacity levels."},
    {GTAVI_SUBMENU_F("Status", &g_player_status_page), .id = 0x0141,
     .desc = "Your health, wanted level and Focus readings, updated while the menu is open."},
    {GTAVI_SUBMENU_F("Animations", &g_player_anim_page), .id = 0x012b,
     .desc = "Performances, scenarios and every animation in the game, on you."},
};
GTAVI_SHARED const gtavi_menu_page g_player_page = {GTAVI_PAGE_F("Player", k_player_items),
                                                    .id = 0x0100, .crumb = "Player",
                                                    .hidden = gtavi_rows_hidden};
