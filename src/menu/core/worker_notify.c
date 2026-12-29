// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The tip shown once after loading, and the toasts that report results.

#include "menu/core/worker_internal.h"
#include "menu_version.h"

// The tip's text. The game's text formatter replaces ~INPUT_<name>~ when it draws; both names occur
// in the game's own texts (SCRIPT_RB in a tip, FRONTEND_LEFT in every cheat sequence). The numeric
// form shows the physical buttons (36 = R1, 6 = D-pad Left). An unknown token most likely draws
// nothing, so a plain text without tokens is the fallback; it stays one sentence.
//
// The strings are in the blob's read-only data, which the loader places in readable memory. The
// game's code pages are execute-only, so the text could not be read there.
//
// The tip is short enough to read before it goes: the menu's name in bold (~h~ toggles bold, ~n~ is
// a new line), the build's label (menu_version.h), then the two chords, R1 first, each on its own
// line, because the help box would wrap in the middle of the second.
#define GTAVI_TIP_READY "~h~" GTAVI_MENU_NAME "~h~~n~" GTAVI_BUILD_LABEL "~n~"
#define GTAVI_TIP_PLAIN GTAVI_MENU_NAME " " GTAVI_BUILD_LABEL ". "
static const char* const k_tip_text[GTAVI_TIP_STYLE_COUNT] = {
    GTAVI_TIP_READY
    "Menu: hold ~INPUT_SCRIPT_RB~ then ~INPUT_FRONTEND_LEFT~~n~"
    "Quick Wheel: hold ~INPUT_SCRIPT_RB~ then ~INPUT_FRONTEND_RIGHT~",
    GTAVI_TIP_READY
    "Menu: hold ~INPUT_36~ then ~INPUT_6~~n~"
    "Quick Wheel: hold ~INPUT_36~ then ~INPUT_7~",
    GTAVI_TIP_PLAIN "Menu: hold R1, then press Left. Quick Wheel: hold R1, then press Right",
};

void gtavi_feature_tip_style(int row, int32_t value, void* user) {
  (void)row;
  if (user && value >= 0 && value < GTAVI_TIP_STYLE_COUNT) {
    ((gtavi_worker_mem*)user)->tip_style = value;
  }
}

void gtavi_feature_show_tip(int row, int32_t value, void* user) {
  (void)row;
  (void)value;
  if (user) {
    gtavi_worker_mem* m = (gtavi_worker_mem*)user;
    m->tip_state = 0;  // shown again as soon as the menu is closed and the gates hold
    m->tip_replays++;
  }
}

GTAVI_SHARED uint32_t gtavi_tip_delay(const gtavi_worker_mem* m) {
  return m->tip_delay_ticks ? m->tip_delay_ticks : 300u;
}

// Shows the "menu loaded" tip once, when the game can take it: enough ticks since loading, and the
// HUD ready (the help function dereferences the HUD object and the help history without null
// checks). tip_state is set before the call, so the call is never made twice.
GTAVI_SHARED void gtavi_worker_tip(gtavi_worker_mem* m) {
  if (m->tip_state || !m->help_text_fn) {
    return;
  }
  if ((m->tip_shown_count == 0 && m->tick_count < gtavi_tip_delay(m)) || m->core.state.open) {
    return;
  }
  if (!gtavi_game_ready(m)) {
    return;
  }
  const uint64_t hud = *(const volatile uint64_t*)(uintptr_t)m->hud_object_ptr;
  const int32_t style =
      (m->tip_style >= 0 && m->tip_style < GTAVI_TIP_STYLE_COUNT) ? m->tip_style : 0;
  const char* prefix = style == GTAVI_TIP_STYLE_PLAIN ? GTAVI_TIP_PLAIN : GTAVI_TIP_READY;
  const size_t prefix_len =
      style == GTAVI_TIP_STYLE_PLAIN ? sizeof(GTAVI_TIP_PLAIN) - 1u : sizeof(GTAVI_TIP_READY) - 1u;
  static char s_tip[192];
  gtavi_writer w;
  gtavi_writer_init(&w, s_tip, (int)sizeof(s_tip));
  gtavi_put(&w, prefix);
  gtavi_put_tr(&w, k_tip_text[style] + prefix_len);
  m->tip_state = 1;
  m->tip_shown_count++;
  gtavi_game_help_text(m->help_text_fn, hud, s_tip);
}

// Row outcomes for one-shot actions (UI feedback audit). A finished outcome shows while recent.
GTAVI_SHARED void gtavi_op_set(gtavi_op_state* out, int32_t status, const char* text) {
  out->status = status;
  out->progress = -1;
  out->text = text;
}

// --- Result toasts (menu_toast.h) ---
// SUCCESS only on a real result, ERROR on a refusal or a timeout, WARN when nothing could be done.
// A state (a queued heal) belongs on the row. What the row already explains (no waypoint, on foot)
// is not repeated in a toast, but a refusal after the row allowed the press is told (the waypoint
// went in between).
GTAVI_SHARED __attribute__((noinline)) void gtavi_worker_toast(gtavi_worker_mem* m, int kind,
                                                               const char* text) {
  gtavi_menu_core_toast(&m->core, kind, text);
}

GTAVI_SHARED __attribute__((noinline)) void gtavi_worker_toast_formatted_flags(gtavi_worker_mem* m,
                                                                               int kind,
                                                                               const char* text,
                                                                               uint8_t flags) {
  gtavi_toast_push_formatted_flags(&m->core.toasts, m->core.now_ms, kind, text, flags);
}

GTAVI_SHARED void gtavi_worker_toast_formatted(gtavi_worker_mem* m, int kind, const char* text) {
  gtavi_worker_toast_formatted_flags(m, kind, text, 0);
}

GTAVI_SHARED void gtavi_op_clear(gtavi_op_state* out) {
  out->status = GTAVI_STATUS_NONE;
  out->progress = -1;
  out->text = 0;
  out->count = 0;
  out->total = 0;
}
