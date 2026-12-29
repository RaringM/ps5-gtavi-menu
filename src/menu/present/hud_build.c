// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Building and releasing the presenter's movie clips.

#include "hud_internal.h"

// ---------------------------------------------------------------- build / release

GTAVI_SHARED int create_child(gtavi_hud_presenter* p, gtavi_sf_value* v, const char* cls,
                              const gtavi_sf_value* parent) {
  if (!gtavi_sf_create(&p->sf, v, cls, 0, 0)) {
    return 0;
  }
  return gtavi_sf_add_child(&p->sf, parent, v);
}
GTAVI_SHARED int create_shape_in(gtavi_hud_presenter* p, gtavi_sf_value* shape, gtavi_sf_value* gfx,
                                 gtavi_sf_value* parent) {
  return create_child(p, shape, "flash.display.Shape", parent) &&
         gtavi_sf_get(&p->sf, shape, "graphics", gfx);
}
static int create_shape(gtavi_hud_presenter* p, gtavi_sf_value* shape, gtavi_sf_value* gfx) {
  return create_shape_in(p, shape, gfx, &p->content);
}
GTAVI_SHARED int create_text_in(gtavi_hud_presenter* p, gtavi_sf_value* tf,
                                const gtavi_sf_value* parent) {
  if (!create_child(p, tf, "flash.text.TextField", parent)) {
    return 0;
  }
  gtavi_sf_set_bool(&p->sf, tf, "embedFonts", 1);
  gtavi_sf_set_bool(&p->sf, tf, "selectable", 0);
  return 1;
}
__attribute__((noinline)) static int create_text(gtavi_hud_presenter* p, gtavi_sf_value* tf) {
  return create_text_in(p, tf, &p->content);
}

// Every engine handle the presenter holds, root first (released in reverse: children, then the
// panel, then root).
static int handles(gtavi_hud_presenter* p, gtavi_sf_value** out) {
  gtavi_sf_value* fixed[] = {&p->root,    &p->space,      &p->panel,   &p->content,
                             &p->g_back,  &p->g_back_gfx, &p->g_rows,  &p->g_rows_gfx,
                             &p->g_sel,   &p->g_sel_gfx,  &p->g_hint,  &p->g_hint_gfx,
                             &p->t_crumb, &p->t_title,    &p->t_count, &p->t_desc};
  int n = 0;
  for (unsigned i = 0; i < sizeof(fixed) / sizeof(fixed[0]); ++i) {
    out[n++] = fixed[i];
  }
  for (int i = 0; i < GTAVI_HUD_TEXT_ROWS; ++i) {
    out[n++] = &p->t_label[i];
    out[n++] = &p->t_value[i];
    out[n++] = &p->t_aux[i];
  }
  for (int i = 0; i < GTAVI_SCENE_HINTS; ++i) {
    out[n++] = &p->t_hint[i];
  }
  out[n++] = &p->t_btn[0];
  out[n++] = &p->t_btn[1];
  gtavi_sf_value* det[] = {&p->d_panel, &p->g_det,   &p->g_det_gfx, &p->t_dtitle,
                           &p->t_dsub,  &p->t_dbody, &p->t_dpic};
  for (unsigned i = 0; i < sizeof(det) / sizeof(det[0]); ++i) {
    out[n++] = det[i];
  }
  for (int i = 0; i < GTAVI_DETAIL_FIELDS; ++i) {
    out[n++] = &p->t_dlab[i];
    out[n++] = &p->t_dval[i];
  }
  out[n++] = &p->t_box;
  out[n++] = &p->g_toast;
  out[n++] = &p->g_toast_gfx;
  for (int i = 0; i < GTAVI_TOASTS; ++i) {
    out[n++] = &p->t_toast[i];
  }
  out[n++] = &p->w_box;
  out[n++] = &p->g_wheel;
  out[n++] = &p->g_wheel_gfx;
  for (int i = 0; i < GTAVI_WHEEL_SLOTS; ++i) {
    out[n++] = &p->t_wslot[i];
  }
  out[n++] = &p->t_wtitle;
  out[n++] = &p->t_wdesc;
  for (int i = 0; i < GTAVI_SCENE_HINTS; ++i) {
    out[n++] = &p->t_whint[i];
  }
  out[n++] = &p->o_box;
  out[n++] = &p->g_ovl;
  out[n++] = &p->g_ovl_gfx;
  out[n++] = &p->t_ovl;
  for (int i = 0; i < GTAVI_OVERLAY_HINTS; ++i) {
    out[n++] = &p->t_ovl_hint[i];
  }
  out[n++] = &p->i_box;
  out[n++] = &p->g_info;
  out[n++] = &p->g_info_gfx;
  for (int i = 0; i < GTAVI_INFO_LINES; ++i) {
    out[n++] = &p->t_info[i];
  }
  gtavi_sf_value* sp[] = {&p->s_box,        &p->g_dial, &p->g_dial_gfx, &p->g_needle,
                          &p->g_needle_gfx, &p->g_hub,  &p->g_hub_gfx,  &p->t_sval,
                          &p->t_sunit,      &p->g_arc,  &p->g_arc_gfx};
  for (unsigned i = 0; i < sizeof(sp) / sizeof(sp[0]); ++i) {
    out[n++] = sp[i];
  }
  for (int i = 0; i < GTAVI_HUD_SPEEDO_NUMERALS; ++i) {
    out[n++] = &p->t_snum[i];
  }
  return n;
}
#define HUD_HANDLES                                                                         \
  (18 + 3 * GTAVI_HUD_TEXT_ROWS + GTAVI_SCENE_HINTS + 7 + 2 * GTAVI_DETAIL_FIELDS + 3 +     \
   GTAVI_TOASTS + 5 + GTAVI_WHEEL_SLOTS + GTAVI_SCENE_HINTS + 4 + GTAVI_OVERLAY_HINTS + 3 + \
   GTAVI_INFO_LINES + 11 + GTAVI_HUD_SPEEDO_NUMERALS)  // the speedometer's 11 (two for the arc)

static void reset_state(gtavi_hud_presenter* p) {
  picture_publish(p, 0, 0, 0, 0, 0, 0);  // no card: the worker must stop drawing into it now
  p->built = 0;
  p->applied_gen = 0;
  p->visible = 0;
  p->open_anim = 0;
  p->page_anim = 1.0f;  // no page transition on the first open
  p->det_built = 0;
  p->det_shown = 0;
  p->det_fields = 0;
  p->det_key = 0;
  p->toast_built = 0;
  p->toast_shown = 0;
  p->toast_key = 0;
  p->ovl_built = 0;
  p->ovl_shown = 0;
  p->ovl_key = 0;
  p->info_built = 0;
  p->info_shown = 0;
  p->info_key = 0;
  p->sp_built = 0;
  p->sp_shown = 0;
  p->sp_key = 0;
  p->sp_digits = 0;
  p->sp_state = GTAVI_SPEEDO_HIDDEN;
  p->sp_angle_q = INT32_MIN;
  p->sp_arc_q = INT32_MIN;
  p->menu_key = 0;
  p->wheel_built = 0;
  p->wheel_shown = 0;
  p->wheel_hold = 0;
  p->wheel_key = 0;
}

// Drop every handle WITHOUT calling the engine: only correct when none is managed any more. The
// movie's list runs through them, and the engine follows it when it ends the movie.
GTAVI_SHARED void forget(gtavi_hud_presenter* p) {
  gtavi_sf_value* all[HUD_HANDLES];
  const int n = handles(p, all);
  for (int i = 0; i < n; ++i) {
    gtavi_sf_empty(all[i]);
  }
  reset_state(p);
}

// Release one handle; with verify_unlink, confirm its list neighbours (node {next +0, prev +8},
// recorded before the release) no longer point at it afterwards.
static int hp_rel(gtavi_hud_presenter* p, gtavi_sf_value* v) {
  if (!gtavi_sf_is_managed(v)) {
    gtavi_sf_empty(v);
    return 1;
  }
  const uint64_t self = (uint64_t)(uintptr_t)v;
  const uint64_t next = v->head0;
  const uint64_t prev = v->head1;
  if (!gtavi_sf_release(&p->sf, v)) {
    return 0;
  }
  if (p->verify_unlink && next && prev && next != ~(uint64_t)0 && prev != ~(uint64_t)0) {
    p->unlink_checked++;
    if (*(const volatile uint64_t*)(uintptr_t)(next + 8) != self &&
        *(const volatile uint64_t*)(uintptr_t)prev != self) {
      p->unlink_ok++;
    }
  }
  return 1;
}

// Whether any handle is still in its movie's list. The engine takes them out as it ends the movie,
// and writes the type last.
static int any_managed(gtavi_hud_presenter* p) {
  gtavi_sf_value* all[HUD_HANDLES];
  int n = handles(p, all);
  while (n > 0 && !gtavi_sf_is_managed(all[n - 1])) {
    --n;
  }
  return n;
}

void gtavi_hud_present_release(gtavi_hud_presenter* p) {
  if (!p) {
    return;
  }
  // A build holds the movie from its first lookup, even if it fails before finishing the panel.
  const int alive = p->held && p->movie && p->sf.movie == p->movie;
  if (alive) {
    if (gtavi_sf_is_object(&p->space)) {
      gtavi_sf_remove_child(&p->sf, &p->root, &p->space);  // takes the whole menu out at once
    }
    // Release every handle (drop the reference, unlink it from the movie's list) while the movie
    // is alive and we are inside its acquire window (S0 M2). Children first, root last.
    gtavi_sf_value* all[HUD_HANDLES];
    const int n = handles(p, all);
    for (int i = n - 1; i >= 0; --i) {
      if (!hp_rel(p, all[i])) {
        p->release_failures++;
      }
    }
  } else if (any_managed(p)) {
    return;  // another movie's handles: still held until the engine has emptied them
  }
  forget(p);
  p->releases++;
  __atomic_store_n(&p->held, 0, __ATOMIC_RELEASE);
}

__attribute__((noinline)) static double hp_num(gtavi_hud_presenter* p, const gtavi_sf_value* o,
                                               const char* name, int* ok) {
  const double v = gtavi_sf_get_number(&p->sf, o, name, -1e30);
  if (v <= -1e29) {
    *ok = 0;
    return 0;
  }
  return v;
}

// Measures the stage and the root transform on the running game. Returns the transform from stage
// to root in rx/ry/sx/sy, or the identity when it cannot be read.
static void measure(gtavi_hud_presenter* p, double* rx, double* ry, double* sx, double* sy) {
  *rx = *ry = 0;
  *sx = *sy = 1;
  p->measured = 0;
  gtavi_sf_value stage;
  gtavi_sf_empty(&stage);
  if (gtavi_sf_get(&p->sf, &p->root, "stage", &stage) && gtavi_sf_is_object(&stage)) {
    int ok = 1;
    const double w = hp_num(p, &stage, "stageWidth", &ok);
    const double h = hp_num(p, &stage, "stageHeight", &ok);
    if (ok && w > 0 && h > 0) {
      p->stage_w = (float)w;
      p->stage_h = (float)h;
      p->measured |= 1;
    }
  }
  hp_rel(p, &stage);  // a managed temporary: released before this frame returns (S0 M6)
  int ok = 1;
  const double x = hp_num(p, &p->root, "x", &ok);
  const double y = hp_num(p, &p->root, "y", &ok);
  const double a = hp_num(p, &p->root, "scaleX", &ok);
  const double b = hp_num(p, &p->root, "scaleY", &ok);
  if (ok) {
    p->measured |= 2;
    p->root_x100 = (int32_t)(x * 100);
    p->root_y100 = (int32_t)(y * 100);
    p->root_sx100 = (int32_t)(a * 100);
    p->root_sy100 = (int32_t)(b * 100);
    if (a > 0.01 && b > 0.01) {
      *rx = x;
      *ry = y;
      *sx = a;
      *sy = b;
    }
  }
}

GTAVI_SHARED int build(gtavi_hud_presenter* p) {
  forget(p);
  const uint32_t calls0 = p->sf.calls;
  // Reserve before the first engine call. Either the worker sees held or we see its request.
  __atomic_store_n(&p->held, 1, __ATOMIC_SEQ_CST);
  if (__atomic_load_n(&p->release_request, __ATOMIC_SEQ_CST) ||
      !gtavi_sf_find(&p->sf, &p->root, "root")) {
    gtavi_hud_present_release(p);  // even a rejected root can be a managed value
    return 0;
  }
  double rx, ry, sx, sy;
  measure(p, &rx, &ry, &sx, &sy);
  // One container in stage pixels: it undoes the root transform, so everything below is drawn in
  // the measured stage's coordinates whatever the HUD root's scale or offset.
  if (!create_child(p, &p->space, "flash.display.Sprite", &p->root)) {
    gtavi_hud_present_release(p);
    return 0;
  }
  if (sx != 1 || sy != 1 || rx != 0 || ry != 0) {
    gtavi_sf_set_number(&p->sf, &p->space, "scaleX", 1.0 / sx);
    gtavi_sf_set_number(&p->sf, &p->space, "scaleY", 1.0 / sy);
    gtavi_sf_set_number(&p->sf, &p->space, "x", -rx / sx);
    gtavi_sf_set_number(&p->sf, &p->space, "y", -ry / sy);
  }
  if (!create_child(p, &p->panel, "flash.display.Sprite", &p->space)) {
    gtavi_hud_present_release(p);
    return 0;
  }
  gtavi_sf_set_bool(&p->sf, &p->panel, "visible", 0);
  // Paint order: surface, selection, row chrome (the controls lie on top of the selection), text,
  // glyphs. The background belongs to the panel. Everything else sits in `content`, which a page
  // change slides and fades while the panel stays where it is.
  int ok = create_shape_in(p, &p->g_back, &p->g_back_gfx, &p->panel) &&
           create_child(p, &p->content, "flash.display.Sprite", &p->panel) &&
           create_shape(p, &p->g_sel, &p->g_sel_gfx) && create_shape(p, &p->g_rows, &p->g_rows_gfx);
  ok = ok && create_text(p, &p->t_crumb) && create_text(p, &p->t_title) &&
       create_text(p, &p->t_count) && create_text(p, &p->t_desc);
  for (int i = 0; ok && i < GTAVI_HUD_TEXT_ROWS; ++i) {
    ok = create_text(p, &p->t_label[i]) && create_text(p, &p->t_value[i]) &&
         create_text(p, &p->t_aux[i]);
  }
  for (int i = 0; ok && i < GTAVI_SCENE_HINTS; ++i) {
    ok = create_text(p, &p->t_hint[i]);
  }
  ok = ok && create_text(p, &p->t_btn[0]) && create_text(p, &p->t_btn[1]);
  ok = ok && create_shape(p, &p->g_hint, &p->g_hint_gfx);
  if (!ok) {
    gtavi_hud_present_release(p);  // never leave a half-built panel in the movie
    return 0;
  }
  gtavi_sf_set_bool(&p->sf, &p->t_desc, "wordWrap", 1);
  gtavi_sf_set_bool(&p->sf, &p->t_desc, "multiline", 1);
  p->built = 1;
  p->builds++;
  p->calls_build = p->sf.calls - calls0;
  return 1;
}
