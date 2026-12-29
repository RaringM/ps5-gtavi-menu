// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The controller data that scePadReadState fills in, and its button bits. They belong to the
// console, not to one game. The payload SDK declares no such struct, so this comes from the game's
// own two readers, which test `connected` at +0x4c (linked 0x6f527e9 / 0x6f52802 on open, 0x84123fd
// per frame).

// The pad data struct (0x78 bytes): buttons u32 at +0x00, connected u8 at +0x4c.
#define GTAVI_PAD_BUTTONS_OFFSET 0x00u
#define GTAVI_PAD_CONNECTED_OFFSET 0x4cu
#define GTAVI_PAD_STRUCT_SIZE 0x78u

// The pad's button bits. Seen at the console: the D-pad, Cross, Circle, L1 and R1 (the menu's own
// inputs) and L2, R2 and L3 (No-Clip's controls).
#define GTAVI_PAD_UP 0x0010u
#define GTAVI_PAD_RIGHT 0x0020u
#define GTAVI_PAD_DOWN 0x0040u
#define GTAVI_PAD_LEFT 0x0080u
#define GTAVI_PAD_L1 0x0400u
#define GTAVI_PAD_R1 0x0800u
#define GTAVI_PAD_CIRCLE 0x2000u
#define GTAVI_PAD_CROSS 0x4000u
#define GTAVI_PAD_R3 0x0004u
// Square: the platform pad layout's bit, consistent with the bits above; not yet observed on this
// title (the favourites pin is what qualifies it).
#define GTAVI_PAD_SQUARE 0x8000u
#define GTAVI_PAD_L3 0x0002u
#define GTAVI_PAD_L2 0x0100u
#define GTAVI_PAD_R2 0x0200u
// Analog fields after the button word (the platform's pad data layout; not yet observed on this
// title): left stick x, y (u8, centre 0x80) at +0x04, right stick at +0x06, L2 and R2 analog (u8)
// at +0x08.
#define GTAVI_PAD_LSTICK_OFFSET 0x04u
#define GTAVI_PAD_RSTICK_OFFSET 0x06u
#define GTAVI_PAD_TRIGGERS_OFFSET 0x08u
// The bytes of each pad read that are copied for the input readout, from the lowest analog offset
// rounded down to 8. If the offsets above were wrong, one readout would show where the sticks and
// triggers are. The window must end inside GTAVI_PAD_STRUCT_SIZE.
#define GTAVI_PAD_RAW_OFFSET (GTAVI_PAD_LSTICK_OFFSET & ~7u)
#define GTAVI_PAD_RAW_LEN 32u
