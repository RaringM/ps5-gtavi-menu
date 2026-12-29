// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The controller keyboard: a page on which text is typed with the pad, because the game has no
// natives for typing. The same page serves Search and the names of builds and outfits.
//
// The key rows share one column, so Up/Down go straight through the grid and Left/Right along a
// row, wrapping. A row shorter than the shared column shows its last key, and the column comes back
// on a longer row. Cross types the key. Below the keys are Space, Delete and Clear; L1/R1 jump
// between Letters, Numbers and Edit; Back is done. Two layouts (Settings > Input and Language >
// Keyboard): ABC, rows of seven in alphabetical order (the default), and QWERTY, rows of ten, nine
// and seven.
//
// The caller owns the text (lower-case ASCII as typed) and is told after every edit, so a search
// narrows while typing. A row opens it with {GTAVI_KEYBOARD_ITEM_F("Type", &kb), .id = ...}.

#include <stdint.h>

#include "menu_item.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gtavi_keyboard {
  char* text;                   // the caller's buffer, NUL-terminated
  uint32_t* len;                // its length (kept in step with text)
  uint32_t cap;                 // buffer size: at most cap - 1 characters are typed
  void (*changed)(void* user);  // after every edit (NULL = none)
  const char* (*status)(
      void* user);   // a short live note for the text row ("12 found"); NULL = none
  const char* desc;  // the text row's description (NULL = a generic one)
  uint32_t words;    // 1 = a name: each word's first letter is typed upper case and the text row
                     // shows the text as typed (0 = a search: lower case, shown in capitals)
  uint32_t digits;   // 1 = an amount: a digit pad (1-5 over 6-0), Delete and Clear; no leading 0
} gtavi_keyboard;

#define GTAVI_KEYBOARD_COLS 10       // the widest key row of any layout
#define GTAVI_KEYBOARD_KEY_ROWS 6    // the most key rows of any layout
#define GTAVI_KEYBOARD_DIGIT_COLS 5  // the digit pad: two rows of five
#define GTAVI_KEYBOARD_DIGIT_ROWS 2
extern const gtavi_menu_page gtavi_keyboard_page;
// The layout (the Keyboard setting; GTAVI_PREFS_INPUT_KEYBOARD persists it): one writer, the
// setting's row. Any other value reads as ABC.
enum { GTAVI_KEYBOARD_ABC = 0, GTAVI_KEYBOARD_QWERTY, GTAVI_KEYBOARD_LAYOUTS };
extern int32_t gtavi_keyboard_layout;
// What a text field opens (the setting Text Entry; GTAVI_PREFS_INPUT_TEXT_ENTRY keeps it, and only
// the setting's row writes it).
//
// System Keyboard (the default): the console's own keyboard, at once. Accepting or closing it
// returns to the row that asked, but a name that had to be shortened stays open for editing. When
// it cannot open, the controller keyboard shows with a toast:
// - A refusal for now (GTAVI_KEYBOARD_SYS_BUSY or `passing`) counts for this field only; the next
//   field tries again.
// - A failure that will likely repeat (unavailable, or GTAVI_KEYBOARD_SYS_FAILED) ends this until
//   the menu restarts. The System Keyboard row still opens it by hand.
// - Closing it without typing is no failure.
//
// Controller Keyboard: always the controller keyboard first.
enum { GTAVI_TEXT_ENTRY_SYSTEM = 0, GTAVI_TEXT_ENTRY_CONTROLLER, GTAVI_TEXT_ENTRIES };
extern int32_t gtavi_text_entry;
// The description of a Search row, by the keyboard Text Entry chooses.
const char* gtavi_keyboard_search_help(void);
// Settings > Tip Style, GTAVI_TIP_STYLE_* of worker_core.h (0 glyph names, the default). One
// writer: the setting's row, whose change also reaches the worker's tip.
extern int32_t gtavi_tip_style;
// The key at (row, col) of the current layout's grid, as typed ('a'..'z', digits, punctuation); 0
// outside it. Rows count letters first, then numbers and marks.
char gtavi_keyboard_key(int32_t row, int32_t col);
// The keys in key row `row` (0 past the last row), and the page row that shows it (-1 for none).
int32_t gtavi_keyboard_row_len(int32_t row);
int32_t gtavi_keyboard_page_row(int32_t row);
#define GTAVI_KEYBOARD_ITEM_F(lbl, kb) GTAVI_SUBMENU_F(lbl, &gtavi_keyboard_page), .data = (kb)
// The keyboard of a saved record's new name over the caller's `buf` (an array) and its length `n`:
// Rename opens it, Save Name sends the text (gtavi_keyboard_name_reason says when it may not).
#define GTAVI_KEYBOARD_NAME(buf, n) \
  {.text = (buf),                   \
   .len = &(n),                     \
   .cap = sizeof(buf),              \
   .words = 1,                      \
   .desc = "The new name. Back, then Save Name keeps it."}
// The text becomes `text` (NULL = empty), cut to the buffer.
void gtavi_keyboard_set(const gtavi_keyboard* kb, const char* text);
// 1 when nothing but spaces is typed.
int gtavi_keyboard_blank(const gtavi_keyboard* kb);
// Why Save Name may not send the new name; NULL when it may. Nothing is typed, or the text is
// `name` already (its ends are trimmed as the worker cleans a name). `renamed`: the row still shows
// its own rename as done, so the reason says that instead.
const char* gtavi_keyboard_name_reason(const gtavi_keyboard* kb, const char* name, int renamed);
// Delete (all = 0: the last character) or Clear (all = 1), then `changed`; nothing when empty.
void gtavi_keyboard_erase(const gtavi_keyboard* kb, int all, void* user);

// The console's own keyboard. The page's last row (id 0x0b6a) opens it over the game with the text
// so far, and an accepted text replaces it under the page's rules (words, search, digits). This
// component does not know the worker: the menu that links one defines gtavi_keyboard_system_hooks
// (weak here). Without it, or while `enabled` says no, the row is not shown.
enum {
  GTAVI_KEYBOARD_SYS_PENDING = 0,  // still open (or nothing asked)
  GTAVI_KEYBOARD_SYS_ACCEPTED,     // `out` holds the text (may be empty)
  GTAVI_KEYBOARD_SYS_CANCELLED,    // closed without a text
  GTAVI_KEYBOARD_SYS_FAILED,       // refused or failed in a way that will likely repeat; `status`
                                   // says why
  GTAVI_KEYBOARD_SYS_BUSY,         // refused for now: something else holds the screen (the game's
                            // keyboard, another system dialog); a later open may work. `status`
                            // says why
};
typedef struct gtavi_keyboard_system {
  int (*enabled)(void* user);              // 0 = no row (not this build)
  const char* (*unavailable)(void* user);  // NULL when it can open now
  // A token for this open (0 = refused). Both inputs are UTF-8. The title uses the menu's
  // language. Accepted input comes back as printable ASCII with accents folded.
  uint32_t (*open)(void* user, const char* title, const char* initial, int digits);
  int (*result)(void* user, uint32_t token, char* out, int cap);  // GTAVI_KEYBOARD_SYS_*
  void (*cancel)(void* user, uint32_t token);
  int (*status)(void* user, char* buf, int cap);  // a short live note; its length
  // 1 when what `unavailable` reports now will pass by itself (an earlier keyboard still closing);
  // NULL or 0 = it will likely stay.
  int (*passing)(void* user);
} gtavi_keyboard_system;
extern const gtavi_keyboard_system gtavi_keyboard_system_hooks;
// The worker's side of these hooks (settings_pages.c); `enabled` is 0 where the loader did not find
// the console's functions. gtavi_keyboard_toast shows a toast from the keyboard, already in the
// menu's language; the worker defines it (weak here, so that this file links alone).
void gtavi_keyboard_toast(void* user, const char* text);
// A direct name edit must show the draft, not a remembered key halfway down the page.
void gtavi_keyboard_show_name(void* user, const gtavi_menu_item* from);

#ifdef __cplusplus
}
#endif
