// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include <stdint.h>

// The functions of the catalog browser (menu_catalog.c) that the worker calls. In the blob the
// browser is compiled above the worker's files and defines GTAVI_HAVE_CATALOG, so the calls are
// plain. A worker test built without the browser gets the weak declarations below and skips the
// calls.
//
// A worker file includes this below its other headers. No header includes it.

#ifndef GTAVI_HAVE_CATALOG
struct gtavi_menu_state;
struct gtavi_catalog;
void gtavi_catalog_tick(void* user, const struct gtavi_menu_state* opened) __attribute__((weak));
void gtavi_catalog_name_resolved(uint32_t hash, const char* name) __attribute__((weak));
int gtavi_catalog_recent_export(uint32_t* page_ids, uint32_t* ids, int max) __attribute__((weak));
uint32_t gtavi_catalog_recent_generation(void) __attribute__((weak));
void gtavi_catalog_recent_restore(const uint32_t* page_ids, const uint32_t* ids, int n)
    __attribute__((weak));
void gtavi_catalog_recent_held(int held) __attribute__((weak));
void gtavi_catalog_recent_defer(void) __attribute__((weak));
void gtavi_catalog_recent_used(const struct gtavi_catalog* c, uint32_t entry_id)
    __attribute__((weak));
#define GTAVI_CATALOG_LINKED (gtavi_catalog_tick != 0)
#else
#define GTAVI_CATALOG_LINKED 1
#endif
