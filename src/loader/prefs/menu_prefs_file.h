// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// The resident daemon's preferences file replacement (its file I/O; the schema and text
// form are menu_prefs.h). The block is six files of version 7 (gtavi_prefs_file_stems): prefs.ini
// and, beside it, state.ini and the four list files. One call formats every file with the newer
// records of its previous text carried forward (gtavi_prefs_format_file) and only then writes,
// each file through a temporary that is written, flushed, closed and renamed over it: the list
// files and state.ini first, prefs.ini last, and a file whose text has not changed not at all.
// Every failure leaves each file either exactly as it was or wholly replaced (the temporary is
// removed) and reports why; nothing is written when a file cannot be formatted.
//
// A line of a previous file that this build cannot read and would not keep (gtavi_prefs_rejected_own)
// is copied to "<stem>.rejected.ini" beside it, before the file is written again: that file holds
// the latest lines a rewrite took out, and the menu never deletes it. When those lines do not fit
// there (GTAVI_PREFS_SYNC_CAPACITY) nothing is written.
//
// Before replacing a nonempty file with no final line ending, keep its bytes once beside it as
// "<stem>.original.ini". A failure to keep the copy leaves that file alone.
// A newer version in any file used to load the block stops all writes.
//
//   GTAVI_PREFS_SYNC_OK        the file now holds the block
//   GTAVI_PREFS_SYNC_CAPACITY  refused: the previous file is larger than the text buffer (its tail
//                              cannot be carried), or a group of newer records would not fit next
//                              to the block. Nothing is dropped to make room.
//   GTAVI_PREFS_SYNC_IO        the previous file exists but cannot be opened or read in full, or
//                              the temporary cannot be opened, written, flushed, closed or renamed
//   GTAVI_PREFS_SYNC_NEWER     refused: the previous file is of a newer version
//   GTAVI_PREFS_SYNC_HELD      (gtavi_prefs_replace_held) the files not held are written; a change
//                              to a file held since load is not
//
// A missing previous file is not an error (nothing to carry). The file operations are a table so
// host tests can inject each failure; the daemon passes gtavi_prefs_stdio.
//
// A file the loader could not read whole (gtavi_prefs_load: an open that failed other than ENOENT,
// a read error, including one after part of the file, or a file that filled the text buffer) is
// held for the session: the block holds none or only part of it, so writing it from the block
// would lose what was not read. A held file is never rewritten. A hold on prefs.ini covers all
// six files unless the sole hold is for misplaced records in a fully read version 7 prefs.ini
// and no newer version was seen. The writer checks its version again before saving the lists.
// In a split layout each file supplies only its own records. A misplaced record or setting
// holds its source. Split rewrites preserve foreign groups even without a load mask.
// When every held file's text in the block matches its text at load, the outcome is
// GTAVI_PREFS_SYNC_OK. Otherwise, once the other files are written, it is GTAVI_PREFS_SYNC_HELD
// at GTAVI_PREFS_STAGE_HELD. The worker uses the held files to distinguish saved changes from
// session-only changes. A newer version seen even in a partial read blocks every write
// (GTAVI_PREFS_SYNC_NEWER).
//
// Of a file not read whole, the block holds what came before the failure. The saved build that part
// ends in may go on in what was not read: it is marked incomplete. The builds above it are whole.

#include "menu/core/menu_prefs.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  // NULL on failure, errno set (ENOENT = missing). Writes open fresh temporaries.
  void* (*open)(const char* path, const char* mode);
  size_t (*read)(void* buf, size_t n, void* f);
  int (*read_error)(void* f);  // ferror after reading
  size_t (*write)(const void* buf, size_t n, void* f);
  int (*flush)(void* f);  // 0 when the written bytes reached the file (fflush, then fsync)
  int (*close)(void* f);  // 0 on success
  int (*rename)(const char* from, const char* to);  // recheck .original.ini is absent before rename
  int (*remove)(const char* path);
} gtavi_prefs_fs;

// Atomic file replacement: temporary write, flush, close, rename.
int gtavi_prefs_write_whole(const gtavi_prefs_fs* fs, const char* tmp, const char* to,
                            const char* text, size_t len, int* err);

extern const gtavi_prefs_fs gtavi_prefs_stdio;

typedef struct {
  uint32_t state;      // GTAVI_PREFS_SYNC_*
  int stage;           // GTAVI_PREFS_STAGE_* where it stopped (GTAVI_PREFS_STAGE_DONE on success)
  int err;             // errno at the failure (0 = none recorded)
  size_t old_len;      // bytes of the previous file read (0 = none)
  int len;             // bytes written on success
  int carried;         // newer-record lines carried forward
  int dropped;         // newer-record lines that would not fit (the replacement was refused)
  int old_version;     // the version the previous file declares (0 = none)
  int old_damaged;     // lines of the previous files this build could not read and does not keep
  int written;         // files written (a file whose text did not change is not written again)
  int rejected;        // lines of the previous files this build cannot read, copied to their
                       // <stem>.rejected.ini before the file was written again
  unsigned originals;  // files copied to <stem>.original.ini for a missing final line end
  unsigned held;       // GTAVI_PREFS_HOLD_BIT of each held file whose change was not written
} gtavi_prefs_replace_info;

enum {
  GTAVI_PREFS_STAGE_READ = 1,  // reading the previous file
  GTAVI_PREFS_STAGE_FORMAT,    // formatting (capacity)
  GTAVI_PREFS_STAGE_OPEN,      // opening the temporary
  GTAVI_PREFS_STAGE_WRITE,
  GTAVI_PREFS_STAGE_FLUSH,
  GTAVI_PREFS_STAGE_CLOSE,
  GTAVI_PREFS_STAGE_RENAME,
  GTAVI_PREFS_STAGE_DONE,
  GTAVI_PREFS_STAGE_HELD,    // a held file's change was not written
};

#define GTAVI_PREFS_HOLD_BIT(file) (1u << (file))
#define GTAVI_PREFS_HOLD_ALL ((1u << GTAVI_PREFS_FILE_COUNT) - 1u)

// The first reason a file is held.
enum {
  GTAVI_PREFS_HOLD_READ = 1,
  GTAVI_PREFS_HOLD_SETTING,
  GTAVI_PREFS_HOLD_RECORD,
};
typedef struct {
  int kind;
  int line;
  int other;  // owner of the misplaced entry
} gtavi_prefs_hold_reason;

typedef struct {
  unsigned unread;  // GTAVI_PREFS_HOLD_BIT of each file not read whole
  unsigned files;   // ... of each file held: never written
  gtavi_prefs_hold_reason reason[GTAVI_PREFS_FILE_COUNT];
  uint64_t loaded[GTAVI_PREFS_FILE_COUNT];  // a hash of each held file's text as loaded
  int err[GTAVI_PREFS_FILE_COUNT];          // the errno of each file not read whole
  int newer;  // a file read at load, whole or in part, declares a newer version: nothing is written
} gtavi_prefs_hold;

// What the loader found for one file.
enum {
  GTAVI_PREFS_LOAD_ABSENT,      // no such file (ENOENT): nothing read, written as usual
  GTAVI_PREFS_LOAD_READ,        // read and parsed
  GTAVI_PREFS_LOAD_UNREADABLE,  // the open failed otherwise, or the read did: held
};

typedef struct {
  int state;      // GTAVI_PREFS_LOAD_*
  int err;        // errno of the failed open or read (EIO when none was set); EFBIG when truncated
  size_t len;     // bytes parsed (an unreadable file parses what was read before the error)
  int truncated;  // the file filled the text buffer: its cut last line was not parsed (held)
  gtavi_prefs_report rep;
} gtavi_prefs_load_file;

typedef struct {
  gtavi_prefs_load_file file[GTAVI_PREFS_FILE_COUNT];
  gtavi_prefs_hold hold;
} gtavi_prefs_load_info;

// The block from `path` (prefs.ini) and the files beside it, as gtavi_prefs_replace writes them:
// `p` is initialised, then each file is parsed into it in gtavi_prefs_file_stems order. Bad lines
// are skipped and reported, never fatal. `each` (may be NULL) is called once per file per pass,
// after parsing, for the loader's log. A failed read retries the set once without clearing earlier
// holds. Load and replacement share static scratch.
typedef void (*gtavi_prefs_load_fn)(int file, const gtavi_prefs_load_file* f, const gtavi_prefs* p);
void gtavi_prefs_load(gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                      gtavi_prefs_load_info* info, gtavi_prefs_load_fn each);

// Replace `path` (prefs.ini; temporary `path` + ".tmp") and the files beside it with the block
// `p`. Returns info->state. Not reentrant: its buffers are static.
uint32_t gtavi_prefs_replace(const gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                             gtavi_prefs_replace_info* info);
// The same, leaving the files of `hold` (may be NULL) as they are.
uint32_t gtavi_prefs_replace_held(const gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                                  const gtavi_prefs_hold* hold, gtavi_prefs_replace_info* info);

#ifdef __cplusplus
}
#endif
