// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Accented Latin letters as plain ones. The menu and the daemon use the same table, for text typed
// on the console's keyboard and for what Search compares.

#include <stdint.h>

// A letter of Latin-1 Supplement or Latin Extended-A as its plain ASCII letter in the same case;
// 0 = not one. Always one letter for one, so a text never grows: "ß" is s, "æ" a, "œ" o.
static inline char gtavi_plain_latin(uint32_t cp) {
  static const char k_plain[] =
      "AAAAAAACEEEEIIIIDNOOOOO?OUUUUYTs"  // U+00C0..U+00DF (? = the multiplication sign)
      "aaaaaaaceeeeiiiidnooooo?ouuuuyty"  // U+00E0..U+00FF (? = the division sign)
      "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIiIiJjKkk"
      "LlLlLlLlLlNnNnNnnNnOoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUu"
      "WwYyYZzZzZzs";  // U+0100..U+017F
  _Static_assert(sizeof(k_plain) == 0x180 - 0xc0 + 1, "one letter per code point");
  if (cp < 0xc0u || cp >= 0x180u || k_plain[cp - 0xc0u] == '?') {
    return 0;
  }
  return k_plain[cp - 0xc0u];
}
