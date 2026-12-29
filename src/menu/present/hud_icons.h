// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/ui/menu_item.h"

#include <stdint.h>

// The menu's own icons: outlines of one line width on a 24-unit grid, drawn as strokes in the row's
// text colour, so no texture has to be loaded. Each icon is a small program:
//   'M' x y        move to          'L' x y      line to
//   'C' cx cy r    stroked circle   'D' cx cy r  filled dot
//   'R' x y w h    stroked rectangle
//
// It ends with 0. All have 1.8-unit strokes and rounded shapes, and only dots are filled.

#define GTAVI_ICON_OPS(...) ((const int8_t[]){__VA_ARGS__, 0})

static const int8_t* const gtavi_icons[GTAVI_ICON_COUNT] = {
    [GTAVI_ICON_PLAYER] = GTAVI_ICON_OPS('C', 12, 8, 4, 'M', 5, 21, 'L', 5, 18, 'L', 8, 14, 'L', 16,
                                         14, 'L', 19, 18, 'L', 19, 21),
    // Two people: the Player figure moved left and a little smaller, a second one behind it on the
    // right (its shoulders stop where they would pass behind the first).
    [GTAVI_ICON_PEOPLE] = GTAVI_ICON_OPS('C', 9, 9, 3, 'M', 3, 21, 'L', 3, 18, 'L', 5, 15, 'L', 13,
                                         15, 'L', 15, 18, 'L', 15, 21, 'C', 16, 7, 3, 'M', 16, 12,
                                         'L', 19, 12, 'L', 21, 15, 'L', 21, 19, 'L', 18, 19),
    [GTAVI_ICON_WORLD] =
        GTAVI_ICON_OPS('C', 12, 12, 9, 'M', 3, 12, 'L', 21, 12, 'M', 12, 3, 'L', 9, 7, 'L', 8, 12,
                       'L', 9, 17, 'L', 12, 21, 'L', 15, 17, 'L', 16, 12, 'L', 15, 7, 'L', 12, 3),
    [GTAVI_ICON_TELEPORT] =
        GTAVI_ICON_OPS('M', 12, 21, 'L', 6, 13, 'L', 5, 9, 'L', 7, 5, 'L', 12, 3, 'L', 17, 5, 'L',
                       19, 9, 'L', 18, 13, 'L', 12, 21, 'C', 12, 9, 2),
    [GTAVI_ICON_VEHICLE] =
        GTAVI_ICON_OPS('M', 3, 16, 'L', 3, 12, 'L', 6, 11, 'L', 8, 7, 'L', 16, 7, 'L', 18, 11, 'L',
                       21, 12, 'L', 21, 16, 'L', 3, 16, 'C', 7, 17, 2, 'C', 17, 17, 2),
    [GTAVI_ICON_WEAPONS] =
        GTAVI_ICON_OPS('C', 12, 12, 7, 'M', 12, 2, 'L', 12, 7, 'M', 12, 17, 'L', 12, 22, 'M', 2, 12,
                       'L', 7, 12, 'M', 17, 12, 'L', 22, 12, 'D', 12, 12, 1),
    [GTAVI_ICON_SETTINGS] =
        GTAVI_ICON_OPS('C', 12, 12, 3, 'C', 12, 12, 7, 'M', 12, 2, 'L', 12, 5, 'M', 12, 19, 'L', 12,
                       22, 'M', 2, 12, 'L', 5, 12, 'M', 19, 12, 'L', 22, 12, 'M', 5, 5, 'L', 7, 7,
                       'M', 17, 17, 'L', 19, 19, 'M', 19, 5, 'L', 17, 7, 'M', 5, 19, 'L', 7, 17),
    [GTAVI_ICON_UTILITIES] =
        GTAVI_ICON_OPS('M', 4, 20, 'L', 13, 11, 'C', 16, 8, 4, 'M', 16, 8, 'L', 19, 5),
    [GTAVI_ICON_FAVORITES] =
        GTAVI_ICON_OPS('M', 12, 3, 'L', 15, 9, 'L', 21, 9, 'L', 16, 13, 'L', 18, 20, 'L', 12, 16,
                       'L', 6, 20, 'L', 8, 13, 'L', 3, 9, 'L', 9, 9, 'L', 12, 3),
    [GTAVI_ICON_HEALTH] =
        GTAVI_ICON_OPS('M', 12, 20, 'L', 4, 12, 'L', 4, 8, 'L', 7, 5, 'L', 10, 5, 'L', 12, 7, 'L',
                       14, 5, 'L', 17, 5, 'L', 20, 8, 'L', 20, 12, 'L', 12, 20),
    [GTAVI_ICON_STAMINA] = GTAVI_ICON_OPS('M', 13, 2, 'L', 6, 13, 'L', 11, 13, 'L', 10, 22, 'L', 18,
                                          10, 'L', 13, 10, 'L', 13, 2),
    [GTAVI_ICON_TIME] = GTAVI_ICON_OPS('C', 12, 12, 9, 'M', 12, 7, 'L', 12, 12, 'L', 16, 14),
    [GTAVI_ICON_WEATHER] =
        GTAVI_ICON_OPS('C', 12, 12, 4, 'M', 12, 2, 'L', 12, 5, 'M', 12, 19, 'L', 12, 22, 'M', 2, 12,
                       'L', 5, 12, 'M', 19, 12, 'L', 22, 12, 'M', 5, 5, 'L', 7, 7, 'M', 17, 17, 'L',
                       19, 19, 'M', 19, 5, 'L', 17, 7, 'M', 5, 19, 'L', 7, 17),
    [GTAVI_ICON_LOCATION] = GTAVI_ICON_OPS('M', 6, 21, 'L', 6, 3, 'M', 6, 4, 'L', 18, 4, 'L', 15, 8,
                                           'L', 18, 12, 'L', 6, 12),
    [GTAVI_ICON_APPEARANCE] = GTAVI_ICON_OPS('C', 12, 12, 9, 'D', 8, 10, 2, 'D', 12, 7, 2, 'D', 16,
                                             10, 2, 'D', 15, 15, 2),
    [GTAVI_ICON_INFO] = GTAVI_ICON_OPS('C', 12, 12, 9, 'M', 12, 11, 'L', 12, 17, 'D', 12, 7, 1),
    [GTAVI_ICON_WARNING] = GTAVI_ICON_OPS('M', 12, 3, 'L', 22, 20, 'L', 2, 20, 'L', 12, 3, 'M', 12,
                                          9, 'L', 12, 14, 'D', 12, 17, 1),
    [GTAVI_ICON_LOCK] = GTAVI_ICON_OPS('R', 6, 11, 12, 9, 'M', 8, 11, 'L', 8, 7, 'L', 10, 5, 'L',
                                       14, 5, 'L', 16, 7, 'L', 16, 11),
    [GTAVI_ICON_CHECK] = GTAVI_ICON_OPS('C', 12, 12, 9, 'M', 8, 12, 'L', 11, 15, 'L', 16, 9),
};
