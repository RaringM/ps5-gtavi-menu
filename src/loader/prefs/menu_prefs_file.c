// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Preferences file replacement for the resident daemon (contract in menu_prefs_file.h).

#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L  // fileno, fsync under -std=c11
#endif

#include "menu_prefs_file.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int is_original(const char* path) {
  static const char suffix[] = ".original.ini";
  const size_t n = strlen(path);
  return n >= sizeof(suffix) - 1 && !strcmp(path + n - (sizeof(suffix) - 1), suffix);
}

static void* stdio_open(const char* path, const char* mode) {
  if (mode[0] == 'w') {
    // A stale temporary can be another name for the saved file. Never truncate through it.
    const int flags = O_WRONLY | O_CREAT | O_EXCL;
    int fd = open(path, flags, 0666);
    if (fd < 0 && errno == EEXIST && unlink(path) == 0) {
      fd = open(path, flags, 0666);
    }
    if (fd < 0) {
      return NULL;
    }
    FILE* f = fdopen(fd, mode);
    if (!f) {
      const int err = errno;
      close(fd);
      unlink(path);
      errno = err;
    }
    return f;
  }
  if (is_original(path)) {
    struct stat st;
    if (lstat(path, &st) != 0) {
      return NULL;
    }
    if (!S_ISREG(st.st_mode)) {
      errno = EINVAL;
      return NULL;
    }
  }
  return fopen(path, mode);
}

static int stdio_rename(const char* from, const char* to) {
  if (is_original(to)) {
    // The daemon is the only writer. Recheck the name after flushing and closing the copy.
    struct stat st;
    if (lstat(to, &st) == 0) {
      errno = EEXIST;
      return -1;
    }
    if (errno != ENOENT) {
      return -1;
    }
  }
  return rename(from, to);
}
static size_t stdio_read(void* buf, size_t n, void* f) {
  return fread(buf, 1, n, (FILE*)f);
}
static int stdio_read_error(void* f) {
  return ferror((FILE*)f);
}
static size_t stdio_write(const void* buf, size_t n, void* f) {
  return fwrite(buf, 1, n, (FILE*)f);
}
static int stdio_flush(void* f) {
  if (fflush((FILE*)f) != 0 || ferror((FILE*)f)) {
    return -1;
  }
  return fsync(fileno((FILE*)f));
}
static int stdio_close(void* f) {
  return fclose((FILE*)f);
}

const gtavi_prefs_fs gtavi_prefs_stdio = {
    stdio_open,  stdio_read,  stdio_read_error, stdio_write,
    stdio_flush, stdio_close, stdio_rename,     remove,
};

static uint32_t fail(gtavi_prefs_replace_info* info, uint32_t state, int stage, int err) {
  info->state = state;
  info->stage = stage;
  info->err = err;
  return state;
}

// `text` into `tmp`, flushed and closed without error, then renamed to `to`. Returns 0, or the
// stage that failed with *err set; the temporary is removed on failure.
int gtavi_prefs_write_whole(const gtavi_prefs_fs* fs, const char* tmp, const char* to,
                            const char* text, size_t len, int* err) {
  errno = 0;
  void* f = fs->open(tmp, "wb");
  if (!f) {
    *err = errno;
    return GTAVI_PREFS_STAGE_OPEN;
  }
  int stage = 0;
  errno = 0;
  if (fs->write(text, len, f) != len) {
    stage = GTAVI_PREFS_STAGE_WRITE;
    *err = errno;
  } else if (fs->flush(f) != 0) {
    stage = GTAVI_PREFS_STAGE_FLUSH;
    *err = errno;
  }
  errno = 0;
  if (fs->close(f) != 0 && !stage) {
    stage = GTAVI_PREFS_STAGE_CLOSE;  // a late write error: the temporary may be incomplete
    *err = errno;
  }
  if (!stage) {
    errno = 0;
    if (fs->rename(tmp, to) != 0) {
      stage = GTAVI_PREFS_STAGE_RENAME;
      *err = errno;
    }
  }
  if (stage) {
    fs->remove(tmp);
  }
  return stage;
}

// "<dir>/prefs.ini" gives "<dir>/<stem>.ini" for the file `file` beside it.
static int sibling_path(char* out, size_t cap, const char* path, int file) {
  if (file == GTAVI_PREFS_FILE_PREFS) {
    const int k = snprintf(out, cap, "%s", path);
    return k > 0 && (size_t)k < cap;
  }
  const char* slash = strrchr(path, '/');
  const int dir = slash ? (int)(slash - path + 1) : 0;
  const int k = snprintf(out, cap, "%.*s%s.ini", dir, path, gtavi_prefs_file_stems[file]);
  return k > 0 && (size_t)k < cap;
}

// Keep the bytes of `path` in <stem>.original.ini unless a copy already exists. Returns 0
// (*made = 1 when this call wrote it), or the stage that failed with *err set.
static int keep_original(const gtavi_prefs_fs* fs, const char* path, const char* text, size_t len,
                         int* made, int* err) {
  char copy[280], tmp[292];
  const char* dot = strrchr(path, '.');
  if (snprintf(copy, sizeof(copy), "%.*s.original.ini", (int)(dot - path), path) >=
          (int)sizeof(copy) ||
      snprintf(tmp, sizeof(tmp), "%s.tmp", copy) >= (int)sizeof(tmp)) {
    *err = ENAMETOOLONG;
    return GTAVI_PREFS_STAGE_OPEN;
  }
  errno = 0;
  void* f = fs->open(copy, "rb");
  if (f) {
    // Only a nonempty file can be an original that lacked a last line ending.
    char byte;
    const int bad = fs->read(&byte, 1, f) != 1 || fs->read_error(f);
    *err = bad ? (errno ? errno : EIO) : 0;
    fs->close(f);
    return bad ? GTAVI_PREFS_STAGE_READ : 0;
  }
  if (errno != ENOENT) {
    *err = errno ? errno : EIO;  // it may exist: not ours to overwrite
    return GTAVI_PREFS_STAGE_READ;
  }
  const int stage = gtavi_prefs_write_whole(fs, tmp, copy, text, len, err);
  *made = !stage;
  return stage;
}

// One previous file, whole, into `old`: 1 when read, 0 when missing; otherwise the failure is set
// in info and returned as a negative state.
static int read_old(const gtavi_prefs_fs* fs, const char* path, char* old, size_t cap, size_t* len,
                    gtavi_prefs_replace_info* info) {
  errno = 0;
  void* in = fs->open(path, "rb");
  if (!in) {
    if (errno == ENOENT) {
      *len = 0;
      return 0;
    }
    return -(int)fail(info, GTAVI_PREFS_SYNC_IO, GTAVI_PREFS_STAGE_READ, errno);
  }
  size_t n = 0;
  for (;;) {
    const size_t got = fs->read(old + n, cap - n, in);
    n += got;
    if (got == 0 || n == cap) {
      break;
    }
  }
  const int bad = fs->read_error(in);
  const int err = errno;
  fs->close(in);  // read-only: a close error loses nothing
  if (bad) {
    return -(int)fail(info, GTAVI_PREFS_SYNC_IO, GTAVI_PREFS_STAGE_READ, err ? err : EIO);
  }
  *len = n;
  if (n == cap) {
    return -(int)fail(info, GTAVI_PREFS_SYNC_CAPACITY, GTAVI_PREFS_STAGE_READ, EFBIG);
  }
  return 1;
}

// A hash of `file`'s text as the block gives it, with nothing carried: what a held file is compared
// by. Returns 0 when the text cannot be formatted.
static int held_text(const gtavi_prefs* p, int file, char* text, size_t cap, uint64_t* hash) {
  const int n =
      gtavi_prefs_format_file(p, file, NULL, 0, GTAVI_PREFS_OLD_OWN, text, cap, NULL, NULL);
  uint64_t h = 0xcbf29ce484222325ull;  // FNV-1a
  for (int i = 0; i < n; ++i) {
    h = (h ^ (unsigned char)text[i]) * 0x100000001b3ull;
  }
  *hash = h;
  return n > 0;
}

// One file into `text` for the loader: 1 when read whole, 0 when missing, -1 when the open or a
// read failed (*err set; *len what was read before the error). A cut last line, at the buffer's
// end or at the error, is never parsed: a shortened token or number can still look valid.
static int load_text(const gtavi_prefs_fs* fs, const char* path, char* text, size_t cap,
                     size_t* len, int* truncated, int* err) {
  *len = 0;
  errno = 0;
  void* in = fs->open(path, "rb");
  if (!in) {
    *err = errno ? errno : EIO;
    return errno == ENOENT ? 0 : -1;
  }
  size_t n = 0;
  for (;;) {
    const size_t got = fs->read(text + n, cap - n, in);
    n += got;
    if (got == 0 || n == cap) {
      break;
    }
  }
  const int bad = fs->read_error(in);
  *err = bad ? (errno ? errno : EIO) : 0;
  fs->close(in);
  *truncated = n == cap;
  if (bad || *truncated) {
    while (n > 0 && text[n - 1] != '\n') {
      --n;
    }
  }
  *len = n;
  return bad ? -1 : 1;
}

// Load and replacement run serially, one file at a time.
static struct {
  char old[GTAVI_PREFS_TEXT_MAX + 1];
  char text[GTAVI_PREFS_TEXT_MAX];
  char rej[GTAVI_PREFS_TEXT_MAX];
  gtavi_prefs was;
} s_buffers;

static void hold_file(gtavi_prefs_hold* h, int file, int kind, int line, int other) {
  if (!(h->files & GTAVI_PREFS_HOLD_BIT(file))) {
    h->reason[file] = (gtavi_prefs_hold_reason){kind, line, other};
    h->files |= GTAVI_PREFS_HOLD_BIT(file);
  }
}

static void load_pass(gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                      gtavi_prefs_load_info* info, gtavi_prefs_load_fn each) {
  char name[256];
  gtavi_prefs_init(p);
  memset(info->file, 0, sizeof(info->file));
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    gtavi_prefs_load_file* f = &info->file[i];
    char* text = s_buffers.text;
    int got = -1;
    if (!sibling_path(name, sizeof(name), path, i)) {
      f->state = GTAVI_PREFS_LOAD_UNREADABLE;
      f->err = ENAMETOOLONG;
    } else {
      got = load_text(fs, name, text, GTAVI_PREFS_TEXT_MAX, &f->len, &f->truncated, &f->err);
      f->state = got > 0    ? GTAVI_PREFS_LOAD_READ
                 : got == 0 ? GTAVI_PREFS_LOAD_ABSENT
                            : GTAVI_PREFS_LOAD_UNREADABLE;
    }
    if (got != 0) {
      gtavi_prefs_parse_own(p, i, text, f->len, &f->rep);
      info->hold.newer |= f->rep.newer;
    }
    if (f->state == GTAVI_PREFS_LOAD_READ && f->truncated) {
      f->err = EFBIG;  // its last line, cut at the buffer, was not parsed
    }
    if (f->state == GTAVI_PREFS_LOAD_UNREADABLE || f->truncated) {
      if (!(info->hold.unread & GTAVI_PREFS_HOLD_BIT(i))) {
        info->hold.err[i] = f->err;
      }
      info->hold.unread |= GTAVI_PREFS_HOLD_BIT(i);
      hold_file(&info->hold, i, GTAVI_PREFS_HOLD_READ, 0, 0);
      if (f->rep.last_build) {  // the lines that were not read may be this build's parts
        p->builds[f->rep.last_build - 1].slot_total |= GTAVI_PREFS_SLOTS_UNREAD;
      }
    }
    if (f->rep.misplaced_line) {
      hold_file(&info->hold, i,
                f->rep.misplaced_setting ? GTAVI_PREFS_HOLD_SETTING : GTAVI_PREFS_HOLD_RECORD,
                f->rep.misplaced_line, f->rep.misplaced_owner);
    }
    if (each) {
      each(i, f, p);
    }
  }
}

void gtavi_prefs_load(gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                      gtavi_prefs_load_info* info, gtavi_prefs_load_fn each) {
  memset(info, 0, sizeof(*info));
  load_pass(p, path, fs, info, each);
  if (info->hold.unread) {
    load_pass(p, path, fs, info, each);
  }
  if (info->hold.files & GTAVI_PREFS_HOLD_BIT(GTAVI_PREFS_FILE_PREFS)) {
    // The lists need only the layout when misplaced records in prefs.ini are the sole problem.
    const int prefs = GTAVI_PREFS_FILE_PREFS;
    const int record_only = info->hold.files == GTAVI_PREFS_HOLD_BIT(prefs) &&
                            info->hold.reason[prefs].kind == GTAVI_PREFS_HOLD_RECORD &&
                            !info->hold.unread && !info->hold.newer && info->file[prefs].rep.version == 7;
    if (!record_only) {
      info->hold.files = GTAVI_PREFS_HOLD_ALL;
    }
  }
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    if (info->hold.files & GTAVI_PREFS_HOLD_BIT(i)) {
      held_text(p, i, s_buffers.text, sizeof(s_buffers.text), &info->hold.loaded[i]);
    }
  }
}

// The lines of `old` this build cannot read, under a header naming the file, into `rej` (*len
// its length). Returns how many lines, or a negative state when they do not fit.
static int rejected_text(int file, const char* old, size_t n, char* rej, size_t cap,
                         size_t* len, gtavi_prefs_replace_info* info) {
  const int k =
      snprintf(rej, cap,
               "# Lines GTAVIMenu could not read in %s.ini, copied here before it wrote that "
               "file again.\n"
               "# Mend a line and paste it back into %s.ini while the game is closed. The "
               "next such copy replaces this file.\n",
               gtavi_prefs_file_stems[file], gtavi_prefs_file_stems[file]);
  int lost = 0;
  const size_t head = k > 0 ? (size_t)k : 0;
  const int lines = gtavi_prefs_rejected_own(old, n, file, rej + head, cap - head, &lost);
  if (lost) {
    return -(int)fail(info, GTAVI_PREFS_SYNC_CAPACITY, GTAVI_PREFS_STAGE_FORMAT, EFBIG);
  }
  *len = head + strlen(rej + head);
  return lines;
}

// The outcome once every file not held is written: GTAVI_PREFS_SYNC_OK while the block's text for
// every held file is still its text as loaded.
static uint32_t held_outcome(const gtavi_prefs* p, const gtavi_prefs_hold* hold, char* text,
                             size_t cap, gtavi_prefs_replace_info* info) {
  int err = 0;
  for (int i = 0; hold && i < GTAVI_PREFS_FILE_COUNT; ++i) {
    uint64_t now = 0;
    if ((hold->files & GTAVI_PREFS_HOLD_BIT(i)) &&
        (!held_text(p, i, text, cap, &now) || now != hold->loaded[i])) {
      info->held |= GTAVI_PREFS_HOLD_BIT(i);
    }
    if ((hold->unread & GTAVI_PREFS_HOLD_BIT(i)) && !err) {
      err = hold->err[i] ? hold->err[i] : EIO;
    }
  }
  if (info->held) {
    return fail(info, GTAVI_PREFS_SYNC_HELD, GTAVI_PREFS_STAGE_HELD, err);
  }
  info->stage = GTAVI_PREFS_STAGE_DONE;
  info->state = GTAVI_PREFS_SYNC_OK;
  return GTAVI_PREFS_SYNC_OK;
}

uint32_t gtavi_prefs_replace(const gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                             gtavi_prefs_replace_info* info) {
  return gtavi_prefs_replace_held(p, path, fs, NULL, info);
}

uint32_t gtavi_prefs_replace_held(const gtavi_prefs* p, const char* path, const gtavi_prefs_fs* fs,
                                  const gtavi_prefs_hold* hold, gtavi_prefs_replace_info* info) {
  // One byte more than the text buffer: a previous file that fills it is too large to carry.
  char* old = s_buffers.old;
  char* text = s_buffers.text;
  char* rej = s_buffers.rej;
  // The list files are written before prefs.ini: a failure part way leaves prefs.ini as it was.
  static const int k_order[GTAVI_PREFS_FILE_COUNT] = {
      GTAVI_PREFS_FILE_STATE,    GTAVI_PREFS_FILE_PLACES,  GTAVI_PREFS_FILE_BUILDS,
      GTAVI_PREFS_FILE_LOADOUTS, GTAVI_PREFS_FILE_OUTFITS, GTAVI_PREFS_FILE_PREFS};
  char names[GTAVI_PREFS_FILE_COUNT][256];
  char rpath[280];
  char tmp[292];
  memset(info, 0, sizeof(*info));
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    if (!sibling_path(names[i], sizeof(names[i]), path, i) || strlen(names[i]) + 4 >= sizeof(tmp)) {
      return fail(info, GTAVI_PREFS_SYNC_IO, GTAVI_PREFS_STAGE_OPEN, ENAMETOOLONG);
    }
  }

  if (hold && hold->newer) {
    // Known at load, perhaps in a file not read whole since: nothing is replaced.
    return fail(info, GTAVI_PREFS_SYNC_NEWER, GTAVI_PREFS_STAGE_READ, 0);
  }
  const unsigned held = hold ? hold->files & GTAVI_PREFS_HOLD_ALL : 0;
  if (held == GTAVI_PREFS_HOLD_ALL) {
    return held_outcome(p, hold, text, sizeof(s_buffers.text), info);
  }

  // 1. prefs.ini, whole. Missing is fine; unreadable or partly read is not (its newer records
  //    could not be carried, so replacing it could lose them).
  size_t len0 = 0;
  const int found = read_old(fs, path, old, sizeof(s_buffers.old), &len0, info);
  if (found < 0) {
    return info->state;
  }
  gtavi_prefs_report rep;
  gtavi_prefs_init(&s_buffers.was);
  gtavi_prefs_parse_own(&s_buffers.was, GTAVI_PREFS_FILE_PREFS, old, len0, &rep);
  info->old_len = len0;
  info->old_version = found ? rep.version : 0;
  if (rep.newer) {
    // A grammar this build cannot write: whatever it wrote would lose what it could not read.
    return fail(info, GTAVI_PREFS_SYNC_NEWER, GTAVI_PREFS_STAGE_READ, 0);
  }
  if ((held & GTAVI_PREFS_HOLD_BIT(GTAVI_PREFS_FILE_PREFS)) && rep.version != 7) {
    // A held prefs.ini must still confirm its version before any list is replaced.
    return fail(info, GTAVI_PREFS_SYNC_IO, GTAVI_PREFS_STAGE_READ, EINVAL);
  }
  const int damaged0 = rep.damaged;

  // 2. Every file formatted with its previous text's newer groups, or nothing is written. Each is
  //    read again when it is written, so one buffer serves.
  for (int pass = 0; pass < 2; ++pass) {
    for (int k = 0; k < GTAVI_PREFS_FILE_COUNT; ++k) {
      const int i = k_order[k];
      if (held & GTAVI_PREFS_HOLD_BIT(i)) {
        continue;  // held files are never rewritten
      }
      size_t n = 0;
      const int got = read_old(fs, names[i], old, sizeof(s_buffers.old), &n, info);
      if (got < 0) {
        return info->state;
      }
      if (got && i != GTAVI_PREFS_FILE_PREFS) {
        gtavi_prefs_init(&s_buffers.was);
        gtavi_prefs_parse_own(&s_buffers.was, i, old, n, &rep);
        if (rep.newer) {
          return fail(info, GTAVI_PREFS_SYNC_NEWER, GTAVI_PREFS_STAGE_READ, 0);
        }
      }
      int carried = 0, dropped = 0;
      // Misplaced groups stay where they are even when the caller supplies no load mask.
      const int len =
          gtavi_prefs_format_file(p, i, got ? old : NULL, n, GTAVI_PREFS_OLD_OWN_STAY, text,
                                  sizeof(s_buffers.text), &carried, &dropped);
      if (len <= 0 || dropped) {
        info->dropped += dropped;
        return fail(info, GTAVI_PREFS_SYNC_CAPACITY, GTAVI_PREFS_STAGE_FORMAT, 0);
      }
      // 3. The lines this build cannot read, kept beside the file before it is written again.
      size_t rlen = 0;
      int rlines = 0;
      if (got) {
        const char* dot = strrchr(names[i], '.');
        snprintf(rpath, sizeof(rpath), "%.*s.rejected.ini", (int)(dot - names[i]), names[i]);
        rlines = rejected_text(i, old, n, rej, sizeof(s_buffers.rej), &rlen, info);
        if (rlines < 0) {
          return info->state;
        }
      }
      if (pass == 0) {
        info->carried += carried;
        if (got) {
          info->old_damaged += i == GTAVI_PREFS_FILE_PREFS ? damaged0 : rep.damaged;
        }
        continue;
      }
      if (i == GTAVI_PREFS_FILE_PREFS) {
        info->len = len;
      }
      if (got && n == (size_t)len && memcmp(old, text, n) == 0) {
        continue;  // unchanged: not written again
      }
      int err = 0;
      // A missing line end can be a hand edit or a cut in a valid number. Keep the first original
      // before the file is written again.
      if (got && n && old[n - 1] != '\n' && old[n - 1] != '\r') {
        int made = 0;
        const int stage = keep_original(fs, names[i], old, n, &made, &err);
        if (stage) {
          return fail(info, GTAVI_PREFS_SYNC_IO, stage, err);
        }
        if (made) {
          info->originals |= GTAVI_PREFS_HOLD_BIT(i);
        }
      }
      if (rlines) {
        snprintf(tmp, sizeof(tmp), "%s.tmp", rpath);
        const int stage = gtavi_prefs_write_whole(fs, tmp, rpath, rej, rlen, &err);
        if (stage) {
          return fail(info, GTAVI_PREFS_SYNC_IO, stage, err);
        }
        info->rejected += rlines;
      }
      // 4. A temporary, written, flushed and closed without error, then renamed over the file.
      snprintf(tmp, sizeof(tmp), "%s.tmp", names[i]);
      const int stage = gtavi_prefs_write_whole(fs, tmp, names[i], text, (size_t)len, &err);
      if (stage) {
        return fail(info, GTAVI_PREFS_SYNC_IO, stage, err);
      }
      info->written++;
    }
  }
  return held_outcome(p, hold, text, sizeof(s_buffers.text), info);
}
