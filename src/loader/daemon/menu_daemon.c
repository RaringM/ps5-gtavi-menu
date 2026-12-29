// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// The resident daemon: it waits for the game, puts the menu into it once ("arms" it) and keeps the
// preference files.
//
// Each poll it reads the foreground big app; while the game is there and its instance (pid + app
// id) has not been handled, it checks without writing whether the game is ready (the player exists,
// the frame-hook site holds the original bytes and the HUD shows its movie) and feeds the answer to
// the state machine in menu_daemon_sm.c. When that asks for it, once per instance, it rechecks the
// instance and calls gtavi_arm_menu (worker_arm.c). A failed or uncertain arm is never retried for
// that instance; a relaunch is a new instance and is armed again.
//
// Single instance: flock(LOCK_EX | LOCK_NB) on GTAVI_DAEMON_LOCK_PATH, held for the daemon's
// lifetime (released by the kernel on exit). A second copy exits without touching the game.
// Stop: create GTAVI_DAEMON_STOP_PATH; the daemon removes it and exits (an armed game stays
// armed: the worker lives in the game process).
//
// Logging: every state transition goes to printf (klog) and is appended to GTAVI_DAEMON_LOG_PATH,
// with a monotonic timestamp. gtavi_arm_menu's own detail lines go to printf only.

#include "generated/menu_languages.h"
#include "loader/arm/arm_flags.h"
#include "loader/arm/arm_record.h"
#include "loader/arm/worker_arm.h"
#include "loader/daemon/code_identity.h"
#include "loader/prefs/menu_paths.h"
#include "loader/prefs/menu_prefs_file.h"
#include "menu/core/menu_dcat.h"
#include "menu/core/menu_prefs.h"
#include "menu/core/menu_version.h"
#include "menu/core/worker_core.h"
#include "menu_daemon_sm.h"
#include "platform/platform.h"
#include "target/target.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

#define GTAVI_DAEMON_GAME GTAVI_TARGET_TITLE " " GTAVI_TARGET_VERSION
#define GTAVI_DAEMON_LOG_PATH GTAVI_DATA_PATH("daemon.log")
#define GTAVI_DAEMON_LOG_OLD_PATH GTAVI_DATA_PATH("daemon.log.old")
#define GTAVI_DAEMON_STOP_PATH GTAVI_DATA_PATH("daemon.stop")
#define GTAVI_DAEMON_ONCE_PATH GTAVI_DATA_PATH("daemon.once")
#define GTAVI_DAEMON_LOG_ROTATE_BYTES (256 * 1024)
#define GTAVI_DAEMON_SLICE_MS 100u
#define GTAVI_DAEMON_OTHER_BUILD_READS 20u  // equal wrong reads of the hook bytes, one a poll

static const uint8_t kPrologue[GTAVI_FRAME_HOOK_STOLEN_LEN] = {GTAVI_FRAME_HOOK_STOLEN_BYTES};

static uint64_t now_ms(void) {
  struct timespec ts;
  if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
    return 0;
  }
  return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static int g_log_file_ok = 1;

static void dlog(const char* fmt, ...) {
  char msg[384];
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg, sizeof(msg), fmt, args);
  va_end(args);
  const uint64_t t = now_ms();
  printf("[gtavi-daemon] t=%llu.%03llu %s\n", (unsigned long long)(t / 1000u),
         (unsigned long long)(t % 1000u), msg);
  if (!g_log_file_ok) {
    return;
  }
  FILE* f = fopen(GTAVI_DAEMON_LOG_PATH, "a");
  if (!f) {
    g_log_file_ok = 0;  // keep klog; do not retry the file every line
    printf("[gtavi-daemon] log file %s unavailable (errno %d); klog only\n", GTAVI_DAEMON_LOG_PATH,
           errno);
    return;
  }
  fprintf(f, "t=%llu.%03llu wall=%lld %s\n", (unsigned long long)(t / 1000u),
          (unsigned long long)(t % 1000u), (long long)time(NULL), msg);
  fclose(f);
}

static void rotate_log(void) {
  struct stat st;
  if (stat(GTAVI_DAEMON_LOG_PATH, &st) == 0 && st.st_size > GTAVI_DAEMON_LOG_ROTATE_BYTES) {
    rename(GTAVI_DAEMON_LOG_PATH, GTAVI_DAEMON_LOG_OLD_PATH);
  }
}

static int stop_requested(void) {
  if (access(GTAVI_DAEMON_STOP_PATH, F_OK) == 0) {
    unlink(GTAVI_DAEMON_STOP_PATH);
    return 1;
  }
  return 0;
}

// A foreground observation can become stale before any of its reads, including between polls.
static int instance_read(int pid, uint64_t appid, uintptr_t at, void* out, size_t n) {
  return appid && gtavi_proc_app_id(pid) == appid ? gtavi_proc_read_nostop(pid, at, out, n) : -1;
}

#define CODE_PAGE_SIZE 4096u
#define CODE_PART_SIZE (1024u * 1024u)
#define CODE_PART_COUNT ((GTAVI_CODE_SIZE + CODE_PART_SIZE - 1u) / CODE_PART_SIZE)

typedef enum { CODE_INTERRUPTED, CODE_MISMATCH, CODE_MATCH, CODE_UNREADABLE } code_result;

// A short check at launch also catches a game that never reaches our readiness addresses.
// Only the full comparison after settling can authorize a load. Neither check writes.
static code_result edition_matches(const gtavi_daemon_fg* fg, int first_only, uint32_t digest[8],
                                   uint64_t parts[CODE_PART_COUNT]) {
  static const uint32_t known[][8] = GTAVI_CODE_DIGESTS;
  uint32_t part[8];
  uint8_t page[CODE_PAGE_SIZE];
  const uint32_t size = first_only ? sizeof(page) : GTAVI_CODE_SIZE;
  for (uint32_t off = 0; off < size; off += sizeof(page)) {
    const uint32_t within = off % CODE_PART_SIZE;
    if (!within && (gtavi_proc_foreground_app_id() != fg->appid ||
                    access(GTAVI_DAEMON_STOP_PATH, F_OK) == 0)) {
      return CODE_INTERRUPTED;  // Leave the stop file for the normal poll loop.
    }
    const uint32_t left = size - off;
    const uint32_t n = left < sizeof(page) ? left : sizeof(page);
    memset(page, first_only ? 0 : 0xa5, sizeof(page));  // A read can succeed and copy nothing.
    if (instance_read(fg->pid, fg->appid, GTAVI_CODE_BASE + off, page, n) != 0) {
      return CODE_UNREADABLE;
    }
    if (first_only) {
      uint32_t i = 0;
      while (i < n && !page[i]) {
        ++i;
      }
      if (i == n) {
        return CODE_UNREADABLE;
      }
    }
    if (n < sizeof(page)) {
      memset(page + n, 0, sizeof(page) - n);
    }
    code_page(digest, page, off, n, n == left);
    if (first_only) {
      static const uint32_t first[8] = GTAVI_CODE_FIRST;
      memcpy(parts, digest, sizeof(*parts));
      return memcmp(digest, first, sizeof(first)) == 0 ? CODE_MATCH : CODE_MISMATCH;
    }
    // Short, independent digests are for the mismatch report only. Reuse the page in hand.
    const int end = n == left || within + n == CODE_PART_SIZE;
    code_page(part, page, within, n, end);
    if (end) {
      memcpy(&parts[off / CODE_PART_SIZE], part, sizeof(*parts));
    }
  }
  for (size_t i = 0; i < sizeof(known) / sizeof(*known); ++i) {
    if (memcmp(digest, known[i], sizeof(known[i])) == 0) {
      return CODE_MATCH;
    }
  }
  return CODE_MISMATCH;
}

// Read-only readiness probe (debug-memory path; never stops the target).
static gtavi_daemon_probe probe_ready(int pid, uint64_t appid) {
  uint64_t ped = 0;
  if (instance_read(pid, appid, (uintptr_t)GTAVI_PLAYER_PED_GLOBAL_LIVE, &ped, sizeof(ped)) != 0) {
    return GTAVI_DAEMON_PROBE_READ_FAILED;
  }
  if (ped == 0) {
    return GTAVI_DAEMON_PROBE_NOT_READY;
  }
  uint8_t type = 0;
  if (instance_read(pid, appid, (uintptr_t)(ped + GTAVI_ENTITY_TYPE_OFFSET), &type, sizeof(type)) !=
      0) {
    return GTAVI_DAEMON_PROBE_READ_FAILED;
  }
  if (type != GTAVI_ENTITY_TYPE_PED) {
    return GTAVI_DAEMON_PROBE_NOT_READY;
  }
  uint8_t live[GTAVI_FRAME_HOOK_STOLEN_LEN] = {0};  // a read can succeed and copy nothing
  if (instance_read(pid, appid, (uintptr_t)GTAVI_FRAME_HOOK_TARGET, live, sizeof(live)) != 0) {
    return GTAVI_DAEMON_PROBE_READ_FAILED;
  }
  if (live[0] == 0xE9) {
    return GTAVI_DAEMON_PROBE_HOOKED;
  }
  if (memcmp(live, kPrologue, sizeof(live)) != 0) {
    return GTAVI_DAEMON_PROBE_UNSUPPORTED;
  }
  // The arm refuses while the HUD's window shows no movie, and a refused arm is not tried again:
  // wait for the movie here. Every other check stays with the arm, which says what is wrong.
  uint64_t movie = 0;
  if (instance_read(pid, appid, (uintptr_t)(GTAVI_HUD_WINDOW_LIVE + GTAVI_HUD_WINDOW_MOVIE_OFF),
                    &movie, sizeof(movie)) != 0) {
    return GTAVI_DAEMON_PROBE_READ_FAILED;
  }
  return movie ? GTAVI_DAEMON_PROBE_READY : GTAVI_DAEMON_PROBE_NOT_READY;
}

// Foreground identity with a per-app-id cache: the app id is unique per launch and its title and
// pid never change, so the search in gtavi_proc_foreground runs only when the app id moves.
typedef struct {
  uint64_t appid;
  uint64_t missed_appid;  // an app whose process was not found, and in how many polls
  unsigned missed;
  int pid;
  char title[32];
} fg_cache;

// A launch has its process within a few polls. After this many the log says what is missing.
#define FOREGROUND_MISSES 20u

static void read_foreground(fg_cache* cache, gtavi_daemon_fg* fg) {
  memset(fg, 0, sizeof(*fg));
  const uint64_t appid = gtavi_proc_foreground_app_id();
  if (appid == 0) {
    cache->appid = 0;
    return;
  }
  if (appid != cache->appid) {
    char title[32] = {0};
    int pid = -1;
    uint64_t token = 0;
    if (gtavi_proc_foreground(title, sizeof(title), &pid, &token) != 0 || token != appid) {
      cache->appid = 0;  // launch in progress or changed during discovery: retry next poll
      cache->missed = appid == cache->missed_appid ? cache->missed + 1 : 1;
      cache->missed_appid = appid;
      if (cache->missed == FOREGROUND_MISSES) {
        dlog("%s: still looking", gtavi_proc_last_error());
      }
      return;
    }
    cache->appid = appid;
    cache->pid = pid;
    memcpy(cache->title, title, sizeof(title));
  }
  fg->present = 1;
  fg->title = cache->title;
  fg->pid = cache->pid;
  fg->appid = cache->appid;
}

static void log_step(const gtavi_daemon_out* out, gtavi_daemon_probe probe, int probed) {
  if (!out->changed) {
    return;
  }
  dlog("%s -> %s pid=%d appid=%#llx probe=%s: %s", gtavi_daemon_state_name(out->from),
       gtavi_daemon_state_name(out->to), out->pid, (unsigned long long)out->appid,
       probed ? gtavi_daemon_probe_name(probe) : "-", out->reason);
}

// The instance the daemon armed, for the preferences writer.
static int g_armed_pid;
// Counts successful arms: the preferences writer follows an armed instance by this, not by its pid,
// which a later launch can reuse.
static uint32_t g_arm_serial;
static uint64_t g_armed_appid;
static uint64_t g_armed_mem;

// Each transfer needs its own check: file work and sleeps can separate the calls of one poll.
static int armed_read(int pid, uintptr_t at, void* out, size_t n) {
  return instance_read(pid, g_armed_appid, at, out, n);
}

static int armed_write(int pid, uintptr_t at, const void* in, size_t n) {
  return g_armed_appid && gtavi_proc_app_id(pid) == g_armed_appid
             ? gtavi_proc_write_nostop(pid, at, in, n)
             : -1;
}

// The arm record (arm_record.h), replaced atomically (temporary, then rename) on every arm. A
// failed write is logged, never fatal: the LAYOUT line in this log carries the same facts for the
// host tools.
static void write_arm_record(int pid, uint64_t appid, const gtavi_arm_result* res) {
  gtavi_arm_record rec;
  memset(&rec, 0, sizeof(rec));
  rec.version = GTAVI_ARM_RECORD_VERSION;
  rec.pid = pid;
  rec.appid = appid;
  rec.region_base = res->region_base;
  rec.region_size = res->region_size;
  rec.mem_addr = res->mem_addr;
  rec.mem_size = res->mem_size;
  rec.gate_addr = res->gate_addr;
  rec.input_addr = res->input_addr;
  rec.pad_ctx_addr = res->pad_ctx_addr;
  char text[GTAVI_ARM_RECORD_TEXT_MAX];
  const int len = gtavi_arm_record_format(&rec, text, sizeof(text));
  FILE* f = len > 0 ? fopen(GTAVI_ARM_RECORD_PATH ".tmp", "wb") : NULL;
  const int ok = f && fwrite(text, 1, (size_t)len, f) == (size_t)len;
  if (f && fclose(f) != 0) {
    dlog("arm record: close failed (errno %d)", errno);
  }
  if (!ok || rename(GTAVI_ARM_RECORD_PATH ".tmp", GTAVI_ARM_RECORD_PATH) != 0) {
    dlog("arm record: write failed (errno %d); the LAYOUT line above has the same facts", errno);
    return;
  }
  dlog("arm record: wrote %s", GTAVI_ARM_RECORD_PATH);
}

// The files the armed instance's loader could not read, never written for it, and the others
// held with them (gtavi_prefs_hold).
static gtavi_prefs_hold g_prefs_hold;

static void log_prefs_hold(void) {
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    if (!(g_prefs_hold.unread & GTAVI_PREFS_HOLD_BIT(i))) {
      continue;
    }
    if (g_prefs_hold.err[i] == EFBIG) {
      dlog("prefs: %s.ini is too large to read whole", gtavi_prefs_file_stems[i]);
    } else {
      dlog("prefs: %s.ini could not be read at load (errno %d)", gtavi_prefs_file_stems[i],
           g_prefs_hold.err[i]);
    }
  }
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    if (g_prefs_hold.files & GTAVI_PREFS_HOLD_BIT(i)) {
      dlog("prefs: %s.ini is not written for this game process", gtavi_prefs_file_stems[i]);
    }
  }
}

// " prefs.ini, places.ini" for the files of `mask` into `out`; returns the length.
static int files_named(char* out, size_t cap, unsigned mask) {
  int k = 0;
  for (int i = 0, first = 1; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    if (mask & GTAVI_PREFS_HOLD_BIT(i)) {
      k += snprintf(out + k, cap - (size_t)k, "%s %s.ini", first ? "" : ",",
                    gtavi_prefs_file_stems[i]);
      first = 0;
    }
  }
  return k;
}

// The console's own notification popup; a refused request is logged.
static void notify_console(const char* text) {
  const int rc = gtavi_plat_notify(text);
  if (rc != 0) {
    dlog("notify: \"%s\" not shown (rc %d)", text, rc);
  }
}

// The Language setting's stored code in a block (-1: none).
static int language_of(const gtavi_prefs* p) {
  int code = -1;
  for (uint32_t i = 0; i < p->setting_count && i < GTAVI_PREFS_SETTINGS; ++i) {
    if (p->settings[i].id == GTAVI_PREFS_LANGUAGE) {
      code = (int)p->settings[i].value;
    }
  }
  return code;
}

// Read-only check of the saved Language setting for notices emitted before gtavi_arm_menu runs
// (or after it refuses). Missing or unreadable files fall back to English without writing disk.
static int prefs_language_es(void) {
  static gtavi_prefs p;
  static gtavi_prefs_load_info info;
  gtavi_prefs_load(&p, GTAVI_PREFS_PATH, &gtavi_prefs_stdio, &info, NULL);
  static const int k_codes[] = GTAVI_LANG_CODES;
  return language_of(&p) == k_codes[GTAVI_LANG_SPANISH];
}

enum notice_id {
#define GTAVI_NOTICE(id, en, es) NOTICE_##id,
#include "loader/daemon/notices.def"
#undef GTAVI_NOTICE
};

static const char* const k_notice_text[][2] = {
#define GTAVI_NOTICE(id, en, es) [NOTICE_##id] = {en, es},
#include "loader/daemon/notices.def"
#undef GTAVI_NOTICE
};

#define GTAVI_NOTICE_FITS(text) (sizeof(text) > 1 && sizeof(text) <= 192)
#define GTAVI_NOTICE(id, en, es)                                 \
  _Static_assert(GTAVI_NOTICE_FITS(en) && GTAVI_NOTICE_FITS(es), \
                 #id " notice exceeds the formatting budget or is empty");
#include "loader/daemon/notices.def"
#undef GTAVI_NOTICE
#undef GTAVI_NOTICE_FITS

// The Language setting's sentence for the notices that come before gtavi_arm_menu has read the
// files, or after it refused.
static void notify_saved(enum notice_id id) {
  notify_console(k_notice_text[id][prefs_language_es()]);
}

// Each part is bounded by the local formatting buffer. If future wording fills the popup,
// send the completed sentences before starting the next one.
static void notice_add(char* text, size_t cap, size_t* n, const char* s) {
  const size_t k = strlen(s);
  if (*n + k >= cap) {
    notify_console(text);
    *n = 0;
  }
  memcpy(text + *n, s, k + 1);
  *n += k;
}

static void notice_holds(char* text, size_t cap, size_t* n, int es, int newer) {
  char part[320];
  unsigned unread = 0;
  int repair = 0;
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    const gtavi_prefs_hold_reason* why = &g_prefs_hold.reason[i];
    const char* name = gtavi_prefs_file_stems[i];
    const char* other = gtavi_prefs_file_stems[why->other];
    switch (why->kind) {
      case GTAVI_PREFS_HOLD_READ:
        unread |= GTAVI_PREFS_HOLD_BIT(i);
        continue;
      case GTAVI_PREFS_HOLD_SETTING:
        snprintf(part, sizeof(part), k_notice_text[NOTICE_HOLD_SETTING][es], name, why->line);
        break;
      case GTAVI_PREFS_HOLD_RECORD:
        snprintf(part, sizeof(part), k_notice_text[NOTICE_HOLD_RECORD][es], name, why->line, other);
        break;
      default:
        continue;
    }
    repair = 1;
    notice_add(text, cap, n, part);
  }
  if (unread) {
    int k = snprintf(part, sizeof(part), "%s", k_notice_text[NOTICE_HOLD_UNREAD][es]);
    k += files_named(part + k, sizeof(part) - (size_t)k, unread);
    snprintf(part + k, sizeof(part) - (size_t)k, ".");
    notice_add(text, cap, n, part);
  }
  if (repair) {
    notice_add(text, cap, n, k_notice_text[NOTICE_HOLD_REPAIR][es]);
  }
  if (newer) {
    return;
  }
  if (g_prefs_hold.files == GTAVI_PREFS_HOLD_ALL) {
    notice_add(text, cap, n, k_notice_text[NOTICE_HOLD_ALL][es]);
  } else if (g_prefs_hold.files == unread) {
    notice_add(text, cap, n, k_notice_text[NOTICE_HOLD_THERE][es]);
  } else {
    int k = snprintf(part, sizeof(part), "%s", k_notice_text[NOTICE_HOLD_WHERE][es]);
    k += files_named(part + k, sizeof(part) - (size_t)k, g_prefs_hold.files);
    snprintf(part + k, sizeof(part) - (size_t)k, "%s", k_notice_text[NOTICE_HOLD_REST][es]);
    notice_add(text, cap, n, part);
  }
}

// Recheck that `pid` is still the instance the state machine approved, then arm. Returns 1 only
// when gtavi_arm_menu reported every hook in place.
static int arm_instance(int pid, uint64_t appid) {
  if (appid == 0 || gtavi_proc_app_id(pid) != appid || gtavi_proc_foreground_app_id() != appid) {
    dlog("arm aborted pid=%d appid=%#llx: instance changed before arming (nothing written)", pid,
         (unsigned long long)appid);
    return 0;
  }
  gtavi_arm_result res;
  const int rc = gtavi_arm_menu(pid, appid, &res);
  if (rc != 0 || !res.armed) {
    dlog("arm FAILED pid=%d appid=%#llx rc=%d%s (see klog for the refusal detail)", pid,
         (unsigned long long)appid, rc,
         res.partial_start ? ": partial start, restart the game" : "");
    static int told_pid;
    static uint64_t told_appid;
    // Once per game launch, however often the arm is retried, and not about a game that is closed.
    if ((told_pid != pid || told_appid != appid) && gtavi_proc_app_id(pid) == appid) {
      told_pid = pid;
      told_appid = appid;
      notify_saved(res.partial_start ? NOTICE_PARTIAL_START : NOTICE_LOAD_FAILED);
    }
    return 0;
  }
  dlog("arm OK pid=%d appid=%#llx mem=%#llx pad_ctx=%#llx", pid, (unsigned long long)appid,
       (unsigned long long)res.mem_addr, (unsigned long long)res.pad_ctx_addr);
  // Every address a host tool needs, in one parseable line (arm_layout.parse_layout).
  dlog(
      "LAYOUT: pid=%d appid=%#llx region=%#llx region_size=%#llx mem=%#llx mem_size=%llu "
      "gate=%#llx input=%#llx pad_ctx=%#llx hud_ctx=%#llx",
      pid, (unsigned long long)appid, (unsigned long long)res.region_base,
      (unsigned long long)res.region_size, (unsigned long long)res.mem_addr,
      (unsigned long long)res.mem_size, (unsigned long long)res.gate_addr,
      (unsigned long long)res.input_addr, (unsigned long long)res.pad_ctx_addr,
      (unsigned long long)res.hud_ctx_addr);
  write_arm_record(pid, appid, &res);
  g_armed_pid = pid;
  g_arm_serial++;
  g_armed_appid = appid;
  g_armed_mem = res.mem_addr;  // the prefs reader follows the armed mem, wherever it lives
  g_prefs_hold = res.prefs_hold;
  log_prefs_hold();
  gtavi_dcat_language(res.prefs_language);
  // The sentences below follow the Language setting as loaded (English or Spanish).
  static const int k_codes[] = GTAVI_LANG_CODES;
  const int es = res.prefs_language == k_codes[GTAVI_LANG_SPANISH];
  // A theme that is there but could not be used: the menu never writes it, so nothing is held for
  // it, and the sentence says so beside any hold.
  const char* theme = "";
  if (res.theme_state == GTAVI_THEME_UNREADABLE) {
    theme = k_notice_text[NOTICE_THEME_UNREAD][es];
  } else if (res.theme_state == GTAVI_THEME_TOO_LARGE) {
    theme = k_notice_text[NOTICE_THEME_LARGE][es];
  }
  if (res.prefs_newer || res.prefs_damaged || res.prefs_conflict || res.prefs_unread ||
      g_prefs_hold.files || theme[0]) {
    char text[1536];
    char part[256];
    size_t n = 0;
    notice_add(text, sizeof(text), &n, k_notice_text[NOTICE_LOADED_BUT][es]);
    if (res.prefs_newer) {
      notice_add(text, sizeof(text), &n, k_notice_text[NOTICE_NEWER][es]);
    }
    if (g_prefs_hold.files) {
      notice_holds(text, sizeof(text), &n, es, res.prefs_newer);
    }
    if (!res.prefs_newer && res.prefs_damaged) {
      snprintf(part, sizeof(part), k_notice_text[NOTICE_DAMAGED][es], res.prefs_damaged);
      notice_add(text, sizeof(text), &n, part);
    }
    if (!res.prefs_newer && res.prefs_conflict) {
      snprintf(part, sizeof(part), k_notice_text[NOTICE_CONFLICT][es], res.prefs_conflict);
      notice_add(text, sizeof(text), &n, part);
    }
    if (res.prefs_unread) {
      snprintf(part, sizeof(part), k_notice_text[NOTICE_UNREAD][es], res.prefs_unread,
               res.prefs_unread_first, res.prefs_unread > 1 ? k_notice_text[NOTICE_MORE][es] : "");
      notice_add(text, sizeof(text), &n, part);
    }
    notice_add(text, sizeof(text), &n, theme);
    notify_console(text);
  } else {
    notify_console(k_notice_text[NOTICE_LOADED][es]);
  }
  if (res.hud_ctx_addr) {
    dlog("hud hook armed (count-only) pid=%d hud_ctx=%#llx hud_hook=%#llx hud=%#llx", pid,
         (unsigned long long)res.hud_ctx_addr, (unsigned long long)res.hud_hook_entry,
         (unsigned long long)res.hud_object);
  }
  if (gtavi_proc_app_id(pid) != appid) {
    dlog("warning: pid=%d no longer reports appid=%#llx after arming", pid,
         (unsigned long long)appid);
  }
  return 1;
}

// Daemon-served catalogs (menu_dcat.h): serve the armed worker's request window when its seq moved.
// Reads and writes the armed instance only, without stopping it; the response's seq is written
// last.
extern const gtavi_dcat_table gtavi_dcat_peds;
extern const gtavi_dcat_table gtavi_dcat_anims;
extern const gtavi_dcat_table gtavi_dcat_wardrobe;
static const gtavi_dcat_table* const k_dcat_tables[GTAVI_DCAT_COUNT] = {
    0, &gtavi_dcat_peds, &gtavi_dcat_anims, &gtavi_dcat_wardrobe};
#if GTAVI_ARMED(HUD_PRESENTER)
// Names the armed worker learned from the game's text (the learn window, names_rt): in memory only,
// for that worker; another arm starts empty.
static gtavi_dcat_learned g_learned;
static uint32_t g_learned_arm;
static void dcat_learn_poll(void) {
  if (g_learned_arm != g_arm_serial) {
    g_learned_arm = g_arm_serial;
    gtavi_dcat_learned_clear(&g_learned);
  }
  const uintptr_t w = (uintptr_t)(g_armed_mem + offsetof(gtavi_worker_mem, dcat_learn));
  uint32_t rseq = 0, aseq = 0;
  if (armed_read(g_armed_pid, w + offsetof(gtavi_dcat_learn_window, req.seq), &rseq,
                 sizeof(rseq)) != 0 ||
      armed_read(g_armed_pid, w + offsetof(gtavi_dcat_learn_window, resp.seq), &aseq,
                 sizeof(aseq)) != 0 ||
      !rseq || rseq == aseq) {
    return;
  }
  static gtavi_dcat_learn_req req;
  if (armed_read(g_armed_pid, w + offsetof(gtavi_dcat_learn_window, req), &req, sizeof(req)) != 0 ||
      req.seq != rseq) {
    return;
  }
  static gtavi_dcat_learn_resp resp;
  gtavi_dcat_learn_serve(k_dcat_tables, GTAVI_DCAT_COUNT, &g_learned, &req, &resp);
  _Static_assert(offsetof(gtavi_dcat_learn_resp, version) == sizeof(resp.seq),
                 "all but the number is written before it");
  const uintptr_t body =
      w + offsetof(gtavi_dcat_learn_window, resp) + offsetof(gtavi_dcat_learn_resp, version);
  if (armed_write(g_armed_pid, body, &resp.version,
                  sizeof(resp) - offsetof(gtavi_dcat_learn_resp, version)) != 0 ||
      armed_write(g_armed_pid, w + offsetof(gtavi_dcat_learn_window, resp.seq), &rseq,
                  sizeof(rseq)) != 0) {
    dlog("catalog: learn answer for seq %u not written (%s)", rseq, gtavi_proc_last_error());
  }
}
#endif

static void dcat_poll(void) {
  static uint32_t served;
  if (!g_armed_pid || !g_armed_mem) {
    return;
  }
#if GTAVI_ARMED(HUD_PRESENTER)
  dcat_learn_poll();
#endif
  const uintptr_t w = (uintptr_t)(g_armed_mem + offsetof(gtavi_worker_mem, dcat));
  uint32_t rseq = 0, aseq = 0;
  if (armed_read(g_armed_pid, w + offsetof(gtavi_dcat_window, req.seq), &rseq, sizeof(rseq)) != 0 ||
      armed_read(g_armed_pid, w + offsetof(gtavi_dcat_window, resp.seq), &aseq, sizeof(aseq)) !=
          0 ||
      !rseq || rseq == aseq) {
    return;
  }
  static gtavi_dcat_req req;
  if (armed_read(g_armed_pid, w + offsetof(gtavi_dcat_window, req), &req, sizeof(req)) != 0 ||
      req.seq != rseq) {
    return;  // moved on: the next slice reads the newer request
  }
  static gtavi_dcat_resp resp;
#if GTAVI_ARMED(HUD_PRESENTER)
  gtavi_dcat_serve_learned(k_dcat_tables, GTAVI_DCAT_COUNT, &g_learned, &req, &resp);
#else
  gtavi_dcat_serve(k_dcat_tables, GTAVI_DCAT_COUNT, &req, &resp);
#endif
  resp.served = ++served;
  const uintptr_t body = w + offsetof(gtavi_dcat_window, resp) + offsetof(gtavi_dcat_resp, version);
  if (armed_write(g_armed_pid, body, &resp.version,
                  sizeof(resp) - offsetof(gtavi_dcat_resp, version)) != 0 ||
      armed_write(g_armed_pid, w + offsetof(gtavi_dcat_window, resp.seq), &rseq, sizeof(rseq)) !=
          0) {
    dlog("catalog: page for seq %u not written (%s)", rseq, gtavi_proc_last_error());
  }
}

// Sleep `ms` in short slices; 1 if a stop was requested meanwhile.
static int wait_ms(uint32_t ms) {
  uint32_t left = ms;
  for (;;) {
    if (stop_requested()) {
      return 1;
    }
    if (left == 0) {
      return 0;
    }
    dcat_poll();  // catalog pages are answered within a slice
    const uint32_t slice = left < GTAVI_DAEMON_SLICE_MS ? left : GTAVI_DAEMON_SLICE_MS;
    usleep((useconds_t)slice * 1000u);
    left -= slice;
  }
}

// Tells the worker the outcome of the last persist attempt (gtavi_worker_mem.prefs_sync_word, which
// only the daemon writes), once per change. A failed write is logged; the next change retries it.
static void prefs_report(gtavi_prefs_sync* sync) {
  static uint64_t reported;
  static uint32_t reported_arm;
  const uint64_t word = GTAVI_PREFS_SYNC_WORD(sync->state_seq, sync->state);
  if (word == reported && reported_arm == g_arm_serial) {
    return;
  }
  const uintptr_t at = (uintptr_t)(g_armed_mem + offsetof(gtavi_worker_mem, prefs_sync_word));
  if (armed_write(g_armed_pid, at, &word, sizeof(word)) != 0) {
    dlog("prefs: status report failed (%s)", gtavi_proc_last_error());
    return;
  }
  reported = word;
  reported_arm = g_arm_serial;
}

// Preferences writer: while the armed instance is still in the foreground, read the worker's
// prefs.seq (read-only, no stop) and, once a change has settled, read the block, validate it and
// replace the files (gtavi_prefs_replace: each previous file survives every failure). Never writes
// for another instance, never writes an invalid block, never acknowledges a seq it did not write,
// and stops following once the instance is gone.
static void prefs_poll(gtavi_prefs_sync* sync, uint64_t now) {
  if (!g_armed_pid || !g_armed_mem) {
    return;
  }
  if (gtavi_proc_app_id(g_armed_pid) != g_armed_appid) {
    dlog("prefs: armed instance pid=%d gone; %u write(s), %u failure(s)", g_armed_pid, sync->writes,
         sync->failures);
    // The record names a process that no longer exists: nothing is left to retire.
    if (unlink(GTAVI_ARM_RECORD_PATH) == 0) {
      dlog("arm record: removed (instance gone)");
    }
    g_armed_pid = 0;
    g_armed_mem = 0;
    memset(&g_prefs_hold, 0, sizeof(g_prefs_hold));
    return;
  }
  static uint32_t followed_arm;
  if (followed_arm != g_arm_serial || sync->instance != (uint64_t)g_armed_pid) {
    followed_arm = g_arm_serial;
    gtavi_prefs_sync_begin(sync, (uint64_t)g_armed_pid, now);
  }
  const uintptr_t block = (uintptr_t)(g_armed_mem + offsetof(gtavi_worker_mem, prefs));
  uint32_t seq = 0;
  if (armed_read(g_armed_pid, block + offsetof(gtavi_prefs, seq), &seq, sizeof(seq)) != 0) {
    return;
  }
  if (!gtavi_prefs_sync_step(sync, (uint64_t)g_armed_pid, seq, now)) {
    return;
  }
  static gtavi_prefs prefs;
  if (armed_read(g_armed_pid, block, &prefs, sizeof(prefs)) != 0 || prefs.seq != seq) {
    // A failed read or a block that moved on: nothing written or acknowledged; the next poll
    // sees the new seq (settling again) or reads this one again.
    dlog("prefs: block seq %u not read whole; retried", seq);
    return;
  }
  if (!gtavi_prefs_valid(&prefs)) {
    dlog("prefs: block seq %u invalid; not written", seq);
    gtavi_prefs_sync_failed(sync, seq, GTAVI_PREFS_SYNC_INVALID, now);
    prefs_report(sync);
    return;
  }
  gtavi_dcat_language(language_of(&prefs));  // the menu shows it whether or not a file can be saved
  gtavi_prefs_replace_info info;
  const uint32_t saved =
      gtavi_prefs_replace_held(&prefs, GTAVI_PREFS_PATH, &gtavi_prefs_stdio, &g_prefs_hold, &info);
  for (int i = 0; i < GTAVI_PREFS_FILE_COUNT; ++i) {
    if (info.originals & GTAVI_PREFS_HOLD_BIT(i)) {
      const char* stem = gtavi_prefs_file_stems[i];
      dlog("prefs: %s.ini had no final line ending, kept a copy as %s.original.ini", stem, stem);
    }
  }
  if (saved != GTAVI_PREFS_SYNC_OK) {
    if (info.stage == GTAVI_PREFS_STAGE_HELD) {
      dlog(
          "prefs: seq %u: %d file(s) written; a change to a file held since load is not saved "
          "(held files changed %#x)",
          seq, info.written, info.held);
      gtavi_prefs_sync_failed(sync, seq, info.state, now);
      sync->refused_seq = seq;  // held for the whole game process: retrying cannot write it
      prefs_report(sync);
      return;
    }
    dlog(
        "prefs: seq %u not written: state %u stage %d errno %d (previous file %zu B version %d, %d "
        "newer line(s) carried, %d would not fit); the files not written are unchanged",
        seq, info.state, info.stage, info.err, info.old_len, info.old_version, info.carried,
        info.dropped);
    gtavi_prefs_sync_failed(sync, seq, info.state, now);
    prefs_report(sync);
    return;
  }
  gtavi_prefs_sync_written(sync, seq);
  prefs_report(sync);
  uint32_t named = 0;  // saved locations carrying a name (written as "name" lines)
  for (uint32_t i = 0; i < prefs.location_count; ++i) {
    named += prefs.locations[i].name.kind != GTAVI_PREFS_KIND_NONE ? 1u : 0u;
  }
  dlog(
      "prefs: wrote seq %u v%u, %d file(s) (%u location(s), %u named, %u favorite(s), %u "
      "setting(s), %u build(s), %d unknown line(s) carried, %d damaged line(s) of the previous "
      "files not kept)",
      seq, GTAVI_PREFS_FILE_VERSION, info.written, prefs.location_count, named,
      prefs.favorite_count, prefs.setting_count, prefs.build_count, info.carried, info.old_damaged);
}

// Once per launch, whichever check of the game's build finds it first. Returns whether this call
// told it.
static int tell_build(uint64_t appid, enum notice_id id) {
  static uint64_t told;
  if (told == appid) {
    return 0;
  }
  told = appid;
  notify_saved(id);
  return 1;
}

typedef struct {
  uint32_t last[8];
  unsigned equal;
} first_page_watch;

static code_result verify_edition(const gtavi_daemon_fg* fg, first_page_watch* watch) {
  const int first_only = watch != NULL;
  uint32_t digest[8];
  uint64_t parts[CODE_PART_COUNT];
  const uint64_t start = now_ms();
  code_result result = edition_matches(fg, first_only, digest, parts);
  if (gtavi_proc_foreground_app_id() != fg->appid || gtavi_proc_app_id(fg->pid) != fg->appid ||
      access(GTAVI_DAEMON_STOP_PATH, F_OK) == 0) {
    result = CODE_INTERRUPTED;
  }
  // At startup only a stable mismatch is evidence. Compare the full digest, never the
  // shortened one in the log. After settling, the full scan has no such grace period.
  if (watch) {
    if (result == CODE_INTERRUPTED || result == CODE_UNREADABLE) {
      watch->equal = 0;
      return CODE_INTERRUPTED;
    }
    if (result == CODE_MISMATCH) {
      if (!watch->equal || memcmp(watch->last, digest, sizeof(digest)) != 0) {
        memcpy(watch->last, digest, sizeof(digest));
        watch->equal = 0;
      }
      if (++watch->equal < GTAVI_DAEMON_OTHER_BUILD_READS) {
        return CODE_INTERRUPTED;
      }
    }
  }
  static const char* const status[] = {[CODE_INTERRUPTED] = "interrupted",
                                       [CODE_MISMATCH] = "mismatch",
                                       [CODE_MATCH] = "matched",
                                       [CODE_UNREADABLE] = "unreadable"};
  dlog("%s %s %s in %llu ms", fg->title, first_only ? "first page" : "code", status[result],
       (unsigned long long)(now_ms() - start));
  if (result == CODE_MISMATCH) {
    dlog("code-mismatch %s %s bytes=%u", fg->title, GTAVI_TARGET_VERSION,
         first_only ? CODE_PAGE_SIZE : GTAVI_CODE_SIZE);
    for (unsigned i = 0; i < (first_only ? 1u : CODE_PART_COUNT); ++i) {
      dlog("code-part %u %016llx", i, (unsigned long long)__builtin_bswap64(parts[i]));
    }
  }
  if (result == CODE_MISMATCH || result == CODE_UNREADABLE) {
    tell_build(fg->appid, NOTICE_NOT_VERIFIED);
  }
  return result;
}

// Another game build never gets past probe_ready, which waits for a player at this build's address.
// So the hook bytes are watched on their own. This only speaks and never stops an arm: they might
// read wrong for a while when the right game loads.
static void watch_build(const gtavi_daemon_fg* fg, const uint8_t* live) {
  static const uint8_t blank[GTAVI_FRAME_HOOK_STOLEN_LEN];
  static uint8_t last[GTAVI_FRAME_HOOK_STOLEN_LEN];
  static uint64_t appid;
  static unsigned equal;
  if (live[0] == 0xE9 || memcmp(live, blank, sizeof(last)) == 0 ||
      memcmp(live, kPrologue, sizeof(last)) == 0) {
    equal = 0;
    return;
  }
  if (appid != fg->appid || memcmp(live, last, sizeof(last)) != 0) {
    equal = 0;
  }
  appid = fg->appid;
  memcpy(last, live, sizeof(last));
  if (++equal == GTAVI_DAEMON_OTHER_BUILD_READS && tell_build(appid, NOTICE_UNSUPPORTED)) {
    dlog("prologue mismatch (not " GTAVI_TARGET_VERSION "): starts %02x%02x%02x%02x", live[0],
         live[1], live[2], live[3]);
  }
}

// The hook bytes of one poll, read once for every check that wants them. They stay zero when the
// read fails, or succeeds and copies nothing.
typedef struct {
  int read;
  uint8_t bytes[GTAVI_FRAME_HOOK_STOLEN_LEN];
} hook_sample;

static const uint8_t* sample_hook(const gtavi_daemon_fg* fg, hook_sample* sample) {
  if (!sample->read) {
    sample->read = 1;
    if (instance_read(fg->pid, fg->appid, GTAVI_FRAME_HOOK_TARGET, sample->bytes,
                      sizeof(sample->bytes)) != 0) {
      memset(sample->bytes, 0, sizeof(sample->bytes));
    }
  }
  return sample->bytes;
}

// Whether the known code is at the hook's place in a game that begins at `base` instead.
static int displaced_code(const gtavi_daemon_fg* fg, uint64_t base) {
  const uintptr_t offset = GTAVI_FRAME_HOOK_TARGET - GTAVI_EXPECTED_GAME_BASE;
  uint8_t shifted[GTAVI_FRAME_HOOK_STOLEN_LEN] = {0};
  return base && base != GTAVI_EXPECTED_GAME_BASE &&
         base <= UINTPTR_MAX - offset - sizeof(shifted) &&
         instance_read(fg->pid, fg->appid, base + offset, shifted, sizeof(shifted)) == 0 &&
         memcmp(shifted, kPrologue, sizeof(shifted)) == 0;
}

// Whether this launch began without kstuff, which has the game's code at the addresses the menu
// knows. The known code there settles it and nothing more is read. Otherwise the game's reported
// base says where else to look, and only the known code at that place refuses the launch: the base
// alone proves nothing. While neither is seen, nothing is held back and the next poll that may
// `look` tries again.
static int needs_kstuff(const gtavi_daemon_fg* fg, hook_sample* sample, int look) {
  static gtavi_daemon_instance checked;
  static enum { UNKNOWN, USUAL, DISPLACED } place;
  static uint64_t logged;
  const int same = fg->appid == checked.appid && fg->pid == checked.pid;
  if (!look || (same && place != UNKNOWN)) {
    return same && place == DISPLACED;
  }
  if (!same) {
    checked = (gtavi_daemon_instance){fg->pid, fg->appid};
    place = UNKNOWN;
    logged = 0;
  }
  if (memcmp(sample_hook(fg, sample), kPrologue, sizeof(kPrologue)) == 0) {
    place = USUAL;
    return 0;
  }
  const uint64_t base = gtavi_plat_game_base(fg->pid, fg->appid);
  if (base && base != logged) {
    logged = base;
    dlog("%s base=%#llx", fg->title, (unsigned long long)base);
  }
  if (!displaced_code(fg, base) || gtavi_proc_foreground_app_id() != fg->appid ||
      gtavi_proc_app_id(fg->pid) != fg->appid) {
    return 0;
  }
  place = DISPLACED;
  dlog("the game's code is not where kstuff puts it -- not arming, game writes=none");
  notify_saved(NOTICE_NEEDS_KSTUFF);
  return 1;
}

// Single-instance guard. Returns the held lock fd, or -1 (another daemon holds it, or the lock
// could not be created; both refuse to run: two daemons could race the same arm).
static int acquire_lock(void) {
  int fd = open(GTAVI_DAEMON_LOCK_PATH, O_CREAT | O_RDWR, 0644);
  if (fd < 0) {
    dlog("lock: cannot open %s (errno %d): refusing to run", GTAVI_DAEMON_LOCK_PATH, errno);
    return -1;
  }
  if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
    const int err = errno;
    close(fd);
    if (err != EWOULDBLOCK) {
      dlog("lock: cannot lock %s (errno %d): refusing to run", GTAVI_DAEMON_LOCK_PATH, err);
      return -1;
    }
    dlog("lock: %s is held: another daemon is running; exiting", GTAVI_DAEMON_LOCK_PATH);
    notify_saved(NOTICE_ALREADY_RUNNING);
    return -1;
  }
  char line[32];
  int n = snprintf(line, sizeof(line), "%d\n", (int)getpid());
  if (ftruncate(fd, 0) == 0 && n > 0) {
    (void)!write(fd, line, (size_t)n);
  }
  return fd;
}

int main(void) {
#ifdef SYS_thr_set_name
  syscall(SYS_thr_set_name, -1, "gtavi-menu.elf");  // Payload Manager lists names that end in .elf
#endif
  printf("[gtavi-daemon] PPSA38500 01.002.001 watch-and-arm menu daemon\n");
  if (gtavi_proc_backend_init() != 0) {
    printf("[gtavi-daemon] backend init failed: %s\n", gtavi_proc_last_error());
    return 1;
  }
  if (mkdir(GTAVI_DATA_DIR, 0755) != 0 && errno != EEXIST) {
    printf("[gtavi-daemon] mkdir %s failed (errno %d)\n", GTAVI_DATA_DIR, errno);
  }
  const int lock_fd = acquire_lock();
  if (lock_fd < 0) {
    return 1;
  }
  unlink(GTAVI_DAEMON_STOP_PATH);  // a leftover sentinel must not stop this fresh daemon
  struct stat sb;
  const int once_mode = (stat(GTAVI_DAEMON_ONCE_PATH, &sb) == 0);
  if (once_mode) {
    unlink(GTAVI_DAEMON_ONCE_PATH);
    dlog("single-shot mode: will exit after first arm");
  }
  rotate_log();

  gtavi_daemon_config cfg;
  gtavi_daemon_config_defaults(&cfg);
  static gtavi_daemon_sm sm;
  gtavi_daemon_sm_init(&sm, GTAVI_TARGET_TITLE, &cfg);
  dlog("started pid=%d: poll=%ums ready_polls=%u settle=%ums; stop with %s", (int)getpid(),
       cfg.poll_ms, cfg.ready_polls, cfg.settle_ms, GTAVI_DAEMON_STOP_PATH);

  fg_cache cache;
  memset(&cache, 0, sizeof(cache));
  gtavi_prefs_use_notes(gtavi_prefs_setting_note, gtavi_prefs_row_note);
  gtavi_prefs_use_toggles(gtavi_prefs_row_is_toggle);
  notify_console(GTAVI_MENU_NAME " v" GTAVI_MENU_VERSION " daemon up");
  static gtavi_prefs_sync prefs_sync;
  gtavi_daemon_instance checked = {0};
  first_page_watch watch = {0};
  code_result first_page = CODE_INTERRUPTED;
  for (;;) {
    prefs_poll(&prefs_sync, now_ms());
    gtavi_daemon_fg fg;
    read_foreground(&cache, &fg);
    // The app id survives a foreground blip. A new launch must earn its own match, even on the same
    // pid. Only the title the target names needs the code comparison.
    const int other = fg.present && strcmp(fg.title, GTAVI_CODE_CHECK_TITLE) == 0;
    if (!other) {
      watch.equal = 0;
    } else if (fg.appid != checked.appid || fg.pid != checked.pid) {
      checked = (gtavi_daemon_instance){fg.pid, fg.appid};
      watch.equal = 0;
      first_page = CODE_INTERRUPTED;
    }
    const char* const admitted = first_page == CODE_MATCH ? GTAVI_CODE_CHECK_TITLE : NULL;
    sm.title = other ? admitted : GTAVI_TARGET_TITLE;
    // The target's own title is looked at only in the polls that read its hook bytes anyway.
    hook_sample sample = {0};
    const int first = other && first_page == CODE_INTERRUPTED;
    if (needs_kstuff(&fg, &sample, first || gtavi_daemon_sm_wants_probe(&sm, &fg))) {
      fg.present = 0;
    } else if (first) {
      first_page = verify_edition(&fg, &watch);
      sm.title = first_page == CODE_MATCH ? GTAVI_CODE_CHECK_TITLE : NULL;
    }
    const int probed = gtavi_daemon_sm_wants_probe(&sm, &fg);
    if (probed) {
      watch_build(&fg, sample_hook(&fg, &sample));
    }
    gtavi_daemon_probe probe =
        probed ? probe_ready(fg.pid, fg.appid) : GTAVI_DAEMON_PROBE_NOT_READY;
    gtavi_daemon_out out;
    const uint64_t now = now_ms();
    int verified = !other;
    if (other && probe == GTAVI_DAEMON_PROBE_READY) {
      // An arm request immediately enters terminal history. Preview this poll on a copy so
      // leaving during the read-only comparison restarts settling without consuming the launch.
      gtavi_daemon_sm next = sm;
      gtavi_daemon_sm_step(&next, &fg, probe, now, &out);
      if (out.action == GTAVI_DAEMON_ACT_ARM) {
        const code_result result = verify_edition(&fg, NULL);
        verified = result == CODE_MATCH;
        if (result == CODE_INTERRUPTED) {
          probe = GTAVI_DAEMON_PROBE_NOT_READY;
        }
      }
    }
    gtavi_daemon_sm_step(&sm, &fg, probe, now, &out);
    log_step(&out, probe, probed);
    if (probed && probe == GTAVI_DAEMON_PROBE_UNSUPPORTED && out.changed &&
        out.to == GTAVI_DAEMON_SKIPPED) {
      tell_build(fg.appid, NOTICE_UNSUPPORTED);
    }
    if (out.action == GTAVI_DAEMON_ACT_ARM) {
      const int ok = verified && arm_instance(out.pid, out.appid);
      gtavi_daemon_sm_arm_result(&sm, ok, &out);
      log_step(&out, probe, 0);
      if (once_mode) {
        dlog("single-shot: arm %s, exiting", ok ? "succeeded" : "failed");
        break;
      }
    }
    if (wait_ms(cfg.poll_ms)) {
      break;
    }
  }
  dlog("stop requested: exiting (arms requested this run: %u)", sm.arms_requested);
  close(lock_fd);
  return 0;
}
