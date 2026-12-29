// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The menu's files on the console. One directory holds the user's configuration (menu-theme.ini,
// prefs.ini) and the daemon's runtime files (daemon.log, daemon.lock, daemon.stop, daemon.once).
#define GTAVI_DATA_DIR "/data/GTAVIMenu"

#define GTAVI_DATA_PATH(name) GTAVI_DATA_DIR "/" name

#define GTAVI_THEME_INI_PATH GTAVI_DATA_PATH("menu-theme.ini")
#define GTAVI_PREFS_PATH GTAVI_DATA_PATH("prefs.ini")
#define GTAVI_DAEMON_LOCK_PATH GTAVI_DATA_PATH("daemon.lock")
// The arm record (arm_record.h): written by the daemon after each arm, read by the retire payload,
// deleted after a verified retirement.
#define GTAVI_ARM_RECORD_PATH GTAVI_DATA_PATH("arm-record.txt")
