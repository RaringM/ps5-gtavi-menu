// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu_format.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The detail panel: a card beside the menu about the selected row (a catalog entry, a saved
// location, a palette). It is only looked at: it takes no focus and follows the selection. A row
// has one when it sets `.detail = fn`. fn fills the card for that row and returns 1, or 0 for no
// card. The card holds a title, a subtitle, up to six label/value fields (each may be a meter in
// one of the theme's tones), a short text and an optional colour strip. While the data is not
// there, the card says LOADING or ERROR.
//
// fn runs on the game thread while the scene is built, only for the selected row. What it shows is
// copied and no pointer is kept, so it may use text it formats on the spot. The place (Auto / Left
// / Right / Off) is the player's choice (Appearance > Components > Detail Panel).

#define GTAVI_DETAIL_FIELDS 6
#define GTAVI_DETAIL_SWATCHES 7
#define GTAVI_DETAIL_TITLE 48
#define GTAVI_DETAIL_SUBTITLE 40
#define GTAVI_DETAIL_BODY 160
#define GTAVI_DETAIL_LABEL 20
#define GTAVI_DETAIL_VALUE 28

// A card's place for a picture (a vehicle preview). The presenter leaves room for a frame of the
// picture's shape across the card and writes "Loading preview" or "No preview" in it. When READY it
// leaves the frame clear and publishes where it is (hud_present.h gtavi_hud_picture), and the
// worker draws the game's texture there. The card's callback takes the state from the worker's own
// report.
enum {
  GTAVI_PICTURE_NONE = 0,  // no slot (the card is laid out as before)
  GTAVI_PICTURE_LOADING,   // requested, not resident yet
  GTAVI_PICTURE_READY,     // resident: the worker draws it in the published frame
  GTAVI_PICTURE_FAILED,    // no picture for this subject, or it could not be loaded
};

enum {
  GTAVI_DETAIL_READY = 0,
  GTAVI_DETAIL_LOADING,  // data requested, not here yet: the card says so instead of guessing
  GTAVI_DETAIL_ERROR,    // data could not be obtained: body = the reason
};

typedef struct {
  char label[GTAVI_DETAIL_LABEL];  // "Class"
  char value[GTAVI_DETAIL_VALUE];  // "Super" (shown as text even when a meter is drawn)
  int16_t frac;                    // meter fill x10000 (0..10000); -1 = plain field
  uint8_t tone;                    // GTAVI_TONE_* for the meter (0 = accent)
  uint8_t reserved;
} gtavi_detail_field;

typedef struct gtavi_detail {
  char title[GTAVI_DETAIL_TITLE];        // defaults to the row's label when left empty
  char subtitle[GTAVI_DETAIL_SUBTITLE];  // "Grotti · Super"
  char body[GTAVI_DETAIL_BODY];          // one or two sentences (or the LOADING/ERROR text)
  gtavi_detail_field fields[GTAVI_DETAIL_FIELDS];
  // 0xRRGGBB colour strip (a palette preview), or GTAVI_COLOR_PENDING / _UNKNOWN (hollow chips).
  uint32_t swatch[GTAVI_DETAIL_SWATCHES];
  uint8_t field_count;
  uint8_t swatch_count;
  uint8_t state;  // GTAVI_DETAIL_*
  // A picker's strip (the paint picker): the swatch being proposed, counted from 1 (0 = none; drawn
  // larger with an outline), and the swatches the subject has now (bit i = swatch i, drawn with a
  // check). The text fields must say the same, so that nobody depends on telling the colours apart.
  uint8_t swatch_sel;
  uint8_t swatch_mark;
  uint8_t picture_state;     // GTAVI_PICTURE_*
  uint8_t picture_aspect10;  // width / height x 10 (20 = 2:1); 0 = 2:1
  // Pages (as the game's own vehicle card: dots, and R3 turns the page). The scene sets
  // `paging` (the menu has a card button) and the requested `page`; the callback calls
  // gtavi_detail_pages to learn which page to fill. Without paging a card fills one page.
  uint8_t page;
  uint8_t pages;  // 1 = no dots
  uint8_t paging;
  uint8_t reserved;
  uint64_t picture_key;  // the texture the worker draws (opaque to the menu), with picture_state
} gtavi_detail;

// Helpers for detail callbacks (they copy; strings may be temporaries). Out of line in
// menu_format.c: every card calls them several times, and inlined copies cost the blob code space.
void gtavi_detail_text(gtavi_detail* d, const char* title, const char* subtitle, const char* body);
gtavi_detail_field* gtavi_detail_field_add(gtavi_detail* d, const char* label, const char* value);
// A value is shown as written: numbers, names and the game's own text are not translated. A menu
// word chosen by code is translated where it is chosen: gtavi_detail_word_add when the field's
// value is always one, gtavi_detail_word when it is a word in some cases and data in others. A test
// refuses a literal value handed to field_add or name_add.
gtavi_detail_field* gtavi_detail_word_add(gtavi_detail* d, const char* label, const char* word);
void gtavi_detail_word(gtavi_detail_field* f, const char* word);
// A field whose label is a data name (a garment, a weapon): copied as written, never looked up.
gtavi_detail_field* gtavi_detail_name_add(gtavi_detail* d, const char* name, const char* value);
// A meter field: `value` is still shown as text (never rely on the bar alone); frac is 0..10000.
gtavi_detail_field* gtavi_detail_meter_add(gtavi_detail* d, const char* label, const char* value,
                                           int32_t frac, uint8_t tone);
// A card of n pages: the page to fill now (0..n-1), or -1 when the menu cannot turn pages (fill one
// page with the most useful fields first, as before paging). Records n for the dots.
static inline int gtavi_detail_pages(gtavi_detail* d, int n) {
  if (n <= 1 || !d->paging) {
    d->pages = 1;
    d->page = 0;
    return n <= 1 ? 0 : -1;
  }
  d->pages = (uint8_t)n;
  d->page = (uint8_t)(d->page % (uint8_t)n);
  return d->page;
}
static inline void gtavi_detail_picture(gtavi_detail* d, uint64_t key, uint8_t aspect10,
                                        uint8_t state) {
  d->picture_key = key;
  d->picture_aspect10 = aspect10;
  d->picture_state = state;
}
static inline void gtavi_detail_swatch_add(gtavi_detail* d, uint32_t rgb) {
  if (d->swatch_count < GTAVI_DETAIL_SWATCHES) {
    d->swatch[d->swatch_count++] = rgb & 0x03ffffffu;  // keeps the pending / unknown bits
  }
}

#ifdef __cplusplus
}
#endif
