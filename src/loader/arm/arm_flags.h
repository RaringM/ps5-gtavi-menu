// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// GTAVI_ARMED(FLAG) is 1 in a build given -DGTAVI_ARM_<FLAG>=1 and 0 otherwise, in #if and in plain
// C, so that a row of the target's bindings.def tests its flag (a macro cannot expand to #ifdef). A
// flag that is set pastes to GTAVI_ARMED_SET_1, whose comma moves the 1 to the second place. A
// mistyped flag reads 0: tests/loader/test_gtavi_arm_bindings.py holds the names to the build's.
#define GTAVI_ARMED(flag) GTAVI_ARMED_FLAG(GTAVI_ARM_##flag)
#define GTAVI_ARMED_FLAG(value) GTAVI_ARMED_VALUE(value)
#define GTAVI_ARMED_VALUE(value) GTAVI_ARMED_PICK(GTAVI_ARMED_SET_##value)
#define GTAVI_ARMED_PICK(set) GTAVI_ARMED_SECOND(set 1, 0, 0)
#define GTAVI_ARMED_SECOND(first, second, ...) second
#define GTAVI_ARMED_SET_1 0,

#define GTAVI_ARM_ALWAYS 1
