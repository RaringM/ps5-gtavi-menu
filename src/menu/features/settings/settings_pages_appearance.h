// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/menu_setting.h"
#include "menu/ui/menu_item.h"
#include "menu/ui/menu_theme.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Settings > Appearance: changes the menu's look from inside the menu.
//
// The page keeps its own option values and, on every change, rebuilds the live theme from the BASE
// theme (what menu-theme.ini gave at the start):
//   live = base -> preset -> density -> size -> text size -> opacity (one resolver pass over an
//          INI text built from the options, so it means exactly what menu-theme.ini would)
//        -> accent, selection, position, content toggles, motion, clock (direct fields)
//
// It never edits the live theme step by step, so choices do not compound, and "Base", 100% and the
// first toggle states give the base back. Size and Text Size scale the file's look; Theme, Density,
// Accent, Selection, Opacity and Position replace it.
//
// The callbacks run inside the menu core's tick on the script thread, the same thread that draws
// from the live theme, so there is only one writer.
//
// Persistence (gtavi_appearance_settings_*): the worker copies the choices into its settings block
// as {id, value} pairs and the daemon writes them to the file. Only choices that differ from the
// base are exported, so menu-theme.ini stays the default for everything not changed in the menu,
// and Reset Appearance exports nothing.

// Bind to the live theme (the menu core's) and capture it as the base. Call once after the
// arm-time theme is in place; until then the page's callbacks do nothing.
void gtavi_appearance_bind(gtavi_menu_theme* live);

// Rebuild the live theme from the base and the current options.
void gtavi_appearance_apply(void);

// Restore every option to what reproduces the base, and apply.
void gtavi_appearance_reset(void);

// The page (Settings > Appearance, id 0x9100; items 0x9101..).
extern const gtavi_menu_page gtavi_appearance_page;

// The Info Display and speedometer options (Visuals > On-Screen Info, id 0x9700).
extern const gtavi_menu_page gtavi_onscreen_info_page;

// --- Persistence. ------------------------------------------------------------------------------
//
// Ids are the options' stable item ids (0x9101..0x9123) plus three that belong to no item:
//   0x91f0 / 0x91f1  Move Menu offset x / y, in 1/1000 of the screen (-500..500)
//   0x91f2           which Custom Colours are edited (bit i = colour row 0x911c + i)
// A selector stores its option index, so the option lists are append-only. Colours are 0xRRGGBB.
// The range 0x9100..0x91ff belongs to appearance.

#define GTAVI_APPEARANCE_SETTINGS_MAX 48
#define GTAVI_APPEARANCE_ID_OFFSET_X 0x91f0u
#define GTAVI_APPEARANCE_ID_OFFSET_Y 0x91f1u
#define GTAVI_APPEARANCE_ID_CUSTOM_MASK 0x91f2u

// The choices that differ from the base (a custom colour only while it is edited), in a fixed
// order. Returns the count, 0 when the menu looks exactly like the base (or is not bound), and -1
// when `cap` is too small (nothing partial is returned as success).
int gtavi_appearance_settings_export(gtavi_setting* out, int cap);

// Restore stored choices on top of the base: every option starts from its default, then each
// pair whose id is known and whose value is in range is taken; unknown ids and invalid values are
// skipped. Silent: no item callback or action runs, the generation does not move, and the live
// theme is rebuilt once at the end. Call after gtavi_appearance_bind. Returns the pairs taken
// (0 when not bound).
int gtavi_appearance_settings_restore(const gtavi_setting* in, int n);

// Moves whenever a user change alters what export would return (and only then: binding and
// restoring keep it). The worker compares it with the value it last mirrored.
uint32_t gtavi_appearance_settings_generation(void);

#ifdef __cplusplus
}
#endif
