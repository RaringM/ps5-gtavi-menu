// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// gtavi_arm_menu puts the menu into a running game; the daemon calls it once per game process.
//
// It makes the game map a region of its own, relocates the embedded worker object into it (code
// first, then its data, the gtavi_worker_mem at the top), makes the region executable, and then
// installs three hooks: the pad read's import slot, the HUD movie's OnAcquire slot and, last, a
// jump at the frame-hook target to a small thunk that calls the worker once a frame. Only thunks
// run in the "cave", unused space at the end of the game's own code: that memory is execute-only,
// so nothing there may be read or written by the menu. Everything goes through the kernel's read
// and write of the process; the game is never stopped.

#include "worker_arm.h"
#include "arm_flags.h"
#include "cave_canary.h"
#include "cave_mmap_probe.h"
#include "cave_worker_reloc.h"
#include "generated/menu_settings_tables.h"
#include "hud_movie.h"
#include "loader/prefs/menu_paths.h"
#include "loader/prefs/menu_prefs_file.h"
#include "menu/core/menu_prefs.h"
#include "menu/core/worker_core.h"
#include "menu/core/worker_home.h"
#include "menu/present/hud_hook.h"
#include "menu/present/pad_hook.h"
#include "menu/ui/menu_theme.h"
#include "menu/ui/menu_theme_ini.h"
#include "platform/platform.h"
#include "target/target.h"

#if !defined(GTAVI_ARM_MMAP) || !defined(GTAVI_ARM_PAD_HOOK) || !defined(GTAVI_ARM_HUD_HOOK)
#error "every build maps a region of its own and installs the pad and HUD hooks"
#endif

#ifndef GTAVI_ARM_MMAP_SIZE
// Keep the region size on one line so tools can read the definition.
#define GTAVI_ARM_MMAP_SIZE 0x200000u
#endif
#define GTAVI_ARM_MMAP_PAGE_SIZE 0x4000u
// The release's gate, result and done: the three words after Phase A's in the checked window.
#define RELEASE_GATE_LIVE (GTAVI_ARM_SCRATCH_LIVE + 24u)
#define RELEASE_RESULT_LIVE (GTAVI_ARM_SCRATCH_LIVE + 32u)
#define RELEASE_DONE_LIVE (GTAVI_ARM_SCRATCH_LIVE + 40u)
#define RELEASE_SCRATCH_LEN 24u
_Static_assert(GTAVI_ARM_SCRATCH_GATE_LIVE == GTAVI_ARM_SCRATCH_LIVE &&
                   GTAVI_ARM_SCRATCH_LEN == 24u,
               "Phase A's words are the window's first 24 bytes");
_Static_assert(24u + RELEASE_SCRATCH_LEN <= GTAVI_ARM_SCRATCH_CHECK_LEN,
               "the release's words end inside the window every arm checks zero");

// The worker object bytes (generated from worker_blob.o by embed_object.py at build time).
#include "worker_blob_obj.h"

#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// Live address of every native the worker calls, indexed like gtavi_worker_mem.nat.
static const uint64_t k_native_live[GTAVI_N_COUNT] = {
#define GTAVI_NATIVE(id, live) [GTAVI_N_##id] = (live),
#include "menu/game/worker_natives.def"
#undef GTAVI_NATIVE
};

#define CAVE_LIVE 0x093692dcULL
#define FRAME_COUNTER_LIVE 0x0eb99614ULL
#define STEAL_LEN 6u
// Bytes at the cave the loader's entry code may use; the mapping thunk is the longest.
#define THUNK_RESERVE 160u
// The process backend copies page by page, each in one call, so a loader that is stopped leaves a
// whole thunk there or none.
_Static_assert((CAVE_LIVE & 0xfffu) + THUNK_RESERVE <= 0x1000u, "the thunks stay inside one page");

// The region is one anonymous mapping, code first, then data (test_shipped_blob_fits_mmap_budget
// holds the built blob to both parts), with the worker memory at its top.
#define GTAVI_ARM_MMAP_CODE_SIZE 0xc0000u
#define CODE_CAP GTAVI_ARM_MMAP_CODE_SIZE
#define DATA_CAP (GTAVI_ARM_MMAP_SIZE - GTAVI_ARM_MMAP_CODE_SIZE)
_Static_assert(GTAVI_ARM_MMAP_CODE_SIZE % GTAVI_ARM_MMAP_PAGE_SIZE == 0,
               "split must be page aligned");
_Static_assert(GTAVI_ARM_MMAP_CODE_SIZE < GTAVI_ARM_MMAP_SIZE, "data needs room");
_Static_assert(GTAVI_MEM_HOME_ALIGN == GTAVI_ARM_MMAP_PAGE_SIZE, "mem home is page aligned");
_Static_assert(GTAVI_MEM_HOME_OFF(GTAVI_ARM_MMAP_SIZE) >= GTAVI_ARM_MMAP_CODE_SIZE,
               "the mem home must sit in the data part");

void gtavi_logf(const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  vprintf(fmt, args);
  va_end(args);
  putchar('\n');
}

static const uint8_t kExpected[GTAVI_FRAME_HOOK_STOLEN_LEN] = {GTAVI_FRAME_HOOK_STOLEN_BYTES};

// The app id of the game this attempt is for, 0 once that game is gone. It is unique per launch. A
// pid is not enough: a later process can get the same one, and the SDK remembers the kernel address
// it found for a pid and never looks again, so a call for a game that is gone reaches whatever the
// kernel keeps there now.
static uint64_t s_appid;

// Whether the game is still that one. Asked before every access below; after the first "no" the
// attempt touches nothing any more.
static int same_game(int pid) {
  if (s_appid && gtavi_proc_app_id(pid) != s_appid) {
    s_appid = 0;
    printf("the game with pid %d is gone: nothing more is read or written\n", pid);
  }
  return s_appid != 0;
}

// A read can report success and copy nothing. So the buffer is filled first with a byte that is no
// zero, no flag and no address of the game's: such a read never looks like a free place, a finished
// call or a value. A failed read leaves the same bytes, whatever was in the buffer before.
static int game_read(int pid, uintptr_t addr, void* buf, size_t n) {
  memset(buf, 0xa5, n);
  return same_game(pid) ? gtavi_proc_read_nostop(pid, addr, buf, n) : -1;
}

static int game_write(int pid, uintptr_t addr, const void* buf, size_t n) {
  return same_game(pid) ? gtavi_proc_write_nostop(pid, addr, buf, n) : -1;
}

static int prot_read(int pid, uint64_t entry, int which, uint8_t* out) {
  return same_game(pid) ? gtavi_plat_map_prot_read(entry, which, out) : -1;
}

static int prot_write(int pid, uint64_t entry, int which, uint8_t value) {
  return same_game(pid) ? gtavi_plat_map_prot_write(entry, which, value) : -1;
}

// Whether the game holds these bytes (at most THUNK_RESERVE) at addr.
static int game_holds(int pid, uint64_t addr, const void* bytes, size_t n) {
  uint8_t now[THUNK_RESERVE];
  return game_read(pid, (uintptr_t)addr, now, n) == 0 && memcmp(now, bytes, n) == 0;
}

// Put a hook or a jump over one of the game's own entries. Returns the write's result. A write that
// reports a failure can have landed, so `may_hold` is false only when the game was already gone and
// nothing was written.
static int write_entry(int pid, uint64_t addr, const void* bytes, size_t n, int* may_hold) {
  const int rc = game_write(pid, (uintptr_t)addr, bytes, n);
  *may_hold = s_appid != 0;
  return rc;
}

// Large external writes go in chunks: a single kernel_proc_copyin of about 42 KB hangs, writes of a
// few KB go through.
#define GTAVI_WRITE_CHUNK 4096u
static int write_chunked(int pid, uint64_t addr, const void* buf, size_t n) {
  const uint8_t* p = (const uint8_t*)buf;
  size_t off = 0;
  while (off < n) {
    size_t c = n - off;
    if (c > GTAVI_WRITE_CHUNK) {
      c = GTAVI_WRITE_CHUNK;
    }
    if (game_write(pid, (uintptr_t)(addr + off), p + off, c) != 0) {
      return -1;
    }
    off += c;
  }
  return 0;
}

// Write a thunk at CAVE_LIVE, before any jump leads there. A write can report success and not have
// landed, and a game thread would then run into whatever is there: only what reads back counts.
static int write_thunk(int pid, const uint8_t* thunk, size_t n) {
  if (game_write(pid, (uintptr_t)CAVE_LIVE, thunk, n) != 0) {
    printf("thunk write failed: %s\n", gtavi_proc_last_error());
    return -1;
  }
  if (!game_holds(pid, CAVE_LIVE, thunk, n)) {
    printf("thunk does not read back as written\n");
    return -1;
  }
  return 0;
}

// The three thunks a start writes at CAVE_LIVE, `out` holding THUNK_RESERVE bytes. Each returns its
// length, or -1.
static int build_map_thunk(uint8_t* out, uint64_t gadget, uint32_t size) {
  return gtavi_cave_mmap_probe_build_xo(out, THUNK_RESERVE, CAVE_LIVE, GTAVI_ARM_SCRATCH_GATE_LIVE,
                                        GTAVI_ARM_SCRATCH_RESULT_LIVE, GTAVI_ARM_SCRATCH_DONE_LIVE,
                                        (uint64_t)GTAVI_FRAME_HOOK_TARGET + STEAL_LEN, gadget, size,
                                        0, kExpected, STEAL_LEN);
}

static int build_worker_thunk(uint8_t* out, uint64_t gate, uint64_t mem_addr, uint64_t worker) {
  return gtavi_frame_hook_build_draw_thunk_abs(
      out, THUNK_RESERVE, CAVE_LIVE, FRAME_COUNTER_LIVE, gate, mem_addr, worker,
      (uint64_t)GTAVI_FRAME_HOOK_TARGET + STEAL_LEN, kExpected, STEAL_LEN);
}

static int build_release_thunk(uint8_t* out, uint64_t gadget, uint64_t region, uint32_t size) {
  return gtavi_cave_munmap_build_xo(
      out, THUNK_RESERVE, CAVE_LIVE, RELEASE_GATE_LIVE, RELEASE_RESULT_LIVE, RELEASE_DONE_LIVE,
      (uint64_t)GTAVI_FRAME_HOOK_TARGET + STEAL_LEN, gadget, region, size, 0, kExpected, STEAL_LEN);
}

// Phase A scratch check (check-before-write): the 64-byte window at GTAVI_ARM_SCRATCH_LIVE must
// read zero. On a nonzero read it prints the bytes and whether they look like a menu Phase A
// leftover (gate=1, a plausible result, done=1), and returns -1: the caller refuses.
static int check_scratch_zero(int pid, const char* when, uint8_t* buf) {
  if (game_read(pid, (uintptr_t)GTAVI_ARM_SCRATCH_LIVE, buf, GTAVI_ARM_SCRATCH_CHECK_LEN) != 0) {
    printf("Phase A scratch %#llx unreadable %s: %s -- refusing\n",
           (unsigned long long)GTAVI_ARM_SCRATCH_LIVE, when, gtavi_proc_last_error());
    return -1;
  }
  int nonzero = 0;
  for (unsigned i = 0; i < GTAVI_ARM_SCRATCH_CHECK_LEN; ++i) {
    nonzero += buf[i] != 0;
  }
  if (!nonzero) {
    printf("Phase A scratch %#llx (%u bytes) reads zero %s\n",
           (unsigned long long)GTAVI_ARM_SCRATCH_LIVE, GTAVI_ARM_SCRATCH_CHECK_LEN, when);
    return 0;
  }
  uint64_t gate = 0, result = 0, done = 0;
  memcpy(&gate, buf, 8);
  memcpy(&result, buf + 8, 8);
  memcpy(&done, buf + 16, 8);
  const int menu_like =
      (gate & 0xff) == 1 && (done & 0xff) == 1 && gtavi_mmap_probe_result_plausible(result);
  const int release_like = buf[24] == 1;  // the release's gate
  printf("Phase A scratch %#llx NOT zero %s (%d nonzero byte(s); %s):",
         (unsigned long long)GTAVI_ARM_SCRATCH_LIVE, when, nonzero,
         menu_like      ? "matches a menu Phase A pattern"
         : release_like ? "matches a menu release pattern"
                        : "not a menu Phase A pattern");
  for (unsigned i = 0; i < GTAVI_ARM_SCRATCH_CHECK_LEN; ++i) {
    printf("%s%02x", (i % 16) ? "" : " ", buf[i]);
  }
  printf(" -- refusing (use a fresh game process)\n");
  return -1;
}

// Region check (check-before-write): `len` bytes at `addr` in the fresh MAP_ANON region must read
// zero before the arm writes there. Bulk reads are fine (only large writes stall).
static int check_region_zero(int pid, uint64_t addr, size_t len, const char* what) {
  static uint8_t buf[16384];
  for (size_t off = 0; off < len; off += sizeof(buf)) {
    const size_t n = len - off < sizeof(buf) ? len - off : sizeof(buf);
    if (game_read(pid, (uintptr_t)(addr + off), buf, n) != 0) {
      printf("%s %#llx unreadable at +%zu: %s -- refusing\n", what, (unsigned long long)addr, off,
             gtavi_proc_last_error());
      return -1;
    }
    for (size_t i = 0; i < n; ++i) {
      if (buf[i] != 0) {
        printf("%s %#llx not zero before the first write (byte %zu = %#x) -- refusing\n", what,
               (unsigned long long)addr, off + i, buf[i]);
        return -1;
      }
    }
  }
  printf("%s %#llx reads zero (%zu bytes)\n", what, (unsigned long long)addr, len);
  return 0;
}

// Build the theme from the defaults plus GTAVI_THEME_INI_PATH (if present) into mem.theme_cfg.
// Bad lines are skipped and reported, never fatal. A file that is missing, cannot be read or is
// larger than GTAVI_THEME_TEXT_MAX keeps the built-in theme; the load notice names the last two.
static int s_theme_state;
static int s_theme_err;

static void load_theme_config(gtavi_worker_mem* mem) {
  static char text[GTAVI_THEME_TEXT_MAX + 1];  // one byte more, so a larger file is seen
  s_theme_state = GTAVI_THEME_READ;
  s_theme_err = 0;
  FILE* f = fopen(GTAVI_THEME_INI_PATH, "rb");
  if (!f) {
    s_theme_err = errno;
    s_theme_state = s_theme_err == ENOENT ? GTAVI_THEME_MISSING : GTAVI_THEME_UNREADABLE;
    if (s_theme_state == GTAVI_THEME_MISSING) {
      printf("theme: %s not found, using the built-in theme\n", GTAVI_THEME_INI_PATH);
    } else {
      printf("theme: %s could not be opened (errno %d), using the built-in theme\n",
             GTAVI_THEME_INI_PATH, s_theme_err);
    }
    return;
  }
  errno = 0;
  size_t len = fread(text, 1, sizeof(text), f);
  const int failed = ferror(f);
  const int err = errno ? errno : EIO;
  fclose(f);
  if (failed) {
    s_theme_state = GTAVI_THEME_UNREADABLE;
    s_theme_err = err;
    printf("theme: %s could not be read (errno %d), using the built-in theme\n",
           GTAVI_THEME_INI_PATH, err);
    return;
  }
  if (len > GTAVI_THEME_TEXT_MAX) {
    s_theme_state = GTAVI_THEME_TOO_LARGE;
    printf("theme: %s is larger than %d bytes, using the built-in theme\n", GTAVI_THEME_INI_PATH,
           GTAVI_THEME_TEXT_MAX);
    return;
  }
  gtavi_menu_theme_defaults(&mem->theme_cfg);
  gtavi_theme_ini_report rep;
  gtavi_menu_theme_ini_apply(&mem->theme_cfg, text, len, &rep);
  mem->theme_cfg_set = 1;
  printf("theme: %s applied %d key(s), skipped %d", GTAVI_THEME_INI_PATH, rep.applied,
         rep.rejected);
  if (rep.first_bad_line) {
    printf(" (first skipped: line %d '%s')", rep.first_bad_line, rep.first_bad_key);
  }
  printf("\n");
}

static void report_prefs_lines(const gtavi_prefs_report* rep, int truncated) {
  if (rep->first_bad_line) {
    printf(" (first skipped: line %d '%s'; %d kept as written, %d not read and not kept)",
           rep->first_bad_line, rep->first_bad_key, rep->unknown, rep->damaged);
  }
  if (rep->unread) {
    printf(" (%d with a word this build does not read, first '%s')", rep->unread,
           rep->first_unread);
  }
  printf("%s%s\n", rep->newer ? " [written by a newer version of the menu]" : "",
         truncated ? " [file truncated at " GTAVI_PREFS_STR(GTAVI_PREFS_TEXT_MAX) " bytes]" : "");
}

// What the last read of the files could not take, for the daemon's message at load.
static int s_prefs_damaged;
static int s_prefs_conflict;
static int s_prefs_newer;
static int s_prefs_unread;
static char s_prefs_unread_first[64];
static gtavi_prefs_hold s_prefs_hold;
static int s_prefs_language;

static void note_prefs_report(const char* stem, const gtavi_prefs_report* rep) {
  s_prefs_damaged += rep->damaged - rep->conflict;
  s_prefs_conflict += rep->conflict;
  s_prefs_newer |= rep->newer;
  if (rep->unread && !s_prefs_unread) {
    snprintf(s_prefs_unread_first, sizeof(s_prefs_unread_first), "%s.ini: %s", stem,
             rep->first_unread);
  }
  s_prefs_unread += rep->unread;
}

static void log_prefs_file(int file, const gtavi_prefs_load_file* f, const gtavi_prefs* p) {
  char path[96];
  snprintf(path, sizeof(path), GTAVI_DATA_DIR "/%s.ini", gtavi_prefs_file_stems[file]);
  switch (f->state) {
    case GTAVI_PREFS_LOAD_ABSENT:
      if (file == GTAVI_PREFS_FILE_PREFS) {
        printf("prefs: %s not found, starting empty\n", GTAVI_PREFS_PATH);
      }
      return;
    case GTAVI_PREFS_LOAD_UNREADABLE:
      printf("prefs: %s could not be read (errno %d, %zu byte(s) read): not written this session\n",
             path, f->err, f->len);
      if (f->len == 0) {
        return;
      }
      break;
    default:
      break;
  }
  if (file == GTAVI_PREFS_FILE_PREFS) {
    printf(
        "prefs: %s %u location(s), %u favourite(s), %u setting(s), %u build(s), skipped %d "
        "line(s)",
        GTAVI_PREFS_PATH, p->location_count, p->favorite_count, p->setting_count, p->build_count,
        f->rep.skipped);
  } else {
    printf("prefs: %s applied %d line(s), skipped %d", path, f->rep.applied, f->rep.skipped);
  }
  report_prefs_lines(&f->rep, f->truncated);
  if (f->truncated) {
    printf("prefs: %s is too large to read whole: not written this session\n", path);
  }
}

// Preferences from prefs.ini and the files beside it (gtavi_prefs_file_stems) into mem.prefs,
// before the first tick (gtavi_prefs_load). A missing file adds nothing; bad lines are skipped and
// reported, never fatal; a file that could not be read is held. The resident daemon writes the
// files back when the worker changes the block (menu_daemon.c).
static void load_prefs(gtavi_worker_mem* mem) {
  static gtavi_prefs_load_info info;
  s_prefs_damaged = 0;
  s_prefs_conflict = 0;
  s_prefs_newer = 0;
  s_prefs_unread = 0;
  gtavi_prefs_load(&mem->prefs, GTAVI_PREFS_PATH, &gtavi_prefs_stdio, &info, log_prefs_file);
  s_prefs_hold = info.hold;
  s_prefs_newer = s_prefs_hold.newer;  // either pass: the notice says what the writer will do
  // The menu marks what lasts this session only: the held files, or every file when a newer
  // version blocks every write.
  mem->prefs_held = s_prefs_hold.newer ? GTAVI_PREFS_HOLD_ALL : s_prefs_hold.files;
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    gtavi_prefs_report rep = info.file[i].rep;
    if (s_prefs_hold.files & GTAVI_PREFS_HOLD_BIT(i)) {
      rep.damaged = 0;  // never written, so its damaged lines are not moved aside
      rep.conflict = 0;
    }
    note_prefs_report(gtavi_prefs_file_stems[i], &rep);
  }
  s_prefs_language = -1;
  for (uint32_t i = 0; i < mem->prefs.setting_count && i < GTAVI_PREFS_SETTINGS; ++i) {
    if (mem->prefs.settings[i].id == GTAVI_PREFS_LANGUAGE) {
      s_prefs_language = (int)mem->prefs.settings[i].value;
    }
  }
  if (s_prefs_hold.files) {
    printf("prefs: held for this session (not written): mask %#x\n", s_prefs_hold.files);
  }
}

// Symbols the loader locates in the relocated blob. The blob is linked with only what these names
// reach: a name added here goes into WORKER_BLOB_ROOTS (make/profiles/production.mk) too.
#if defined(GTAVI_ARM_HUD_PRESENTER) && defined(GTAVI_ARM_HUD_PROBE)
#error "the HUD hook draws the menu (GTAVI_ARM_HUD_PRESENTER) or runs the probe, not both"
#endif
#if defined(GTAVI_ARM_HUD_PRESENTER)
#define ARM_NAME_COUNT 7
#elif defined(GTAVI_ARM_HUD_PROBE)
#define ARM_NAME_COUNT 6
#else
#define ARM_NAME_COUNT 5
#endif
enum {
  ARM_NAME_WORKER = 0,
  ARM_NAME_PAD_HOOK,
  ARM_NAME_PAD_CTX,
  ARM_NAME_HUD_HOOK,
  ARM_NAME_HUD_CTX,
  ARM_NAME_HUD_PROBE,
  ARM_NAME_HUD_PRESENTER,
};
static const char* const kArmNames[7] = {
    "gtavi_worker_tick",    "gtavi_pad_hook",    "gtavi_pad_hook_ctx_g", "gtavi_hud_hook",
    "gtavi_hud_hook_ctx_g", "gtavi_hud_probe_g", "gtavi_hud_presenter_g"};

// Not through game_read: the finder starts every value at 0, takes a 0 for "nothing there" and
// would follow a pointer of fill bytes.
static int read_game(void* user, uint64_t addr, void* out, size_t len) {
  const int pid = *(const int*)user;
  return same_game(pid) ? gtavi_proc_read_nostop(pid, (uintptr_t)addr, out, len) : -1;
}

// The movie the menu will draw in, or 0; the line says which, or which check refused (hud_movie.h).
static uint64_t arm_find_hud(int pid) {
  gtavi_hud_movie_report rep;
  char line[256];
  const uint64_t movie = gtavi_hud_movie_find(read_game, &pid, &rep);
  gtavi_hud_movie_describe(&rep, line, sizeof(line));
  printf("%s\n", line);
  return movie;
}

// What the steps of gtavi_arm_menu hand on to the ones after them. A value one step uses stays
// local to it.
typedef struct {
  uint64_t hud_object;  // the HUD movie, found before any write
  uint64_t code_base;
  uint32_t code_cap_live;
  uint64_t data_base;
  gtavi_cave_worker_image img;
  uint64_t addrs[ARM_NAME_COUNT];  // kArmNames, relocated
  uint64_t worker_entry, pad_hook_entry, pad_ctx_addr;
  uint64_t thunk_addr;
  uint64_t mem_addr, last_frame_addr, input_addr;
  uint64_t hud_hook_entry, hud_ctx_addr;
  // What a release after a refusal needs.
  uint64_t gadget;
  int region_written;  // the arm has written into the region
  unsigned long entry;
  unsigned char orig_prot, orig_maxprot;
  int prot_raised;  // the entry's protection is raised now
  int prot_left;    // a restore did not read back: the entry is inconsistent
  int hooks;        // how many hooks may be in place, in the order they go in: pad, HUD, frame
  int jump;         // the mapping's or the release's jump may be at the frame hook's site
  uint64_t pad_orig;
} arm_state;

// The relocated images and the worker memory image: static, not on the stack.
static uint8_t code_img[CODE_CAP];
static uint8_t data_img[DATA_CAP];
static gtavi_worker_mem mem;

// The entry code goes behind the end of the game's code, where the game this menu was made for has
// only zeros. Changed game files can have a function there, and writing over it would break the
// game.
static int check_cave_empty(int pid) {
  uint8_t bytes[THUNK_RESERVE];
  if (game_read(pid, (uintptr_t)CAVE_LIVE, bytes, sizeof(bytes)) != 0) {
    printf("place for the entry code %#llx unreadable: %s -- not patching\n", CAVE_LIVE,
           gtavi_proc_last_error());
    return 1;
  }
  for (unsigned i = 0; i < sizeof(bytes); ++i) {
    if (bytes[i]) {
      printf(
          "place for the entry code %#llx is not empty (%#x at +%u): another program's code is "
          "there -- not patching; restart the game, and if this comes again its files differ from "
          "the ones this menu knows\n",
          CAVE_LIVE, bytes[i], i);
      return 1;
    }
  }
  printf("place for the entry code %#llx is empty\n", CAVE_LIVE);
  return 0;
}

// The poll's interval (2 s): once the prologue is back that long, no thread is in the entry code.
static void wait_out_the_jump(void) {
  for (int i = 0; i < 8; ++i) {
    usleep(250000);
  }
}

// Leave the cave as it was after a failed start, or the next start in this game would find it
// taken. The caller has waited since the jump was last in place: a thread still inside the entry
// code would run into the zeros. Where the prologue does not read back the code stays, and the next
// start refuses. Returns whether a jump may still be there.
static int clear_cave(int pid) {
  static const uint8_t zeros[THUNK_RESERVE];
  if (!same_game(pid)) {
    return 0;
  }
  if (!game_holds(pid, GTAVI_FRAME_HOOK_TARGET, kExpected, STEAL_LEN)) {
    printf("entry code left at %#llx: the prologue is not back\n", CAVE_LIVE);
    return 1;
  }
  if (game_write(pid, (uintptr_t)CAVE_LIVE, zeros, sizeof(zeros)) != 0) {
    printf("entry code left at %#llx: %s\n", CAVE_LIVE, gtavi_proc_last_error());
  }
  return 0;
}

static int arm_check(int pid, arm_state* s) {
  // Validate the hook prologue before touching anything.
  uint8_t live[GTAVI_FRAME_HOOK_STOLEN_LEN];
  if (game_read(pid, (uintptr_t)GTAVI_FRAME_HOOK_TARGET, live, sizeof(live)) != 0) {
    printf("read prologue failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  if (memcmp(live, kExpected, sizeof(live)) != 0) {
    printf("prologue mismatch -- not patching\n");
    return 1;
  }
  printf("prologue validated at %#llx\n", (unsigned long long)GTAVI_FRAME_HOOK_TARGET);
  if (check_cave_empty(pid) != 0) {
    return 1;
  }
  // Fail closed before any write: the OnAcquire slot must still hold the original.
  {
    uint64_t slot = 0;
    if (game_read(pid, (uintptr_t)GTAVI_HUD_ONACQUIRE_SLOT_LIVE, &slot, sizeof(slot)) != 0) {
      printf("OnAcquire slot read failed: %s\n", gtavi_proc_last_error());
      return 1;
    }
    if (slot != GTAVI_HUD_ONACQUIRE_ORIG_LIVE) {
      printf("OnAcquire slot %#llx holds %#llx, expected %#llx -- not patching\n",
             (unsigned long long)GTAVI_HUD_ONACQUIRE_SLOT_LIVE, (unsigned long long)slot,
             (unsigned long long)GTAVI_HUD_ONACQUIRE_ORIG_LIVE);
      return 1;
    }
    printf("OnAcquire slot validated (%#llx)\n", (unsigned long long)slot);
  }
  s->hud_object = arm_find_hud(pid);
#if defined(GTAVI_ARM_HUD_PRESENTER) || defined(GTAVI_ARM_HUD_PROBE)
  // Without the HUD movie nothing we draw would be visible: refuse before any write. The build that
  // only counts calls goes on without it.
  if (!s->hud_object) {
    printf("no HUD movie -- not arming; try again once the HUD is up\n");
    return 1;
  }
#endif
  return 0;
}

// Zero the Phase A scratch, so the game image holds no menu bytes, and verify it.
static int zero_phase_a_scratch(int pid, uint8_t* buf, const char* when) {
  memset(buf, 0, GTAVI_ARM_SCRATCH_LEN);
  if (game_write(pid, (uintptr_t)GTAVI_ARM_SCRATCH_GATE_LIVE, buf, GTAVI_ARM_SCRATCH_LEN) != 0) {
    printf("mmap scratch zero failed\n");
    return 1;
  }
  return check_scratch_zero(pid, when, buf) != 0;
}

// Look for a thunk's done byte every quarter second, 120 times. 0 when it was never set or the game
// is gone.
static int arm_poll_done(int pid, uint64_t done_at) {
  for (int i = 0; i < 120 && s_appid; ++i) {
    if (i) {
      usleep(250000);
    }
    uint8_t d = 0;
    if (game_read(pid, (uintptr_t)done_at, &d, 1) == 0 && d == 1) {
      return 1;
    }
  }
  return 0;
}

// The thunks call the raw `syscall; ret`: a refusal returns the errno, a small positive number,
// with the carry flag set (the libc form returns -1). No page starts below 0x1000.
static int is_refusal(uint64_t result) {
  return (result && result < 0x1000u) || result == UINT64_MAX;
}

static int arm_release_region(int pid, arm_state* s, uint64_t region);

// A Phase A that timed out or returned no usable region: put the prologue back, give a thread
// that took the jump before that the poll's interval (2 s) to finish, clear the cave and say what
// is left. The wait is the assumption the success path's disarm makes too: a thread already in the
// jump is through the thunk within it. Always returns 1 (the arm refuses).
static int arm_unwind_phase_a(int pid, arm_state* s, int done_seen, uint8_t* buf) {
  const uintptr_t site = (uintptr_t)GTAVI_FRAME_HOOK_TARGET;
  (void)game_write(pid, site, kExpected, STEAL_LEN);  // the read-back decides
  if (!game_holds(pid, site, kExpected, STEAL_LEN)) {
    printf("Phase A unwind failed: the Phase A jump is still in place at %#llx\n",
           (unsigned long long)site);
    return 1;
  }
  s->jump = 0;
  printf("Phase A unwind: prologue restored at %#llx\n", (unsigned long long)site);
  uint8_t gate = 0, done = 0;
  wait_out_the_jump();
  // The thunk writes the result, then `done`: read in the other order, a result seen with `done` is
  // the finished one.
  uint64_t result = 0;
  const int unread = game_read(pid, (uintptr_t)GTAVI_ARM_SCRATCH_DONE_LIVE, &done, 1) != 0 ||
                     game_read(pid, (uintptr_t)GTAVI_ARM_SCRATCH_GATE_LIVE, &gate, 1) != 0 ||
                     game_read(pid, (uintptr_t)GTAVI_ARM_SCRATCH_RESULT_LIVE, &result, 8) != 0;
  if (!same_game(pid)) {
    return 1;  // what was read above says nothing
  }
  if (unread) {
    // A thread may be inside the mapping call: nothing more is written.
    printf(
        "Phase A unwind: the scratch %#llx is unreadable; it is left as it is and a mapping may "
        "still appear\n",
        (unsigned long long)GTAVI_ARM_SCRATCH_LIVE);
    return 1;
  }
  if (done_seen || done == 1) {
    if (zero_phase_a_scratch(pid, buf, "after the unwind") != 0) {
      return 1;
    }
    if (gtavi_mmap_probe_result_plausible(result)) {
      printf("Phase A unwind: the mapping completed late; releasing the region %#llx+%#x\n",
             (unsigned long long)result, (unsigned)GTAVI_ARM_MMAP_SIZE);
      return arm_release_region(pid, s, result);  // after the scratch's zeroing: it checks zero
    }
    clear_cave(pid);
    if (is_refusal(result)) {
      printf("Phase A unwind: the system refused the mapping (%lld); nothing is mapped\n",
             (long long)result);
    } else {
      printf(
          "Phase A unwind: result %#llx is neither an error nor a region; it is possibly "
          "mapped and left\n",
          (unsigned long long)result);
    }
    return 1;
  }
  if (gate) {
    // Zeroing now could hand the gate to a second thread; nothing more is written.
    printf(
        "Phase A unwind: a thread is inside the mapping call; the scratch %#llx is left "
        "claimed and a mapping may still appear\n",
        (unsigned long long)GTAVI_ARM_SCRATCH_LIVE);
    return 1;
  }
  if (zero_phase_a_scratch(pid, buf, "after the unwind") != 0) {
    return 1;
  }
  clear_cave(pid);
  printf("Phase A unwind: no thread took the jump; nothing is mapped\n");
  return 1;
}

static int arm_map_region(int pid, arm_state* s) {
  {
    // Phase A: a one-shot thunk in the cave calls mmap on the game thread. Its 24-byte
    // gate/result/done scratch must be in game memory (no menu memory exists yet) within rel32 of
    // the cave: the unreferenced tail of the last RW page past p_memsz (frame-hook params). The
    // whole 64-byte window must read zero before anything is written, or the arm refuses.
    const uint64_t mmap_result = GTAVI_ARM_SCRATCH_RESULT_LIVE;
    const uint64_t mmap_done = GTAVI_ARM_SCRATCH_DONE_LIVE;
    uint8_t zprobe[GTAVI_ARM_SCRATCH_CHECK_LEN];
    if (check_scratch_zero(pid, "before Phase A", zprobe) != 0) {
      return 1;
    }
    uintptr_t gadget = 0;
    if (!same_game(pid) || gtavi_proc_resolve_syscall_gadget(pid, &gadget) != 0) {
      printf("gadget resolve failed: %s\n", gtavi_proc_last_error());
      return 1;
    }
    printf("mmap gadget: %#llx\n", (unsigned long long)gadget);
    s->gadget = (uint64_t)gadget;

    uint8_t mmap_thunk[THUNK_RESERVE];
    const int mmap_len = build_map_thunk(mmap_thunk, s->gadget, GTAVI_ARM_MMAP_SIZE);
    if (mmap_len <= 0) {
      printf("mmap thunk build failed\n");
      return 1;
    }
    if (write_thunk(pid, mmap_thunk, (size_t)mmap_len) != 0) {
      clear_cave(pid);
      return 1;
    }
    {
      const int64_t rel = (int64_t)CAVE_LIVE - ((int64_t)(uint64_t)GTAVI_FRAME_HOOK_TARGET + 5);
      uint8_t jump[5] = {0xE9};
      int32_t r32 = (int32_t)rel;
      memcpy(jump + 1, &r32, 4);
      if (write_entry(pid, GTAVI_FRAME_HOOK_TARGET, jump, sizeof(jump), &s->jump) != 0) {
        printf("mmap arm failed\n");
        return arm_unwind_phase_a(pid, s, 0, zprobe);
      }
    }
    printf("mmap thunk armed, polling...\n");
    if (!arm_poll_done(pid, mmap_done)) {
      if (!same_game(pid)) {
        return 1;
      }
      printf("TIMEOUT: mmap never completed\n");
      return arm_unwind_phase_a(pid, s, 0, zprobe);
    }
    uint64_t mmap_addr = 0;
    game_read(pid, (uintptr_t)mmap_result, &mmap_addr, 8);
    printf("mmap result: %#llx\n", (unsigned long long)mmap_addr);
    if (!gtavi_mmap_probe_result_plausible(mmap_addr)) {
      printf("mmap result not plausible — aborting\n");
      return arm_unwind_phase_a(pid, s, 1, zprobe);
    }
    if (game_write(pid, (uintptr_t)GTAVI_FRAME_HOOK_TARGET, kExpected, STEAL_LEN) != 0) {
      printf("mmap disarm failed\n");
      return 1;
    }
    s->jump = 0;
    printf("mmap disarmed, region at %#llx (RWX from mmap)\n", (unsigned long long)mmap_addr);
    if (zero_phase_a_scratch(pid, zprobe, "after Phase A") != 0) {
      return arm_release_region(pid, s, mmap_addr);  // its own check of the window falls back
    }
    s->code_base = mmap_addr;
    s->code_cap_live = GTAVI_ARM_MMAP_SIZE;
  }
  return 0;
}

static int arm_relocate(int pid, arm_state* s) {
  // Code and data share the region so PC32 relocations stay within ±2 GiB. The gtavi_worker_mem,
  // the frame gate and the input slot sit at a fixed page-aligned offset at its top
  // (worker_home.h): the worker reaches mem through rdi and the thunk loads the gate with movabs,
  // so nothing the menu writes per frame lands in game data.
  s->data_base = s->code_base + GTAVI_ARM_MMAP_CODE_SIZE;
  memset(code_img, 0, sizeof(code_img));
  memset(data_img, 0, sizeof(data_img));
  const char* const* names = kArmNames;
  int rc = gtavi_cave_worker_relocate(worker_blob_obj, worker_blob_obj_len, s->code_base,
                                      s->data_base, code_img, sizeof(code_img), data_img,
                                      sizeof(data_img), names, s->addrs, ARM_NAME_COUNT, &s->img);
  if (rc != 0) {
    printf("relocate failed rc=%d\n", rc);
    return 1;
  }
  if (s->img.code_len > GTAVI_ARM_MMAP_CODE_SIZE) {
    printf("worker code (%zu) exceeds the code part (%u)\n", s->img.code_len,
           GTAVI_ARM_MMAP_CODE_SIZE);
    return 1;
  }
  if (s->data_base + s->img.data_len > s->code_base + s->code_cap_live) {
    printf("code+data exceed mmap region: code=%zu data=%zu cap=%u\n", s->img.code_len,
           s->img.data_len, s->code_cap_live);
    return 1;
  }
  // One overlap check catches growth on either side.
  s->mem_addr = s->code_base + GTAVI_MEM_HOME_OFF(GTAVI_ARM_MMAP_SIZE);
  s->last_frame_addr = s->mem_addr + GTAVI_MEM_HOME_GATE_OFF;
  s->input_addr = s->mem_addr + GTAVI_MEM_HOME_INPUT_OFF;
  if (s->data_base + s->img.data_len > s->mem_addr) {
    printf(
        "relocated data (%zu) reaches the worker mem home at +%#zx (data part room %zu) -- "
        "refusing\n",
        s->img.data_len, (size_t)GTAVI_MEM_HOME_OFF(GTAVI_ARM_MMAP_SIZE),
        (size_t)(s->mem_addr - s->data_base));
    return 1;
  }
  s->worker_entry = s->addrs[ARM_NAME_WORKER];
  s->pad_hook_entry = s->addrs[ARM_NAME_PAD_HOOK];
  s->pad_ctx_addr = s->addrs[ARM_NAME_PAD_CTX];
  printf(
      "relocated: worker=%#llx pad_hook=%#llx pad_ctx=%#llx code_len=%zu data_len=%zu "
      "relocs=%d got=%d code_base=%#llx data_base=%#llx\n",
      (unsigned long long)s->worker_entry, (unsigned long long)s->pad_hook_entry,
      (unsigned long long)s->pad_ctx_addr, s->img.code_len, s->img.data_len, s->img.relocs_applied,
      s->img.got_slots, (unsigned long long)s->code_base, (unsigned long long)s->data_base);

  s->thunk_addr = CAVE_LIVE;
  // One parseable line before anything is written into the region or the hooks go in: tools
  // (arm_layout.parse_layout, read_gtavi_god, disarm_gtavi_menu) take the addresses from it.
  printf(
      "LAYOUT: region=%#llx region_size=%#x code_size=%#x data_len=%zu mem=%#llx mem_off=%#zx "
      "mem_size=%zu gate=%#llx input=%#llx pad_ctx=%#llx blob_len=%u\n",
      (unsigned long long)s->code_base, (unsigned)GTAVI_ARM_MMAP_SIZE,
      (unsigned)GTAVI_ARM_MMAP_CODE_SIZE, s->img.data_len, (unsigned long long)s->mem_addr,
      (size_t)GTAVI_MEM_HOME_OFF(GTAVI_ARM_MMAP_SIZE), sizeof(gtavi_worker_mem),
      (unsigned long long)s->last_frame_addr, (unsigned long long)s->input_addr,
      (unsigned long long)s->pad_ctx_addr, (unsigned)worker_blob_obj_len);
  // A fresh MAP_ANON region reads zero. Check the relocated data span and the home BEFORE any
  // write into the region (do not zero first): nonzero means a wrong address or a reused region.
  if (check_region_zero(pid, s->data_base, s->img.data_len, "relocated data span") != 0 ||
      check_region_zero(pid, s->mem_addr, GTAVI_MEM_HOME_SPAN, "worker mem home") != 0) {
    return 1;
  }
  return 0;
}

static void arm_fill_mem(int pid, arm_state* s) {
  (void)pid;  // the system keyboard's lookups (presenter builds)
  // Build the worker mem image: backend + pad masks; the core initializes from the root page
  // (gtavi_menu_root) on the first tick.
  memset(&mem, 0, sizeof(mem));
  // The constants of this game build, each under its arm flag (the target's bindings.def).
#define GTAVI_BIND(flag, field, value) \
  if (GTAVI_ARMED(flag)) mem.field = (value);
#define GTAVI_BIND2(flag_a, flag_b, field, value) \
  if (GTAVI_ARMED(flag_a) || GTAVI_ARMED(flag_b)) mem.field = (value);
#include GTAVI_TARGET_BINDINGS
#undef GTAVI_BIND
#undef GTAVI_BIND2
  mem.buttons = (const uint32_t*)(uintptr_t)s->input_addr;
  mem.ui_tsc_per_ms = GTAVI_UI_TSC_PER_MS;  // UI clock: real time, unaffected by the time scale
  // worker_natives.def pairs each slot with an address from the target header. The native
  // hash beside each address identifies the expected function.
  for (int i = 0; i < GTAVI_N_COUNT; ++i) {
    mem.nat[i] = k_native_live[i];
  }
  // Where the weapon records are (read only: the played character's weapon slots beside the
  // inventory id of the vehicle in use). The trunk diagnostic only; elsewhere nothing is read and
  // the getter is never called.
#ifdef GTAVI_ARM_DIAG_TRUNK
  mem.trunk.enabled = 1;
#endif
#ifdef GTAVI_ARM_HUD_PRESENTER
  // System keyboard: find the platform's text dialog in the game process by reading its module list
  // (nothing is written there). A function left at 0 refuses every request ("System keyboard not
  // found") and text entry falls back to the controller keyboard.
  {
    static const char* const k_sk_lib[GTAVI_SK_FNS] = {
        "libSceImeDialog", "libSceImeDialog", "libSceImeDialog",    "libSceImeDialog",
        "libSceImeDialog", "libSceImeDialog", "libSceCommonDialog", "libSceUserService"};
    static const char* const k_sk_sym[GTAVI_SK_FNS] = {
        "sceImeDialogInit",      "sceImeDialogGetStatus",
        "sceImeDialogGetResult", "sceImeDialogTerm",
        "sceImeDialogAbort",     "sceImeDialogGetPanelSize",
        "sceCommonDialogIsUsed", "sceUserServiceGetForegroundUser"};
    mem.sk_enabled = 1;
    mem.sk_active_addr = GTAVI_IME_ACTIVE_LIVE;
    for (int i = 0; i < GTAVI_SK_FNS; ++i) {
      mem.sk_fn[i] = !same_game(pid) ? 0 : gtavi_plat_module_sym(pid, k_sk_lib[i], k_sk_sym[i]);
      gtavi_logf("syskb: %s = 0x%lx\n", k_sk_sym[i], (unsigned long)mem.sk_fn[i]);
    }
  }
#endif
#ifdef GTAVI_ARM_DIAG_STUDIO_APPLY
#ifndef GTAVI_ARM_DIAG_STUDIO_MANUAL
  mem.cs_apply_auto = 1;  // one identity round-trip (no edits) after the read-side run
#endif                    // MANUAL: the Studio page's Identity Check starts it instead
#endif
  load_theme_config(&mem);
  load_prefs(&mem);
}

static int arm_write_images(int pid, arm_state* s) {
  // The relocated data, the worker memory, the gate and the input slot, then the code.
  s->region_written = 1;
  if (write_chunked(pid, s->data_base, data_img, s->img.data_len) != 0) {
    printf("worker data write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  if (write_chunked(pid, s->mem_addr, &mem, sizeof(mem)) != 0) {
    printf("mem write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  uint64_t zero_gate = 0;
  if (game_write(pid, (uintptr_t)s->last_frame_addr, &zero_gate, sizeof(zero_gate)) != 0) {
    printf("gate write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  // The pad hook publishes here; zero means nothing is held (menu closed).
  uint32_t input_init = 0;
  if (game_write(pid, (uintptr_t)s->input_addr, &input_init, sizeof(input_init)) != 0) {
    printf("input slot write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }

  // The region is still read-write at this point.
  if (write_chunked(pid, s->code_base, code_img, s->img.code_len) != 0) {
    printf("worker code write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  return 0;
}

// After a failed change, put the region's original protection bytes back: the maximum first when
// both were raised, the inverse of the arm's order. The entry is looked up again: the kernel may
// have freed the one the arm raised. The read-back decides, not the writes' return values. Returns
// 0 when both bytes read back as the originals, -2 if the mapping cannot be confirmed.
static int arm_restore_protection(int pid, uint64_t region, uint64_t expected_entry,
                                  unsigned char prot, unsigned char maxprot, int both) {
  gtavi_plat_map_entry found;
  if (!same_game(pid) || gtavi_plat_map_find(pid, region, &found) != 0 ||
      found.kaddr != expected_entry ||
      !gtavi_arm_entry_is_region(found.start, found.end, region, GTAVI_ARM_MMAP_SIZE)) {
    printf("protection left raised: the map entry of %#llx+%#x was not found again\n",
           (unsigned long long)region, (unsigned)GTAVI_ARM_MMAP_SIZE);
    return -2;
  }
  const unsigned long entry = (unsigned long)found.kaddr;
  if (both) {
    (void)prot_write(pid, entry, GTAVI_PLAT_MAP_MAXPROT, maxprot);
  }
  (void)prot_write(pid, entry, GTAVI_PLAT_MAP_PROT, prot);
  unsigned char now_prot = 0, now_maxprot = 0;
  const int read = prot_read(pid, entry, GTAVI_PLAT_MAP_PROT, &now_prot) == 0 &&
                   prot_read(pid, entry, GTAVI_PLAT_MAP_MAXPROT, &now_maxprot) == 0;
  if (read && now_prot == prot && now_maxprot == maxprot) {
    printf("vm_map_entry %#lx restored: prot=%d max_prot=%d\n", entry, now_prot, now_maxprot);
    return 0;
  }
  printf("protection left at prot=%d max_prot=%d at entry %#lx (originals %d/%d%s)\n", now_prot,
         now_maxprot, entry, prot, maxprot, read ? "" : "; the read-back failed");
  return -1;
}

// Zero the release's three words and check the window.
static int zero_release_scratch(int pid, const char* when) {
  uint8_t buf[GTAVI_ARM_SCRATCH_CHECK_LEN] = {0};
  if (game_write(pid, (uintptr_t)RELEASE_GATE_LIVE, buf, RELEASE_SCRATCH_LEN) != 0) {
    printf("release scratch zero failed\n");
    return 1;
  }
  return check_scratch_zero(pid, when, buf) != 0;
}

static int zero_span(int pid, uint64_t addr, size_t len) {
  static const uint8_t zeros[GTAVI_WRITE_CHUNK];
  for (size_t off = 0; off < len; off += sizeof(zeros)) {
    const size_t n = len - off < sizeof(zeros) ? len - off : sizeof(zeros);
    if (game_write(pid, (uintptr_t)(addr + off), zeros, n) != 0) {
      return -1;
    }
  }
  return 0;
}

// The smaller form, when the release does not complete: the region stays mapped, but the
// protection is dropped first (to read-write, its maximum to the original) and the bytes the arm
// wrote are zeroed, then the whole region is read back. Only what the arm wrote is written: a
// write faults an untouched page in.
static int release_fallback(int pid, const arm_state* s, uint64_t region) {
  if (!same_game(pid)) {
    return 1;
  }
  char prot[64] = "protection never raised";
  if (s->prot_raised) {
    const int restored = arm_restore_protection(pid, region, s->entry, 3, s->orig_maxprot, 1);
    if (restored == -2) {
      printf("release: the region mapping changed or is unreadable; left untouched\n");
      return 1;
    }
    if (restored == 0) {
      snprintf(prot, sizeof(prot), "non-executable");
    } else {
      snprintf(prot, sizeof(prot), "still executable at entry %#lx", s->entry);
    }
  }
  if (s->region_written && (zero_span(pid, s->data_base, s->img.data_len) != 0 ||
                            zero_span(pid, s->mem_addr, GTAVI_MEM_HOME_SPAN) != 0 ||
                            zero_span(pid, s->code_base, s->img.code_len) != 0)) {
    printf(
        "release: fell back: region %#llx+%#x left mapped, not zeroed (a zero write failed), %s\n",
        (unsigned long long)region, (unsigned)GTAVI_ARM_MMAP_SIZE, prot);
    return 1;
  }
  static uint8_t buf[16384];
  size_t nonzero = 0;
  for (size_t off = 0; off < GTAVI_ARM_MMAP_SIZE; off += sizeof(buf)) {
    if (game_read(pid, (uintptr_t)(region + off), buf, sizeof(buf)) != 0) {
      printf(
          "release: fell back: region %#llx+%#x left mapped, zero writes done, read-back failed at "
          "+%#zx, %s\n",
          (unsigned long long)region, (unsigned)GTAVI_ARM_MMAP_SIZE, off, prot);
      return 1;
    }
    for (size_t i = 0; i < sizeof(buf); ++i) {
      nonzero += buf[i] != 0;
    }
  }
  if (nonzero) {
    printf(
        "release: fell back: region %#llx+%#x left mapped, zero writes done, read-back found %zu "
        "nonzero bytes, %s\n",
        (unsigned long long)region, (unsigned)GTAVI_ARM_MMAP_SIZE, nonzero, prot);
  } else {
    printf(
        "release: fell back: region %#llx+%#x left mapped, %s (whole region read back zero), %s\n",
        (unsigned long long)region, (unsigned)GTAVI_ARM_MMAP_SIZE,
        s->region_written ? "zeroed" : "nothing written to it", prot);
  }
  return 1;
}

// After a refusal that follows a completed mapping, unmap the region on the game thread: a
// one-shot munmap thunk in the cave behind a jump at the hook site, as Phase A mapped it. The
// prologue is always put back and read back, then the poll's whole interval passes before
// anything is decided or zeroed: a second thread that took the jump before the restore must still
// find the gate taken, or it would unmap the range again after the game may have reused it.
// Always returns 1 (the arm refuses).
static int arm_release_region(int pid, arm_state* s, uint64_t region) {
  const uintptr_t site = (uintptr_t)GTAVI_FRAME_HOOK_TARGET;
  uint8_t window[GTAVI_ARM_SCRATCH_CHECK_LEN];
  if (check_scratch_zero(pid, "before the release", window) != 0) {
    return release_fallback(pid, s, region);
  }
  // The cave still holds Phase A's thunk, disarmed moments ago without a wait: a thread that took
  // its jump just before the disarm must be out of it before its bytes are rewritten.
  wait_out_the_jump();
  uint8_t thunk[THUNK_RESERVE];
  const int len = build_release_thunk(thunk, s->gadget, region, GTAVI_ARM_MMAP_SIZE);
  if (len <= 0 || write_thunk(pid, thunk, (size_t)len) != 0) {
    printf("release: thunk not written\n");
    s->jump = clear_cave(pid);
    return release_fallback(pid, s, region);
  }
  const int64_t rel = (int64_t)CAVE_LIVE - ((int64_t)site + 5);
  uint8_t jump[5] = {0xE9};
  const int32_t r32 = (int32_t)rel;
  memcpy(jump + 1, &r32, 4);
  if (write_entry(pid, site, jump, sizeof(jump), &s->jump) == 0) {
    printf("release: thunk armed, polling...\n");
    (void)arm_poll_done(pid, RELEASE_DONE_LIVE);  // the words read below decide
  } else {
    printf("release: jump write failed\n");
  }
  if (!same_game(pid)) {
    return 1;
  }
  (void)game_write(pid, site, kExpected, STEAL_LEN);  // the read-back decides
  if (!game_holds(pid, site, kExpected, STEAL_LEN)) {
    printf("release: the jump is still in place at %#llx\n", (unsigned long long)site);
    return 1;
  }
  s->jump = 0;
  printf("release: prologue restored at %#llx\n", (unsigned long long)site);
  wait_out_the_jump();
  uint8_t gate = 0, done = 0;
  uint64_t result = 0;
  // The done byte first, as in the unwind: a result read before it can be the zero from before a
  // refused munmap.
  if (game_read(pid, (uintptr_t)RELEASE_DONE_LIVE, &done, 1) != 0 ||
      game_read(pid, (uintptr_t)RELEASE_GATE_LIVE, &gate, 1) != 0 ||
      game_read(pid, (uintptr_t)RELEASE_RESULT_LIVE, &result, 8) != 0) {
    printf("release: the scratch %#llx did not read; the region's state is unknown\n",
           (unsigned long long)RELEASE_GATE_LIVE);
    return 1;
  }
  if (done == 1 && result && !is_refusal(result)) {
    // Not read, so the region may be gone and the range the game's again: no fallback into it.
    printf("release: result %#llx is no answer of munmap; the region's state is unknown\n",
           (unsigned long long)result);
    return 1;
  }
  if (gate && done != 1) {
    printf(
        "release: a thread is inside munmap; the scratch %#llx is left claimed and the region's "
        "state is unknown\n",
        (unsigned long long)RELEASE_GATE_LIVE);
    return 1;
  }
  clear_cave(pid);
  if (done == 1 && result == 0) {
    const int left = zero_release_scratch(pid, "after the release");
    printf("release: region %#llx+%#x unmapped%s\n", (unsigned long long)region,
           (unsigned)GTAVI_ARM_MMAP_SIZE, left ? "; the scratch is not zero" : "");
    return 1;
  }
  if (done == 1) {
    printf("release: the system refused munmap (%lld)\n", (long long)result);
    if (zero_release_scratch(pid, "after the release") != 0) {
      return 1;
    }
  } else {
    printf("release: no thread took the jump\n");
  }
  return release_fallback(pid, s, region);
}

// Put the game's own bytes back at every hook that may be in place, the last one first. Returns 0
// when all of them read back.
static int arm_unhook(int pid, const arm_state* s) {
  const uint64_t hud_orig = GTAVI_HUD_ONACQUIRE_ORIG_LIVE;
  const struct {
    uint64_t at;
    const void* own;
    size_t len;
  } hooks[] = {{GTAVI_PAD_READ_STATE_GOT_LIVE, &s->pad_orig, sizeof(s->pad_orig)},
               {GTAVI_HUD_ONACQUIRE_SLOT_LIVE, &hud_orig, sizeof(hud_orig)},
               {GTAVI_FRAME_HOOK_TARGET, kExpected, STEAL_LEN}};
  int left = 0;
  for (int i = s->hooks; i-- > 0;) {
    if (game_holds(pid, hooks[i].at, hooks[i].own, hooks[i].len)) {
      continue;
    }
    (void)game_write(pid, (uintptr_t)hooks[i].at, hooks[i].own, hooks[i].len);
    if (!game_holds(pid, hooks[i].at, hooks[i].own, hooks[i].len)) {
      printf("the hook at %#llx is still in place\n", (unsigned long long)hooks[i].at);
      left = 1;
    }
  }
  return left;
}

// A refusal after the mapping. Before the first hook the region is released; with the entry's
// protection left inconsistent it is not. After a hook the region is not released either: a thread
// may still be inside the hook's code. The hooks are taken out, and since the frame hook goes in
// last the worker has not run, so nothing of the menu is left in the game but the region.
static void arm_take_back(int pid, arm_state* s) {
  if (!same_game(pid)) {
    return;
  }
  if (s->hooks) {
    const int left = arm_unhook(pid, s);
    printf("release: not run: %s; the region %#llx+%#x stays mapped until the game is closed\n",
           left ? "a hook may be in place" : "the hooks were taken out again",
           (unsigned long long)s->code_base, (unsigned)GTAVI_ARM_MMAP_SIZE);
    return;
  }
  if (s->prot_left) {
    printf(
        "release: not run: the entry's protection is not its original; the region %#llx+%#x is "
        "left mapped\n",
        (unsigned long long)s->code_base, (unsigned)GTAVI_ARM_MMAP_SIZE);
    wait_out_the_jump();
    s->jump = clear_cave(pid);
    return;
  }
  (void)arm_release_region(pid, s, s->code_base);
}

// Every refusal from the mapping on ends here, also the one that finds the game gone: whether it is
// really closed is for the caller to ask before it tells the player to restart it.
static int arm_refused(int pid, arm_state* s, gtavi_arm_result* res) {
  if (s->code_base) {
    arm_take_back(pid, s);
  }
  if (res) {
    res->partial_start = s->hooks || s->jump;
  }
  return 1;
}

static int arm_make_executable(int pid, arm_state* s) {
  // The kernel caps a game process's mmap'd pages at max_protection = RW, so neither mmap(prot=7)
  // nor kernel_set_vmem_protection(prot=7) gives executable pages: the second writes only
  // vm_map_entry.protection (+0x64), not max_protection (+0x65). Write both fields.
  {
    gtavi_plat_map_entry found;
    if (!same_game(pid) || gtavi_plat_map_find(pid, s->code_base, &found) != 0) {
      printf("no settled vm_map_entry for code_base %#llx: not patched\n",
             (unsigned long long)s->code_base);
      return 1;
    }
    const unsigned long entry = (unsigned long)found.kaddr;
    const unsigned long start = (unsigned long)found.start, end = (unsigned long)found.end;
    unsigned char old_prot = 0, old_maxprot = 0;
    if (prot_read(pid, entry, GTAVI_PLAT_MAP_PROT, &old_prot) != 0 ||
        prot_read(pid, entry, GTAVI_PLAT_MAP_MAXPROT, &old_maxprot) != 0) {
      // A restore and the retire record both need the originals.
      printf("vm_map_entry %#lx: protection bytes unreadable: not patched\n", entry);
      return 1;
    }
    printf("vm_map_entry %#lx: start=%#lx end=%#lx prot=%d max_prot=%d\n", entry, start, end,
           old_prot, old_maxprot);
    s->entry = entry;
    s->orig_prot = old_prot;
    s->orig_maxprot = old_maxprot;
    if (GTAVI_ARMED(DIAG_REFUSE_AFTER_MAP)) {
      // On purpose: the release runs on the console through a real refusal's path.
      printf("vm_map_entry %#lx: the diagnostic build refuses here: not patched\n", entry);
      return 1;
    }
    if (!gtavi_arm_entry_is_region(start, end, s->code_base, GTAVI_ARM_MMAP_SIZE)) {
      // Nothing is hooked yet: the region stays inert and no other mapping changes.
      printf("vm_map_entry spans %#lx..%#lx, not exactly the region %#lx+%#x: not patched\n", start,
             end, (unsigned long)s->code_base, (unsigned)GTAVI_ARM_MMAP_SIZE);
      return 1;
    }
    // The map stays unlocked: a change of this entry since the walks above, a few kernel reads ago,
    // would go unseen.
    if (prot_write(pid, entry, GTAVI_PLAT_MAP_PROT, 7)) {
      printf("write protection failed\n");
      return 1;
    }
    if (prot_write(pid, entry, GTAVI_PLAT_MAP_MAXPROT, 7)) {
      printf("write max_protection failed\n");
      s->prot_left =
          arm_restore_protection(pid, s->code_base, s->entry, old_prot, old_maxprot, 0) != 0;
      return 1;
    }
    // A write can report success and not land, and a hook into memory that is not executable is a
    // crash. Only two sevens read back let the start go on; an unread byte stays 0.
    unsigned char new_prot = 0, new_maxprot = 0;
    const int read = prot_read(pid, entry, GTAVI_PLAT_MAP_PROT, &new_prot) == 0 &&
                     prot_read(pid, entry, GTAVI_PLAT_MAP_MAXPROT, &new_maxprot) == 0;
    if (!read || new_prot != 7 || new_maxprot != 7) {
      printf("vm_map_entry %#lx not raised: it reads back prot=%d max_prot=%d%s\n", entry, new_prot,
             new_maxprot, read ? "" : "; the read-back failed");
      s->prot_left =
          arm_restore_protection(pid, s->code_base, s->entry, old_prot, old_maxprot, 1) != 0;
      return 1;
    }
    s->prot_raised = 1;
    printf("vm_map_entry patched: prot=%d->%d max_prot=%d->%d\n", old_prot, new_prot, old_maxprot,
           new_maxprot);
    // Record the region, the entry's kernel address and the original protection bytes in the live
    // gtavi_worker_mem so the retire payload can verify them and restore the original bytes.
    // arm_hook_pad records the pad slot's original.
    {
      const uint64_t region_base = s->code_base;
      const uint64_t region_size = GTAVI_ARM_MMAP_SIZE;
      const uint64_t vm_entry = (uint64_t)entry;
      const uint8_t one = 1;
      if (game_write(pid, (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_region_base)),
                     &region_base, sizeof(region_base)) != 0 ||
          game_write(pid, (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_region_size)),
                     &region_size, sizeof(region_size)) != 0 ||
          game_write(pid, (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_vm_entry)),
                     &vm_entry, sizeof(vm_entry)) != 0 ||
          game_write(pid, (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_orig_prot)),
                     &old_prot, 1) != 0 ||
          game_write(pid,
                     (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_orig_maxprot)),
                     &old_maxprot, 1) != 0 ||
          game_write(pid, (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_recorded)),
                     &one, 1) != 0) {
        printf("retire fields write failed: %s\n", gtavi_proc_last_error());
        s->prot_left =
            arm_restore_protection(pid, s->code_base, s->entry, old_prot, old_maxprot, 1) != 0;
        s->prot_raised = 0;
        return 1;
      }
      printf("retire recorded: region %#llx size %#llx entry %#llx orig prot=%d max_prot=%d\n",
             (unsigned long long)region_base, (unsigned long long)region_size,
             (unsigned long long)vm_entry, old_prot, old_maxprot);
    }
  }
  return 0;
}

// Put the `nth` hook in and count it as soon as it may be there.
static int write_hook(int pid, arm_state* s, int nth, uint64_t addr, const void* bytes, size_t n) {
  int may_hold;
  const int rc = write_entry(pid, addr, bytes, n, &may_hold);
  if (may_hold) {
    s->hooks = nth;
  }
  return rc;
}

static int arm_hook_frame(int pid, arm_state* s) {
  // The thunk: once per frame, call the worker entry with rdi = mem.
  uint8_t thunk[256];
  // The gate is in the region (out of rel32 reach of the cave): load its address with movabs.
  int thunk_len = build_worker_thunk(thunk, s->last_frame_addr, s->mem_addr, s->worker_entry);
  if (thunk_len <= 0 || (size_t)thunk_len > THUNK_RESERVE) {
    printf("thunk build failed (%d, reserve %u)\n", thunk_len, THUNK_RESERVE);
    return 1;
  }
  if (write_thunk(pid, thunk, (size_t)thunk_len) != 0) {
    return 1;
  }
  printf("thunk written: %#llx len=%d -> worker entry %#llx (rdi=mem %#llx)\n",
         (unsigned long long)s->thunk_addr, thunk_len, (unsigned long long)s->worker_entry,
         (unsigned long long)s->mem_addr);

  // Arm: E9 rel32 at the hook target -> the trampoline.
  const int64_t rel = (int64_t)s->thunk_addr - ((int64_t)(uint64_t)GTAVI_FRAME_HOOK_TARGET + 5);
  if (rel < INT32_MIN || rel > INT32_MAX) {
    printf("thunk out of rel32 reach (%lld)\n", (long long)rel);
    return 1;
  }
  uint8_t jump[5];
  jump[0] = 0xE9;
  int32_t rel32 = (int32_t)rel;
  memcpy(jump + 1, &rel32, sizeof(rel32));
  // A write that reports a failure can have landed. The worker runs then, and the menu is whole.
  if (write_hook(pid, s, 3, GTAVI_FRAME_HOOK_TARGET, jump, sizeof(jump)) != 0 &&
      !game_holds(pid, GTAVI_FRAME_HOOK_TARGET, jump, sizeof(jump))) {
    printf("hook write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }

  printf(
      "ARMED: E9 %#x at %#llx -> worker thunk %#llx; code %#llx(%zu) data %#llx(%zu) "
      "mem %#llx gate %#llx input %#llx\n",
      (unsigned)rel32, (unsigned long long)GTAVI_FRAME_HOOK_TARGET,
      (unsigned long long)s->thunk_addr, (unsigned long long)s->code_base, s->img.code_len,
      (unsigned long long)s->data_base, s->img.data_len, (unsigned long long)s->mem_addr,
      (unsigned long long)s->last_frame_addr, (unsigned long long)s->input_addr);
  return 0;
}

static int arm_hook_pad(int pid, arm_state* s) {
  // Swap the scePadReadState GOT entry to the relocated pad hook, after writing its config. The
  // kernel write ignores the RELRO page protection. The hook publishes the buttons to the worker's
  // input slot.
  const uint64_t open_flag_addr = s->mem_addr + offsetof(gtavi_worker_mem, core) +
                                  offsetof(gtavi_menu_core, state) +
                                  offsetof(gtavi_menu_state, open);
  if (game_read(pid, (uintptr_t)GTAVI_PAD_READ_STATE_GOT_LIVE, &s->pad_orig, sizeof(s->pad_orig)) !=
      0) {
    printf("pad GOT read failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  // The hook calls this value on every controller read, and a refusal later on writes it back into
  // the slot, so it must at least look like a function. An unread one does not (game_read).
  if (s->pad_orig < 0x10000u || s->pad_orig >> 47) {
    printf("pad GOT %#llx holds %#llx, no function -- not patching\n",
           (unsigned long long)GTAVI_PAD_READ_STATE_GOT_LIVE, (unsigned long long)s->pad_orig);
    return 1;
  }
  // Record the original scePadReadState GOT value so the retire payload can confirm the pad hook
  // was restored (GOT == this) before it touches the region.
  if (game_write(pid, (uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, retire_pad_got_orig)),
                 &s->pad_orig, sizeof(s->pad_orig)) != 0) {
    printf("retire pad GOT original write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  gtavi_pad_hook_ctx ctx;
  memset(&ctx, 0, sizeof(ctx));
  ctx.orig = s->pad_orig;
  ctx.published = (uint32_t*)(uintptr_t)s->input_addr;
  ctx.open_flag = (const int32_t*)(uintptr_t)open_flag_addr;
  ctx.filter.suppress_mask = GTAVI_MENU_SUPPRESS_MASK;
  ctx.filter.toggle_mask = GTAVI_MENU_MASK_TOGGLE;
  ctx.filter.wheel_mask = GTAVI_MENU_MASK_WHEEL;
  ctx.filter.dir_mask =
      GTAVI_MENU_MASK_UP | GTAVI_MENU_MASK_DOWN | GTAVI_MENU_MASK_LEFT | GTAVI_MENU_MASK_RIGHT;
  ctx.filter.prev = 0;
  ctx.wheel_flag = (const int32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, core) +
                                               offsetof(gtavi_menu_core, state) +
                                               offsetof(gtavi_menu_state, wheel));
  ctx.filter.latched = 0;
  ctx.buttons_off = GTAVI_PAD_BUTTONS_OFFSET;
  // No-Clip's analog input (sticks and triggers into worker memory) and its suppression flag.
  ctx.published_analog =
      (uint32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, pad_analog));
  ctx.analog_off = GTAVI_PAD_BUTTONS_OFFSET + GTAVI_PAD_LSTICK_OFFSET;
  ctx.triggers_off = GTAVI_PAD_BUTTONS_OFFSET + GTAVI_PAD_TRIGGERS_OFFSET;
  ctx.noclip_flag =
      (const int32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, nc_applied));
#ifdef GTAVI_ARM_DIAG_TK
  // The worker's pad_capture is set by No-Clip or Telekinesis, so both capture the same buttons.
  ctx.noclip_flag =
      (const int32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, pad_capture));
#endif
  ctx.noclip_mask = GTAVI_NOCLIP_SUPPRESS_MASK;
  ctx.noclip_exits =
      (const uint32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, nc_exits));
  // The input readout's raw window of each pad read (read-only telemetry in worker memory).
  _Static_assert(GTAVI_PAD_RAW_OFFSET + GTAVI_PAD_RAW_LEN <= GTAVI_PAD_STRUCT_SIZE,
                 "the raw window stays inside the pad data struct");
  _Static_assert(GTAVI_PAD_RAW_LEN == GTAVI_PAD_RAW_N, "the worker's window matches the params");
  ctx.published_raw = (uint8_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, pad_raw_live));
  ctx.published_raw_seq =
      (uint32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, pad_raw_seq));
  ctx.raw_off = GTAVI_PAD_BUTTONS_OFFSET + GTAVI_PAD_RAW_OFFSET;
  ctx.raw_len = GTAVI_PAD_RAW_LEN;
  // Pause input release: stop suppressing when the worker has not ticked for GTAVI_PAD_STALL_READS
  // consecutive pad reads (paused game), so the pause menu stays usable.
  ctx.heartbeat =
      (const volatile uint32_t*)(uintptr_t)(s->mem_addr + offsetof(gtavi_worker_mem, tick_count));
  ctx.stall_reads = GTAVI_PAD_STALL_READS;
  if (game_write(pid, (uintptr_t)s->pad_ctx_addr, &ctx, sizeof(ctx)) != 0) {
    printf("pad ctx write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  if (write_hook(pid, s, 1, GTAVI_PAD_READ_STATE_GOT_LIVE, &s->pad_hook_entry,
                 sizeof(s->pad_hook_entry)) != 0) {
    printf("pad GOT swap failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  printf(
      "PAD ARMED: GOT %#llx: %#llx -> pad_hook %#llx; ctx %#llx orig %#llx open_flag %#llx "
      "suppress %#x\n",
      (unsigned long long)GTAVI_PAD_READ_STATE_GOT_LIVE, (unsigned long long)s->pad_orig,
      (unsigned long long)s->pad_hook_entry, (unsigned long long)s->pad_ctx_addr,
      (unsigned long long)s->pad_orig, (unsigned long long)open_flag_addr,
      (unsigned)GTAVI_MENU_SUPPRESS_MASK);
  return 0;
}

static int arm_hook_hud(int pid, arm_state* s) {
  // The movie object's OnAcquire slot -> gtavi_hud_hook. Write only the loader-owned prefix of the
  // context (everything before `scene`): the worker owns `scene`, and until its first tick sets it
  // the hook draws nothing; the hook owns the telemetry after it. Without a presenter the hook
  // counts or runs the HUD probe.
  s->hud_hook_entry = s->addrs[ARM_NAME_HUD_HOOK];
  s->hud_ctx_addr = s->addrs[ARM_NAME_HUD_CTX];
  gtavi_hud_hook_ctx hctx;
  memset(&hctx, 0, sizeof(hctx));
  hctx.orig = GTAVI_HUD_ONACQUIRE_ORIG_LIVE;
  hctx.hud_at = GTAVI_HUD_WINDOW_LIVE + GTAVI_HUD_WINDOW_MOVIE_OFF;
  hctx.presenter = 0;
  hctx.enabled = 0;
  hctx.holder_off = GTAVI_MOVIE_HOLDER_OFF;
  hctx.movie_off = GTAVI_HOLDER_MOVIE_ROOT_OFF;
  hctx.movie_id_off = GTAVI_MOVIE_ID_OFF;
  hctx.timer_ms = GTAVI_GAME_TIMER_MS_LIVE;
  hctx.frame_addr = GTAVI_FRAME_COUNT_LIVE;
  hctx.ui_ms_addr = s->mem_addr + offsetof(gtavi_worker_mem, ui_ms);  // presenter animation clock
  hctx.movie_kind_off = GTAVI_MOVIE_KIND_OFF;
  hctx.movie_holder_off = GTAVI_MOVIE_HOLDER_BACK_OFF;
#ifdef GTAVI_ARM_HUD_PRESENTER
  // The presenter draws the menu from the hook (hud_present.c) with these engine entry points.
  const uint64_t presenter_addr = s->addrs[ARM_NAME_HUD_PRESENTER];
  hctx.fn_create = GTAVI_SF_FN_CREATE_LIVE;
  hctx.fn_set = GTAVI_SF_FN_SET_LIVE;
  hctx.fn_get = GTAVI_SF_FN_GET_LIVE;
  hctx.fn_invoke = GTAVI_SF_FN_INVOKE_LIVE;
  hctx.fn_find = GTAVI_SF_FN_FIND_LIVE;
  hctx.fn_release = GTAVI_SF_FN_RELEASE_LIVE;
  hctx.presenter = (gtavi_hud_presenter*)(uintptr_t)presenter_addr;
  hctx.enabled = 1;
#endif
#ifdef GTAVI_ARM_HUD_PROBE
  // The probe drives a text field or a layout from the hook (hud_probe.c).
  const uint64_t probe_addr = s->addrs[ARM_NAME_HUD_PROBE];
  hctx.fn_create = GTAVI_SF_FN_CREATE_LIVE;
  hctx.fn_set = GTAVI_SF_FN_SET_LIVE;
  hctx.fn_get = GTAVI_SF_FN_GET_LIVE;
  hctx.fn_invoke = GTAVI_SF_FN_INVOKE_LIVE;
  hctx.fn_find = GTAVI_SF_FN_FIND_LIVE;
  hctx.fn_release = GTAVI_SF_FN_RELEASE_LIVE;
  {
    // The probe's configuration, before the probe is reachable. Mode 2 (default) shows a single
    // text field; mode 3 a layout that stays until the release, which checks it was unlinked.
#if defined(GTAVI_ARM_HUD_PROBE_MODE) && GTAVI_ARM_HUD_PROBE_MODE == 3
    const uint32_t cfg[3] = {GTAVI_S3_MOVE_FRAMES, GTAVI_S3_REMOVE_FRAMES,
                             (uint32_t)GTAVI_S3_MOVE_DY};
    const int32_t mode_cfg[2] = {3, 1};  // mode, verify_unlink
    _Static_assert(offsetof(gtavi_hud_probe, verify_unlink) == offsetof(gtavi_hud_probe, mode) + 4,
                   "probe mode/verify_unlink adjacent");
    if (game_write(pid, (uintptr_t)(probe_addr + offsetof(gtavi_hud_probe, mode)), mode_cfg,
                   sizeof(mode_cfg)) != 0) {
      printf("S3 probe mode write failed: %s\n", gtavi_proc_last_error());
      return 1;
    }
#else
    const uint32_t cfg[3] = {GTAVI_S2_MOVE_FRAMES, GTAVI_S2_REMOVE_FRAMES,
                             (uint32_t)GTAVI_S2_MOVE_DY};
#endif
    _Static_assert(offsetof(gtavi_hud_probe, move_frames) == 0 &&
                       offsetof(gtavi_hud_probe, remove_frames) == 4 &&
                       offsetof(gtavi_hud_probe, move_dy) == 8,
                   "probe config layout");
    if (game_write(pid, (uintptr_t)probe_addr, cfg, sizeof(cfg)) != 0) {
      printf("S2 probe config write failed: %s\n", gtavi_proc_last_error());
      return 1;
    }
  }
#endif
  _Static_assert(offsetof(gtavi_hud_hook_ctx, scene) ==
                     offsetof(gtavi_hud_hook_ctx, movie_holder_off) + sizeof(hctx.movie_holder_off),
                 "the loader's part ends before what the worker writes");
  if (game_write(pid, (uintptr_t)s->hud_ctx_addr, &hctx, offsetof(gtavi_hud_hook_ctx, scene)) !=
      0) {
    printf("hud ctx write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
#ifdef GTAVI_ARM_HUD_PRESENTER
  {
    const int32_t verify = 1;  // every presenter release checks its value was unlinked
    if (game_write(
            pid,
            (uintptr_t)(s->hud_ctx_addr + offsetof(gtavi_hud_hook_ctx, presenter_verify_unlink)),
            &verify, sizeof(verify)) != 0) {
      printf("hud ctx.presenter_verify_unlink write failed: %s\n", gtavi_proc_last_error());
      return 1;
    }
    // Pause hiding: HUD acquires keep running while the frame counter is frozen (paused); after
    // this many consecutive calls on one frame key the panel is suspended and the next frame
    // restores it. Normal play gives about 13 calls per frame.
    const uint32_t pause_hide = GTAVI_S4_PAUSE_HIDE_CALLS;
    if (game_write(pid,
                   (uintptr_t)(s->hud_ctx_addr + offsetof(gtavi_hud_hook_ctx, pause_hide_calls)),
                   &pause_hide, sizeof(pause_hide)) != 0) {
      printf("hud ctx.pause_hide_calls write failed: %s\n", gtavi_proc_last_error());
      return 1;
    }
  }
  printf(
      "S4 presenter bound: presenter %#llx enabled 1 verify_unlink 1 pause_hide %u (quads off)\n",
      (unsigned long long)presenter_addr, (unsigned)GTAVI_S4_PAUSE_HIDE_CALLS);
#endif
#ifdef GTAVI_ARM_HUD_PROBE
  if (game_write(pid, (uintptr_t)(s->hud_ctx_addr + offsetof(gtavi_hud_hook_ctx, probe)),
                 &probe_addr, sizeof(probe_addr)) != 0) {
    printf("hud ctx.probe write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
#if defined(GTAVI_ARM_HUD_PROBE_MODE) && GTAVI_ARM_HUD_PROBE_MODE == 3
  printf(
      "S3 probe bound: probe %#llx mode 3 verify_unlink 1 move %u remove %u (until release) dy "
      "%d\n",
      (unsigned long long)probe_addr, (unsigned)GTAVI_S3_MOVE_FRAMES,
      (unsigned)GTAVI_S3_REMOVE_FRAMES, (int)GTAVI_S3_MOVE_DY);
#else
  printf("S2 probe bound: probe %#llx move %u remove %u dy %d\n", (unsigned long long)probe_addr,
         (unsigned)GTAVI_S2_MOVE_FRAMES, (unsigned)GTAVI_S2_REMOVE_FRAMES, (int)GTAVI_S2_MOVE_DY);
#endif
#endif
  uint64_t slot_now = 0;
  if (game_read(pid, (uintptr_t)GTAVI_HUD_ONACQUIRE_SLOT_LIVE, &slot_now, sizeof(slot_now)) != 0 ||
      slot_now != GTAVI_HUD_ONACQUIRE_ORIG_LIVE) {
    printf("OnAcquire slot changed before install (%#llx) -- not patching\n",
           (unsigned long long)slot_now);
    return 1;
  }
  if (write_hook(pid, s, 2, GTAVI_HUD_ONACQUIRE_SLOT_LIVE, &s->hud_hook_entry,
                 sizeof(s->hud_hook_entry)) != 0) {
    printf("OnAcquire slot write failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  uint64_t slot_after = 0;
  game_read(pid, (uintptr_t)GTAVI_HUD_ONACQUIRE_SLOT_LIVE, &slot_after, sizeof(slot_after));
  if (slot_after != s->hud_hook_entry) {
    printf("OnAcquire slot readback %#llx != hook %#llx\n", (unsigned long long)slot_after,
           (unsigned long long)s->hud_hook_entry);
    return 1;
  }
  printf("HUD HOOK ARMED: slot %#llx: %#llx -> hud_hook %#llx; ctx %#llx hud %#llx\n",
         (unsigned long long)GTAVI_HUD_ONACQUIRE_SLOT_LIVE,
         (unsigned long long)GTAVI_HUD_ONACQUIRE_ORIG_LIVE, (unsigned long long)s->hud_hook_entry,
         (unsigned long long)s->hud_ctx_addr, (unsigned long long)s->hud_object);
  return 0;
}

int gtavi_arm_menu(int pid, uint64_t appid, gtavi_arm_result* res) {
  s_appid = appid;
  if (res) {
    memset(res, 0, sizeof(*res));
    res->pid = pid;
  }
  arm_state s = {0};
  if (arm_check(pid, &s) != 0) {
    return 1;
  }
  // From here a refusal takes out the hooks or releases the region.
  if (arm_map_region(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  if (arm_relocate(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  arm_fill_mem(pid, &s);
  if (arm_write_images(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  if (arm_make_executable(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  if (arm_hook_pad(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  if (arm_hook_hud(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  if (arm_hook_frame(pid, &s) != 0) {
    return arm_refused(pid, &s, res);
  }
  if (res) {
    res->mem_addr = s.mem_addr;
    res->mem_size = sizeof(gtavi_worker_mem);
    res->gate_addr = s.last_frame_addr;
    res->input_addr = s.input_addr;
    res->region_base = s.code_base;
    res->region_size = GTAVI_ARM_MMAP_SIZE;
    res->pad_ctx_addr = s.pad_ctx_addr;
    res->hud_ctx_addr = s.hud_ctx_addr;
    res->hud_hook_entry = s.hud_hook_entry;
    res->hud_object = s.hud_object;
    res->armed = 1;
    res->prefs_damaged = s_prefs_damaged;
    res->prefs_conflict = s_prefs_conflict;
    res->prefs_newer = s_prefs_newer;
    res->prefs_unread = s_prefs_unread;
    memcpy(res->prefs_unread_first, s_prefs_unread_first, sizeof(res->prefs_unread_first));
    res->prefs_hold = s_prefs_hold;
    res->prefs_language = s_prefs_language;
    res->theme_state = s_theme_state;
    res->theme_err = s_theme_err;
  }
  return 0;
}
