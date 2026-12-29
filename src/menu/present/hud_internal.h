// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// What the presenter's files share: the layout of one frame (geom), the text builder (html_out),
// the overlays' plan, and the functions that one file defines and another calls. In the blob the
// presenter is one unit and these are static; a host test links the files, and there they are
// external.

#include "hud_present.h"

#include "hud_theme.h"
#include "menu/ui/menu_info.h"
#include "menu/ui/menu_metrics.h"

typedef struct {
  float k, w, h, x, y;
  float head_h, row_h, desc_h, foot_h;
  float head_x;  // extra header height for text above Medium (the title clears the breadcrumb)
  float list_top, desc_top, foot_top;
  float left, right;
  float ts;                       // text scale from the theme's body cap (text_size option)
  float label_x;                  // where labels start (indented when the page shows icons)
  float ry[GTAVI_HUD_TEXT_ROWS];  // each visible row's top and height (headings are shorter)
  float rh[GTAVI_HUD_TEXT_ROWS];
  float list_h;
  float h_ref;   // reference height (a full page): stable anchoring for the header
  float h_page;  // the same for this page's rows: what the overlays keep clear of (plan_overlays)
  // Slider tracks shared by the visible sliders (align_sliders): the value slot and track width,
  // 0 when each slider lays out alone.
  float sl_slot, sl_tw;
} geom;

typedef struct {
  char* b;
  int cap;
  int n;
} html_out;

typedef struct {
  float x0, y0, x1, y1;  // stage px; x1 <= x0 = none
} ovl_rect;
typedef struct {
  ovl_rect br, bl;       // the corner groups at their corners
  float br_dx, bl_dx;    // their slide while the menu is open (0 = in the corner)
  float br_ref, bl_ref;  // the slide a full page (h_ref) would need: notifications and the card
                         // keep clear of a group at its corner and there, whatever the page
  int br_hide, bl_hide;  // no room beside the menu either: hidden while it is open
  int card_left;         // the side the detail card opens on (draw_detail's choice)
  float card_w;          // its width; 0 = no side has room (or cards are off)
  float card_floor;      // the lowest the card may reach
  float toast_x, toast_y, toast_w;  // the top of the notification stack and its width
  float toast_th, toast_gap;        // one card's height and the gap between cards
  int toast_side;                   // the stack is in the card's column
} ovl_plan;

// --- Defined in one of the presenter's files, called from another ---
GTAVI_SHARED float sqrtf_approx(float v);
GTAVI_SHARED uint32_t rgb(const uint8_t c[4]);
GTAVI_SHARED double alpha(const uint8_t c[4]);
GTAVI_SHARED float clampf(float v, float lo, float hi);
__attribute__((noinline)) GTAVI_SHARED void g_fill(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   uint32_t c, double a);
__attribute__((noinline)) GTAVI_SHARED void g_end(gtavi_hud_presenter* p, const gtavi_sf_value* g);
__attribute__((noinline)) GTAVI_SHARED void g_rect(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   float x, float y, float w, float h);
__attribute__((noinline)) GTAVI_SHARED void g_rrect(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                    float x, float y, float w, float h, float r);
__attribute__((noinline)) GTAVI_SHARED void g_circle(gtavi_hud_presenter* p,
                                                     const gtavi_sf_value* g, float x, float y,
                                                     float r);
__attribute__((noinline)) GTAVI_SHARED void g_line(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   float t, uint32_t c, double a);
__attribute__((noinline)) GTAVI_SHARED void g_noline(gtavi_hud_presenter* p,
                                                     const gtavi_sf_value* g);
__attribute__((noinline)) GTAVI_SHARED void g_move(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                   float x, float y);
__attribute__((noinline)) GTAVI_SHARED void g_to(gtavi_hud_presenter* p, const gtavi_sf_value* g,
                                                 float x, float y);
__attribute__((noinline)) GTAVI_SHARED void g_clear(gtavi_hud_presenter* p,
                                                    const gtavi_sf_value* g);
GTAVI_SHARED void filled_rect(gtavi_hud_presenter* p, const gtavi_sf_value* g, const uint8_t c[4],
                              float x, float y, float w, float h);
GTAVI_SHARED void filled_rrect(gtavi_hud_presenter* p, const gtavi_sf_value* g, const uint8_t c[4],
                               double a, float x, float y, float w, float h, float r);
__attribute__((noinline)) GTAVI_SHARED void h_put(html_out* o, const char* s);
GTAVI_SHARED void h_hex(html_out* o, uint32_t c);
GTAVI_SHARED void h_num(html_out* o, int v);
GTAVI_SHARED const char* tr(const char* en);
GTAVI_SHARED void h_text(html_out* o, const char* s, int upper, const char* bold_face);
GTAVI_SHARED void h_open(html_out* o, const char* align, const char* face, float size,
                         const uint8_t c[4]);
GTAVI_SHARED void h_close(html_out* o);
GTAVI_SHARED void tf_set(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* html,
                         float x, float y, float w, float h);
GTAVI_SHARED void tf_line(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* text,
                          int upper, const char* align, const char* face, float size,
                          const uint8_t c[4], float x, float y, float w, float h);
GTAVI_SHARED int create_child(gtavi_hud_presenter* p, gtavi_sf_value* v, const char* cls,
                              const gtavi_sf_value* parent);
GTAVI_SHARED int create_shape_in(gtavi_hud_presenter* p, gtavi_sf_value* shape, gtavi_sf_value* gfx,
                                 gtavi_sf_value* parent);
GTAVI_SHARED int create_text_in(gtavi_hud_presenter* p, gtavi_sf_value* tf,
                                const gtavi_sf_value* parent);
GTAVI_SHARED void forget(gtavi_hud_presenter* p);
GTAVI_SHARED int build(gtavi_hud_presenter* p);
GTAVI_SHARED void compute_geom(const gtavi_hud_presenter* p, const gtavi_scene* s, geom* g);
GTAVI_SHARED void draw_back(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g);
GTAVI_SHARED void chevron(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float cx, float cy,
                          float s, int dir, float t, const uint8_t c[4], double a);
GTAVI_SHARED void glyph(gtavi_hud_presenter* p, const gtavi_sf_value* gx, int kind, float cx,
                        float cy, float d, const uint8_t c[4]);
GTAVI_SHARED void draw_icon(gtavi_hud_presenter* p, const gtavi_sf_value* gx, int id, float cx,
                            float cy, float size, const uint8_t c[4], double a);
GTAVI_SHARED int row_icon(const gtavi_scene* s, const gtavi_scene_row* r);
GTAVI_SHARED void chip(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float x, float y, float w,
                       float h, uint32_t rgb_value, int state, const uint8_t outline[4], float k);
GTAVI_SHARED uint32_t hue_rgb(int h);
GTAVI_SHARED uint32_t mix_rgb(uint32_t a, uint32_t b, int t256);
GTAVI_SHARED void lock_icon(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float cx, float cy,
                            float d, const uint8_t c[4], double a);
GTAVI_SHARED int str_chars(const char* s, int cap);
GTAVI_SHARED void align_sliders(const gtavi_scene* s, geom* g);
GTAVI_SHARED float cut_to_fit(gtavi_hud_presenter* p, const gtavi_sf_value* tf, const char* text,
                              const char* align, const char* face, float size, const uint8_t c[4],
                              float x, float y, float w, float used);
GTAVI_SHARED void marquee_animate(gtavi_hud_presenter* p, float dt);
GTAVI_SHARED float draw_control(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g, int j,
                                int keep_text);
GTAVI_SHARED void draw_selection(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g);
__attribute__((noinline)) GTAVI_SHARED uint32_t fnv(uint32_t h, const void* data, unsigned n);
GTAVI_SHARED void picture_publish(gtavi_hud_presenter* p, uint32_t ready, uint64_t key, float x,
                                  float y, float w, float h);
GTAVI_SHARED ovl_rect info_box(const gtavi_hud_presenter* p, const gtavi_menu_theme* t,
                               const geom* g, int n);
GTAVI_SHARED float column_floor_now(const gtavi_hud_presenter* p, const gtavi_menu_theme* t,
                                    const ovl_plan* o, float x0, float x1, float gap);
GTAVI_SHARED void plan_overlays(const gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g,
                                ovl_plan* o);
GTAVI_SHARED void draw_page(gtavi_hud_presenter* p, const gtavi_scene* s);
GTAVI_SHARED void draw_detail(gtavi_hud_presenter* p, const gtavi_scene* s, const geom* g);
GTAVI_SHARED void draw_toasts(gtavi_hud_presenter* p, const gtavi_scene* s);
GTAVI_SHARED void draw_overlay(gtavi_hud_presenter* p, const gtavi_scene* s);
GTAVI_SHARED void group_move(gtavi_hud_presenter* p, int bl, float to, int snap);
GTAVI_SHARED void draw_info(gtavi_hud_presenter* p, const gtavi_scene* s);
GTAVI_SHARED void sp_place(const gtavi_hud_presenter* p, const gtavi_scene* s, float k, float* cx,
                           float* cy, float* r);
GTAVI_SHARED void sp_needle(gtavi_hud_presenter* p, int force);
GTAVI_SHARED void sp_arc(gtavi_hud_presenter* p, int force);
GTAVI_SHARED void draw_speedo(gtavi_hud_presenter* p, const gtavi_scene* s);
GTAVI_SHARED void wheel_segment(gtavi_hud_presenter* p, const gtavi_sf_value* gx, float cx,
                                float cy, float ri, float ro, int a0, int a1);
GTAVI_SHARED void draw_wheel(gtavi_hud_presenter* p, const gtavi_scene* s);
