// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The load tip takes the name and version from here. Release notes and user guides repeat them, so change both.
#pragma once

#define GTAVI_MENU_NAME "GTAVIMenu"
// "-dev" between releases. The commit a release is built from has none, and is tagged with it.
#define GTAVI_MENU_VERSION "0.1.0"
// The second line of the load tip, passed in by the build: "v" and the version for a release, else the
// short commit after it. Without it (host tests, digest builds) the version.
#ifndef GTAVI_BUILD_LABEL
#define GTAVI_BUILD_LABEL "v" GTAVI_MENU_VERSION
#endif
