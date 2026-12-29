// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// How a function or object shared between the blob's units is linked.
//
// The shipped blob is one translation unit (worker_blob.c includes every unit), so a shared helper
// keeps `static` linkage there (GTAVI_SHARED): the blob's code generation, inlining and size are
// those of a single file. Host tests compile each unit as its own translation unit, where the same
// helpers become external functions linked across units. A helper is shared only when a second unit
// calls it; everything else stays static in its own file.
//
// GTAVI_SHARED_DECL declares an object that one unit defines with GTAVI_SHARED and another names
// before the definition is seen: `static` in the blob, `extern` in a host test. The object needs a
// complete type at the declaration (an array gives its length).
//
// GTAVI_OUTLINE keeps a small helper that many call sites share as one function in the blob. The
// single translation unit would otherwise inline it at every site: that is the size of its body
// times its callers, for helpers that cost a call at most. Host builds leave `inline` alone, which
// gcc refuses to combine with the attribute.
#ifndef GTAVI_BLOB_LINKAGE_H
#define GTAVI_BLOB_LINKAGE_H

#ifdef GTAVI_WORKER_BLOB
#define GTAVI_SHARED static
#define GTAVI_SHARED_DECL static
#define GTAVI_OUTLINE __attribute__((noinline))
#else
#define GTAVI_SHARED
#define GTAVI_SHARED_DECL extern
#define GTAVI_OUTLINE
#endif

#endif
