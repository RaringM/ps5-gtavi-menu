# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
# GTA VI menu for PS5 (PPSA38500 01.002.001). `make` builds build/gtavi-menu.elf.
#
#   PS5_PAYLOAD_SDK   where the PS5 payload SDK is (/opt/ps5-payload-sdk)
#   LLVM_CONFIG       the full path of the llvm-config to use, if the SDK should not choose
#   OUT               the folder to build into (build)
#
# The bytes of a release come out of the container only (Containerfile).
-include make/private.mk
.DEFAULT_GOAL := $(or $(GTAVI_DEFAULT_GOAL),menu)

OUT ?= build
PS5_PAYLOAD_SDK ?= /opt/ps5-payload-sdk
export PS5_PAYLOAD_SDK
# The version the menu shows; between releases with the commit it was built from.
VERSION := $(shell sed -n 's/^.define GTAVI_MENU_VERSION "\(.*\)"$$/\1/p' src/menu/core/menu_version.h)
COMMIT = $(if $(filter %-dev,$(VERSION)),$(shell git rev-parse --short=9 HEAD 2>/dev/null))
# The room the loader gives the worker.
ROOM := $(shell sed -n 's/^.define GTAVI_ARM_\(MMAP_[A-Z_]*SIZE\) \(0x[0-9a-f]*\)u$$/-D\1=\2/p' src/loader/arm/worker_arm.c)
MENU_MAKE = $(MAKE) -s -f make/menu.mk OUT="$(OUT)" BUILD_LABEL="$(strip v$(VERSION) $(COMMIT))"

.PHONY: menu
menu:
	@test -x "$(PS5_PAYLOAD_SDK)/bin/prospero-clang" || \
		{ echo "No PS5 payload SDK in $(PS5_PAYLOAD_SDK). Install it there or set PS5_PAYLOAD_SDK."; exit 1; }
	@test "$(OUT)" != build || { mkdir -p build && echo "*" >build/.gitignore; }
	+@$(MENU_MAKE) "$(OUT)/worker_blob.o"
	@"$(PS5_PAYLOAD_SDK)/bin/clang" $(ROOM) -Isrc tools/check_worker.c -o "$(OUT)/check_worker"
	@"$(OUT)/check_worker" "$(OUT)/worker_blob.o"
	+@$(MENU_MAKE) "$(OUT)/gtavi-menu.elf"
	@sha256sum "$(OUT)/gtavi-menu.elf"
