# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
# The production profile: what the shipped menu is built from and with.
#
# make/menu.mk takes the shipped menu's flags from this file alone. Development builds with extra
# flags have separate program names.

PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
CC := $(PS5_PAYLOAD_SDK)/bin/prospero-clang

# The menu: a daemon that waits for the game, maps the worker's region and arms it.
MENU_ARTIFACT := gtavi-menu.elf

# What the menu's loader arms: the pad hook, the mapped region, the HUD hook and the menu drawn through it.
MENU_ARM_FLAGS := -DGTAVI_ARM_PAD_HOOK=1 -DGTAVI_ARM_MMAP=1 -DGTAVI_ARM_HUD_HOOK=1 -DGTAVI_ARM_HUD_PRESENTER=1

# Leave all diagnostic code out of the shipped worker blob.
BLOB.default := 0 0 0

# Options of a build, given on the command line.
# GTAVI_GAME_TEXT_BAKED=0 leaves out the name tables made from the game's text, as a public build must. Its
# default is 0 unless a development build supplies both the tables and a default in a makefile.
# An environment variable cannot turn it on.
-include make/text-default.mk
GTAVI_GAME_TEXT_BAKED := $(or $(and $(wildcard src/generated/*_text.h),$(filter file,$(origin GTAVI_TEXT_DEFAULT)),$(GTAVI_TEXT_DEFAULT)),0)
ifeq ($(GTAVI_GAME_TEXT_BAKED),1)
ifeq ($(wildcard src/generated/*_text.h),)
$(error GTAVI_GAME_TEXT_BAKED=1 needs the game's text tables (src/generated/*_text.h), which this tree does not have)
endif
endif
# GTAVI_MENU_TEST_TEXT=1 replaces the menu's words with pseudo-text that shows clipped or unfitted rows.
GTAVI_MENU_TEST_TEXT ?= 0
# The second line of the load tip. Without it the menu shows its version alone.
BUILD_LABEL ?=

# Kernel copy-in and copy-out replace debug-memory writes, which newer firmware refuses, when the SDK has them.
GTAVI_SDK_HAS_PROC_COPYIO := $(shell grep -qs 'kernel_proc_copyin' \
	"$(PS5_PAYLOAD_SDK)/target/include/ps5/kernel.h" && echo 1 || echo 0)

# Pass the same text setting to the loader and the worker blob. An unset switch leaves the tables out.
# Another compiler may warn where ours does not, so a warning stops the build only where make/diagnostics.mk exists.
WERROR := $(if $(wildcard make/diagnostics.mk),-Werror)
CFLAGS := -O2 -std=c11 -Wall -Wextra $(WERROR) -ffunction-sections -fdata-sections \
	-DGTAVI_SDK_HAS_PROC_COPYIO=$(GTAVI_SDK_HAS_PROC_COPYIO) \
	-Isrc -DGTAVI_GAME_TEXT_BAKED=$(GTAVI_GAME_TEXT_BAKED)
LDFLAGS := -Wl,--gc-sections -Wl,--build-id=sha1
LDLIBS := -lSceSystemService -lSceSysCore

# The worker blob: one freestanding relocatable object (src/menu/worker_blob.c lists its units), embedded
# in the loader and relocated into the mapped region at arm time.
WORKER_BLOB_SRC := src/menu/worker_blob.c
WORKER_BLOB_CFLAGS := -Os -std=c11 -ffreestanding -fvisibility=hidden -mcmodel=small \
	-fno-jump-tables -fno-stack-protector -fno-asynchronous-unwind-tables \
	-Isrc \
	-DGTAVI_GAME_TEXT_BAKED=$(GTAVI_GAME_TEXT_BAKED) \
	-DGTAVI_MENU_TEST_TEXT=$(GTAVI_MENU_TEST_TEXT) \
	$(if $(strip $(BUILD_LABEL)),-DGTAVI_BUILD_LABEL='"$(BUILD_LABEL)"')
# The names the loader looks up in the blob (kArmNames in src/loader/arm/worker_arm.c). The blob keeps what
# these reach and nothing else, so the loader cannot find a name that is missing here.
WORKER_BLOB_ROOTS := gtavi_worker_tick gtavi_pad_hook gtavi_pad_hook_ctx_g gtavi_hud_hook \
	gtavi_hud_hook_ctx_g gtavi_hud_probe_g gtavi_hud_presenter_g
WORKER_BLOB_LD := $(PS5_PAYLOAD_SDK)/bin/ld.lld
WORKER_BLOB_LDFLAGS := -r --gc-sections $(addprefix --undefined=,$(WORKER_BLOB_ROOTS))

LOADER_COMMON_SRCS := src/loader/arm/cave_canary.c src/loader/arm/frame_detour_reloc.c \
	src/platform/ps5/proc_backend_sdk.c src/platform/ps5/map_entry.c \
	src/platform/ps5/module_sym.c

MENU_SRCS := src/loader/daemon/menu_daemon.c src/loader/daemon/menu_daemon_sm.c \
	src/loader/prefs/menu_prefs_file.c src/loader/prefs/menu_prefs_names.c src/loader/daemon/menu_dcat.c \
	src/generated/dcat_peds.c src/generated/dcat_anims.c src/generated/dcat_wardrobe.c \
	src/loader/arm/worker_arm.c src/loader/arm/hud_movie.c src/loader/arm/cave_worker_reloc.c \
	src/menu/ui/menu_theme.c src/menu/ui/menu_theme_ini.c src/menu/core/menu_prefs.c \
	$(LOADER_COMMON_SRCS) \
	src/loader/arm/cave_mmap_probe.c src/loader/arm/arm_record.c src/platform/ps5/notify.c
