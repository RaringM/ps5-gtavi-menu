// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The native presenter: animation, the tick and the public entry points. It draws
// the scene in the game's HUD movie; its other parts are the hud_*.c files hud_internal.h names.

#include "hud_internal.h"

// ---------------------------------------------------------------- tick

static float approach(float cur, float target, float dt_ms, float tau_ms) {
  if (tau_ms <= 0) {
    return target;
  }
  const float a = dt_ms / tau_ms;
  return cur + (target - cur) * (a > 1 ? 1 : a);
}

// Every presenter tick: ease the needle toward the latest reading on the real-time UI clock (so
// Slow Motion does not slow it), ~120 ms with Motion Full, 60 ms Reduced, at once with Off.
static void speedo_animate(gtavi_hud_presenter* p, float dt) {
  if (!p->sp_shown || p->sp_state != GTAVI_SPEEDO_VALID || p->sp_value == p->sp_target) {
    return;
  }
  const int m = (uint32_t)p->cur.theme.motion <= 2u ? p->cur.theme.motion : 0;
  const float v = approach(p->sp_value, p->sp_target, dt,
                           m == 0   ? GTAVI_HUD_MS_NEEDLE
                           : m == 1 ? GTAVI_HUD_MS_NEEDLE_REDUCED
                                    : 0.0f);
  const float d = v - p->sp_target;
  p->sp_value = (d < 0.2f && d > -0.2f) ? p->sp_target : v;  // under a needle quantum
  sp_needle(p, 0);
  sp_arc(p, 0);
}

// Every presenter tick: slide a corner group toward its planned place beside (or back from) the
// open menu, ~80 ms with Motion Full (group_move already snapped it otherwise).
static void ovl_animate(gtavi_hud_presenter* p, float dt) {
  for (int bl = 0; bl < 2; ++bl) {
    const float now = bl ? p->bl_dx_now : p->br_dx_now, to = bl ? p->bl_dx_to : p->br_dx_to;
    if (now == to) {
      continue;
    }
    const float v = approach(now, to, dt, GTAVI_HUD_MS_CORNER_SLIDE);
    const float d = v - to;
    *(bl ? &p->bl_dx_now : &p->br_dx_now) = (d < 0.5f && d > -0.5f) ? to : v;
    group_move(p, bl, to, 0);
  }
}

void gtavi_hud_present_defaults(gtavi_hud_presenter* p) {
  volatile uint8_t* b = (volatile uint8_t*)p;
  for (unsigned i = 0; i < sizeof(*p); ++i) {
    b[i] = 0;
  }
  gtavi_hud_present_init(p);
}

void gtavi_hud_present_init(gtavi_hud_presenter* p) {
  p->stage_w = 3840.0f;
  p->stage_h = 2160.0f;
  // The game takes the face of a $fontN alias from its data, not from its program: $font30 is
  // condensed bold, $font12 regular, $font13 bold and $font18 digits. Avoid $font24, whose face
  // has only 55 of the 95 ASCII characters.
  gtavi_str_copy(p->font_head, GTAVI_HUD_FONT, "$font30");
  gtavi_str_copy(p->font_body, GTAVI_HUD_FONT, "$font12");
  gtavi_str_copy(p->font_bold, GTAVI_HUD_FONT, "$font13");
  gtavi_str_copy(p->font_digits, GTAVI_HUD_FONT, "$font18");
  forget(p);
}

static int present_tick(gtavi_hud_presenter* p, void* movie);

void gtavi_hud_present_suspend(gtavi_hud_presenter* p, int on) {
  if (!p || p->suspended == (on != 0)) {
    return;
  }
  p->suspended = on != 0;
  if (p->built && p->sf.movie && p->sf.movie == p->movie && gtavi_sf_is_object(&p->panel)) {
    gtavi_sf_set_bool(&p->sf, &p->panel, "visible", !p->suspended && p->visible);
    if (p->toast_shown) {
      gtavi_sf_set_bool(&p->sf, &p->t_box, "visible", !p->suspended);
    }
    if (p->ovl_shown) {
      gtavi_sf_set_bool(&p->sf, &p->o_box, "visible", !p->suspended);
    }
    if (p->info_shown) {
      gtavi_sf_set_bool(&p->sf, &p->i_box, "visible", !p->suspended);
    }
    if (p->sp_shown) {
      gtavi_sf_set_bool(&p->sf, &p->s_box, "visible", !p->suspended);
    }
    if (p->wheel_shown) {
      // A pause closes the wheel, but the worker does that on its first tick after the resume,
      // which can come after this presenter's: keep it hidden until the scene says closed.
      p->wheel_hold = p->suspended ? GTAVI_HUD_WHEEL_PAUSE_HOLD : p->wheel_hold;
      gtavi_sf_set_bool(&p->sf, &p->w_box, "visible", !p->suspended && !p->wheel_hold);
    }
  }
}

int gtavi_hud_present_tick(gtavi_hud_presenter* p, void* movie) {
  if (!p) {
    return 0;
  }
  p->ticks++;
  p->sf.movie = movie;
  const uint32_t calls0 = p->sf.calls;
  const uint32_t builds0 = p->builds;
  const int r = present_tick(p, movie);
  p->calls_last = p->sf.calls - calls0;
  if (p->builds == builds0 && p->calls_last > p->calls_max) {
    p->calls_max = p->calls_last;  // steady-state cost (the build is reported separately)
  }
  return r;
}

// Once, after the first page is drawn: whether each font can be used. A text field with text that
// measures zero width did not find the font behind its $font name (only $font30 is known to work).
// That style then takes a face that does, and the page is drawn again.
static void check_faces(gtavi_hud_presenter* p, const gtavi_scene* s) {
  p->font_checked = 1;
  for (int j = 0; j < s->row_count && j < GTAVI_HUD_TEXT_ROWS; ++j) {
    if (s->rows[j].kind == GTAVI_ITEM_SECTION || !s->rows[j].label[0]) {
      continue;
    }
    if (gtavi_sf_get_number(&p->sf, &p->t_label[j], "textWidth", 1.0) <= 0.0) {
      gtavi_str_copy(p->font_body, GTAVI_HUD_FONT, p->font_head);
      gtavi_str_copy(p->font_bold, GTAVI_HUD_FONT, p->font_head);
      p->font_fallbacks |= 1u;
    }
    break;
  }
  if (p->t_count.type && s->sel_total > 1 && s->theme.counter &&
      gtavi_sf_get_number(&p->sf, &p->t_count, "textWidth", 1.0) <= 0.0) {
    gtavi_str_copy(p->font_digits, GTAVI_HUD_FONT, p->font_body);
    p->font_fallbacks |= 2u;
  }
  if (p->font_fallbacks) {
    p->applied_gen = 0;  // re-apply the page with the fallback faces on the next tick
  }
}

static int present_tick(gtavi_hud_presenter* p, void* movie) {
  if (p->held && movie != p->movie) {
    gtavi_hud_present_release(p);  // our objects end with the old movie
    if (p->held) {
      return 0;
    }
  }
  if (__atomic_load_n(&p->release_request, __ATOMIC_ACQUIRE)) {
    if (p->held) {
      gtavi_hud_present_release(p);
    }
    return 0;
  }
  if (!movie || !p->scene) {
    return 0;
  }
  const uint32_t gen = gtavi_scene_read(p->scene, &p->next);
  if (!gen && !p->built) {
    return 0;
  }
  if (!p->built) {
    if (!p->next.open && !p->next.toast_count && !p->next.wheel_open && !p->next.overlay_on &&
        !p->next.info_count && p->next.speedo.state == GTAVI_SPEEDO_HIDDEN) {
      return 0;  // build lazily, on the first open (or the first notification)
    }
    p->movie = movie;
    if (!build(p)) {
      return 0;
    }
  }
  const uint32_t now = p->timer_ms ? *p->timer_ms : p->last_ms + 33u;
  float dt = p->last_ms ? (float)(uint32_t)(now - p->last_ms) : 0.0f;
  if (p->last_ms && now == p->last_ms) {
    dt = 16.0f;  // frozen clock (paused): one 60 Hz step, so a running fade still completes
  } else if (dt > GTAVI_HUD_MS_STEP_MAX) {
    // A long gap (pause, load) never jumps a fade (GTAVI_UI_STEP_MAX_MS, a test holds them equal).
    dt = GTAVI_HUD_MS_STEP_MAX;
  }
  p->last_ms = now;

  if (gen && gen != p->applied_gen) {
    const int was_open = p->cur.open != 0;
    // Keep cur intact until the page has compared its fields with the new snapshot.
    const gtavi_scene* s = &p->next;
    p->applied_gen = gen;
    if (s->open && was_open && p->visible &&
        (s->page_id != p->cur.page_id || s->depth != p->cur.depth)) {
      p->page_anim = 0.0f;  // a new page: transition its content in
      p->page_dir = s->depth < p->cur.depth ? -1 : 1;
    }
    if (s->open) {
      // Only when the menu's own part changed: a new speedometer or info reading republishes
      // the scene many times a second while the menu itself stays as it is.
      uint32_t key = fnv(2166136261u, &s->open,
                         (unsigned)(__builtin_offsetof(gtavi_scene, toast_count) -
                                    __builtin_offsetof(gtavi_scene, open)));
      _Static_assert(__builtin_offsetof(gtavi_scene, toast_count) ==
                         __builtin_offsetof(gtavi_scene, detail) + sizeof(s->detail),
                     "the menu's own part ends with the detail card");
      key = fnv(key, &s->theme, sizeof(s->theme));
      if (!p->menu_key || key != p->menu_key || s->language != p->cur.language) {
        draw_page(p, s);
        if (!p->font_checked) {
          check_faces(p, s);
        }
        p->menu_key = p->applied_gen == gen ? key : 0;  // a requested re-apply stays requested
      }
    } else {
      p->det_key = 0;                       // reopening must republish even an unchanged picture
      p->menu_key = 0;                       // the next open applies afresh
      picture_publish(p, 0, 0, 0, 0, 0, 0);  // closed: no card, so no picture frame (the worker
                                             // stops drawing on its next tick)
    }
    volatile const uint8_t* src = (volatile const uint8_t*)s;
    volatile uint8_t* dst = (volatile uint8_t*)&p->cur;
    for (unsigned i = 0; i < sizeof(p->cur); ++i) {
      dst[i] = src[i];
    }
    draw_toasts(p, &p->cur);
    draw_overlay(p, &p->cur);
    draw_info(p, &p->cur);
    draw_speedo(p, &p->cur);
    draw_wheel(p, &p->cur);
  } else if (p->wheel_hold > 0) {
    draw_wheel(p, &p->cur);  // run the post-pause hold down even while the scene is unchanged
  }
  speedo_animate(p, dt);
  ovl_animate(p, dt);
  marquee_animate(p, dt);

  // Quick Wheel fade-in (about 150 ms, out-cubic); one alpha write per frame while it runs.
  if (p->wheel_shown && p->wheel_anim < 1.0f) {
    const int m = (uint32_t)p->cur.theme.motion <= 2u ? p->cur.theme.motion : 0;
    p->wheel_anim =
        m >= 2 ? 1.0f : clampf(p->wheel_anim + dt / GTAVI_HUD_MS_WHEEL_OPEN, 0.0f, 1.0f);
    const float u = 1.0f - p->wheel_anim;
    gtavi_sf_set_number(&p->sf, &p->w_box, "alpha", 1.0f - u * u * u);
  }

  // Open/close and selection motion (time-based; first frame of an open starts at alpha 0).
  const int want = p->cur.open != 0;
  const float k = p->stage_h / 1080.0f;
  int force = 0;
  if (want && !p->visible) {
    p->visible = 1;
    p->sel_y = p->sel_target;
    force = 1;
    gtavi_sf_set_bool(&p->sf, &p->panel, "visible", 1);
  }
  if (p->visible) {
    const float dur = p->motion >= 2 ? 0.0f : (want ? GTAVI_HUD_MS_OPEN : GTAVI_HUD_MS_CLOSE);
    const float before = p->open_anim;
    p->open_anim = dur <= 0 ? (want ? 1.0f : 0.0f)
                            : clampf(p->open_anim + (want ? dt : -dt) / dur, 0.0f, 1.0f);
    if (force || p->open_anim != before) {
      const float u = 1.0f - p->open_anim;
      const float e = 1.0f - u * u * u;  // out-cubic
      gtavi_sf_set_number(&p->sf, &p->panel, "alpha", e);
      const float slide = p->motion ? 0.0f : (1.0f - e) * 40.0f * k;
      gtavi_sf_set_number(&p->sf, &p->panel, "x", p->panel_x + slide);
    }
    // Page change: the content slides in from the direction of travel and fades up (Full); fades
    // only (Reduced); appears at once (Off).
    if (p->page_anim < 1.0f) {
      p->page_anim =
          p->motion >= 2 ? 1.0f : clampf(p->page_anim + dt / GTAVI_HUD_MS_PAGE_IN, 0.0f, 1.0f);
      const float u = 1.0f - p->page_anim;
      const float e = 1.0f - u * u * u;
      gtavi_sf_set_number(&p->sf, &p->content, "alpha", 0.2f + 0.8f * e);
      gtavi_sf_set_number(&p->sf, &p->content, "x",
                          p->motion == 0 ? (1.0f - e) * p->page_dir * 32.0f * k : 0.0f);
    }
    // The selection glides between rows (Full); jumps (Reduced, Off).
    const float sy =
        approach(p->sel_y, p->sel_target, dt, p->motion == 0 ? GTAVI_HUD_MS_SELECTION : 0.0f);
    const float d = sy - p->sel_target;
    const float ny = (d < 0.25f && d > -0.25f) ? p->sel_target : sy;
    if (force || ny != p->sel_y) {
      p->sel_y = ny;
      gtavi_sf_set_number(&p->sf, &p->g_sel, "y", p->sel_y);
    }
    if (!want && p->open_anim <= 0) {
      p->visible = 0;
      gtavi_sf_set_bool(&p->sf, &p->panel, "visible", 0);
    }
  }
  return p->visible;
}
