// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The one include that selects a game build. Everything that depends on the title's revision
// (addresses, structure offsets, hashes, the frame hook site, the pad layout) comes through here,
// so a source file never names a target's own header.

#include "target/ppsa38500-01.002.001/build_checks.h"
#include "target/ppsa38500-01.002.001/ppsa38500-01.002.001-frame-hook-params.h"
#include "target/ppsa38500-01.002.001/ppsa38500-01.002.001-gameplay-params.h"
#include "target/ppsa38500-01.002.001/ppsa38500-01.002.001-input-params.h"

// What the loader binds into the worker memory for this build: an X-macro table, not a header
// (arm_fill_mem in src/loader/arm/worker_arm.c includes it by this name).
#define GTAVI_TARGET_BINDINGS "target/ppsa38500-01.002.001/bindings.def"
