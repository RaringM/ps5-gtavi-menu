# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) RaringM
# Run from the repository root with the PS5 payload SDK. The menu is built from make/profiles/production.mk.
#
#   make -f make/menu.mk OUT=<dir> <dir>/<artifact>    one artifact
#   make -f make/menu.mk OUT=<dir>                     the artifacts `all` names
#   make -f make/menu.mk list-artifacts                name, blob variant and flags of every artifact
#
# The root Makefile calls these rules for the menu.

.DEFAULT_GOAL := all
.DELETE_ON_ERROR:

MAKE_FILES := make/menu.mk make/profiles/production.mk $(wildcard make/diagnostics.mk make/text-default.mk)
include make/profiles/production.mk
-include make/diagnostics.mk

OUT ?= build/menu

# The daemon is the only public program.
PUBLIC_PROGRAMS := $(MENU_ARTIFACT)

# A loader program is compiled and linked by one command, so every project header is its prerequisite.
# The blob's prerequisites come from the compiler (BLOB_DEPFLAGS).
PROJECT_HEADERS := $(shell find src -name '*.h' -o -name '*.def' | LC_ALL=C sort)

# ---- the tables, read into one record per program: sources, blob variant (none: no blob), flags ----

VARIANTS := $(sort $(patsubst VARIANT.%,%,$(filter VARIANT.%,$(.VARIABLES))))
OTHER_PROGRAMS := $(sort $(patsubst PROGRAM.%,%,$(filter PROGRAM.%,$(.VARIABLES))))
BLOB_VARIANTS := $(sort $(patsubst BLOB.%,%,$(filter BLOB.%,$(.VARIABLES))))

define record
PROGRAMS += $(1)
$(1).srcs := $(2)
$(1).blob := $(3)
$(1).flags := $(4)
endef

$(eval $(call record,$(MENU_ARTIFACT),$(MENU_SRCS),default,$(MENU_ARM_FLAGS)))
$(foreach v,$(VARIANTS),$(eval $(call record,menu-mmap-$(v)-daemon.elf,$(MENU_SRCS),$(firstword \
	$(VARIANT.$(v))),$(MENU_ARM_FLAGS) $(wordlist 2,99,$(VARIANT.$(v))))))
$(foreach p,$(OTHER_PROGRAMS),$(eval $(call record,$(p),$($(firstword $(PROGRAM.$(p)))),$(word 2,$(PROGRAM.$(p))),$(wordlist \
	3,99,$(PROGRAM.$(p))))))

$(foreach p,$(PROGRAMS),$(if $(filter none $(BLOB_VARIANTS),$($(p).blob)),,$(error $(p): unknown blob '$($(p).blob)')))

ARM_SET_PROGRAMS := $(foreach s,$(DIAG_ARM_SETS),menu-mmap-diag-arms-$(s)-daemon.elf)

IN_ALL := $(PUBLIC_PROGRAMS) $(foreach v,$(ALL_VARIANTS),menu-mmap-$(v)-daemon.elf) $(ALL_PROGRAMS)
$(foreach p,$(IN_ALL),$(if $(filter $(p),$(PROGRAMS)),,$(error `all` names $(p), which is no row of the tables)))

.PHONY: all list-artifacts
all: $(addprefix $(OUT)/,$(IN_ALL) $(ARM_SET_PROGRAMS))

# ---- the worker blob and its variants ----

blob_dir = $(OUT)$(if $(filter default,$(1)),,/$(1))
# Optional trailing words default to 0 (text residency sample, wardrobe witness, HUD probe); the sixth sets the
# names Character Studio takes from the game, which every blob has when it is left out.
blob_switches = -DGTAVI_WITH_DIAG_TEX=$(word 1,$(1)) -DGTAVI_WITH_ANIM_REG=$(word 2,$(1)) \
	-DGTAVI_WITH_DIAG_PAINTSCAN=$(word 3,$(1)) -DGTAVI_WITH_NAMES_SAMPLE=$(or $(word 4,$(1)),0) \
	-DGTAVI_WITH_DIAG_WITNESS=$(or $(word 5,$(1)),0) $(if $(word 6,$(1)),-DGTAVI_WITH_NAMES_RT=$(word 6,$(1))) \
	-DGTAVI_WITH_HUD_PROBE=$(or $(word 7,$(1)),0)
BLOB_DEPFLAGS = -MMD -MP -MF "$(@:.o=.d)"

$(OUT) $(foreach b,$(filter-out default,$(BLOB_VARIANTS)),$(OUT)/$(b)):
	mkdir -p "$@"

# The switches given on the command line change what every compile makes, but no file says so: without this
# stamp a second build into the same OUT with another switch would keep the first one's objects. The stamp is
# rewritten only when the switches differ, so an unchanged build stays up to date.
BUILD_SWITCHES := GTAVI_GAME_TEXT_BAKED=$(GTAVI_GAME_TEXT_BAKED) GTAVI_MENU_TEST_TEXT=$(GTAVI_MENU_TEST_TEXT) \
	BUILD_LABEL=$(BUILD_LABEL)
SWITCH_STAMP := $(OUT)/.build-switches
.PHONY: gtavi-switches-changed
$(SWITCH_STAMP): gtavi-switches-changed | $(OUT)
	@test "$$(cat "$@" 2>/dev/null)" = '$(BUILD_SWITCHES)' || printf '%s\n' '$(BUILD_SWITCHES)' > "$@"

# The compiler makes every function and object of the units (worker_blob_full.o); the linker keeps what the loader's
# names reach (worker_blob.o, still one relocatable object).
define blob_rules
$(call blob_dir,$(1))/worker_blob_full.o: $$(WORKER_BLOB_SRC) $$(MAKE_FILES) $$(SWITCH_STAMP) | $(call blob_dir,$(1))
	"$$(CC)" -c $$(WORKER_BLOB_CFLAGS) $$(BLOB_DEPFLAGS) $(call blob_switches,$(BLOB.$(1))) $$(WORKER_BLOB_SRC) -o "$$@"
$(call blob_dir,$(1))/worker_blob.o: $(call blob_dir,$(1))/worker_blob_full.o $$(MAKE_FILES)
	"$$(WORKER_BLOB_LD)" $$(WORKER_BLOB_LDFLAGS) "$$<" -o "$$@"
	@echo "built $$@"
$(call blob_dir,$(1))/worker_blob_obj.h: $(call blob_dir,$(1))/worker_blob.o tools/embed_object.py
	python3 tools/embed_object.py "$$<" "$$@" worker_blob_obj
	@echo "generated $$@"
-include $(call blob_dir,$(1))/worker_blob_full.d
endef
$(foreach b,$(BLOB_VARIANTS),$(eval $(call blob_rules,$(b))))

# ---- the programs ----

blob_header = $(if $(filter none,$(1)),,$(call blob_dir,$(1))/worker_blob_obj.h)
blob_include = $(if $(filter none,$(1)),,-I"$(call blob_dir,$(1))")

define program_rule
$$(OUT)/$(1): $$($(1).srcs) $(call blob_header,$($(1).blob)) $$(PROJECT_HEADERS) $$(MAKE_FILES) \
		$$(SWITCH_STAMP) | $$(OUT)
	"$$(CC)" $$(CFLAGS) $$($(1).flags) $(call blob_include,$($(1).blob)) $$(LDFLAGS) $$($(1).srcs) $$(LDLIBS) -o "$$@"
	@echo "built $$@"
endef
$(foreach p,$(PROGRAMS),$(eval $(call program_rule,$(p))))

# ---- arm sets (development builds that supply DIAG_ARMS) ----

ifdef DIAG_ARMS
gtavi_upper = $(subst a,A,$(subst b,B,$(subst c,C,$(subst d,D,$(subst e,E,$(subst f,F,$(subst g,G,$(subst \
	h,H,$(subst i,I,$(subst j,J,$(subst k,K,$(subst l,L,$(subst m,M,$(subst n,N,$(subst o,O,$(subst p,P,$(subst \
	q,Q,$(subst r,R,$(subst s,S,$(subst t,T,$(subst u,U,$(subst v,V,$(subst w,W,$(subst x,X,$(subst y,Y,$(subst \
	z,Z,$(1)))))))))))))))))))))))))))
gtavi_arm_list = $(subst -, ,$(1))
gtavi_space := $() $()
gtavi_arm_canon = $(subst $(gtavi_space),-,$(sort $(call gtavi_arm_list,$(1))))
gtavi_arm_check = $(if $(filter-out $(DIAG_ARMS),$(call gtavi_arm_list,$(1))),$(error arm set '$(1)': unknown \
	arm(s) '$(filter-out $(DIAG_ARMS),$(call gtavi_arm_list,$(1)))'; offered: $(DIAG_ARMS)))$(if $(subst \
	$(call gtavi_arm_canon,$(1)),,$(1))$(subst $(1),,$(call gtavi_arm_canon,$(1))),$(error arm set '$(1)' is \
	not canonical: write '$(call gtavi_arm_canon,$(1))'))
gtavi_arm_flags = $(foreach a,$(call gtavi_arm_list,$(1)),-DGTAVI_ARM_DIAG_$(call gtavi_upper,$(a))=1)

$(OUT)/menu-mmap-diag-arms-%-daemon.elf: $(MENU_SRCS) $(call blob_header,default) $(PROJECT_HEADERS) $(MAKE_FILES) \
		$(SWITCH_STAMP) | $(OUT)
	$(call gtavi_arm_check,$*)"$(CC)" $(CFLAGS) $(MENU_ARM_FLAGS) $(call gtavi_arm_flags,$*) $(call blob_include,default) $(LDFLAGS) $(MENU_SRCS) $(LDLIBS) -o "$@"
	@echo "built $@"

# The arms an arm set may name.
.PHONY: list-arms
list-arms:
	@echo $(DIAG_ARMS)
endif

# ---- for tools and tests: one line per artifact, tab-separated: name, blob variant, flags ----

list-artifacts:
	@$(foreach p,$(PROGRAMS),printf '%s\t%s\t%s\n' '$(p)' '$($(p).blob)' '$(strip $($(p).flags))';)
	@$(foreach s,$(DIAG_ARM_SETS),printf '%s\t%s\t%s\n' 'menu-mmap-diag-arms-$(s)-daemon.elf' 'default' '$(strip \
		$(MENU_ARM_FLAGS) $(call gtavi_arm_flags,$(s)))';)
