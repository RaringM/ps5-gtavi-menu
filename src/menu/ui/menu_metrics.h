// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The menu's layout metrics: every size, spacing and time the presenter draws with that has a name.
//
// Sizes are in rp, reference pixels at 1080 lines and Size 100%; the presenter multiplies them by k
// (stage_h / 1080 x Size). Text sizes (GTAVI_HUD_TS_*) are multiplied by k and by ts, the Text Size
// factor. Times are milliseconds of the real-time UI clock, so Slow Motion does not slow the menu.
// A literal that stays in the presenter is a one-off, or a value equal to one of these by chance.
#pragma once

// Panel layout metrics shared by the presenter and the theme resolution that must agree with it
// (gtavi_hud_fit_rows, gtavi_hud_panel_floor).
#define GTAVI_HUD_RP_HEAD 56.0f       // breadcrumb + title band
#define GTAVI_HUD_RP_LIST_PAD 6.0f    // above and below the list
#define GTAVI_HUD_RP_DESC_LINE 24.0f  // description leading at 18 rp
#define GTAVI_HUD_RP_DESC_PAD 16.0f   // above and below the description text
#define GTAVI_HUD_RP_CONFIRM 36.0f    // extra description height with a confirmable action
#define GTAVI_HUD_RP_FOOT 36.0f       // controller hints
#define GTAVI_HUD_RP_ROW_MIN 28.0f    // the least row height the body text needs (x text size)
#define GTAVI_HUD_DESC_LINES_MAX 4    // the tallest description zone the presenter draws
#define GTAVI_HUD_HEAD_GROW \
  44.0f  // header growth per unit of text scale above Medium (the
         // breadcrumb's and the title's growth together)

// The game's minimap with its bars, bottom left, which the menu's panel does not cover. The game's
// HUD does not follow the menu's Size, so these are fractions of the stage (rp at 1080 lines,
// 16:9). An ESTIMATE, made from an earlier game's radar and from one report of a 16-row panel that
// touched the HUD; a measurement on the console should replace it.
#define GTAVI_HUD_MINIMAP_TOP_RP 230.0f  // its top, above the game's bottom safe margin
#define GTAVI_HUD_MINIMAP_W_RP 360.0f    // its right edge, from the game's left safe margin
#define GTAVI_HUD_GAME_MARGIN 0.05f      // the game's own safe margin (both axes)
#define GTAVI_HUD_RP_KEEP_GAP 12.0f      // clearance between the panel and a keep-out

// The panel.
#define GTAVI_HUD_RP_TITLE_BASE 46.0f  // title and counter baseline inside the header
#define GTAVI_HUD_RP_CRUMB_TOP 7.0f
#define GTAVI_HUD_SECTION_RATIO 0.72f  // a heading row is shorter than an interactive row
#define GTAVI_HUD_RP_INSET 20.0f
#define GTAVI_HUD_RP_SEL_INSET 8.0f
#define GTAVI_HUD_RP_RADIUS 4.0f
#define GTAVI_HUD_RP_GAP 12.0f  // between the panel, the detail card and the overlays around them

// Text width estimates and fitting.
#define GTAVI_HUD_EM 0.52f  // average glyph advance per font size, with a little wrap margin
// The smallest a description is set before it is cut with "…".
#define GTAVI_HUD_DESC_SHRINK_MIN 0.85f
// A value may shrink to this fraction of the row's value size before it is cut or scrolled.
#define GTAVI_HUD_VALUE_SHRINK_MIN 0.85f
// A card's picture may shrink to this fraction of its height to fit the card's column.
#define GTAVI_HUD_PIC_MIN 0.5f

// A row's control.
// Kept between a row's label (and its tag) and the control right of it.
#define GTAVI_HUD_RP_LABEL_GAP 12.0f
#define GTAVI_HUD_RP_ARROW 12.0f     // a stepper's arrow slot
#define GTAVI_HUD_RP_ARROW_GAP 8.0f  // between an arrow and the value or chip beside it
#define GTAVI_HUD_RP_CHIP_W 34.0f    // a colour chip
#define GTAVI_HUD_RP_CHIP_H 18.0f
#define GTAVI_HUD_RP_CHIP_SMALL_W 30.0f  // a proposed colour's chip beside a stepper's value

// The type scale (x k x ts). A size names a role; two roles of one size have two names.
#define GTAVI_HUD_TS_TITLE 26.0f          // the page title
#define GTAVI_HUD_TS_COUNTER 15.0f        // the row counter beside it
#define GTAVI_HUD_TS_CAPTION 13.0f        // breadcrumb, row tag, card subtitle, squeezed toast
#define GTAVI_HUD_TS_ROW 21.0f            // a row's label and value
#define GTAVI_HUD_TS_SECTION 14.0f        // a section heading row
#define GTAVI_HUD_TS_DESC 18.0f           // the description, before it shrinks
#define GTAVI_HUD_TS_HINT 14.0f           // controller hints and the confirm buttons
#define GTAVI_HUD_TS_OVERLAY_TITLE 22.0f  // the detail card's and the Quick Wheel's title
#define GTAVI_HUD_TS_OVERLAY 17.0f        // card facts, toasts, the Info Display, wheel labels
#define GTAVI_HUD_TS_OVERLAY_BODY \
  16.0f  // running text: the card's body, its picture's note, the wheel's
#define GTAVI_HUD_TS_WHEEL_TIGHT 12.0f  // the wheel's description when it needs four lines
#define GTAVI_HUD_TS_WHEEL_VALUE 20.0f  // the selected wheel slot's value
#define GTAVI_HUD_TS_TIP_TITLE 18.0f    // the gameplay hint's title
#define GTAVI_HUD_TS_TIP 15.0f          // the gameplay hint's text

// Motion (ms). With Motion Reduced or Off the presenter shortens or skips these.
#define GTAVI_HUD_MS_OPEN 220.0f  // the panel's open slide and fade
#define GTAVI_HUD_MS_CLOSE 140.0f
#define GTAVI_HUD_MS_PAGE_IN 170.0f   // a new page's content
#define GTAVI_HUD_MS_SELECTION 55.0f  // the selection bar's ease (Motion Full only)
#define GTAVI_HUD_MS_WHEEL_OPEN 150.0f
#define GTAVI_HUD_MS_CORNER_SLIDE 80.0f  // a corner group moving beside the open menu
#define GTAVI_HUD_MS_NEEDLE 120.0f       // the speedometer needle's ease, Motion Full
#define GTAVI_HUD_MS_NEEDLE_REDUCED 60.0f
// Cap a fade after a pause or load at the same step as the worker's GTAVI_UI_STEP_MAX_MS.
#define GTAVI_HUD_MS_STEP_MAX 100.0f
// Marquee of a value too long for its row: holds (ms) and speed (rp per second).
#define GTAVI_HUD_MQ_HOLD_START 1200.0f
#define GTAVI_HUD_MQ_HOLD_END 1000.0f
#define GTAVI_HUD_MQ_SPEED 70.0f
#define GTAVI_HUD_WHEEL_PAUSE_HOLD 30  // presenter ticks (about half a second) at most

// The Info Display, bottom right: its text's width and the padding left of it.
#define GTAVI_HUD_RP_INFO_W 300.0f
#define GTAVI_HUD_RP_INFO_PAD 14.0f

// The speedometer.
#define GTAVI_HUD_SP_SWEEP 240.0f  // degrees, centred on the top
#define GTAVI_HUD_SP_RP_NORMAL 90.0f
#define GTAVI_HUD_SP_RP_LARGE 118.0f
// The Info Display's panel, which the dial keeps clear of.
#define GTAVI_HUD_SP_RP_INFO_W (GTAVI_HUD_RP_INFO_W + GTAVI_HUD_RP_INFO_PAD)
#define GTAVI_HUD_SP_RP_GAP 14.0f    // between the dial and the Info Display
#define GTAVI_HUD_SP_RP_BASE 102.0f  // above the bottom margin: the Info Display's bottom edge
#define GTAVI_HUD_SP_ARC_STEP 2.0f   // degrees
