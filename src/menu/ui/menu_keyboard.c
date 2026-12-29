// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Controller keyboard page (menu_keyboard.h). Ids: page 0x3860, text row 0x0b60, key rows
// 0x0b61..0x0b66 (in their order, whatever the layout), Space 0x0b67, Delete 0x0b68, Clear 0x0b69,
// System Keyboard 0x0b6a (last, only with the hooks and in a build that has it).
// The digit pad (digits = 1) uses the same page: text, Digits (two key rows, 0x0b61..0x0b62),
// Edit (Delete, Clear). Page rows: 0 text, 1 Letters, the letter rows, Numbers and Marks, those
// rows, Edit, Space, Delete, Clear.
#include "menu_keyboard.h"

#include "menu_format.h"
#include "menu_scene.h"

// Each layout types the same 42 keys: 26 letters, 10 digits and - ' . & ! ?.
typedef struct {
  int32_t letter_rows;  // the first rows are letters, the rest numbers and marks
  int32_t rows;
  const char* keys[GTAVI_KEYBOARD_KEY_ROWS];
} kb_layout;
static const kb_layout k_layouts[GTAVI_KEYBOARD_LAYOUTS] = {
    {4, 6, {"ABCDEFG", "HIJKLMN", "OPQRSTU", "VWXYZ-'", "1234567", "890.&!?"}},
    {3, 5, {"QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM", "1234567890", "-'.&!?"}},
};
int32_t gtavi_keyboard_layout;
int32_t gtavi_text_entry;
const char* gtavi_keyboard_search_help(void) {
  return gtavi_text_entry == GTAVI_TEXT_ENTRY_CONTROLLER
             ? "Find one by name: pick letters with Left/Right and Cross."
             : "Find one by name: type it on the console's keyboard, or on the menu's own when "
               "that cannot open.";
}
int32_t gtavi_tip_style;
// One single-key string per printable character (a key row's options: the value between arrows).
static char k_chr[96][2];
static const char* k_opts[GTAVI_KEYBOARD_KEY_ROWS][GTAVI_KEYBOARD_COLS];
static const char k_digits[GTAVI_KEYBOARD_DIGIT_ROWS][GTAVI_KEYBOARD_DIGIT_COLS + 1] = {"12345",
                                                                                        "67890"};
static const char k_digit_str[GTAVI_KEYBOARD_DIGIT_ROWS * GTAVI_KEYBOARD_DIGIT_COLS][2] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};

static const gtavi_keyboard* s_kb;
static int32_t s_col;  // the column every key row shares
// Each key row's own value: the shared column, or its last key when the row is shorter. A row
// whose value moved since it was built (Left/Right on it) carries the move to the shared column.
static int32_t s_row_col[GTAVI_KEYBOARD_KEY_ROWS];
static int32_t s_row_set[GTAVI_KEYBOARD_KEY_ROWS];
static char s_title[24];
static char s_show[GTAVI_SCENE_LABEL];
static char s_key_label[GTAVI_KEYBOARD_KEY_ROWS][GTAVI_KEYBOARD_COLS * 2 + 3];  // "A B [C] D"
static gtavi_menu_item s_rows[1 + GTAVI_KEYBOARD_KEY_ROWS + 3];

extern const gtavi_keyboard_system gtavi_keyboard_system_hooks __attribute__((weak));
extern void gtavi_keyboard_toast(void* user, const char* text) __attribute__((weak));
extern void gtavi_keyboard_show_name(void* user, const gtavi_menu_item* from) __attribute__((weak));

static const kb_layout* kb_lay(void) {
  return &k_layouts[(gtavi_keyboard_layout >= 0 && gtavi_keyboard_layout < GTAVI_KEYBOARD_LAYOUTS)
                        ? gtavi_keyboard_layout
                        : GTAVI_KEYBOARD_ABC];
}
int32_t gtavi_keyboard_row_len(int32_t row) {
  const kb_layout* l = kb_lay();
  int32_t n = 0;
  if (row >= 0 && row < l->rows) {
    while (l->keys[row][n]) {
      ++n;
    }
  }
  return n;
}
char gtavi_keyboard_key(int32_t row, int32_t col) {
  if (col < 0 || col >= gtavi_keyboard_row_len(row)) {
    return 0;
  }
  const char c = kb_lay()->keys[row][col];
  return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

static int kb_digits(void) {
  return s_kb && s_kb->digits;
}
int32_t gtavi_keyboard_page_row(int32_t row) {
  const kb_layout* l = kb_lay();
  if (kb_digits()) {
    return (row == 0 || row == 1) ? row + 2 : -1;
  }
  return (row < 0 || row >= l->rows) ? -1 : row < l->letter_rows ? row + 2 : row + 3;
}
static uint8_t s_sys_trimmed;
static char s_limit_note[GTAVI_SCENE_VALUE];
static int32_t s_sys_outcome;
static void kb_clear_trim(void) {
  if (s_sys_trimmed) {
    s_sys_trimmed = 0;
    s_sys_outcome = 0;
  }
}
static void kb_put(char c, void* user) {
  if (!s_kb || !c || *s_kb->len + 1 >= s_kb->cap) {
    return;
  }
  if (kb_digits() && c == '0' && !*s_kb->len) {
    return;  // an amount never starts with 0
  }
  kb_clear_trim();
  s_kb->text[(*s_kb->len)++] = c;
  s_kb->text[*s_kb->len] = 0;
  if (s_kb->changed) {
    s_kb->changed(user);
  }
}
// The key row a page row shows (letters from page row 2, numbers and marks after their heading);
// -1 for another row. The digit pad: rows 2..3 are its two key rows.
static int32_t kb_key_of(int32_t page_row) {
  if (kb_digits()) {
    return (page_row == 2 || page_row == 3) ? page_row - 2 : -1;
  }
  const kb_layout* l = kb_lay();
  return (page_row >= 2 && page_row < 2 + l->letter_rows)             ? page_row - 2
         : (page_row >= 3 + l->letter_rows && page_row < 3 + l->rows) ? page_row - 3
                                                                      : -1;
}
static void kb_type(int row, int32_t v, void* user) {
  const int32_t r = kb_key_of(row);
  char c = !kb_digits()                                          ? gtavi_keyboard_key(r, v)
           : (r >= 0 && v >= 0 && v < GTAVI_KEYBOARD_DIGIT_COLS) ? k_digits[r][v]
                                                                 : 0;
  if (s_kb && s_kb->words && c >= 'a' && c <= 'z' &&
      (!*s_kb->len || s_kb->text[*s_kb->len - 1] == ' ')) {
    c = (char)(c - 'a' + 'A');  // "My Drift Car"
  }
  kb_put(c, user);
}
static void kb_space(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  if (s_kb && *s_kb->len && s_kb->text[*s_kb->len - 1] != ' ') {  // no leading or double spaces
    kb_put(' ', user);
  }
}
void gtavi_keyboard_erase(const gtavi_keyboard* kb, int all, void* user) {
  if (kb && kb == s_kb) {
    kb_clear_trim();
  }
  if (kb && *kb->len) {
    *kb->len = all ? 0u : *kb->len - 1u;
    kb->text[*kb->len] = 0;
    if (kb->changed) {
      kb->changed(user);
    }
  }
}
void gtavi_keyboard_set(const gtavi_keyboard* kb, const char* text) {
  if (kb == s_kb) {
    kb_clear_trim();
  }
  *kb->len = (uint32_t)gtavi_str_copy(kb->text, (int)kb->cap, text);
}
int gtavi_keyboard_blank(const gtavi_keyboard* kb) {
  for (uint32_t k = 0; k < *kb->len; ++k) {
    if (kb->text[k] != ' ') {
      return 0;
    }
  }
  return 1;
}
const char* gtavi_keyboard_name_reason(const gtavi_keyboard* kb, const char* name, int renamed) {
  if (gtavi_keyboard_blank(kb)) {
    return "Type a name first (Rename)";
  }
  uint32_t a = 0, z = *kb->len;
  while (kb->text[a] == ' ') {
    ++a;
  }
  while (kb->text[z - 1] == ' ') {
    --z;
  }
  uint32_t k = 0;
  for (; a + k < z; ++k) {
    if (name[k] != kb->text[a + k]) {
      return 0;
    }
  }
  return name[k] ? 0 : renamed ? "Name updated. Edit to rename again." : "That is its name already";
}
static void kb_delete(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_keyboard_erase(s_kb, 0, user);
}
static void kb_clear(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  gtavi_keyboard_erase(s_kb, 1, user);
}
static const char* kb_empty(void* user) {
  (void)user;
  return (s_kb && *s_kb->len) ? 0 : "Nothing typed yet";
}
static const char* kb_full(void* user) {
  (void)user;
  return (s_kb && *s_kb->len + 1 >= s_kb->cap) ? "That is as long as it can be." : 0;
}
static const char* kb_space_reason(void* user) {
  const char* r = kb_full(user);
  return r ? r : (s_kb && *s_kb->len) ? 0 : "Type a letter first";
}

// --- System Keyboard: one open at a time, for the keyboard that asked; its outcome stays on the
// row until the page opens again.
static uint32_t s_sys_token;            // the open in flight (0 = none)
static const gtavi_keyboard* s_sys_kb;  // the keyboard it was opened for
static char s_sys_note[64];
static uint8_t s_direct;      // this visit opened the system keyboard itself (Text Entry)
static uint8_t s_direct_off;  // a direct open could not be made: not tried again this session
static const gtavi_keyboard_system* kb_sys(void* user) {
  const gtavi_keyboard_system* h = &gtavi_keyboard_system_hooks;
  return (h && h->enabled && h->enabled(user)) ? h : 0;
}
// An accepted text under this keyboard's rules: printable ASCII, no leading or double spaces; a
// name's words start upper case, a search is lower case, an amount keeps its digits (no leading 0).
static void kb_sys_take(const char* in, void* user) {
  uint32_t n = 0;
  for (const char* p = in; *p; ++p) {
    char c = *p;
    if (s_kb->digits) {
      if (c < '0' || c > '9' || (c == '0' && !n)) {
        continue;
      }
    } else if (c < ' ' || c > '~' || (c == ' ' && (!n || s_kb->text[n - 1] == ' '))) {
      continue;
    } else if (s_kb->words && (!n || s_kb->text[n - 1] == ' ')) {
      c = (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
    } else if (!s_kb->words) {
      c = (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    if (n + 1 >= s_kb->cap) {
      // Spaces past the limit might all be trailing. Only a lost printable word counts.
      if (s_kb->words && c == ' ') {
        continue;
      }
      s_sys_trimmed = s_kb->words != 0;
      break;
    }
    s_kb->text[n++] = c;
  }
  if (n && s_kb->text[n - 1] == ' ') {
    --n;
  }
  s_kb->text[n] = 0;
  *s_kb->len = n;
  if (s_kb->changed) {
    s_kb->changed(user);
  }
}
// Called while the page is shown: an open that ended is taken once (the text only if accepted,
// only into the keyboard that asked).
static void kb_sys_poll(void* user) {
  const gtavi_keyboard_system* h = kb_sys(user);
  if (!h || !s_sys_token) {
    return;
  }
  char out[128];
  const int r = h->result ? h->result(user, s_sys_token, out, (int)sizeof(out)) : 0;
  if (r == GTAVI_KEYBOARD_SYS_PENDING) {
    return;
  }
  out[sizeof(out) - 1] = 0;
  const int same_visit = s_kb && s_kb == s_sys_kb;
  s_sys_token = 0;
  s_sys_outcome = same_visit ? r : 0;
  s_sys_note[0] = 0;
  if (same_visit && h->status) {
    h->status(user, s_sys_note, (int)sizeof(s_sys_note));
  }
  if (same_visit && r == GTAVI_KEYBOARD_SYS_ACCEPTED) {
    kb_sys_take(out, user);
  }
}
static void kb_sys_open(int row, int32_t v, void* user) {
  (void)row;
  (void)v;
  const gtavi_keyboard_system* h = kb_sys(user);
  if (!h || !h->open || !s_kb || s_sys_token) {
    return;
  }
  s_sys_outcome = 0;
  s_sys_trimmed = 0;
  s_sys_kb = s_kb;
  s_sys_token = h->open(user, gtavi_tr(s_title), s_kb->text, (int)s_kb->digits);
  if (!s_sys_token) {  // refused at once: the worker's note says why
    s_sys_outcome = GTAVI_KEYBOARD_SYS_FAILED;
    s_sys_note[0] = 0;
    if (h->status) {
      h->status(user, s_sys_note, (int)sizeof(s_sys_note));
    }
  }
}
// Cross on the busy row. The dialog takes the pad while it is up, so this runs once it has closed,
// or for an opening that will never report (a newer request replaced its token). It cancels, takes
// an outcome that arrived, or else counts it as cancelled, so the row never stays busy for good.
static void kb_sys_cancel(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_keyboard_system* h = kb_sys(user);
  if (!h || !s_sys_token) {
    return;
  }
  if (h->cancel) {
    h->cancel(user, s_sys_token);
  }
  kb_sys_poll(user);
  if (s_sys_token) {
    s_sys_token = 0;
    s_sys_outcome = GTAVI_KEYBOARD_SYS_CANCELLED;
    s_sys_note[0] = 0;
  }
}
static void kb_sys_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user) {
  (void)it;
  const gtavi_keyboard_system* h = kb_sys(user);
  if (!h) {
    return;
  }
  if (s_sys_token) {
    static char live[64];
    live[0] = 0;
    if (h->status) {
      h->status(user, live, (int)sizeof(live));
    }
    out->status = GTAVI_STATUS_PENDING;
    out->text = live[0] ? live : "Typing on the system keyboard";
    return;
  }
  if (s_sys_outcome) {
    out->status = s_sys_trimmed                                   ? GTAVI_STATUS_PARTIAL
                  : s_sys_outcome == GTAVI_KEYBOARD_SYS_ACCEPTED  ? GTAVI_STATUS_DONE
                  : s_sys_outcome == GTAVI_KEYBOARD_SYS_CANCELLED ? GTAVI_STATUS_CANCELLED
                                                                  : GTAVI_STATUS_FAILED;
    out->text = s_sys_trimmed ? "Shortened to fit; edit here or press Back"
                : s_sys_outcome == GTAVI_KEYBOARD_SYS_ACCEPTED  ? "Typed on the system keyboard"
                : s_sys_note[0]                                 ? s_sys_note
                : s_sys_outcome == GTAVI_KEYBOARD_SYS_CANCELLED ? "Closed without typing"
                                                                : "The system keyboard failed";
  }
}
static const char* kb_sys_reason(const gtavi_menu_item* it, void* user) {
  (void)it;
  const gtavi_keyboard_system* h = kb_sys(user);
  if (!h || s_sys_token) {
    return 0;  // its open shows on the row
  }
  return h->unavailable ? h->unavailable(user) : 0;
}
static gtavi_menu_item s_sys_row = {
    GTAVI_ACTION_F("System Keyboard", kb_sys_open),
    .id = 0x0b6a,
    .verb = "Open",
    .flags = GTAVI_ITEM_EXPERIMENTAL | GTAVI_ITEM_NO_PIN,
    .reason = kb_sys_reason,
    .op = kb_sys_op,
    .cancel = kb_sys_cancel,
    .desc =
        "Opens the console's own keyboard over the game with what you typed so far. What you "
        "accept there replaces the text here."};

// When the console's keyboard could not open: the controller keyboard shows instead, and a toast
// says why (at most GTAVI_TOAST_TEXT - 1 characters; the worker's reasons fit with either ending).
// After a refusal for now (`passing`) the next field tries the console's keyboard again. Any other
// failure ends that until the menu restarts.
static void kb_direct_fell_back(void* user, const char* why, int passing) {
  s_direct_off = passing ? s_direct_off : 1;
  if (gtavi_keyboard_toast) {
    char msg[GTAVI_TOAST_TEXT];
    gtavi_writer w;
    gtavi_writer_init(&w, msg, (int)sizeof(msg));
    const gtavi_arg reason = GTAVI_ARG_WORD(why && *why ? why : "System keyboard did not open");
    gtavi_put_fmt(&w, passing ? "{0}; this keyboard for now" : "{0}; off until restart", &reason,
                  1);
    gtavi_keyboard_toast(user, msg);
  }
}
// With Text Entry on System Keyboard, open it at once for this field (never over an open in
// flight).
static void kb_direct_open(void* user) {
  s_direct = 0;
  const gtavi_keyboard_system* h = kb_sys(user);
  if (gtavi_text_entry != GTAVI_TEXT_ENTRY_SYSTEM || s_direct_off || !s_kb || s_sys_token) {
    return;
  }
  const char* why = !h ? 0 : h->unavailable ? h->unavailable(user) : 0;
  if (!h || why) {
    if (h) {  // a build without it says nothing: the setting explains
      kb_direct_fell_back(user, why, h->passing && h->passing(user));
    }
    return;
  }
  kb_sys_open(0, 0, user);
  if (s_sys_token) {
    s_direct = 1;
  } else {
    kb_direct_fell_back(user, s_sys_note, 0);
  }
}
// The page closes itself (back to the row that asked) once a direct open was accepted or closed;
// a refusal or failure keeps the controller keyboard, with the outcome on the System Keyboard row.
static int kb_close_now(void* user) {
  if (!s_direct) {
    return 0;
  }
  kb_sys_poll(user);
  if (s_sys_token) {
    return 0;
  }
  s_direct = 0;
  if (s_sys_outcome == GTAVI_KEYBOARD_SYS_FAILED || s_sys_outcome == GTAVI_KEYBOARD_SYS_BUSY) {
    kb_direct_fell_back(user, s_sys_note, s_sys_outcome == GTAVI_KEYBOARD_SYS_BUSY);
    return 0;
  }
  return !s_sys_trimmed;
}

static void kb_open(const gtavi_menu_item* from, void* user) {
  s_kb = from ? (const gtavi_keyboard*)from->data : 0;
  s_sys_kb = 0;  // an outstanding reply belongs to the old visit, even for the same field
  s_sys_trimmed = 0;
  if (!s_sys_token) {
    s_sys_outcome = 0;  // the last open's outcome belongs to the visit that asked
  }
  gtavi_str_copy(s_title, (int)sizeof(s_title), (from && from->label) ? from->label : "Type");
  s_col = 0;
  for (int32_t r = 0; r < GTAVI_KEYBOARD_KEY_ROWS; ++r) {
    s_row_col[r] = s_row_set[r] = 0;
  }
  for (int c = 32; c < 127; ++c) {
    k_chr[c - 32][0] = (char)c;
  }
  kb_direct_open(user);
  if (s_direct && s_kb->words && gtavi_keyboard_show_name) {
    gtavi_keyboard_show_name(user, from);
  }
}
static int32_t kb_count(void* user) {
  kb_sys_poll(user);
  const int32_t sys = kb_sys(user) ? 1 : 0;  // System Keyboard last
  if (kb_digits()) {
    return 7 + sys;  // text, Digits, two key rows, Edit, Delete, Clear
  }
  return kb_lay()->rows + 7 + sys;  // text, three headings, the key rows, Space, Delete, Clear
}
static const gtavi_menu_item k_sec_letters = {GTAVI_SECTION_F("Letters")};
static const gtavi_menu_item k_sec_numbers = {GTAVI_SECTION_F("Numbers and Marks")};
static const gtavi_menu_item k_sec_edit = {GTAVI_SECTION_F("Edit")};
static const gtavi_menu_item k_sec_digits = {GTAVI_SECTION_F("Digits")};
static const gtavi_menu_item* kb_control(gtavi_menu_item* it) {
  if (s_kb && s_kb->words) {
    it->flags |= GTAVI_ITEM_DRAFT;
    it->data = s_kb->text;
  } else {
    it->flags &= ~GTAVI_ITEM_DRAFT;
    it->data = 0;
  }
  return it;
}
static const gtavi_menu_item* kb_key_row(int32_t r) {
  gtavi_menu_item* it = &s_rows[1 + r];
  const int dg = kb_digits();
  const int32_t cols = dg ? GTAVI_KEYBOARD_DIGIT_COLS : gtavi_keyboard_row_len(r);
  const char* const keys = dg ? k_digits[r] : kb_lay()->keys[r];
  for (int32_t c = 0; c < cols; ++c) {
    k_opts[r][c] = dg ? k_digit_str[r * cols + c] : k_chr[keys[c] - 32];
  }
  if (s_row_col[r] != s_row_set[r]) {
    s_col = s_row_col[r];  // Left/Right moved along this row: the column follows
  }
  const int32_t col = s_col < cols ? s_col : cols - 1;
  s_row_col[r] = s_row_set[r] = col;
  // "A B [C] D E F G": every key of the row, the shared column in brackets (a cue without color).
  char* o = s_key_label[r];
  for (int32_t c = 0; c < cols; ++c) {
    if (c) {
      *o++ = ' ';
    }
    if (c == col) {
      *o++ = '[';
    }
    *o++ = keys[c];
    if (c == col) {
      *o++ = ']';
    }
  }
  *o = 0;
  it->kind = GTAVI_ITEM_ACTION;
  it->label = s_key_label[r];
  it->value = &s_row_col[r];
  it->options = k_opts[r];
  it->option_count = cols;
  it->on_change = kb_type;
  it->verb = "Type";
  it->id = 0x0b61u + (uint32_t)r;
  it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_NO_COUNT | GTAVI_ITEM_VERBATIM;  // the keys themselves
  it->unavailable = kb_full;
  it->desc = "Left/Right moves along the row, Up/Down keeps the column. Cross types the key.";
  return kb_control(it);
}
static const gtavi_menu_item* kb_row(int32_t i, void* user) {
  // 0 text, 1 Letters, the letter rows, Numbers, their rows, Edit, then Space, Delete and Clear
  // (ABC: 2..5, 6, 7..8, 9, 10..12); the digit pad: 0 text, 1 Digits, 2..3 key rows, 4 Edit,
  // 5 Delete, 6 Clear.
  const kb_layout* l = kb_lay();
  int32_t e = i - (l->rows + 4);  // 0 Space, 1 Delete, 2 Clear
  if (kb_digits() && i >= 1) {
    if (i == 1 || i == 4) {
      return i == 1 ? &k_sec_digits : &k_sec_edit;
    }
    e = i - 4;  // Delete and Clear
  } else if (i == 1) {
    return &k_sec_letters;
  } else if (i == 2 + l->letter_rows) {
    return &k_sec_numbers;
  } else if (i == 3 + l->rows) {
    return &k_sec_edit;
  }
  const int32_t key = kb_key_of(i);
  if (key >= 0) {
    return kb_key_row(key);
  }
  if (e == 3 && kb_sys(user)) {
    s_sys_row.label = s_sys_trimmed ? "System Keyboard: shortened" : "System Keyboard";
    return kb_control(&s_sys_row);
  }
  gtavi_menu_item* it;
  if (i == 0) {
    it = &s_rows[0];
    char* const end = s_show + sizeof(s_show) - 2;
    char* o = s_show;
    for (uint32_t k = 0; s_kb && k < *s_kb->len && o < end; ++k) {
      const char c = s_kb->text[k];
      *o++ = (c >= 'a' && c <= 'z' && !s_kb->words) ? (char)(c - 'a' + 'A') : c;
    }
    *o++ = '_';
    *o = 0;
    it->kind =
        GTAVI_ITEM_INFO;  // not selectable: the page opens on the keys, the text stays in view
    it->flags = GTAVI_ITEM_NO_PIN | GTAVI_ITEM_VERBATIM;  // what the user typed
    it->label = s_show;
    if (s_kb && s_kb->status) {
      it->note = s_kb->status(user);
    } else if (s_kb && s_kb->words && s_kb->cap > 1) {
      gtavi_writer w;
      gtavi_writer_init(&w, s_limit_note, (int)sizeof(s_limit_note));
      if (s_sys_trimmed) {
        const gtavi_arg a[2] = {GTAVI_ARG_INT((int32_t)*s_kb->len),
                                GTAVI_ARG_INT((int32_t)(s_kb->cap - 1u))};
        gtavi_put_fmt(&w, "Shortened: {0}/{1}", a, 2);
      } else {
        gtavi_put_uint(&w, *s_kb->len, 0);
        gtavi_put(&w, "/");
        gtavi_put_uint(&w, s_kb->cap - 1u, 0);
      }
      it->note = s_limit_note;
    } else {
      it->note = 0;
    }
    it->id = 0x0b60;
    it->desc = (s_kb && s_kb->desc) ? s_kb->desc : "What you typed. Back when you are done.";
    return it;
  }
  e = e >= 0 && e < 3 ? e : 2;
  it = &s_rows[1 + GTAVI_KEYBOARD_KEY_ROWS + e];
  it->kind = GTAVI_ITEM_ACTION;
  it->flags = GTAVI_ITEM_NO_PIN;
  it->id = 0x0b67u + (uint32_t)e;
  if (e == 0) {
    it->label = "Space";
    it->verb = "Type";
    it->on_change = kb_space;
    it->unavailable = kb_space_reason;
    it->desc = "Adds a space between words.";
  } else if (e == 1) {
    it->label = "Delete";
    it->verb = "Delete";
    it->on_change = kb_delete;
    it->unavailable = kb_empty;
    it->desc = "Removes the last character.";
  } else {
    it->label = "Clear";
    it->verb = "Clear";
    it->on_change = kb_clear;
    it->unavailable = kb_empty;
    it->desc = "Removes everything typed.";
  }
  return kb_control(it);
}
static void kb_square(void* user) {
  kb_delete(0, 0, user);
}
const gtavi_menu_page gtavi_keyboard_page = {.title = s_title,
                                             .crumb = s_title,
                                             .id = 0x3860,
                                             .on_open = kb_open,
                                             .count = kb_count,
                                             .row = kb_row,
                                             .on_square = kb_square,
                                             .square_hint = "Delete",
                                             .close_now = kb_close_now};
