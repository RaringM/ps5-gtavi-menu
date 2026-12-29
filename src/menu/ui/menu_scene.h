// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_detail.h"
#include "menu_format.h"
#include "menu_nav.h"
#include "menu_overlay.h"
#include "menu_theme.h"
#include "menu_toast.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The scene: exactly what the menu shows in this frame, without how it is drawn. The header,
// breadcrumb, counter, the visible rows with their formatted values, the description, the button
// hints and the theme. The worker builds it on the game thread from the menu's state; the presenter
// reads it in the HUD's tick on another thread.
//
// One writer and one reader share it without locks. The writer makes `seq` odd, writes, then makes
// it even. The reader copies the scene between two reads of the same even `seq`, and otherwise
// keeps what it had. `generation` changes only when the content does, so the presenter can skip a
// frame without changes.

#define GTAVI_SCENE_ROWS 16  // most rows a scene carries (theme->visible_rows is clamped)
// A provider page of at most this many rows counts its selectable rows exactly (bigger lists give
// an ordinal callback or the window estimate).
#define GTAVI_SCENE_COUNT_ALL_MAX 128
#define GTAVI_SCENE_LABEL 48  // row label bytes (UTF-8, NUL-terminated)
#define GTAVI_SCENE_VALUE 48  // row value bytes (a full person name with its distance)
#define GTAVI_SCENE_TITLE 48
#define GTAVI_SCENE_CRUMB 96
#define GTAVI_SCENE_DESC 320  // room for translations (224 cut the longest test texts)
#define GTAVI_SCENE_HINTS 4
#define GTAVI_SCENE_HINT_LABEL 16

// Row state bits.
#define GTAVI_ROW_SELECTED 1u
#define GTAVI_ROW_UNAVAILABLE 2u     // static flag or a dynamic reason
#define GTAVI_ROW_ON 4u              // toggle state
#define GTAVI_ROW_AT_MIN 8u          // slider/no-wrap stepper at its lower end (arrow dims)
#define GTAVI_ROW_AT_MAX 16u         // ... at its upper end
#define GTAVI_SCENE_DESC_PANEL 1u    // the page describes at least one row
#define GTAVI_SCENE_DESC_CONFIRM 2u  // ... and has a confirmable action (room for the buttons)
#define GTAVI_SCENE_DESC_DRAFT 4u    // literal draft and cursor, even when optional help is off
#define GTAVI_ROW_DESTRUCTIVE 32u    // destructive action (confirm in the danger colour)
#define GTAVI_ROW_PARAM 64u          // a parameterized action: value adjusts, Cross fires
#define GTAVI_ROW_METER 128u         // an INFO row with a meter (frac in the row's tone)
#define GTAVI_ROWX_FAVORITE 1u       // the row is one of the user's favourites (a star)
#define GTAVI_ROWX_BETA 2u         // aux is the BETA tag (kept like a state, whatever the language)
#define GTAVI_ROWX_UNQUALIFIED 4u  // unqualified, aux ACTIVE: BETA when ACTIVE gives way
#define GTAVI_ROWX_NOTE_YIELDS \
  8u                        // value is a GTAVI_ITEM_NOTE_YIELDS note: it gives way to the label
#define GTAVI_SCENE_AUX 12  // row auxiliary text bytes ("4/13", "PENDING", "BETA")
// What the row changes lasts this session only, on a page that is not marked as a whole. Its tag
// reads SESSION ONLY and is never left out for want of room; only the state of a running operation
// goes before it.
#define GTAVI_ROWX_SESSION 16u
// has_desc: the selected row is a GTAVI_ROWX_SESSION row, so the description leads with SESSION
// ONLY, even when optional help is off.
#define GTAVI_SCENE_DESC_SESSION 8u
#define GTAVI_SCENE_DESC_WARNING 16u  // row warning or untagged result, even with help hidden

// Controller glyphs for hints (the presenter draws the native outline glyphs).
enum {
  GTAVI_GLYPH_NONE = 0,
  GTAVI_GLYPH_CROSS,
  GTAVI_GLYPH_CIRCLE,
  GTAVI_GLYPH_SQUARE,
  GTAVI_GLYPH_TRIANGLE,
  GTAVI_GLYPH_DPAD_LR,
  GTAVI_GLYPH_DPAD_UD,  // up/down arrows (reordering)
  GTAVI_GLYPH_DPAD,     // all four arrows (moving something freely)
  GTAVI_GLYPH_LSTICK,   // the left stick (a ring around an L): movement
  GTAVI_GLYPH_RSTICK,   // the right stick (a ring around an R): the camera
};

typedef struct {
  uint32_t id;    // item id (0 when the menu gives none)
  uint8_t kind;   // gtavi_item_kind
  uint8_t state;  // GTAVI_ROW_* bits
  uint16_t icon;  // item icon index (0 = none)
  int16_t frac;   // slider fill fraction x10000 (0..10000); -1 = not a slider
  uint8_t index;  // stepper option index + 1 (0 = not a stepper)
  uint8_t count;  // stepper option count
  char label[GTAVI_SCENE_LABEL];
  char value[GTAVI_SCENE_VALUE];
  uint8_t tone;    // GTAVI_TONE_* (hud_theme.h)
  uint8_t status;  // GTAVI_STATUS_* (menu_item.h)
  uint8_t track;   // GTAVI_TRACK_* for a slider's track (gradients use rgb as the far end)
  uint8_t chip;    // swatch: 0 none, 1 rgb, 2 being read (hollow), 3 no colour (hollow, slashed)
  uint32_t rgb;    // 0xRRGGBB: the swatch colour or the gradient's far end
  char aux[GTAVI_SCENE_AUX];  // small secondary text: option counter or status tag
  int16_t progress;           // operation progress 0..1000; -1 = none or indeterminate
  uint16_t xstate;            // GTAVI_ROWX_* bits
} gtavi_scene_row;

typedef struct {
  uint32_t seq;   // stable while the same toast is shown
  uint8_t kind;   // GTAVI_TOAST_* (menu_toast.h)
  uint8_t count;  // 1, or repeats absorbed ("x2")
  uint16_t reserved;
  char text[GTAVI_TOAST_TEXT];
} gtavi_scene_toast;

typedef struct {
  char label[GTAVI_SCENE_LABEL];
  char value[20];  // formatted value (selector option, slider value, On/Off)
  uint16_t icon;   // GTAVI_ICON_* (0 = none)
  uint8_t kind;    // gtavi_item_kind; 0xff = empty slot
  uint8_t state;   // GTAVI_ROW_ON / GTAVI_ROW_UNAVAILABLE / GTAVI_ROW_SELECTED
} gtavi_scene_slot;

typedef struct {
  uint8_t glyph;  // GTAVI_GLYPH_*
  char label[GTAVI_SCENE_HINT_LABEL];
} gtavi_scene_hint;

typedef struct {
  // --- Seqlock (written by gtavi_scene_publish only). ---
  volatile uint32_t seq;  // odd while the writer is inside
  uint32_t generation;    // bumps when the published content changes

  // --- Content. ---
  uint32_t open;             // 0 = menu closed (nothing else is meaningful)
  uint32_t page_id;          // current page id
  uint16_t depth;            // 1 = root
  uint16_t row_count;        // rows[] used
  uint16_t first_row;        // index of rows[0] within the page (for the scrollbar)
  uint16_t page_rows;        // all rows on the page (for the scrollbar)
  uint16_t sel_ordinal;      // 1-based position of the selection among selectable rows
  uint16_t sel_total;        // selectable rows on the page (the counter excludes sections)
  uint8_t desc_unavailable;  // the description is an unavailable reason
  uint8_t has_desc;          // GTAVI_SCENE_DESC_* bits: reserve the description panel on this page

  uint8_t hint_count;
  uint8_t confirm;  // GTAVI_CONFIRM_* : the selected action awaits confirmation (desc = question)
  uint16_t desc_max_chars;  // longest description text on this page (descriptions, unavailable
                            // reasons with their lead-in, confirm questions): sizes the panel
  uint8_t capture;          // 1 = the selected item owns the directional buttons (e.g. Move Menu)
  uint8_t desc_status;      // GTAVI_STATUS_* when the description is the operation's text (lead-in)
  uint8_t detail_on;  // 1 = `detail` describes the selected row (the presenter shows the card)
  uint8_t back_hold;  // Circle held towards closing: 0 none, 1..255 progress (a ring on its glyph)
  // 1: changes made on this page last this session only (the file that keeps them is held): the
  // header shows SESSION ONLY, whatever the description mode.
  uint8_t session_only;
  char title[GTAVI_SCENE_TITLE];
  char crumb[GTAVI_SCENE_CRUMB];  // parent path, e.g. "STORY MENU > WORLD" ("" at the root)
  char desc[GTAVI_SCENE_DESC];
  // While `confirm` is set: what the row does on yes, for that button ("Delete"). Empty when the
  // row names nothing; the presenter then says "Confirm", as it does when the word does not fit.
  char confirm_verb[GTAVI_SCENE_HINT_LABEL];
  gtavi_scene_hint hints[GTAVI_SCENE_HINTS];
  uint8_t save_status;  // shared write warning on a saved page, unless session_only
  gtavi_scene_row rows[GTAVI_SCENE_ROWS];
  gtavi_detail detail;
  uint32_t toast_count;  // notifications to show (also while the menu is closed)
  // Quick Wheel (while open the list menu is closed; desc/hints describe the selected slot).
  uint8_t wheel_open;
  uint8_t wheel_sel;
  uint8_t wheel_count;  // filled slots
  uint8_t language;     // also affects the words the presenter supplies
  gtavi_scene_slot slots[GTAVI_WHEEL_SLOTS];
  gtavi_scene_toast toasts[GTAVI_TOASTS];
  // The gameplay hint outside the menu (menu_overlay.h), shown whether or not the menu is open.
  uint8_t overlay_on;
  uint8_t overlay_hint_count;
  uint8_t reserved_o[2];
  char overlay_text[GTAVI_OVERLAY_TEXT];
  gtavi_scene_hint overlay_hints[GTAVI_OVERLAY_HINTS];
  // The info readout (menu_info.h): lines shown in a corner panel, also with the menu closed.
  uint32_t info_count;
  char info[GTAVI_INFO_LINES][GTAVI_INFO_LINE];
  // The speedometer (menu_info.h): state HIDDEN unless the gauge is on and the player drives.
  gtavi_speedo_reading speedo;
  gtavi_menu_theme theme;  // resolved theme (presenters style from this only)
} gtavi_scene;

// 1 when the menu and the wheel are closed, no toast, overlay, info or speedometer shows, and `pub`
// already holds that same closed scene (same language and theme): there is nothing to build.
int gtavi_scene_closed_same(const gtavi_scene* pub, const gtavi_menu_state* st,
                            const gtavi_menu_theme* t);

// Builds the scene for the current state into `out` (seq and generation are left alone). `user` is
// passed to the availability and value-text callbacks. The visible rows start at the current
// level's scroll, min(theme->visible_rows, GTAVI_SCENE_ROWS) of them. Returns 1 when built, 0 on
// invalid input.
int gtavi_scene_build(const gtavi_menu_state* st, const gtavi_menu_theme* t, void* user,
                      const gtavi_format_opts* fo, gtavi_scene* out);

// Publish `next` into the shared `pub` when its content differs (seqlock write; bumps
// generation). Returns 1 when published, 0 when unchanged.
int gtavi_scene_publish(gtavi_scene* pub, const gtavi_scene* next);

// Reader side: copy a consistent scene from `pub` into `out`. Returns the generation copied, or
// 0 when the writer was mid-update (keep the previous copy and try again next tick).
uint32_t gtavi_scene_read(const gtavi_scene* pub, gtavi_scene* out);

#ifdef __cplusplus
}
#endif
