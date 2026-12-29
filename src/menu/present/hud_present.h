// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "hud_theme.h"
#include "menu/ui/menu_scene.h"
#include "sf_api.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The presenter: draws the menu's scene (menu_scene.h) with objects inside the game's own HUD
// movie. So the menu gets the game's fonts, smooth vector shapes and blending.
//
// Everything is under ONE panel object added to the movie's root. Removing the menu is one
// removeChild, the fade and slide on opening are two properties of the panel, and nothing of ours
// mixes with the game's own HUD. Objects are created once and changed only when the scene's
// generation changes. The animations (opening, closing, the gliding selection) follow the game's
// timer.
//
// gtavi_hud_present_tick runs on whatever thread uses the HUD's movie (hud_hook.h). It reads the
// worker's scene through the seqlock and never touches the menu's state. When `release_request` is
// set, the hook removes the panel, or waits until the old movie has unlinked its values. The
// release is confirmed only when `held` clears.

#define GTAVI_HUD_TEXT_ROWS GTAVI_SCENE_ROWS
#define GTAVI_HUD_FONT 24
#define GTAVI_HUD_SPEEDO_NUMERALS 7  // most numerals on a speedometer range (menu_info.h)

// Where the card wants its picture (menu_detail.h GTAVI_PICTURE_READY). The presenter's tick writes
// it, and the worker reads it on the game thread to draw the texture; like the scene it is guarded
// by seq (odd while written). Stage coordinates (stage_w x stage_h, before the HUD's root
// transform). `ready` 0 = draw nothing: no card, no picture, not loaded yet, or the card is hidden.
typedef struct {
  volatile uint32_t seq;
  uint32_t ready;
  uint64_t key;
  float x, y, w, h;
} gtavi_hud_picture;

typedef struct {
  // --- Configuration (set before the first tick). ---
  gtavi_sf sf;                        // engine entry points (movie is set per tick)
  const gtavi_scene* scene;           // the worker's published scene
  const volatile uint32_t* timer_ms;  // animation clock in ms: the worker's real-time UI clock
                                      // (hud_hook ui_ms_addr; NULL: assume 33 ms per tick)
  float stage_w;                      // stage size: measured at build (root.stage), else this
  float stage_h;
  char font_head[GTAVI_HUD_FONT];  // htmlText face aliases ($fontN; see the defaults)
  char font_body[GTAVI_HUD_FONT];
  char font_bold[GTAVI_HUD_FONT];    // *bold* runs in descriptions
  char font_digits[GTAVI_HUD_FONT];  // counter (digits-only face)
  int32_t motion;                    // 0 full, 1 reduced (fades only), 2 off
  int32_t verify_unlink;             // 1 = check each release unlinked the value (S0 list)

  // --- Requests from the worker (another thread; plain words, single writer). ---
  volatile int32_t release_request;  // nonzero: tear down on the next tick

  // --- State (presenter thread only). ---
  volatile int32_t held;  // building or holding handles (feeds the worker's held_mask)
  void* movie;            // movie the objects were built in
  int32_t built;
  uint32_t applied_gen;
  uint32_t last_ms;
  int32_t visible;    // panel currently shown (or fading out)
  int32_t suspended;  // hidden while the game is paused (gtavi_hud_present_suspend)
  float page_anim;    // 0 .. 1 page-change transition (content only; the panel stays put)
  int32_t page_dir;   // +1 deeper / next page, -1 back
  float open_anim;    // 0 closed .. 1 open
  float sel_y;        // selection shape y (animated)
  float sel_target;
  float panel_x;  // resting x of the panel
  float panel_y;
  gtavi_scene cur;       // last applied scene
  gtavi_hud_tokens tok;  // derived colours for the applied scene's theme
  gtavi_scene next;      // read buffer

  // Handles.
  gtavi_sf_value root;
  gtavi_sf_value space;  // stage-space container under root (inverse of the root transform)
  gtavi_sf_value panel;
  gtavi_sf_value content;  // everything above the background: slides and fades on a page change
  gtavi_sf_value g_back, g_back_gfx;  // surface, header band, keyline, sunken zone
  gtavi_sf_value g_rows, g_rows_gfx;  // separators, section rules, row controls
  gtavi_sf_value g_sel, g_sel_gfx;    // selection (moved by y)
  gtavi_sf_value g_hint, g_hint_gfx;  // hint glyphs, scrollbar
  gtavi_sf_value t_crumb, t_title, t_count, t_desc;
  gtavi_sf_value t_label[GTAVI_HUD_TEXT_ROWS];
  gtavi_sf_value t_value[GTAVI_HUD_TEXT_ROWS];
  gtavi_sf_value t_aux[GTAVI_HUD_TEXT_ROWS];  // option counters and status tags
  gtavi_sf_value t_hint[GTAVI_SCENE_HINTS];
  gtavi_sf_value t_btn[2];  // confirmation buttons: Cancel, then yes
  // Detail card (menu_detail.h): a child of the panel beside the menu, outside `content` (page
  // slides do not move it), built on first use so menus without cards pay nothing for it.
  gtavi_sf_value d_panel;
  gtavi_sf_value g_det, g_det_gfx;
  gtavi_sf_value t_dtitle, t_dsub, t_dbody, t_dpic;
  gtavi_sf_value t_dlab[GTAVI_DETAIL_FIELDS];
  gtavi_sf_value t_dval[GTAVI_DETAIL_FIELDS];
  int32_t det_built;
  int32_t det_shown;
  float det_x0, det_y0, det_x1, det_y1;
  // Notifications that could only go under a tall card, over a corner group's place (the group
  // yields while they show): their box (stage px).
  int32_t toast_over;
  float tov_x0, tov_y0, tov_x1, tov_y1;  // the card as last placed (stage px): a corner group
                                         // it still covers hides while it shows
  int32_t det_fields;                    // fields drawn last time (only those are cleared)
  // > 0: the picture's height for this layout pass (a card too tall for its column).
  float det_pic_cap;
  uint32_t det_key;           // hash of the card content and placement last drawn (skip if equal)
  uint32_t calls_detail;      // engine calls of the latest card draw (telemetry)
  gtavi_hud_picture picture;  // the card's READY picture frame, for the worker to draw into
  // Notifications (menu_toast.h): their own Sprite under the stage container, so they show while
  // the menu is closed; built on first use.
  gtavi_sf_value t_box;
  gtavi_sf_value g_toast, g_toast_gfx;
  gtavi_sf_value t_toast[GTAVI_TOASTS];
  int32_t toast_built;
  int32_t toast_shown;
  uint32_t toast_key;
  // Quick Wheel: its own Sprite at the stage centre, built on first use.
  gtavi_sf_value w_box;
  gtavi_sf_value g_wheel, g_wheel_gfx;
  gtavi_sf_value t_wslot[GTAVI_WHEEL_SLOTS];
  gtavi_sf_value t_wtitle, t_wdesc;
  gtavi_sf_value t_whint[GTAVI_SCENE_HINTS];
  // The gameplay hint (menu_overlay.h: No-clip's controls): its own Sprite under the stage
  // container, shown whether or not the menu is open, hidden while paused.
  gtavi_sf_value o_box, g_ovl, g_ovl_gfx, t_ovl;
  gtavi_sf_value t_ovl_hint[GTAVI_OVERLAY_HINTS];
  int32_t ovl_built;
  int32_t ovl_shown;
  uint32_t ovl_key;
  // The info readout (menu_info.h): a corner panel of up to 3 lines, shown whether or not the menu
  // is open, hidden while paused.
  gtavi_sf_value i_box, g_info, g_info_gfx;
  gtavi_sf_value t_info[GTAVI_INFO_LINES];
  int32_t info_built;
  int32_t info_shown;
  uint32_t info_key;
  // The corner groups' slide beside the open menu (plan_overlays): the bottom-right group (the
  // readout and the gauge) and the bottom-left one (empty since the gauge left it), now and planned.
  float br_dx_now, br_dx_to, bl_dx_now, bl_dx_to;
  // The selected row's value as the scene gave it, when its row showed it cut with an ellipsis
  // (the description then leads with the whole value); cut_sel 0 = nothing cut this frame.
  char cut_value[GTAVI_SCENE_VALUE];
  uint8_t cut_sel;
  // The same for the selected row's label (cut_lsel 1: its row shows it cut).
  char cut_label[GTAVI_SCENE_LABEL];
  uint8_t cut_lsel;
  // A value too long for its row (Motion Full): the selected row shows it whole in its own field,
  // scrolled with scrollH after a pause. mq_j = text slot (-1 none), mq_range = px to scroll, mq_t
  // = ms into the cycle, mq_x = the scrollH last set. mq_id and cut_value tell that it is still the
  // same value after a redraw, so the scrolling goes on.
  int8_t mq_j, mq_last;
  uint16_t mq_id;
  float mq_range, mq_t, mq_x;
  // The speedometer (menu_info.h): a dial in a bottom corner, with the menu open or closed; hidden
  // while the open menu covers it and while paused. Dial, numerals and unit are redrawn only when
  // their key changes, the digits when they change, and the needle (a shape of its own under the
  // hub) when its angle moves by a quarter degree.
  gtavi_sf_value s_box, g_dial, g_dial_gfx, g_needle, g_needle_gfx, g_hub, g_hub_gfx;
  gtavi_sf_value g_arc, g_arc_gfx;  // the lit arc along the track, under the needle
  gtavi_sf_value t_snum[GTAVI_HUD_SPEEDO_NUMERALS];
  gtavi_sf_value t_sval, t_sunit;
  int32_t sp_built;
  int32_t sp_shown;
  uint32_t sp_key;           // dial: theme, size, placement and range last drawn
  uint32_t sp_digits;        // hash of the digits last written
  uint32_t sp_vehicle;       // gtavi_speedo_reading.vehicle the needle follows
  uint32_t sp_state;         // reading state last applied (HIDDEN while not shown)
  int32_t sp_max;            // dial full scale (display units)
  int32_t sp_angle_q;        // needle angle drawn, in quarter degrees (INT32_MIN = none)
  int32_t sp_arc_q;          // lit arc drawn, in 2-degree steps (INT32_MIN = none)
  float sp_value;            // needle position (display units, eased in real time)
  float sp_target;           // the reading (display units)
  float sp_cx, sp_cy, sp_r;  // dial centre and radius (stage px)
  int32_t wheel_built;
  int32_t wheel_shown;
  uint32_t wheel_key;
  int32_t wheel_hold;
  float wheel_anim;  // 0..1 fade-in after the wheel appears (Motion: Full/Reduced fade, Off none)
                     // // ticks the wheel stays hidden after a pause (until the scene says closed)

  // Telemetry.
  uint32_t ticks;
  uint32_t builds;
  uint32_t updates;
  uint32_t releases;
  uint32_t release_failures;  // handles that could not be released (no fn_release/movie)

  // Measured at run time.
  int32_t measured;   // bit 0 stage size read, bit 1 root transform read
  int32_t root_x100;  // root x, y, scaleX, scaleY (x100) as read at build
  int32_t root_y100;
  int32_t root_sx100;
  int32_t root_sy100;
  uint32_t calls_build;     // engine calls spent building the panel
  uint32_t calls_last;      // engine calls in the latest tick
  uint32_t calls_max;       // most engine calls in one tick (after the build)
  uint32_t unlink_checked;  // releases whose list neighbours were checked
  uint32_t unlink_ok;       // ... and no longer pointed at the value
  int32_t font_checked;     // the one-time face check ran
  uint32_t font_fallbacks;  // bit 0 body -> head face, bit 1 digits -> body face (alias unresolved)
  uint32_t menu_key;        // hash of the menu part of the applied scene (apply only on change)
  uint32_t desc_page_id;    // page the description-height correction below belongs to
  int32_t desc_lines_min;   // measured: this page's description needed at least this many lines
  char html[1024];          // htmlText scratch (a 320-byte description, escaped, with its tags)
  float panel_h;  // height last drawn, including the measured description and footer
} gtavi_hud_presenter;

// Fill defaults (stage 3840x2160, fonts $font30/$font12/$font13/$font18, full motion).
void gtavi_hud_present_defaults(gtavi_hud_presenter* p);

// First hook call on zero-initialized storage. The worker may already have requested release.
void gtavi_hud_present_init(gtavi_hud_presenter* p);

// One HUD tick. `movie` is the HUD movie (validated by the caller); a different movie than the
// one the objects were built in forces a rebuild, once the engine has ended the old one.
// Returns 1 when the panel is shown, 0 otherwise.
int gtavi_hud_present_tick(gtavi_hud_presenter* p, void* movie);

// Removes the panel from the movie and forgets every handle; the tick does this too on
// release_request. Calling it again is safe.
//
// When sf.movie is no longer the movie the handles belong to, no engine call is made, and `held`
// stays set until the engine has emptied the handles while ending that movie. If we emptied them
// first, the engine would follow broken links.
void gtavi_hud_present_release(gtavi_hud_presenter* p);

// Hides (on = 1) or restores (on = 0) the panel without touching the menu's state. While the game
// is paused the worker does not tick, and an open menu would stand frozen over the pause menu and
// the map, because our objects draw above them. One engine call; does nothing when nothing is
// built.
void gtavi_hud_present_suspend(gtavi_hud_presenter* p, int on);

#ifdef __cplusplus
}
#endif
