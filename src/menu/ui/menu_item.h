// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The menu's rows and pages as plain data. A menu is a tree of pages; a page is a flat array of
// items; an item has a kind, a label, an optional bound int32 value and an optional callback. Only
// the menu's core writes a bound value, and it calls on_change on the game thread after a value
// changes or an action is chosen. Values are int32, so steps are exact.

typedef enum {
  GTAVI_ITEM_ACTION = 0,  // fires on_change(row, 0, user); no stored value
  GTAVI_ITEM_TOGGLE,      // value in {0,1}; SELECT flips it, LEFT=off / RIGHT=on
  GTAVI_ITEM_SLIDER,      // value in [min, max] moved by step; clamps at the ends
  GTAVI_ITEM_STEPPER,     // value is an index into options[0..option_count); wraps
  GTAVI_ITEM_SUBMENU,     // SELECT descends into child
  GTAVI_ITEM_SECTION,     // a group heading: label only, never selectable, not counted
  GTAVI_ITEM_INFO,        // a read-only value (value / value_text); selectable only with
                          // GTAVI_ITEM_SELECTABLE (e.g. to show its description)
  GTAVI_ITEM_COLOR,       // value is 0xRRGGBB; shows a swatch, Cross opens the shared colour
                          // picker (menu_color.h), which edits it live and fires on_change
} gtavi_item_kind;
#define GTAVI_ITEM_KINDS 8
_Static_assert(GTAVI_ITEM_COLOR + 1 == GTAVI_ITEM_KINDS,
               "a new kind takes a line in gtavi_item_kind_of");

// What each kind says it does and whether it can be a favourite. A new kind takes a line here.
typedef struct {
  const char* verb;  // NULL: no hint
  uint8_t lr;        // the hint is Left/Right, not Cross
  uint8_t pin;
} gtavi_item_kind_info;
static inline const gtavi_item_kind_info* gtavi_item_kind_of(gtavi_item_kind k) {
  static const gtavi_item_kind_info kinds[GTAVI_ITEM_KINDS] = {
      [GTAVI_ITEM_ACTION] = {"Select", 0, 1}, [GTAVI_ITEM_TOGGLE] = {"Toggle", 0, 1},
      [GTAVI_ITEM_SLIDER] = {"Adjust", 1, 1}, [GTAVI_ITEM_STEPPER] = {"Change", 1, 1},
      [GTAVI_ITEM_SUBMENU] = {"Open", 0, 1},  [GTAVI_ITEM_SECTION] = {0, 0, 0},
      [GTAVI_ITEM_INFO] = {0, 0, 0},          [GTAVI_ITEM_COLOR] = {"Edit", 0, 1},
  };
  return &kinds[(unsigned)k < GTAVI_ITEM_KINDS ? k : GTAVI_ITEM_SECTION];
}

// How a slider / info value is shown (presenters format it; navigation stays integer-only).
typedef enum {
  GTAVI_FMT_INT = 0,   // 2,500,000 (grouped from 10,000)
  GTAVI_FMT_PERCENT,   // 75%
  GTAVI_FMT_HOUR,      // an hour 0-23 shown as a clock time ("2:00 pm" / "14:00")
  GTAVI_FMT_FIXED,     // value / 10^decimals ("1.5")
  GTAVI_FMT_MULT,      // multiplier, value / 10^decimals ("x1.5")
  GTAVI_FMT_CURRENCY,  // $2,500
} gtavi_item_fmt;

struct gtavi_menu_page;
struct gtavi_detail;

// Called on the hooked game thread. `row` is the row the item was declared at, even when it is
// shown in Favorites. `value` is the new value, an action's chosen parameter or a capture code (0
// for a plain action). The worker passes its gtavi_worker_mem as `user`.
typedef void (*gtavi_item_fn)(int row, int32_t value, void* user);

// Row ids built at run time: a page names each range's base as
//   #define NAME GTAVI_ID_RANGE(first, last, "what the ids are")
// The id registry reserves the whole range so a static row cannot take one of its ids.
// Nothing checks a built id against `last` at run time.
#define GTAVI_ID_RANGE(first, last, what) (first)

// Item flags.
#define GTAVI_ITEM_UNAVAILABLE 1u     // shown dimmed; Cross and Left/Right do nothing (say why)
#define GTAVI_ITEM_DESTRUCTIVE 2u     // activation asks for confirmation (confirm text)
// 4u is retired (HOLD_CONFIRM). Choose another bit.
#define GTAVI_ITEM_SELECTABLE 8u      // an INFO row that can be highlighted
// 16u is retired (LIVE). Visible values are read on every scene build.
#define GTAVI_ITEM_NO_WRAP 32u        // a stepper that stops at its ends instead of wrapping
#define GTAVI_ITEM_METER 64u          // an INFO row drawn with a meter from min..max (in its tone)
#define GTAVI_ITEM_EXPERIMENTAL 128u  // works, but not proven yet: tagged BETA
// An ACTION that takes the directional buttons while active: Cross starts, then on_change(row,
// code) runs with a GTAVI_CAPTURE_* code for each step; Cross keeps, Circle cancels.
#define GTAVI_ITEM_CAPTURE 256u
#define GTAVI_ITEM_CAPTURE_VERTICAL 1024u  // a CAPTURE that only uses Up/Down (reordering)
// Never a favourite: a row of a shared page bound when it opens (the colour picker's channels), so
// a pin would point at nothing.
#define GTAVI_ITEM_NO_PIN 512u
// An ACTION that goes back to the parent page after it fires (the catalog's Jump to Letter); the
// parent's on_return may then move its selection.
#define GTAVI_ITEM_RETURN 2048u
// An options row without the "n/total" counter: its label already shows the position.
#define GTAVI_ITEM_NO_COUNT 4096u
// Every STEPPER and SLIDER row declares HOLDS or CHOICE. HOLDS: the row keeps an effect in the game
// whenever it is away from its rest value (option 0 of a stepper, the maximum of a slider), and
// Turn Off All puts it back through the row's own callback. CHOICE: the row only picks a parameter,
// a preference or a one-time value, and Turn Off All leaves it.
#define GTAVI_ITEM_HOLDS 8192u
#define GTAVI_ITEM_CHOICE 16384u
// The row's note is a detail its description repeats, never a state: when the label would be cut,
// the note leaves the row and leads the description.
#define GTAVI_ITEM_NOTE_YIELDS 32768u
// The label is a name (a catalog entry, game text, something the user typed), shown as written in
// every language.
#define GTAVI_ITEM_VERBATIM 65536u
// When the lock repeats a DONE or FAILED result, its text leads with that status.
#define GTAVI_ITEM_LOCK_RECEIPT 131072u
// The Quick Wheel needs a vehicle sample even while the list menu is closed.
#define GTAVI_ITEM_WHEEL_VEHICLE 262144u
// data points to the editable text, kept in view while this control has the focus.
#define GTAVI_ITEM_DRAFT 524288u
#define GTAVI_ITEM_WHEEL_VCTL 8388608u  // also read control positions for this vehicle slot
#define GTAVI_ITEM_WHEEL_OBJECTIVE 16777216u  // the Quick Wheel samples the mission objective
#define GTAVI_ITEM_WHEEL_WAYPOINT 33554432u   // the Quick Wheel samples the map waypoint
// A stepper whose Cross applies the shown step again, while its operation offers that (not busy,
// with a non-empty cancel_verb, which is the hint). Left and Right still choose, but one step per
// press: a held button does not repeat.
#define GTAVI_ITEM_REAPPLY 67108864u
// The feature reports every wheel press itself, including a refusal.
#define GTAVI_ITEM_WHEEL_RECEIPT 134217728u
// Keep the short static warning in Essential mode. A describe callback can add ordinary help.
#define GTAVI_ITEM_WARNING 268435456u
#define GTAVI_ITEM_PIN_LABEL 536870912u  // pin_label replaces data for this action
// The wheel reports each remaining failure, partial result or cancellation. An action that
// announces some results itself must end its follow-up for those.
#define GTAVI_ITEM_WHEEL_REPORT 1073741824u
// The Quick Wheel also reads who drives and which vehicle it is, so a paint or Mod Shop slot is
// refused once another car is driven than the one the wheel showed.
#define GTAVI_ITEM_WHEEL_PAINT 2147483648u
// The file that keeps what the row changes or opens (0..6; the worker's are GTAVI_PREFS_FILE_*), in
// bits 20 to 22. While that file's changes last this session only (gtavi_menu_state.held_files) the
// row is marked. A submenu row needs none when its page names the file (GTAVI_PAGE_SAVED_IN).
#define GTAVI_ITEM_SAVED_SHIFT 20
#define GTAVI_ITEM_SAVED_IN(file) (((uint32_t)(file) + 1u) << GTAVI_ITEM_SAVED_SHIFT)
#define GTAVI_ITEM_SAVED_OF(flags) (((uint32_t)(flags) >> GTAVI_ITEM_SAVED_SHIFT) & 7u)

// What a row keeps in the game while it is on (the item's `holds`), so that a release can be
// checked. Every TOGGLE and every HOLDS row on a page Turn Off All walks declares one:
//   GTAVI_HOLDS(GTAVI_HELD_x)    a bit of the worker's held_mask
//   GTAVI_HOLDS2(GTAVI_HELD2_x)  a bit of held_mask_ext
//   GTAVI_HOLDS_NOTHING          nothing to put back: off only stops what the row kept sending
//   GTAVI_HOLDS_UNTRACKED        a change no held bit shows, put back in the tick the row goes off
//
// A toggle on another page declares why Turn Off All need not reach it:
//   GTAVI_HOLDS_OPTION           a choice the menu keeps for a later action; no effect by itself
//   GTAVI_HOLDS_WITH_OWNER       an order to a person or object, released with it by its owner
#define GTAVI_HOLDS_NOTHING 1
#define GTAVI_HOLDS_UNTRACKED 2
#define GTAVI_HOLDS_BIT0 3    // held_mask bit n is GTAVI_HOLDS_BIT0 + n
#define GTAVI_HOLDS2_BIT0 35  // held_mask_ext bit n is GTAVI_HOLDS2_BIT0 + n
#define GTAVI_HOLDS_OPTION 100
#define GTAVI_HOLDS_WITH_OWNER 101
// What a held row acts on (the item's `target`). Keep Features On keeps only rows whose target
// exists when the menu loads: the played character and the world.
#define GTAVI_TARGET_NONE 0     // undeclared: never kept
#define GTAVI_TARGET_PLAYER 1   // the played character (its health, wanted level, weapons, camera)
#define GTAVI_TARGET_WORLD 2    // the clock, weather, water, traffic and people around
#define GTAVI_TARGET_VEHICLE 3  // the vehicle you are in
#define GTAVI_TARGET_PERSON 4   // a follower, a picked person or a placed object
#define GTAVI_BIT2_(x) ((x) & 2u ? 1 : 0)
#define GTAVI_BIT4_(x) ((x) & 0xcu ? 2 + GTAVI_BIT2_((x) >> 2) : GTAVI_BIT2_(x))
#define GTAVI_BIT8_(x) ((x) & 0xf0u ? 4 + GTAVI_BIT4_((x) >> 4) : GTAVI_BIT4_(x))
#define GTAVI_BIT16_(x) ((x) & 0xff00u ? 8 + GTAVI_BIT8_((x) >> 8) : GTAVI_BIT8_(x))
#define GTAVI_BIT32_(x) ((x) & 0xffff0000u ? 16 + GTAVI_BIT16_((x) >> 16) : GTAVI_BIT16_(x))
#define GTAVI_HOLDS(bit) (GTAVI_HOLDS_BIT0 + GTAVI_BIT32_((uint32_t)(bit)))
#define GTAVI_HOLDS2(bit)                                                                \
  (GTAVI_HOLDS2_BIT0 + ((uint64_t)(bit) >> 32 ? 32 + GTAVI_BIT32_((uint64_t)(bit) >> 32) \
                                              : GTAVI_BIT32_((uint64_t)(bit))))

enum {
  GTAVI_CAPTURE_BEGIN = 0,
  GTAVI_CAPTURE_LEFT,
  GTAVI_CAPTURE_RIGHT,
  GTAVI_CAPTURE_UP,
  GTAVI_CAPTURE_DOWN,
  GTAVI_CAPTURE_DONE,
  GTAVI_CAPTURE_CANCEL,
};

// Slider track styles (gradient tracks for colour editing); 0 = the plain accent track.
enum { GTAVI_TRACK_PLAIN = 0, GTAVI_TRACK_HUE, GTAVI_TRACK_SATURATION, GTAVI_TRACK_BRIGHTNESS };

// A colour this row shows (0xRRGGBB): a gradient track's far end, or a preview swatch. A swatch
// with no colour to show returns one of the two below and is drawn hollow. It belongs to the value
// the row shows: never return the previous value's colour while the new one is being read.
typedef uint32_t (*gtavi_item_color_fn)(void* user);
#define GTAVI_COLOR_PENDING 0x01000000u  // being read: hollow chip
#define GTAVI_COLOR_UNKNOWN \
  0x02000000u  // no colour (a failed read, or the game has none): hollow with a slash

// Parameterized actions: an ACTION with a bound `value` (and min/max/step, or options) is adjusted
// with Left/Right WITHOUT firing and fires on Cross with the chosen value. Build them with
// GTAVI_PARAM_F / GTAVI_PARAM_OPTIONS_F.

// Operation states (an item's request in flight or finished). PENDING and LOADING are "busy": Cross
// then cancels if the item can cancel, and never repeats the request.
enum {
  GTAVI_STATUS_NONE = 0,   // no state; a text with it stands alone, with no tag or lead-in
  GTAVI_STATUS_PENDING,    // requested, waiting for the game (a queued heal)
  GTAVI_STATUS_FAILED,     // the last request failed (text = why)
  GTAVI_STATUS_LOADING,    // a resource is being streamed (progress if known, else indeterminate)
  GTAVI_STATUS_DONE,       // the last request completed (show briefly, then NONE)
  GTAVI_STATUS_CANCELLED,  // the last request was cancelled
  // A request finished with some steps not done. The text says what landed ("5 of 7 applied").
  GTAVI_STATUS_PARTIAL,
  // Held for a character you are not playing. Not busy: the row stays usable.
  GTAVI_STATUS_WAITING,
  // The effect is on, as the worker read it (a task is active, a ride is driving), never only
  // because it was sent. The row is not busy, and Cross never cancels: it does what the row
  // documents for a running effect (a new pace) or nothing.
  GTAVI_STATUS_ACTIVE,
  GTAVI_STATUS_LAST = GTAVI_STATUS_ACTIVE,  // append new states after it, never reorder
};
// The state of one item's operation, filled by `op`. The strings must outlive the frame.
// - progress: 0..1000 only when the operation really knows it, -1 = unknown.
// - text: a short reason shown in the description ("Timed out"), NULL = none.
// - count / total: for a request of several steps, the steps read back in place and the steps asked
//   for (total 0 = not counted). A PARTIAL or FAILED tag then shows them ("PARTIAL 5/7").
// - cancel_verb: the hint at Cross. An empty string hides it. While busy, NULL means "Cancel";
//   while ACTIVE, NULL means the row's own verb. On an idle GTAVI_ITEM_REAPPLY stepper a text
//   offers to apply the shown step again.
typedef struct gtavi_op_state {
  int32_t status;
  int32_t progress;
  const char* text;
  int32_t count;
  int32_t total;
  const char* cancel_verb;
} gtavi_op_state;
typedef int (*gtavi_item_status_fn)(void* user);

// Icons, drawn by the presenter (hud_icons.h): on submenus by default, on any item that names one
// when the user picks "All".
enum {
  GTAVI_ICON_NONE = 0,
  GTAVI_ICON_PLAYER,
  GTAVI_ICON_WORLD,
  GTAVI_ICON_TELEPORT,
  GTAVI_ICON_VEHICLE,
  GTAVI_ICON_WEAPONS,
  GTAVI_ICON_SETTINGS,
  GTAVI_ICON_UTILITIES,
  GTAVI_ICON_FAVORITES,
  GTAVI_ICON_HEALTH,
  GTAVI_ICON_STAMINA,
  GTAVI_ICON_TIME,
  GTAVI_ICON_WEATHER,
  GTAVI_ICON_LOCATION,
  GTAVI_ICON_APPEARANCE,
  GTAVI_ICON_INFO,
  GTAVI_ICON_WARNING,
  GTAVI_ICON_LOCK,
  GTAVI_ICON_CHECK,
  GTAVI_ICON_PEOPLE,
  GTAVI_ICON_COUNT,
};

// Dynamic availability: NULL when the item can be used now, else a short reason ("No waypoint
// set"). Called on the game thread with the core's `user`.
typedef const char* (*gtavi_item_reason_fn)(void* user);

// Custom value text: write at most cap-1 chars + NUL into buf and return the length. Called on the
// game thread.
typedef int (*gtavi_item_text_fn)(int32_t value, char* buf, int cap, void* user);

typedef struct gtavi_menu_item {
  gtavi_item_kind kind;
  uint32_t flags;  // GTAVI_ITEM_* flags
  const char* label;
  const char* desc;            // one or two short sentences for the description panel (may be NULL)
  int32_t* value;              // bound value (NULL for action/submenu/section)
  int32_t min;                 // slider lower bound
  int32_t max;                 // slider upper bound
  int32_t step;                // slider step (>= 1)
  uint16_t bind;               // a bound row: its worker field's offset / 4 (0 = none)
  uint16_t bind_mark;          // a field set to 1 after each bound write (0 = none)
  const char* const* options;  // stepper option labels (NULL otherwise)
  int32_t option_count;        // number of stepper options
  int32_t big_step;            // accelerated step when Left/Right is held (0 = 10% of the range)
  const struct gtavi_menu_page* child;  // submenu target (NULL otherwise)
  gtavi_item_fn on_change;              // change/activate callback (may be NULL)

  // --- Presentation metadata (all optional; zero = default). ---
  uint32_t id;            // stable id, unique across the menu (favorites, remembered selection)
  uint16_t icon;          // GTAVI_ICON_* index into the presenter's icon table (0 = none)
  uint8_t fmt;            // gtavi_item_fmt for slider / info values
  uint8_t decimals;       // for GTAVI_FMT_FIXED / GTAVI_FMT_MULT
  uint8_t tone;           // GTAVI_TONE_* for an INFO value / meter (0 = the accent)
  uint8_t track;          // GTAVI_TRACK_* for a slider (gradient tracks use `color`)
  uint8_t holds;          // GTAVI_HOLDS* for a toggle or HOLDS row
  uint8_t target;         // GTAVI_TARGET_* of a held row
  uint8_t needs;  // GTAVI_ARM_* capability without which a build leaves the row out (0 = none)
  uint8_t bind_form;      // GTAVI_BIND_FORM_* of a bound row
  uint16_t outcome_tick;  // worker uint32_t outcome tick offset / 4 (0 = none)
  const char*
      suffix;  // unit after the value ("m", "km/h", "star|stars" = singular|plural); NULL = none
  const char* verb;     // action hint label ("Teleport"); NULL = "Select"; "" = no Cross hint
  const char* confirm;  // confirmation question for DESTRUCTIVE items (NULL = generic)
  gtavi_item_reason_fn unavailable;  // dynamic availability (NULL = always available)
  gtavi_item_text_fn value_text;     // custom value text (NULL = use fmt)
  gtavi_item_status_fn status;       // operation state (pending / failed); NULL = none
  gtavi_item_color_fn color;         // colour shown by a gradient track / preview; NULL = none
  const char* note;  // short static text shown right-aligned (a count, a class); NULL = none
  union {
    const void* data;  // opaque payload for the page the item opens (e.g. a catalog); NULL = none
    const char* pin_label;  // action name outside its own page, with GTAVI_ITEM_PIN_LABEL
  };
  // Contextual detail card while this row is selected (menu_detail.h): fill `out`, return 1.
  int (*detail)(const struct gtavi_menu_item* it, struct gtavi_detail* out, void* user);
  // Item-aware operation state (wins over `status`), for rows that share one callback, and the
  // cancel for a busy operation (NULL = cannot be cancelled).
  void (*op)(const struct gtavi_menu_item* it, gtavi_op_state* out, void* user);
  void (*cancel)(const struct gtavi_menu_item* it, void* user);
  // A description that depends on live state: the text, or NULL to fall back to `desc`. Strings
  // must outlive the frame. Keep both about the same length: the panel is sized from `desc`.
  const char* (*describe)(const struct gtavi_menu_item* it, void* user);
  // Item-aware availability, for rows that share one callback. Checked after `unavailable`.
  const char* (*reason)(const struct gtavi_menu_item* it, void* user);
  // Item-aware colour swatch, for rows that share one callback. Wins over `color`; on a plain
  // action row the chip sits at the right, clear of the Cross glyph.
  uint32_t (*swatch)(const struct gtavi_menu_item* it, void* user);
} gtavi_menu_item;
_Static_assert(sizeof(void*) != 8 || sizeof(gtavi_menu_item) == 216,
               "a new item field costs every row in the blob: use the padding or measure first");

// A bound row has no callback: firing it writes its value into a field of the worker memory, which
// `user` is (the macros that bind a row are in core/worker_access.h). BOOL stores value != 0; RANGE
// stores the value when it is in the row's own range, else 0.
#define GTAVI_BIND_FORM_BOOL 1
#define GTAVI_BIND_FORM_RANGE 2

static inline GTAVI_OUTLINE int32_t gtavi_item_value(const gtavi_menu_item* it, const void* user) {
  if (it->bind && user) {
    return *(const int32_t*)((const uint8_t*)user + 4u * it->bind);
  }
  return it->value ? *it->value : 0;
}

static inline uint32_t gtavi_item_outcome_tick(const gtavi_menu_item* it, const void* user) {
  if (it->outcome_tick && user) {
    return *(const uint32_t*)(const void*)((const uint8_t*)user + 4u * it->outcome_tick);
  }
  return 0;
}

// Whether firing the row does anything: a callback, or a binding.
static inline int gtavi_item_fires(const gtavi_menu_item* it) {
  return it->on_change || it->bind;
}

// The one way a row's change or activation reaches the feature: its callback, else its binding.
GTAVI_SHARED void gtavi_item_fire(const gtavi_menu_item* it, int row, int32_t value, void* user);

// 1 when this build offers the row (its `needs`). Defined with the pages (features/menu_pages.c); a
// host test of a component supplies its own.
GTAVI_SHARED int gtavi_item_offered(const gtavi_menu_item* it, void* user);

// Why the item cannot be used now ("" for the static GTAVI_ITEM_UNAVAILABLE flag), NULL when it
// can.
static inline const char* gtavi_item_unavailable(const gtavi_menu_item* it, void* user) {
  const char* r = it->unavailable ? it->unavailable(user) : 0;
  r = r ? r : (it->reason ? it->reason(it, user) : 0);
  return r ? r : ((it->flags & GTAVI_ITEM_UNAVAILABLE) ? "" : 0);
}

// The item's description: `describe` when it returns text, else `desc` (may be NULL).
static inline const char* gtavi_item_desc(const gtavi_menu_item* it, void* user) {
  const char* d = it->describe ? it->describe(it, user) : 0;
  return d ? d : it->desc;
}

// The item's operation state (from `op`, else `status`, else none).
static inline int32_t gtavi_item_op(const gtavi_menu_item* it, gtavi_op_state* o, void* user) {
  o->status = GTAVI_STATUS_NONE;
  o->progress = -1;
  o->text = 0;
  o->count = 0;
  o->total = 0;
  o->cancel_verb = 0;
  if (it->op) {
    it->op(it, o, user);
  } else if (it->status) {
    o->status = it->status(user);
  }
  return o->status;
}
static inline int gtavi_op_busy(int32_t status) {
  return status == GTAVI_STATUS_PENDING || status == GTAVI_STATUS_LOADING;
}
static inline int gtavi_op_running(int32_t status) {
  return gtavi_op_busy(status) || status == GTAVI_STATUS_ACTIVE;
}

// A toggle that is on can always be switched off: neither a busy status nor a dynamic reason blocks
// it.
static inline int gtavi_item_turns_off(const gtavi_menu_item* it, const void* user) {
  return it && it->kind == GTAVI_ITEM_TOGGLE && gtavi_item_value(it, user);
}

static inline int gtavi_item_is_param(const gtavi_menu_item* it) {
  return it->kind == GTAVI_ITEM_ACTION && it->value != 0;
}

// For pages whose rows arrive later. Keep stale() read-only. Only take() may adopt a reply,
// after dispatch, so a press acts on the list the player saw.
typedef struct {
  int (*stale)(void* user);  // the subject changed: input is refused until take() (checked on top)
  void (*take)(void* user);  // adopts a reply, once per step on every page on the stack
  void (*prepare)(uint32_t want_id, void* user);  // before on_open, with the remembered row id
  // The row to select when a remembered id is absent (-1 = the default). *defer = 1 keeps waiting
  // for it while stale(user) is nonzero.
  int32_t (*miss_row)(uint32_t want_id, int* defer, void* user);
} gtavi_menu_page_sync;

typedef struct gtavi_menu_page {
  const char* title;
  const gtavi_menu_item* items;
  int32_t item_count;
  uint32_t id;         // stable page id (remembered selection); 0 = none
  const char* crumb;   // short name for the breadcrumb; NULL = title
  const char* desc;    // page-level fallback description; NULL = none
  uint16_t icon;       // GTAVI_ICON_* for the header; 0 = none
  uint16_t flags;      // GTAVI_PAGE_*
  uint32_t order_rev;  // a provider increments this when its rows change order under the selection
  // Called when the page is entered from `from` (the item that opened it), before it is shown:
  // shared editors bind their target here, data-backed pages refresh. NULL = none.
  void (*on_open)(const gtavi_menu_item* from, void* user);
  // Provider page (large or data-backed lists): count(user) rows, row(i, user) returning row i,
  // valid until the next row() call on this page. Only the rows on screen are asked for. NULL =
  // static items.
  int32_t (*count)(void* user);
  const gtavi_menu_item* (*row)(int32_t i, void* user);
  // Provider pages that show items declared elsewhere (Favourites): the row each item has on its
  // own page, for its callbacks. NULL = the row itself.
  int32_t (*source_row)(int32_t i, void* user);
  // Sibling switching: Left/Right anywhere on this page moves to the previous/next row of the
  // parent that opens this same page (a catalog's categories); the hint reads this text. NULL =
  // off.
  const char* lr_hint;
  // Provider pages with headings: the 1-based position of `row` among the selectable rows, their
  // number in *total, for the "n / total" counter. Runs on every scene build. NULL = every row
  // counts.
  int32_t (*ordinal)(int32_t row, int32_t* total, void* user);
  // Called when navigation comes back from a page this one opened: the row to select now, shown at
  // the top of the window under its headings, or -1 to keep the selection. NULL = keep.
  int32_t (*on_return)(void* user);
  // The row to start on when the page has no remembered place; a heading moves on to the first
  // usable row below it. NULL = the first usable row.
  int32_t (*first_row)(void* user);
  // Square on this page runs this instead of pin / unpin, and the hint reads `square_hint`. NULL =
  // pin.
  void (*on_square)(void* user);
  const char* square_hint;
  // Asked once a step while this page is on top: 1 goes back from it, as Circle does. NULL = never.
  int (*close_now)(void* user);
  // Asynchronous data (catalog service): count and row read the last snapshot. NULL = none.
  const gtavi_menu_page_sync* sync;
  // For static pages with rows this build may not have: hidden(it, user) returning 1 leaves a row
  // out. A section whose rows are all out goes too, and so does a submenu whose page shows nothing.
  // Callbacks still get the row the item was declared at (gtavi_page_source_row). Provider pages
  // ignore it. NULL = every row shows.
  int (*hidden)(const struct gtavi_menu_item* it, void* user);
} gtavi_menu_page;
// The page's title (and crumb) is a name set when it opens, shown as written in every language.
#define GTAVI_PAGE_VERBATIM_TITLE 1u
// The notification history can gain rows between input and scene publication.
#define GTAVI_PAGE_TOAST_LOG 2u
// Opening the page discards its rows. Start at first_row on every entry.
#define GTAVI_PAGE_NO_MEMO 4u
// The provider changed the result set. If the pending ID disappears, return to the controls.
#define GTAVI_PAGE_RESTART_ON_MISS 64u
// The new data was the first answer of a new result: rows replaced the single "Loading" row. Not
// set when a further page of a list already shown arrives.
#define GTAVI_PAGE_FIRST_ANSWER 128u
// The file that keeps what the page changes (as GTAVI_ITEM_SAVED_IN), in bits 3 to 5: while its
// changes last this session only, the page and the pages it opens show the session-only mark.
#define GTAVI_PAGE_SAVED_SHIFT 3
#define GTAVI_PAGE_SAVED_IN(file) ((uint16_t)(((unsigned)(file) + 1u) << GTAVI_PAGE_SAVED_SHIFT))
#define GTAVI_PAGE_SAVED_OF(flags) (((unsigned)(flags) >> GTAVI_PAGE_SAVED_SHIFT) & 7u)
_Static_assert(sizeof(void*) != 8 || sizeof(gtavi_menu_page) == 152,
               "a new page field costs every page in the blob: use the padding or measure first");

// Rows of any page. A static page with `hidden` shows only the rows this build offers; `declared`
// row numbers are positions in pg->items, visible ones positions on screen.
static inline int gtavi_page_hides(const gtavi_menu_page* pg, int32_t j, void* user, int depth);
static inline int gtavi_page_has_shown(const gtavi_menu_page* pg, void* user, int depth) {
  for (int32_t j = 0; j < pg->item_count; ++j) {
    if (!gtavi_page_hides(pg, j, user, depth)) {
      return 1;
    }
  }
  return 0;
}
static inline int32_t gtavi_page_shown_count(const gtavi_menu_page* pg, void* user, int depth) {
  int32_t n = 0;
  for (int32_t j = 0; j < pg->item_count; ++j) {
    n += !gtavi_page_hides(pg, j, user, depth);
  }
  return n;
}
static inline int gtavi_page_hides(const gtavi_menu_page* pg, int32_t j, void* user, int depth) {
  const gtavi_menu_item* it = &pg->items[j];
  if (pg->hidden(it, user)) {
    return 1;
  }
  if (it->kind == GTAVI_ITEM_SECTION) {
    int32_t k = j + 1;
    for (; k < pg->item_count && pg->items[k].kind != GTAVI_ITEM_SECTION; ++k) {
      if (!gtavi_page_hides(pg, k, user, depth)) {
        return 0;
      }
    }
    return k > j + 1;  // an empty section (two headings in a row) is left as declared
  }
  const gtavi_menu_page* c = it->kind == GTAVI_ITEM_SUBMENU ? it->child : 0;
  return c && c != pg && !c->row && c->hidden && depth < 4 &&
         !gtavi_page_has_shown(c, user, depth + 1);
}
static inline GTAVI_OUTLINE int32_t gtavi_page_count(const gtavi_menu_page* pg, void* user) {
  if (!pg) {
    return 0;
  }
  if (pg->row) {
    return pg->count ? pg->count(user) : pg->item_count;
  }
  return pg->hidden ? gtavi_page_shown_count(pg, user, 0) : pg->item_count;
}
// The declared row shown at visible row i (-1 past the end).
static inline GTAVI_OUTLINE int32_t gtavi_page_declared(const gtavi_menu_page* pg, int32_t i,
                                                        void* user) {
  if (pg->row || !pg->hidden) {
    return i;
  }
  for (int32_t j = 0; j < pg->item_count; ++j) {
    if (!gtavi_page_hides(pg, j, user, 0) && i-- == 0) {
      return j;
    }
  }
  return -1;
}
// The visible row of declared row j, or -1 when this build leaves it out.
static inline int32_t gtavi_page_visible(const gtavi_menu_page* pg, int32_t j, void* user) {
  if (pg->row || !pg->hidden) {
    return j;
  }
  if (j < 0 || j >= pg->item_count || gtavi_page_hides(pg, j, user, 0)) {
    return -1;
  }
  int32_t n = 0;
  for (int32_t k = 0; k < j; ++k) {
    n += !gtavi_page_hides(pg, k, user, 0);
  }
  return n;
}
static inline GTAVI_OUTLINE const gtavi_menu_item* gtavi_page_row(const gtavi_menu_page* pg,
                                                                  int32_t i, void* user) {
  if (pg->row) {
    return pg->row(i, user);
  }
  if (!pg->hidden) {
    return &pg->items[i];
  }
  const int32_t j = gtavi_page_declared(pg, i, user);
  return &pg->items[j >= 0 ? j : 0];  // callers stay below gtavi_page_count
}
// The row a callback receives for visible row i: where the item was declared.
static inline int32_t gtavi_page_source_row(const gtavi_menu_page* pg, int32_t i, void* user) {
  return pg->source_row ? pg->source_row(i, user) : gtavi_page_declared(pg, i, user);
}
static inline GTAVI_OUTLINE int gtavi_page_row_hidden(const gtavi_menu_page* pg, int32_t j, void* user) {
  return pg && !pg->row && pg->hidden && j >= 0 && j < pg->item_count &&
         gtavi_page_hides(pg, j, user, 0);
}

// A page is a table of items. Each macro fills the fields its kind needs, and the entry adds the
// rest (features/world/world_pages.c is a good example):
//
//   {GTAVI_TOGGLE_F("God Mode", &g_god, fn), .id = 0x0101, .desc = "Prevents ordinary damage."},
#define GTAVI_ACTION_F(lbl, fn) .kind = GTAVI_ITEM_ACTION, .label = (lbl), .on_change = (fn)
#define GTAVI_TOGGLE_F(lbl, valp, fn)                                                        \
  .kind = GTAVI_ITEM_TOGGLE, .label = (lbl), .value = (valp), .min = 0, .max = 1, .step = 1, \
  .on_change = (fn)
#define GTAVI_SLIDER_F(lbl, valp, lo, hi, st, fn)                                       \
  .kind = GTAVI_ITEM_SLIDER, .label = (lbl), .value = (valp), .min = (lo), .max = (hi), \
  .step = (st), .on_change = (fn)
#define GTAVI_STEPPER_F(lbl, valp, opts, cnt, fn)                                 \
  .kind = GTAVI_ITEM_STEPPER, .label = (lbl), .value = (valp), .options = (opts), \
  .option_count = (cnt), .on_change = (fn)
#define GTAVI_SUBMENU_F(lbl, pagep) .kind = GTAVI_ITEM_SUBMENU, .label = (lbl), .child = (pagep)
#define GTAVI_COLOR_F(lbl, valp, fn) \
  .kind = GTAVI_ITEM_COLOR, .label = (lbl), .value = (valp), .on_change = (fn)
#define GTAVI_PARAM_F(lbl, valp, lo, hi, st, fn)                                        \
  .kind = GTAVI_ITEM_ACTION, .label = (lbl), .value = (valp), .min = (lo), .max = (hi), \
  .step = (st), .on_change = (fn)
#define GTAVI_PARAM_OPTIONS_F(lbl, valp, opts, cnt, fn)                          \
  .kind = GTAVI_ITEM_ACTION, .label = (lbl), .value = (valp), .options = (opts), \
  .option_count = (cnt), .on_change = (fn)
#define GTAVI_SECTION_F(lbl) .kind = GTAVI_ITEM_SECTION, .label = (lbl)
#define GTAVI_INFO_F(lbl, valp, textfn) \
  .kind = GTAVI_ITEM_INFO, .label = (lbl), .value = (valp), .value_text = (textfn)

// The same without further fields.
#define GTAVI_ACTION(lbl, fn) {GTAVI_ACTION_F(lbl, fn)}
#define GTAVI_TOGGLE(lbl, valp, fn) {GTAVI_TOGGLE_F(lbl, valp, fn)}
#define GTAVI_SLIDER(lbl, valp, lo, hi, st, fn) {GTAVI_SLIDER_F(lbl, valp, lo, hi, st, fn)}
#define GTAVI_STEPPER(lbl, valp, opts, cnt, fn) {GTAVI_STEPPER_F(lbl, valp, opts, cnt, fn)}
#define GTAVI_SUBMENU(lbl, pagep) {GTAVI_SUBMENU_F(lbl, pagep)}
#define GTAVI_SECTION(lbl) {GTAVI_SECTION_F(lbl)}
#define GTAVI_INFO(lbl, valp, textfn) {GTAVI_INFO_F(lbl, valp, textfn)}

// A page from a title and its item array.
#define GTAVI_PAGE_F(ttl, itemsarr)    \
  .title = (ttl), .items = (itemsarr), \
  .item_count = (int32_t)(sizeof(itemsarr) / sizeof((itemsarr)[0]))
#define GTAVI_PAGE(ttl, itemsarr) {GTAVI_PAGE_F(ttl, itemsarr)}

// Whether navigation can land on an item (section headings and plain info rows are skipped).
static inline int gtavi_item_selectable(const gtavi_menu_item* it) {
  return it->kind != GTAVI_ITEM_SECTION &&
         (it->kind != GTAVI_ITEM_INFO || (it->flags & GTAVI_ITEM_SELECTABLE));
}

#ifdef __cplusplus
}
#endif
