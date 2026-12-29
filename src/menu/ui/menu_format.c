// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Numbers, translated texts and sentences for the menu (menu_format.h).

#include "menu_format.h"

#include "generated/menu_locale_tables.h"
#include "menu_detail.h"

GTAVI_OUTLINE int gtavi_str_eq(const char* a, const char* b) {
  if (!a || !b) {
    return a == b;
  }
  while (*a && *a == *b) {
    ++a;
    ++b;
  }
  return *a == *b;
}

__attribute__((noinline)) int gtavi_str_copy(char* dst, int cap, const char* s) {
  int n = 0;
  if (!dst || cap <= 0) {
    return 0;
  }
  if (s) {
    while (s[n] && n < cap - 1) {
      dst[n] = s[n];
      ++n;
    }
    // Cut short: never leave half a UTF-8 character ("…", "—", an accent) at the end.
    while (s[n] && n > 0 && ((uint8_t)s[n] & 0xc0u) == 0x80u) {
      --n;
    }
  }
  dst[n] = '\0';
  return n;
}

// --- Menu language (menu_format.h). ---

int32_t gtavi_menu_language;

typedef struct {
  const uint32_t* keys;  // FNV-1a of the English text, ascending
  const char* const* text;
  uint32_t count;
} tr_table;

static uint32_t tr_hash(uint32_t h, const char* s) {
  while (*s) {
    h ^= (uint8_t)*s++;
    h *= 16777619u;
  }
  return h;
}

// Active language's translation table, or NULL when English, Test Text, or out of range.
static const tr_table* tr_active_table(void) {
  static const tr_table tables[GTAVI_LANGS] = GTAVI_LANG_TABLES;
  const uint32_t lang = (uint32_t)gtavi_menu_language;
  if (lang >= GTAVI_LANGS || !tables[lang].count) {
    return 0;
  }
  return &tables[lang];
}

// The active language's slot keyed by hash h. A present slot with no value keeps the English.
static const char* const* tr_find(const tr_table* t, uint32_t h) {
  uint32_t lo = 0, hi = t->count;
  while (lo < hi) {
    const uint32_t mid = lo + (hi - lo) / 2;
    if (t->keys[mid] < h) {
      lo = mid + 1;
    } else {
      hi = mid;
    }
  }
  return lo < t->count && t->keys[lo] == h ? &t->text[lo] : 0;
}

const char* gtavi_tr(const char* en) {
  const tr_table* t = (en && en[0]) ? tr_active_table() : 0;
  const char* const* s = t ? tr_find(t, tr_hash(2166136261u, en)) : 0;
  return s && *s ? *s : en;
}

// A context line's key is the hash of its context, the byte 0x04 and the English, as the generator
// writes it.
const char* gtavi_tr_in_with_identity(const char* ctx, const char* en, int* identity) {
  const tr_table* t = (ctx && en && en[0]) ? tr_active_table() : 0;
  const char* const* s =
      t ? tr_find(t, tr_hash((tr_hash(2166136261u, ctx) ^ 4u) * 16777619u, en)) : 0;
  if (identity) {
    *identity = s && !*s;
  }
  return s && *s ? *s : en;
}

const char* gtavi_tr_in(const char* ctx, const char* en) {
  return gtavi_tr_in_with_identity(ctx, en, 0);
}

const char* gtavi_tr_word(const char* ctx, const char* en) {
  int identity = 0;
  const char* text = gtavi_tr_in_with_identity(ctx, en, &identity);
  return identity || text != en ? text : gtavi_tr(en);
}

// Whole UTF-8 characters into dst (never half of one); p NULL only counts.
typedef struct {
  char* p;
  int cap;
  int n;      // bytes written
  int chars;  // characters written (counted even with no buffer)
  int full;
} tr_out;

static void tr_put(tr_out* o, const char* c, int len) {
  if (o->full) {
    return;
  }
  if (o->p) {
    if (o->n + len > o->cap - 1) {
      o->full = 1;
      return;
    }
    for (int i = 0; i < len; ++i) {
      o->p[o->n + i] = c[i];
    }
  }
  o->n += len;
  o->chars++;
}

static int utf8_len(uint8_t c) {
  return c < 0x80u ? 1 : (c >> 5) == 6u ? 2 : (c >> 4) == 14u ? 3 : (c >> 3) == 30u ? 4 : 1;
}

// The test language: [Accénted téxt wíith eévéry vóowél dóoubléed], about a third longer (as
// translations often are), so a cut, an overlap or text that skipped translation shows at once.
static void tr_accent(tr_out* o, const char* s, const char* end) {
  // The second UTF-8 byte of the Latin-1 lowercase letter for a..z (0 = kept as is); the capital
  // is 0x20 lower: á ç é í ñ ó ú ý.
  static const uint8_t acc[26] = {0xa1, 0,    0xa7, 0, 0xa9, 0, 0, 0,    0xad, 0, 0, 0,    0,
                                  0xb1, 0xb3, 0,    0, 0,    0, 0, 0xba, 0,    0, 0, 0xbd, 0};
  while (*s && s != end && !o->full) {
    const uint8_t c = (uint8_t)*s;
    const int lower = c >= 'a' && c <= 'z', upper = c >= 'A' && c <= 'Z';
    const uint8_t a = lower ? acc[c - 'a'] : upper ? acc[c - 'A'] : 0;
    if (a) {
      const char two[2] = {(char)0xc3, (char)(upper ? a - 0x20 : a)};
      tr_put(o, two, 2);
      const char lc = (char)(c | 0x20);
      if (lc == 'a' || lc == 'e' || lc == 'i' || lc == 'o' || lc == 'u') {
        const char plain = (char)(upper ? lc : c);  // the vowel again, unaccented and lowercase
        tr_put(o, &plain, 1);
      }
      ++s;
      continue;
    }
    int len = utf8_len(c);
    int k = 1;
    while (k < len && s[k]) {
      ++k;
    }
    tr_put(o, s, k);
    s += k;
  }
}

static void tr_pseudo(tr_out* o, const char* s) {
  tr_put(o, "[", 1);
  tr_accent(o, s, 0);
  tr_put(o, "]", 1);
}

// s up to end (0: its NUL), whole characters only.
static void tr_copy_n(tr_out* o, const char* s, const char* end) {
  if (!s || o->full) {
    return;
  }
  while (s != end && *s && !o->full) {
    const uint8_t c = (uint8_t)*s;
    if (c < 0x80u) {
      if (o->p) {
        char* const dst = o->p;
        int n = o->n;
        const int lim = o->cap - 1;
        int chars = o->chars;
        while (s != end && *s && (uint8_t)*s < 0x80u) {
          if (n >= lim) {
            o->full = 1;
            break;
          }
          dst[n++] = *s++;
          ++chars;
        }
        o->n = n;
        o->chars = chars;
      } else {
        int n = o->n;
        int chars = o->chars;
        while (s != end && *s && (uint8_t)*s < 0x80u) {
          ++s;
          ++n;
          ++chars;
        }
        o->n = n;
        o->chars = chars;
      }
      continue;
    }
    const int len = utf8_len(c);
    int k = 1;
    while (k < len && s + k != end && s[k]) {
      ++k;
    }
    tr_put(o, s, k);
    s += k;
  }
}

static void tr_write(tr_out* o, const char* en) {
  if (!en || !en[0]) {
    return;
  }
  if (gtavi_menu_language == GTAVI_LANG_TEST) {
    // A sentence that gtavi_put_fmt wrote is already in Test Text, and as a row label or
    // description it comes through here again. It must not get a second pair of brackets. No text
    // of the menu looks like this by itself (the locale generator refuses one). A sentence that was
    // cut has lost its ']' and is marked again, which shows that it was cut.
    const char* last = en;
    while (last[1]) {
      ++last;
    }
    if (en[0] == '[' && *last == ']' && last != en) {
      tr_copy_n(o, en, 0);
    } else {
      tr_pseudo(o, en);
    }
    return;
  }
  tr_copy_n(o, gtavi_tr(en), 0);
}

__attribute__((noinline)) int gtavi_tr_copy(char* dst, int cap, const char* en) {
  if (!dst || cap <= 0) {
    return 0;
  }
  tr_out o = {dst, cap, 0, 0, 0};
  tr_write(&o, en);
  dst[o.n] = '\0';
  return o.n;
}

int gtavi_tr_chars(const char* en) {
  tr_out o = {0, 0, 0, 0, 0};
  tr_write(&o, en);
  return o.chars;
}

// --- The text writer (menu_format.h). ---

__attribute__((noinline)) void gtavi_writer_init(gtavi_writer* w, char* buf, int cap) {
  w->buf = buf;
  w->len = 0;
  w->truncated = 0;
  w->cap = 0;
  if (!buf || cap < 0 || cap > GTAVI_WRITER_CAP_MAX) {
    w->truncated = 1;  // refused: nothing is ever written
    return;
  }
  w->cap = (uint16_t)cap;
  if (cap) {
    buf[0] = '\0';
  }
}

// `n` bytes as one piece: all of them, or none and the writer is truncated from here on.
static __attribute__((noinline)) void w_bytes(gtavi_writer* w, const char* s, int n) {
  if (w->truncated || n <= 0) {
    return;
  }
  if (!w->cap || n > w->cap - 1 - w->len) {
    w->truncated = 1;
    return;
  }
  for (int i = 0; i < n; ++i) {
    w->buf[w->len + i] = s[i];
  }
  w->len = (uint16_t)(w->len + n);
  w->buf[w->len] = '\0';
}

// Whole characters of s up to `end` (NULL: up to the NUL).
static void put_n(gtavi_writer* w, const char* s, const char* end) {
  while (s && *s && s != end && !w->truncated) {
    const int len = utf8_len((uint8_t)*s);
    int k = 1;
    while (k < len && s[k] && s + k != end) {
      ++k;
    }
    w_bytes(w, s, k);
    s += k;
  }
}

GTAVI_OUTLINE void gtavi_put(gtavi_writer* w, const char* s) {
  put_n(w, s, 0);
}

void gtavi_put_tr(gtavi_writer* w, const char* en) {
  if (w->truncated || !en || !en[0]) {
    return;
  }
  if (!w->cap) {
    w->truncated = 1;
    return;
  }
  tr_out o = {w->buf + w->len, w->cap - w->len, 0, 0, 0};
  tr_write(&o, en);
  w->len = (uint16_t)(w->len + o.n);
  w->buf[w->len] = '\0';
  w->truncated = (uint8_t)o.full;
}

// A number's text, built whole before it is written: sign or prefix, digits, commas.
typedef struct {
  char t[32];
  int n;
} num_text;

static void num_c(num_text* x, char c) {
  if (x->n < (int)sizeof(x->t)) {
    x->t[x->n++] = c;
  }
}

// Decimal digits of u, at least `width` of them, with commas from `group` up (0 = never).
static void num_u(num_text* x, uint64_t u, uint64_t group, int width) {
  char d[24];
  int i = 0;
  const int grouped = group && u >= group;
  do {
    d[i++] = (char)('0' + (int)(u % 10u));
    u /= 10u;
  } while (u && i < 20);
  while (i < width && i < 20) {
    d[i++] = '0';
  }
  for (int k = i - 1; k >= 0; --k) {
    num_c(x, d[k]);
    if (grouped && k > 0 && k % 3 == 0) {
      num_c(x, ',');
    }
  }
}

static uint64_t magnitude(int64_t v) {
  return v < 0 ? (uint64_t)(-(v + 1)) + 1u : (uint64_t)v;
}

static uint32_t pow10u(int d) {
  uint32_t p = 1;
  for (int i = 0; i < d; ++i) {
    p *= 10u;
  }
  return p;
}

static void num_signed(num_text* x, int32_t v) {
  x->n = 0;
  if (v < 0) {
    num_c(x, '-');
  }
  num_u(x, magnitude(v), 0, 0);
}

void gtavi_put_int(gtavi_writer* w, int32_t v) {
  num_text x;
  num_signed(&x, v);
  w_bytes(w, x.t, x.n);
}

__attribute__((noinline)) void gtavi_put_uint(gtavi_writer* w, uint32_t v, uint32_t group) {
  num_text x;
  x.n = 0;
  num_u(&x, v, group, 0);
  w_bytes(w, x.t, x.n);
}

static int fmt_slot(const char* p) {
  return p[0] == '{' && p[1] >= '0' && p[1] <= '9' && p[2] == '}';
}

// Out of line: the blob is one translation unit, and some seventy sentences call it.
static __attribute__((noinline)) void put_locale_format(gtavi_writer* w, const char* en,
                                                         const gtavi_arg* args, int n,
                                                         const char* context) {
  if (w->truncated || !en || !en[0]) {
    return;
  }
  if (!w->cap) {
    w->truncated = 1;
    return;
  }
  const int pseudo = gtavi_menu_language == GTAVI_LANG_TEST;
  tr_out o = {w->buf + w->len, w->cap - w->len, 0, 0, 0};
  if (pseudo) {
    tr_put(&o, "[", 1);
  }
  const char* text = pseudo ? en : gtavi_tr_word(context, en);
  for (const char* s = text; *s && !o.full;) {
    const char* p = s;
    while (*p && !fmt_slot(p)) {
      ++p;
    }
    if (pseudo) {
      tr_accent(&o, s, p);
    } else {
      tr_copy_n(&o, s, p);
    }
    if (!*p) {
      break;
    }
    const int i = p[1] - '0';
    if (i < n && args[i].s && args[i].v) {
      tr_write(&o, args[i].s);
    } else if (i < n && args[i].s) {
      tr_copy_n(&o, args[i].s, 0);
    } else if (i < n) {
      num_text x;
      num_signed(&x, args[i].v);
      tr_put(&o, x.t, x.n);
    }
    s = p + 3;
  }
  if (pseudo) {
    tr_put(&o, "]", 1);
  }
  w->len = (uint16_t)(w->len + o.n);
  w->buf[w->len] = '\0';
  w->truncated = (uint8_t)o.full;
}

GTAVI_OUTLINE void gtavi_put_fmt(gtavi_writer* w, const char* en, const gtavi_arg* args, int n) {
  put_locale_format(w, en, args, n, 0);
}

void gtavi_put_count_fmt(gtavi_writer* w, const char* en, unsigned count, const gtavi_arg* args,
                         int n) {
  put_locale_format(w, en, args, n, count == 1u ? "@one" : "@other");
}

int gtavi_put_causes(gtavi_writer* w, const uint32_t* n, const char* const* words, int k,
                     int after) {
  int written = 0;
  for (int i = 0; i < k; ++i) {
    if (n[i]) {
      gtavi_put(w, after || written ? ", " : "");
      gtavi_put_uint(w, n[i], 0);
      gtavi_put(w, words[i]);
      written++;
    }
  }
  return written;
}

void gtavi_put_fixed(gtavi_writer* w, int32_t v, int decimals) {
  num_text x;
  x.n = 0;
  const int d = decimals < 0 ? 0 : (decimals > 9 ? 9 : decimals);
  const uint64_t u = magnitude(v), p = pow10u(d);
  if (v < 0) {
    num_c(&x, '-');
  }
  num_u(&x, u / p, 0, 0);
  if (d) {
    num_c(&x, '.');
    num_u(&x, u % p, 0, d);
  }
  w_bytes(w, x.t, x.n);
}

void gtavi_put_hex(gtavi_writer* w, uint32_t v, int width, int upper) {
  const char* const digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
  int n = 1;
  while (n < 8 && (v >> (4 * n)) != 0) {
    ++n;
  }
  if (n < width) {
    n = width > 8 ? 8 : width;
  }
  char t[8];
  for (int i = 0; i < n; ++i) {
    t[i] = digits[(v >> (4 * (n - 1 - i))) & 15u];
  }
  w_bytes(w, t, n);
}

void gtavi_put_money(gtavi_writer* w, int64_t dollars) {
  num_text x;
  x.n = 0;
  if (dollars < 0) {
    num_c(&x, '-');
  }
  num_c(&x, '$');
  num_u(&x, magnitude(dollars), 1000u, 0);
  w_bytes(w, x.t, x.n);
}

void gtavi_put_percent(gtavi_writer* w, int32_t pct) {
  num_text x;
  num_signed(&x, pct);
  num_c(&x, '%');
  w_bytes(w, x.t, x.n);
}

static void num_s(num_text* x, const char* s) {
  while (*s) {
    num_c(x, *s++);
  }
}

// The same arithmetic in float as the place cards had: whole metres or feet under 999.5, then
// tenths of a kilometre or mile under 99.95, then whole ones.
void gtavi_put_distance(gtavi_writer* w, float metres, int imperial) {
  num_text x;
  x.n = 0;
  if (!(metres >= 0.0f)) {
    metres = 0.0f;
  }
  const float small = imperial ? metres * 3.28084f : metres;
  const float miles = metres / 1609.344f;
  if (small < 999.5f) {
    num_u(&x, (uint32_t)(small + 0.5f), 0, 0);
    num_s(&x, imperial ? " ft" : " m");
  } else if (imperial ? miles < 99.95f : metres < 99950.0f) {
    const uint32_t tenths =
        imperial ? (uint32_t)(miles * 10.0f + 0.5f) : (uint32_t)(metres / 100.0f + 0.5f);
    num_u(&x, tenths / 10u, 0, 0);
    num_c(&x, '.');
    num_c(&x, (char)('0' + tenths % 10u));
    num_s(&x, imperial ? " mi" : " km");
  } else {
    const float whole = imperial ? miles + 0.5f : metres / 1000.0f + 0.5f;
    num_u(&x, whole < 4.0e9f ? (uint32_t)whole : 4000000000u, 0, 0);
    num_s(&x, imperial ? " mi" : " km");
  }
  w_bytes(w, x.t, x.n);
}

float gtavi_step_metres(int32_t value, int imperial) {
  return imperial ? (float)(value * 3) * 0.3048f : (float)value;
}

void gtavi_put_speed(gtavi_writer* w, float kmh, int imperial) {
  if (kmh == kmh) {
    const float v = kmh < 0.0f ? 0.0f : (imperial ? kmh * GTAVI_KMH_TO_MPH : kmh) + 0.5f;
    gtavi_put_uint(w, v < 4.0e9f ? (uint32_t)v : 4000000000u, 0);
  } else {
    gtavi_put(w, "\xe2\x80\x94");  // unknown, never zero
  }
  gtavi_put(w, imperial ? " mph" : " km/h");
}

int gtavi_format_number(char* buf, int cap, int32_t v, uint8_t fmt, uint8_t decimals,
                        const char* suffix, const gtavi_format_opts* opts) {
  if (!buf || cap <= 0) {
    return 0;
  }
  gtavi_writer w;
  gtavi_writer_init(&w, buf, cap > GTAVI_WRITER_CAP_MAX ? GTAVI_WRITER_CAP_MAX : cap);
  const int neg = v < 0;
  const uint32_t u = (uint32_t)magnitude(v);
  switch (fmt) {
    case GTAVI_FMT_HOUR: {
      const uint32_t h = u % 24u;
      num_text x;
      x.n = 0;
      if (opts && opts->clock24) {
        num_u(&x, h, 0, 2);
        w_bytes(&w, x.t, x.n);
        gtavi_put(&w, ":00");
      } else {
        num_u(&x, h % 12u == 0 ? 12u : h % 12u, 0, 0);
        w_bytes(&w, x.t, x.n);
        gtavi_put(&w, h < 12u ? ":00 am" : ":00 pm");
      }
      break;
    }
    case GTAVI_FMT_MULT:
      gtavi_put(&w, "x");
      gtavi_put_fixed(&w, v, decimals);
      break;
    case GTAVI_FMT_FIXED:
      gtavi_put_fixed(&w, v, decimals);
      break;
    case GTAVI_FMT_CURRENCY:
      gtavi_put_money(&w, v);
      break;
    case GTAVI_FMT_PERCENT:
      gtavi_put_percent(&w, v);
      break;
    case GTAVI_FMT_INT:
    default: {
      num_text x;
      x.n = 0;
      if (neg) {
        num_c(&x, '-');
      }
      num_u(&x, u, 10000u, 0);
      w_bytes(&w, x.t, x.n);
      break;
    }
  }
  // The unit: one space, then the suffix (its own leading spaces are dropped). "star|stars" picks
  // the singular for exactly 1 (a whole value) and the plural otherwise.
  while (suffix && *suffix == ' ') {
    ++suffix;
  }
  if (suffix && suffix[0]) {
    gtavi_put(&w, " ");
    const char* bar = suffix;
    while (*bar && *bar != '|') {
      ++bar;
    }
    const int one =
        u == 1u && !neg && (fmt == GTAVI_FMT_INT || (fmt == GTAVI_FMT_FIXED && !decimals));
    put_n(&w, (*bar && !one) ? bar + 1 : suffix, (*bar && one) ? bar : 0);
  }
  return w.len;
}

int gtavi_format_item(char* buf, int cap, const gtavi_menu_item* it, void* user,
                      const gtavi_format_opts* o) {
  if (!buf || cap <= 0) {
    return 0;
  }
  buf[0] = '\0';
  if (!it) {
    return 0;
  }
  const int32_t v = gtavi_item_value(it, user);
  if (it->value_text) {
    const int n = it->value_text(v, buf, cap, user);
    buf[cap - 1] = '\0';
    return n < 0 ? 0 : (n >= cap ? cap - 1 : n);
  }
  // A choice row (a parameter with options) shows its proposed option, never a note: a note there
  // would hide which action Cross runs (Saved Locations).
  if (it->note && !(gtavi_item_is_param(it) && it->options && it->option_count > 0)) {
    return gtavi_tr_copy(buf, cap, it->note);
  }
  switch (it->kind) {
    case GTAVI_ITEM_TOGGLE:
      return gtavi_tr_copy(buf, cap, v ? "On" : "Off");
    case GTAVI_ITEM_STEPPER:
      if (it->options && v >= 0 && v < it->option_count) {
        return gtavi_tr_copy(buf, cap, it->options[v]);
      }
      return 0;
    case GTAVI_ITEM_COLOR: {  // "#RRGGBB"
      static const char hx[] = "0123456789ABCDEF";
      if (!it->value || cap < 8) {
        return 0;
      }
      const uint32_t rgb = (uint32_t)v;
      buf[0] = '#';
      for (int i = 0; i < 6; ++i) {
        buf[1 + i] = hx[(rgb >> (20 - 4 * i)) & 15u];
      }
      buf[7] = 0;
      return 7;
    }
    case GTAVI_ITEM_ACTION:  // a parameterized action shows its proposed value
      if (!it->value) {
        return 0;
      }
      if (it->options) {
        return (v >= 0 && v < it->option_count) ? gtavi_tr_copy(buf, cap, it->options[v]) : 0;
      }
      return gtavi_format_number(buf, cap, v, it->fmt, it->decimals, it->suffix, o);
    case GTAVI_ITEM_SLIDER:
    case GTAVI_ITEM_INFO:
      if (!it->value) {
        return 0;
      }
      return gtavi_format_number(buf, cap, v, it->fmt, it->decimals, it->suffix, o);
    default:
      return 0;
  }
}

// --- Detail card helpers (menu_detail.h). ---

GTAVI_OUTLINE void gtavi_detail_text(gtavi_detail* d, const char* title, const char* subtitle,
                                     const char* body) {
  if (title) {
    gtavi_str_copy(d->title, GTAVI_DETAIL_TITLE, title);
  }
  if (subtitle) {
    gtavi_tr_copy(d->subtitle, GTAVI_DETAIL_SUBTITLE, subtitle);
  }
  if (body) {
    gtavi_tr_copy(d->body, GTAVI_DETAIL_BODY, body);
  }
}
gtavi_detail_field* gtavi_detail_field_add(gtavi_detail* d, const char* label, const char* value) {
  if (d->field_count >= GTAVI_DETAIL_FIELDS) {
    return 0;
  }
  gtavi_detail_field* f = &d->fields[d->field_count++];
  gtavi_tr_copy(f->label, GTAVI_DETAIL_LABEL, label);
  gtavi_str_copy(f->value, GTAVI_DETAIL_VALUE, value);
  f->frac = -1;
  return f;
}
__attribute__((noinline)) void gtavi_detail_word(gtavi_detail_field* f, const char* word) {
  if (f) {
    gtavi_tr_copy(f->value, GTAVI_DETAIL_VALUE, word);
  }
}
__attribute__((noinline)) gtavi_detail_field* gtavi_detail_word_add(gtavi_detail* d,
                                                                    const char* label,
                                                                    const char* word) {
  gtavi_detail_field* f = gtavi_detail_field_add(d, label, "");
  gtavi_detail_word(f, word);
  return f;
}
gtavi_detail_field* gtavi_detail_name_add(gtavi_detail* d, const char* name, const char* value) {
  gtavi_detail_field* f = gtavi_detail_field_add(d, "", value);
  if (f) {
    gtavi_str_copy(f->label, GTAVI_DETAIL_LABEL, name);
  }
  return f;
}
gtavi_detail_field* gtavi_detail_meter_add(gtavi_detail* d, const char* label, const char* value,
                                           int32_t frac, uint8_t tone) {
  gtavi_detail_field* f = gtavi_detail_field_add(d, label, value);
  if (f) {
    f->frac = (int16_t)(frac < 0 ? 0 : (frac > 10000 ? 10000 : frac));
    f->tone = tone;
  }
  return f;
}
