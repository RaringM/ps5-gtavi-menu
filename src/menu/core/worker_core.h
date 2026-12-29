// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "menu/core/blob_linkage.h"
#include "menu/core/names_rt.h"
#include "menu/core/worker_access.h"
#include "menu/ui/menu_core.h"
#include "menu/ui/menu_info.h"
#include "menu/ui/menu_scene.h"
#include "menu_dcat.h"
#include "menu_prefs.h"
#include "menu_setting.h"
#include "platform/perf_tsc.h"
#include "platform/worker_platform.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The menu's working state and the worker's entry point. Once per frame the frame hook calls
// gtavi_worker_tick(m), which reads the pad, steps the menu (input, navigation, callbacks), runs
// the features and publishes the scene that hud_present.c draws in the game's own HUD.

// Natives the worker may call: GTAVI_N_<ID> indexes gtavi_worker_mem.nat (worker_natives.def).
typedef enum {
#define GTAVI_NATIVE(id, live) GTAVI_N_##id,
#include "menu/game/worker_natives.def"
#undef GTAVI_NATIVE
  GTAVI_N_COUNT
} gtavi_native_id;

#define GTAVI_NAT(m, id) ((m)->nat[GTAVI_N_##id])

// What the worker still holds in the game: GTAVI_HELD_<ID> bits of held_mask and GTAVI_HELD2_<ID>
// bits of held_mask_ext, one worker_held.def line each.
#include "generated/worker_held_bits.h"

#define GTAVI_SPAWN_SNAP_MAX 1024u  // pool capacity the snapshot can hold (refuse a larger pool)

#include "menu/core/worker_core_types.h"

enum {
#define GTAVI_RELEASE(unit, id, kind, label, check, fn) GTAVI_RELEASE_ID_##id,
#define GTAVI_RELEASE_PAGE_JOB(unit, id, kind, label, state, stop, host_case) GTAVI_RELEASE_ID_##id,
#define GTAVI_RELEASE_PENDING(unit, id, kind, label, check) GTAVI_RELEASE_ID_##id,
#include "menu/core/units.def"
#define GTAVI_HELD_BIT(word, bit, id, name, tool) GTAVI_RELEASE_ID_HOLD_##id,
#include "menu/core/worker_held.def"
#undef GTAVI_HELD_BIT
  GTAVI_RELEASE_COUNT
};

// Some counters and last results are only read by test tools to check what the worker did.
typedef struct gtavi_worker_mem {
  // --- Filled before the first tick (by the arming loader on hardware, or by a test). ---
  const uint32_t* buttons;  // shared slot the pad hook publishes pre-mask buttons to (may be 0)
  uint32_t pad_analog;  // the pad hook's left stick x, y and L2, R2 (x | y<<8 | l2<<16 | r2<<24)
  uint64_t pad_layout_addr;  // loader: GTAVI_PAD_LAYOUT_ADDR_LIVE (gtavi_pad_side)
  // Set (recomputed every tick) while No-Clip or Telekinesis takes L2, R2, L3 and Circle: the pad
  // hook then hides them from the game while the menu is closed. Builds without Telekinesis point
  // the hook at nc_applied instead.
  int32_t pad_capture;
  uint32_t mask_up;
  uint32_t mask_down;
  uint32_t mask_left;
  uint32_t mask_right;
  uint32_t mask_select;
  uint32_t mask_back;
  uint32_t mask_toggle;
  uint32_t mask_fav;    // favourites pin (Square); 0 = favourites disabled
  uint32_t mask_card;   // detail card page (R3); 0 = one page only
  uint32_t mask_wheel;  // Quick Wheel chord (R1+Right); 0 = no wheel shortcut

  // --- Native entry points (0 = unbound, the feature stays inert). The arming loader fills them
  // from the target header, tests bind mocks. Read them with GTAVI_NAT(m, ID). ---
  uint64_t nat[GTAVI_N_COUNT];

  // --- Worker-owned state. ---
  int32_t initialized;
  gtavi_menu_core core;

  // --- Diagnostics, read by the host tests and the live readers. ---
  uint32_t tick_count;
  int32_t menu_open;
  int32_t menu_selected;
  int32_t menu_depth;

  // One native call's cells.
  struct {
    uint64_t cells_ptr;  // +0x00 -> &args[0]
    uint64_t ret_ptr;    // +0x08 -> &ret[0]
    uint64_t argcount;   // +0x10
    uint64_t reserved;   // +0x18
    uint64_t args[2];
    uint64_t ret[2];  // GET_PLAYER_PED writes the 2-cell handle here
  } god_call;

  // The theme from menu-theme.ini: the loader writes it whole before the first tick, the worker
  // copies it once.
  int32_t theme_cfg_set;
  gtavi_menu_theme theme_cfg;

  // "Menu loaded" tip through the game's help-text popup (not a native), shown once when the game
  // is ready.
  uint64_t help_text_fn;      // help(hud, const char*)
  uint64_t hud_object_ptr;    // address of the HUD object global
  uint64_t hud_init_guard;    // address of the HUD static-init guard byte
  uint64_t help_history_ptr;  // address of the help-history pointer global
  uint32_t tip_delay_ticks;   // worker ticks to wait after arming (default 300 ~ 10 s)
  int32_t tip_state;          // 0 = pending, 1 = shown (set BEFORE the call: never retried)
  int32_t tip_style;          // GTAVI_TIP_STYLE_*: 0 glyph names, 1 numeric buttons, 2 plain
  uint32_t tip_shown_count;   // tips posted (the arming delay applies only to the first)
  uint32_t tip_replays;       // "Show Tip" requests
  // Retirement: release_all asks the worker to release what it holds and keep it released.
  // Wait for both held_mask and held_mask_ext to clear before disarming.
  int32_t release_all;
  uint32_t held_mask;
  // Turn Off All Features: the request and its verified outcome (gtavi_all_off_*).
  uint32_t all_off_tick;       // tick of the request (0 = never)
  uint32_t all_off_done_tick;  // tick the outcome settled (0 = still releasing)
  uint32_t all_off_left;       // GTAVI_ALL_OFF_MASK bits still held when it settled
  uint32_t all_off_classes;    // which release work the request admitted
  char all_off_text[64];       // "Still held: Weather and 2 more" (PARTIAL only)
  // Vehicle preview: the one key a card asks for. It is let go GTAVI_PREVIEW_KEEPALIVE_TICKS after
  // the last request, and by release_all.
  uint64_t preview_key;        // 0 = none wanted
  uint32_t preview_seen_tick;  // tick_count of the last request for preview_key
  uint32_t preview_releases;   // keys let go (keep-alive lapse, a new key, retirement)
  // The card picture (gtavi_worker_preview).
  uint32_t preview_on;         // loader: request, hold and draw the card's picture
  int32_t preview_step;        // GTAVI_PV_*
  uint64_t preview_held;       // the key requested from the game (0 = none held)
  uint64_t preview_failed;     // the last key that could not be loaded (FAILED until wanted again)
  uint32_t preview_tick0;      // the held key's request tick
  uint32_t preview_want_tick;  // when preview_key last changed (requests wait for it to settle)
  uint32_t preview_undrawn;    // ticks since the last draw (the release waits for this)
  uint32_t preview_requests, preview_ready, preview_fails, preview_draws, preview_frame_misses;
  uint32_t preview_ready_before;  // keys already resident before any request (not ours: refused)
  uint32_t preview_why;           // GTAVI_PPV_F_* of the last failure
  // The engine's garbage collector and native code. The natives that create a prop or a person
  // return a Task, a managed object: it moves at the next minor collection (0x0b8b10 moves objects
  // of the copying nursery and rewrites each root slot), and it is freed once nothing roots it,
  // because those natives' wrappers release their own root before they return.
  //
  // So the worker roots the Task in the same tick through the game's own pin (0x03bfaa60), reads it
  // only through that slot and releases the slot (0x03bfa840) at every end.
  //
  // The table has one 0x30-byte entry per domain (the TLS index): capacity +4, slots +8, free ring
  // size +0x10, head +0x14, tail +0x18. The pin traps when no slot is free (tail == head), so the
  // worker checks that first and refuses.
  uint64_t gc_pin_fn;                         // loader (0 = no rooting: the creators never call)
  uint64_t gc_release_fn;                     // loader
  uint64_t gc_roots;                          // loader: the per-domain table
  uint32_t gc_domain_tls;                     // loader: TLS offset of the domain index
  uint32_t gc_domain_test;                    // TEST ONLY: domain + 1 instead of the TLS read
  int32_t gc_domain;                          // the last domain read (-1 = refused)
  uint32_t gc_pins, gc_releases, gc_refused;  // telemetry
  // Ticks that found a root pinned in another VM domain: each has its own root ring and collector
  // lock, so such a tick neither reads nor releases the root. gc_domains_seen: bit d = a tick
  // consulted the table under domain d.
  uint32_t gc_domain_waits;
  // The script VM's reader lock for this thread's domain. While it is held, a collection cannot
  // move objects under the hook. A script thread holds it while it runs natives; without it a tick
  // must not pin, read or release a root.
  //
  // From the game's acquire and release (linked 0x0124c990 / 0x0124ce80): the domain object is at
  // fs:0 - 0x198, its per-thread slot index at +0x39b0, the recursive reader depth at fs:0 + index
  // * 4 - 0x190.
  int32_t gc_reader_depth;  // the last depth read (0 = the lock is not held: refused)
  uint32_t gc_unlocked;     // rooting refused because the depth was not positive, or unreadable
  uint32_t gc_depth_test;   // TEST ONLY: depth + 1 instead of the TLS read (with gc_domain_test)
  uint32_t gc_domains_seen;
  // Catalogs served by the daemon (menu_dcat.h), and when the current request was made ("service
  // not running").
  gtavi_dcat_window dcat;
  uint32_t dcat_ask_tick;
  // Texture key probe (GTAVI_WITH_DIAG_TEX): once, GTAVI_TEX_PROBE_TICK ticks after arming, whether
  // GTAVI_TEX_PROBE_KEYS fixed keys resolve.
  int32_t tex_state;     // 0 = not run, 1 = done, 2 = native unbound
  uint32_t tex_tick;     // tick_count when it ran
  uint64_t tex_keys[8];  // the keys tested (gtavi_tex_probe_keys)
  uint8_t tex_res[8];    // low byte of each result (1 = resolves)
  // Picture request (GTAVI_WITH_DIAG_TEX), once after the key probe: one vehicle tile is requested
  // pinned, polled, held, released and checked released.
  uint32_t tex2_state;  // GTAVI_TEX2_*
  uint32_t tex2_fail;   // GTAVI_TEX2_F_* (REFUSED)
  uint64_t tex2_key;
  uint64_t tex2_frame;    // the VM frame whose module resolves the token
  uint64_t tex2_module;   // that module
  uint32_t tex2_frames;   // frames stepped down from the top
  uint32_t tex2_imports;  // the module's import count
  uint32_t tex2_start;    // the native import's type range
  uint32_t tex2_end;
  uint32_t tex2_token;         // the token passed (cell 2)
  uint32_t tex2_tick0;         // tick_count at the request
  uint64_t tex2_type_hash;     // descriptor hash of the token's type (recorded; not known offline)
  uint64_t tex2_task;          // the request's return (the Task; unused)
  uint32_t tex2_ready_before;  // handle test before the request
  uint32_t tex2_ready_tick;    // ticks from the request until the handle tested ready (0 = never)
  uint32_t tex2_release_tick;  // ticks from the request until the release
  uint32_t tex2_ready_after;   // handle test GTAVI_TEX2_AFTER_TICKS after the release
  uint32_t tex2_draws;         // frames the picture was drawn (0 = drawing off)
  uint32_t tex2_draw_on;       // loader: draw while held

  // The scene for the presenter (hud_hook.h), published through a seqlock only when it changes.
  gtavi_scene scene;            // published scene (read by the presenter thread)
  gtavi_scene scene_build;      // build buffer (worker only)
  gtavi_format_opts scene_fmt;  // value formatting options (clock24)

  // The worker's own thread tag (%fs:0), like the HUD hook's: tells a reader whether OnAcquire ever
  // runs on the thread the worker ticks on.
  uint64_t worker_thread_tag;

  // The vehicle in use and, while the menu is open, the waypoint and the Player page's readings.
  // Sampled every GTAVI_READINGS_PERIOD frames and at once when the menu opens.
  uint64_t cur_veh[2];      // vehicle in use (0,0 = on foot or not sampled)
  int32_t cur_veh_known;    // 1 once cur_veh reflects a sample since the context became needed
  int32_t waypoint_active;  // last sample of IS_WAYPOINT_ACTIVE (HUD guards held), else 0
  uint32_t context_frames;
  uint32_t context_samples;
  int32_t context_prev_open;  // GTAVI_CONTEXT_* of the last tick
  // Names from the game's own text: the engine's lookup and a small cache of copies.
  uint64_t text_fn;          // 0 = names off (fallback labels)
  uint64_t text_lang_addr;   // loader: GTAVI_TEXT_LANGUAGE_ADDR_LIVE
  uint64_t street_label_fn;  // loader: GTAVI_STREET_LABEL_FN_LIVE (gtavi_street_label)
  uint32_t text_language;    // names_rt.h: the game's language the cached text is in
  int32_t text_was_open;     // Clear on list opening or when the wheel opens from a closed menu.
  uint32_t text_budget;      // lookups left this tick
  uint32_t text_next;        // next cache slot to replace
  uint32_t text_lookups;
  uint32_t text_misses;
  int32_t text_opened;    // the menu opened this tick (the catalog checks its sort keys again)
  uint32_t sort_lookups;  // display-name lookups for catalog sort keys (not cached)
  // The info readout (menu_info.h): sampled every GTAVI_INFO_PERIOD ticks while any part is on (the
  // street every GTAVI_INFO_STREET_PERIOD), formatted every tick.
  gtavi_info_readings info;
  uint32_t info_frames;
  uint32_t info_samples;
  // The speedometer (menu_info.h): a vehicle-only reading every GTAVI_SPEEDO_PERIOD ticks while the
  // gauge is on, no native calls while it is off.
  gtavi_speedo_reading speedo;
  uint64_t speedo_veh[2];  // the vehicle the reading belongs to (0 = not driving)
  uint32_t speedo_frames;
  uint32_t speedo_samples;
  gtavi_text_slot text_cache[GTAVI_TEXT_SLOTS];
  uint32_t text_given[GTAVI_TEXT_SLOTS / 32];  // the slots whose names this update gave out

  // Preferences and saved lists (menu_prefs.h). The loader fills the block from the files before
  // the first tick; then the worker is its only writer and bumps prefs.seq on every change, and the
  // daemon writes the files when seq changes.
  gtavi_prefs prefs;
  // The daemon's last persist outcome, GTAVI_PREFS_SYNC_WORD(seq, state), in one aligned 8-byte
  // write that only the daemon makes. 0 = nothing reported. Read it with gtavi_prefs_sync_state.
  uint64_t prefs_sync_word;
  // The preferences files held for this game process, a bit per GTAVI_PREFS_FILE_*: the loader
  // could not read them whole (a newer version holds every file), so they are never written and a
  // change to what they keep lasts this session only.
  uint32_t prefs_held;
  // A checksum of each held file's part of the block at its last change (gtavi_prefs_commit tells
  // at once that a change to it is not saved).
  uint32_t prefs_held_sum[GTAVI_PREFS_FILE_COUNT];
  // Held files changed this tick and not yet said (gtavi_prefs_feedback).
  uint32_t prefs_held_unsaid;
  uint64_t prefs_report_seen;
  uint32_t settings_retry;  // low bits for worker tables, high bit for generation mirrors
  uint32_t settings_warned;

  uint64_t inv_fail_value_addr;  // loader: u32 failure value (0 = skip)
  uint64_t inv_txn_slots_addr;   // loader: transaction slot table (0 = skip)

  uint64_t inv_registry_addr;  // loader: address of the inventory registry pointer (0 = skip)
  uint64_t inv_weapon_vtable;  // loader: the weapon-item vtable (0 = never read weapon fields)
  uint32_t q1c_reg_probes;     // registry groups probed (0 = registry not read)
  // Out buffers for the item natives (one caller at a time on the game thread).
  uint32_t inv_guid[4];
  uint32_t inv_info[GTAVI_INV_INFO_WORDS];

  // The menu core owns the favourites (menu_favorites.h); the worker copies them into
  // prefs.favorites whenever their generation moves.
  uint32_t fav_generation_seen;
  // The appearance generation last mirrored into prefs.settings (settings_pages_appearance.h).
  uint32_t appearance_generation_seen;
  uint32_t ui_input_generation_seen;       // Input and Language (menu_pages.h), as appearance's
  uint32_t catalog_views_generation_seen;  // each catalog's Browse By (menu_catalog.h), the same

  // Frame cost (perf_tsc.h): cycles per worker tick. The counter's rate comes from the first and
  // the latest pair of TSC and game timer: (cal_tsc - cal_tsc0) / (cal_ms - cal_ms0) cycles per ms.
  gtavi_perf tick_perf;
  uint64_t perf_cal_tsc0;
  uint64_t perf_cal_tsc;
  uint32_t perf_cal_ms0;
  uint32_t perf_cal_ms;
  uint64_t perf_prev_tsc;  // end of the previous tick (a long gap = the game was paused or loading)
  uint32_t wheel_pause_closes;  // Quick Wheel closed because of a pause or a tick gap
  // Input after a gap. After a pause or a stall, or when the system keyboard hands the buttons
  // back, the buttons held at that moment count as already held (gtavi_menu_core_resync). Otherwise
  // the Cross that closed the pause menu would press the selected row. act_*: the last row a press
  // fired.
  uint32_t input_gap;        // set by gtavi_worker_tick when this tick follows a gap; consumed
  uint32_t tick_gap;         // input_gap as this tick's units see it (input_gap is consumed first)
  uint32_t input_paused;     // the presenter is suspended while the worker still ticks
  uint32_t input_withheld;   // the previous tick's buttons were withheld (system keyboard)
  uint32_t input_resyncs;    // resyncs done
  uint32_t act_count;        // rows fired by a press (menu_core fire_count, mirrored)
  uint32_t act_id;           // the last one: item id
  int32_t act_value;         // the value its callback received
  uint32_t act_src;          // GTAVI_FIRE_NONE (0), _MENU (1), _WHEEL (2) or _RESTORE (3)
  uint32_t act_tick;         // tick_count when it fired
  uint32_t act_wheel_opens;  // times the Quick Wheel opened
  uint32_t menu_row_id;  // id of the selected row while a page is open, else 0 (a section has id 0)
  uint32_t menu_confirm;  // the menu's confirmation state (0 none, else which answer has the focus)
  uint32_t menu_wheel;    // 1 while the Quick Wheel is open
  int32_t menu_row_value;       // the selected row's bound value, 0 when it has none
  uint64_t game_timer_ms_addr;  // loader: u32 game timer in ms (perf calibration only)

  // Pad readout. The pad hook copies a window of every pad read to pad_raw_live between two
  // increments of pad_raw_seq (odd = a copy is running). A tick that finds a complete newer read
  // publishes the fields below and sets pad_valid; any other tick clears pad_valid and leaves them.
  // The values are the platform's, before the menu or No-Clip hides anything. At rest: buttons 0,
  // each stick axis 0x80, each trigger 0.
  uint32_t pad_raw_seq;                   // pad hook
  uint8_t pad_raw_live[GTAVI_PAD_RAW_N];  // pad hook
  uint32_t pad_seq_seen;                  // pad_raw_seq of the read last published
  uint32_t pad_valid;                     // 1 = this tick published a new read
  uint32_t pad_tick;                      // tick_count when the fields below were published
  uint32_t pad_samples;                   // reads published
  uint32_t pad_buttons;                   // the button word the worker read this tick
  uint8_t pad_lx, pad_ly;                 // left stick: pad_analog bytes 0 and 1 (No-Clip's)
  uint8_t pad_rx, pad_ry;                 // right stick: from the window (no feature reads it)
  uint8_t pad_l2, pad_r2;                 // triggers: pad_analog bytes 2 and 3 (No-Clip's)
  uint8_t pad_raw[GTAVI_PAD_RAW_N];       // the window: pad data from GTAVI_PAD_RAW_OFFSET

  // UI clock: real time for toasts, fades and glides, which must not follow SET_TIME_SCALE as the
  // game timer does. Advanced once per tick from the TSC at the loader's fixed rate, each step
  // clamped to GTAVI_UI_STEP_MAX_MS so toasts survive a pause. ui_tsc_per_ms = 0 (host tests): 33
  // ms per tick.
  uint64_t ui_tsc_per_ms;   // loader: counter cycles per ms (GTAVI_UI_TSC_PER_MS)
  uint64_t ui_cycles;       // accumulated clamped cycles (keeps the sub-ms remainder)
  uint64_t ui_prev_tsc;     // TSC at the previous step (0 = not started)
  volatile uint32_t ui_ms;  // published: the UI clock in ms (the presenter reads it)
  // That comparison's readings.
  int32_t pool_check_done;
  int32_t pool_check_ok;  // every check held
  uint32_t pool_cap;
  uint32_t pool_live;
  uint32_t pool_stride;
  uint32_t pool_mask;
  uint64_t pool_veh_ptr;  // the vehicle in use, resolved from its handle
  int32_t pool_slot;      // its slot index (-1 = not in the pool)
  uint32_t pool_slot_flags;
  uint32_t pool_ent_id;        // u32 [ent+0x9c]
  int32_t pool_ent_type;       // u8 [ent+0x30]
  uint64_t pool_model_raw;     // [[ent+0x20]+0x60]
  uint64_t pool_model_native;  // GET_ENTITY_MODEL on its handle

  // --- Giving the memory region back ---
  // The loader makes the menu's own memory region executable by patching its vm_map_entry
  // (prot/max_prot +0x64/+0x65 = 7). It records the region, the entry and the protection bytes it
  // read before. The retire payload then checks that the hooks are gone and the bytes are still
  // 7/7, and writes the originals back (+0x65 first, then +0x64). retire_recorded == 0: not
  // recorded. The worker never touches this block.
  uint64_t retire_region_base;      // mmap region base (code_base)
  uint64_t retire_region_size;      // region size (GTAVI_ARM_MMAP_SIZE)
  uint64_t retire_vm_entry;         // kernel address of the vm_map_entry covering the region
  uint64_t retire_pad_got_orig;     // original scePadReadState GOT value (0 = pad hook not armed)
  uint8_t retire_orig_prot;         // vm_map_entry +0x64 read before the patch (typically 3)
  uint8_t retire_orig_maxprot;      // vm_map_entry +0x65 read before the patch (typically 0)
  uint8_t retire_recorded;          // 1 once the loader recorded the fields above
  uint8_t retire_done;              // retire payload: 1 once the originals were restored (ack)
  uint8_t retire_prot_after;        // retire payload: +0x64 readback after the restore
  uint8_t retire_maxprot_after;     // retire payload: +0x65 readback after the restore
  gtavi_perf menu_perf;             // cycles of gtavi_menu_core_step a tick, outside vp_tick_perf
  uint32_t recent_generation_seen;  // catalog Recent lists mirrored into prefs at this generation
  uint32_t mask_sect_prev;  // L1: previous top-level section (gtavi_menu_nav_section); 0 = off
  uint32_t mask_sect_next;  // R1: next top-level section (a tap with nothing else pressed)
  // The second held word: GTAVI_HELD2_* bits, recomputed every tick like held_mask, whose 32 bits
  // are all assigned. Bits from 32 up are (1ull << n). Disarm only once both words are 0.
  uint64_t held_mask_ext;
  uint64_t all_off_left_ext;  // GTAVI_HELD2_* bits still held when Turn Off All settled
  // --- System keyboard: the platform text dialog, polled on this thread, one request at a time.
  // The menu asks (gtavi_syskb_open); the worker opens, polls and terminates it, with Abort on
  // cancel, timeout or release_all. Held (GTAVI_HELD2_SYSKB) until a Term returns 0. The title and
  // initial text arrive in UTF-8; the accepted result is printable ASCII.
  int32_t sk_enabled;
  uint64_t sk_fn[GTAVI_SK_FNS];  // loader: resolved addresses in the game process (0 = unresolved)
  uint64_t sk_active_addr;    // loader: the game's own keyboard-active byte (GTAVI_IME_ACTIVE_LIVE)
  int32_t sk_state;           // GTAVI_SK_S_*
  int32_t sk_result;          // GTAVI_SK_R_* of the last request (for sk_result_token)
  uint32_t sk_token;          // the last token handed out (0 = never)
  uint32_t sk_result_token;   // the request sk_result answers
  int32_t sk_req;             // 1: open sk_token on this tick (the menu writes, the worker takes)
  int32_t sk_cancel;          // 1: abort the open request (the menu writes, the worker takes)
  int32_t sk_digits;          // the request is an amount (the number type)
  int32_t sk_abort_cause;     // GTAVI_SK_CAUSE_* of the last Abort
  uint32_t sk_open_tick;      // tick of the Init
  uint32_t sk_abort_tick;     // tick of the Abort
  uint32_t sk_last_term_try;  // tick of the last Term retry while unresolved
  int32_t sk_rc_user, sk_rc_panel, sk_rc_init, sk_rc_status, sk_rc_result, sk_rc_term, sk_rc_abort;
  int32_t sk_user;                  // the foreground user given to Init
  int32_t sk_outcome;               // the result record's outcome (0 accepted, 1 cancel, 2 abort)
  uint32_t sk_panel_w, sk_panel_h;  // the platform panel size (centres it as stock does)
  uint32_t sk_opens, sk_refusals, sk_accepts, sk_cancels, sk_aborts, sk_terms, sk_polls;
  uint32_t sk_lost, sk_unresolved, sk_late_terms, sk_ticks_open, sk_stranded;
  uint32_t sk_zero_streak;  // consecutive status-0 reads while ours (startup grace)
  uint32_t sk_zero_max;     // the longest such streak (readout: startup timing)
  uint32_t sk_replaced;     // characters of the last accepted text not kept as typed
  uint16_t sk_text16[GTAVI_SK_MAX_UNITS + 1];  // the persistent in/out buffer (kept until Term)
  uint16_t sk_title16[40];                     // the persistent title
  uint8_t sk_param[0x60] __attribute__((aligned(16)));  // the Init parameter (kept until Term)
  uint8_t sk_res[0x20] __attribute__((aligned(16)));    // the result record (16 bytes used)
  char sk_text[GTAVI_SK_MAX_UNITS + 1];                 // the accepted text (ASCII)
  uint32_t keep_generation_seen;  // Keep Features On's range (settings_pages_keep.h), as the others
  uint32_t weapon_generation_seen;  // Weapons' settings (weapons_pages.h), as appearance's
  gtavi_played_identity played_identity;
  uint32_t hold_sample_state;  // GTAVI_HOLD_SAMPLE_*
  uint32_t hold_wait_ticks;
  uint32_t hold_resumed;
  uint64_t hold_left_pending;  // held slots waiting on an outgoing character
  // Wardrobe names learned for Search (menu_dcat.h's learn window): the worker looks the daemon's
  // keys up in the game's text and hands it the results.
  gtavi_dcat_learn_window dcat_learn;
  uint32_t learn_state;       // GTAVI_DCAT_LEARN_S_*
  uint32_t learn_pos;         // keys of dcat_learn.resp.keys looked up for the next request
  uint32_t learn_ask_tick;    // when the request in flight was sent
  uint32_t learn_lookups;     // engine lookups the pass made (each counted in text_lookups too)
  uint32_t learn_resets;      // passes started again because the game's language changed
  uint32_t learn_start_tick;  // the tick the pass started
  uint32_t learn_done_ticks;  // ticks it took to settle every key (0 = not yet)
  uint32_t learn_language;    // the game's language when the pass started
  uint32_t learn_check;  // the menu opened: once the pass is done it asks its missed keys once more
  uint32_t text_opens;   // menu opens and language changes: a name made before one may be stale
  uint32_t all_off_done_ms;         // UI clock ms when the release outcome settled
  gtavi_applied_ped confirm_owner;  // the played character the open confirmation was asked for
  gtavi_asked confirm_asked;        // ...in full, for a question about its own cash or level
  uint32_t confirm_gap;  // ticks for which it has not been clear who is played (0 = it is clear)

  // Each feature's own part.
#include "menu/features/mod_shop/mod_shop_memory.def"
#include "menu/features/people/people_memory.def"
#include "menu/features/player/player_memory.def"
#include "menu/features/spawning/spawning_memory.def"
#include "menu/features/studio/studio_memory.def"
#include "menu/features/teleport/teleport_memory.def"
#include "menu/features/vehicle/vehicle_memory.def"
#include "menu/features/visuals/visuals_memory.def"
#include "menu/features/weapons/weapons_memory.def"
#include "menu/features/world/world_memory.def"
} gtavi_worker_mem;

enum {
  GTAVI_LV_NOTICE_NONE,
  GTAVI_LV_NOTICE_PART,   // part confirmed, waiting for the paint check
  GTAVI_LV_NOTICE_PAINT,  // the paint worker owns the final notification
  GTAVI_LV_NOTICE_LOST,   // no retry advice on an uncertain target
  GTAVI_LV_NOTICE_RETRY,  // live until the claim is cleared or the car changes
};

// Bounds of the guarded raw reads of an inventory object (the trunk read).
#define GTAVI_Q1C_LIST_CAP_MAX 256u  // a carried list with a larger capacity is not read
#define GTAVI_Q1C_REG_GROUPS_MAX 4096u
#define GTAVI_Q1C_REG_PROBES 64u  // registry groups probed per lookup (bounded)
#define GTAVI_Q1C_DUMP_OFF 0x30u  // raw dump of a weapon item: +0x30 .. +0xb0
#define GTAVI_TEXT_PER_TICK 8u

// Turn Off All Features: what the request covers, and a verified outcome for its row. The page
// turns every gameplay toggle off through its own callback, then calls gtavi_all_off_begin; the
// worker watches both held words until all covered bits clear or GTAVI_ALL_OFF_SETTLE_TICKS pass.
// Weather can take a transition to clear. Restore All removes placed props, the
// outstanding pickup and spawned people without stopping features.
#define GTAVI_ALL_OFF_MASK (~(GTAVI_HELD_SCALEFORM | GTAVI_HELD_MODEL | GTAVI_HELD_PREVIEW))
#ifndef GTAVI_ALL_OFF_SETTLE_TICKS
#define GTAVI_ALL_OFF_SETTLE_TICKS 300u  // about 10 s at 30 fps
#endif
#define GTAVI_RELEASE_STOP 1u
#define GTAVI_RELEASE_REVERT 2u
#define GTAVI_RELEASE_REMOVE 4u
#define GTAVI_RELEASE_ALL (GTAVI_RELEASE_STOP | GTAVI_RELEASE_REVERT | GTAVI_RELEASE_REMOVE)
void gtavi_all_off_begin_selected(void* user, uint32_t classes);
GTAVI_SHARED void gtavi_release_capture(gtavi_worker_mem* m, uint32_t classes);
void gtavi_all_off_begin(void* user);
static inline int gtavi_all_off_selects(const gtavi_worker_mem* m, uint32_t classes) {
  return m->all_off_tick && !m->all_off_done_tick && (m->all_off_classes & classes);
}
// Row state: LOADING while releasing, then for GTAVI_FEEDBACK_TICKS DONE when nothing covered is
// held, else PARTIAL ("Still held: Weather and 1 more").
void gtavi_all_off_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
void gtavi_restore_all_op(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
// 1 when the worker holds a row's `.holds` bit h in the game now (GTAVI_HOLDS_BIT0 up to
// GTAVI_HOLDS_OPTION).
GTAVI_SHARED int gtavi_held_bit(const void* user, uint32_t h);
enum {
  GTAVI_TEX2_F_NONE = 0,
  GTAVI_TEX2_F_UNBOUND,        // natives or the script holder unavailable
  GTAVI_TEX2_F_ALREADY_READY,  // the handle tested ready before any request (no token path)
  GTAVI_TEX2_F_FRAME,          // no usable VM frame / module
  GTAVI_TEX2_F_IMPORT,         // no import with the native program's type count
  GTAVI_TEX2_F_CHECK,          // the check descriptors' hashes did not match
};
#define GTAVI_TEX2_FRAMES_MAX 64u
#define GTAVI_AR_MAX 1024u   // resident dictionaries kept per snapshot
#define GTAVI_AR_NAMES 128u  // verified names cached (by hash, oldest replaced)
#define GTAVI_AR_CLIPS 128u  // clips listed for the open dictionary
uint32_t gtavi_joaat(const char* s, uint32_t n);  // the game's name hash (ASCII lower-cased)

// Preferences persistence as last reported by the daemon: GTAVI_PREFS_SYNC_* (NONE until it
// reports). *seq (may be NULL) = the block seq it is for. A failure stays until a later write
// succeeds.
uint32_t gtavi_prefs_sync_state(const void* user, uint32_t* seq);
void gtavi_save_status(const gtavi_menu_item* it, gtavi_op_state* out, void* user);
// Failure of the block write. Some individual files may already have been replaced.
const char* gtavi_prefs_unsaved_reason(void* user);
// Whether the daemon has written what `file` (GTAVI_PREFS_FILE_*) keeps at `seq` or later. A file
// held since load is never written.
int gtavi_prefs_saved(const void* user, uint32_t seq, int file);
// Name of the first set bit in worker_held.def order, or 0. The bit numbers are not sorted.
const char* gtavi_held_name(uint32_t mask);
// The same for held_mask_ext (GTAVI_HELD2_*), in the table's line order.
const char* gtavi_held_ext_name(uint64_t mask);

// Transient row feedback: a result reported at `tick` stays visible for GTAVI_FEEDBACK_TICKS
// worker ticks (about 5 s at 30 fps).
#define GTAVI_FEEDBACK_TICKS 150u
static inline int gtavi_recent(const gtavi_worker_mem* m, uint32_t tick) {
  return tick != 0 && m->tick_count - tick < GTAVI_FEEDBACK_TICKS;
}

// One frame. Sets the menu core up the first time, reads the pad's buttons (0 when no slot), steps
// the menu, runs the features and publishes the scene.
void gtavi_worker_tick(gtavi_worker_mem* m);

// Tip text styles (Settings > Tip style) and the "Show Tip" action (re-post on the next close).
#define GTAVI_TIP_STYLE_GLYPHS 0
#define GTAVI_TIP_STYLE_BUTTONS 1
#define GTAVI_TIP_STYLE_PLAIN 2
#define GTAVI_TIP_STYLE_COUNT 3
void gtavi_feature_tip_style(int row, int32_t value, void* user);

// The game's text for a label hash, or NULL (use the fallback). Game thread only; valid until this
// update's scene is built.
const char* gtavi_worker_label_text(gtavi_worker_mem* m, uint32_t hash);
int gtavi_worker_label_ready(gtavi_worker_mem* m, uint32_t hash);
GTAVI_SHARED int gtavi_worker_search_label_ready(gtavi_worker_mem* m, uint32_t hash);
// Copy game text without its inline codes ("~b~"; "~n~" becomes a space); returns the length.
uint32_t gtavi_text_clean(char* out, uint32_t cap, const char* src);
// The key a catalog sorts label `hash` by (menu_catalog.h sort_key), from the display cache or one
// lookup of this tick's budget. 1 = name, 2 = no such text, 0 = no budget left,
// GTAVI_CATALOG_SORT_RETRY = the lookup is to be repeated, -1 = names are off. Hash 0 only asks
// whether names are on (-1 off, else 0).
int gtavi_worker_sort_key(gtavi_worker_mem* m, uint32_t hash, uint8_t* key);
#define GTAVI_GC_DOMAINS_MAX 8u
// A root value names its slot and the domain it was pinned in: (domain + 1) << 24 | (slot + 1),
// 0 = none. The slot fits 24 bits (capacity at most GTAVI_GC_CAPACITY_MAX).
#define GTAVI_GC_ROOT_SLOT(r) ((r) & 0x00ffffffu)
#define GTAVI_GC_ROOT_DOMAIN(r) ((int32_t)((r) >> 24) - 1)
#define GTAVI_GC_DOMAIN_SIZE 0x30u
#define GTAVI_GC_FREE_MIN 16u  // free ring entries required before a creator call
#define GTAVI_GC_CAPACITY_MAX 0x100000u

// What this build offers, by the names of core/arms.def: a row's `.needs` and the argument of
// gtavi_arm_has, which reads the enable the loader set. The "Not in this build" locks ask the same.
enum {
  GTAVI_ARM_NONE,
#define GTAVI_ARM(name, armed) GTAVI_ARM_##name,
#include "menu/core/arms.def"
  GTAVI_ARM_COUNT,
  GTAVI_ARM_NEVER = 0xff,
};
_Static_assert(GTAVI_ARM_COUNT <= GTAVI_ARM_NEVER, "an arm's value is one byte of a row");
int gtavi_arm_has(const void* user, uint32_t arm);
#define GTAVI_UI_STEP_MAX_MS 100u         // largest UI clock step per tick (a pause or load)
#define GTAVI_GC_DOMAIN_OBJ_TLS 0x198u    // fs:0 - this = the thread's GC domain object
#define GTAVI_GC_DOMAIN_SLOT_OFF 0x39b0u  // its per-thread slot index (u32)
#define GTAVI_GC_READER_DEPTH_TLS 0x190   // fs:0 + index * 4 - this = recursive reader depth (i32)
#define GTAVI_GC_SLOT_MAX 8u
#define GTAVI_GC_DOMAIN_UNLOCKED (-2)  // gc_domain when this tick does not hold the reader lock
// A gap this long between ticks means the script thread stopped (pause menu, loading): about
// 0.5-1.2 s at the counter's possible rates, against 16-33 ms frames.
#define GTAVI_PAUSE_GAP_CYCLES 2000000000ull
extern const uint32_t gtavi_firearm_specs[];
#define GTAVI_CHAR_ANY 0
#define GTAVI_CHAR_LUCIA 1
#define GTAVI_CHAR_JASON 2
// The current story character from the sampled player model (GTAVI_CHAR_ANY when unknown).
int gtavi_player_character(const gtavi_worker_mem* m);

// Model streaming states / results. One request at a time; GTAVI_HELD_MODEL while not idle.
#define GTAVI_STREAM_IDLE 0
#define GTAVI_STREAM_LOADING 1
#define GTAVI_STREAM_READY 2
#define GTAVI_STREAM_R_NONE 0
#define GTAVI_STREAM_R_LOADED 1
#define GTAVI_STREAM_R_INVALID 2  // not in the image, or the wrong kind of model
#define GTAVI_STREAM_R_BUSY 3     // another request is outstanding
#define GTAVI_STREAM_R_TIMEOUT 4
#define GTAVI_STREAM_R_UNAVAILABLE 5  // natives not bound
#define GTAVI_STREAM_TIMEOUT_FRAMES 600u
#define GTAVI_STREAM_KIND_ANY 0
#define GTAVI_STREAM_KIND_VEHICLE 1

// Begin streaming `model` after the image and kind checks. Returns GTAVI_STREAM_R_NONE when the
// request is now loading, else the refusal. Poll each frame (returns the state); release once the
// model has been used or abandoned.
int32_t gtavi_stream_begin(gtavi_worker_mem* m, uint64_t model, int32_t kind);
int32_t gtavi_stream_poll(gtavi_worker_mem* m);
void gtavi_stream_release(gtavi_worker_mem* m);
void gtavi_feature_show_tip(int row, int32_t value, void* user);
// 89 degrees: the camera's look direction never degenerates.
#define GTAVI_CAM_PITCH_MAX 1.5533f

// Readings the menu shows (Player > Status), written only by the worker's context sample while the
// menu is open.
typedef struct {
  int32_t health;        // current health (GET_ENTITY_HEALTH)
  int32_t health_max;    // GET_PED_MAX_HEALTH
  int32_t health_pct;    // 0-100, for the meter
  int32_t wanted;        // GET_PLAYER_WANTED_LEVEL (stars)
  int32_t wanted_state;  // GTAVI_WS_*, from the same sample
  int32_t valid;         // 1 once sampled with a player
  uint64_t player_generation;
  // The vehicle in use (Vehicle > Status). veh_valid is 1 only for a sample taken in a vehicle.
  float veh_speed_kmh;     // unrounded until converted for display; NaN for an invalid sample
  int32_t veh_engine_pct;  // GET_VEHICLE_ENGINE_HEALTH (0..1 on this build) as 0-100, clamped
  int32_t veh_body_pct;    // GET_VEHICLE_BODY_HEALTH (0..1) as 0-100, clamped
  int32_t veh_valid;
  // The energy stores of the vehicle in use, summed (current / capacity); valid only when the read
  // native reported a nonzero capacity.
  int32_t veh_fuel_pct;
  int32_t veh_fuel_valid;
  // Player > Focus: slot 0's charge and active bit. focus_tenths is the raw charge x10; focus_pct
  // its share of the full value, or -1 until a fill of ours has saturated and shown what full is.
  int32_t focus_pct;
  int32_t focus_tenths;
  int32_t focus_active;
  int32_t focus_valid;
  // Player > Status > Breath: the share left, remaining / (remaining + used). breath_valid is
  // GTAVI_BREATH_UNDER (some is used), GTAVI_BREATH_SURFACED (a reserve and nothing used) or 0
  // (unknown); breath_pct is -1 unless under. How the values relate to seconds is not established.
  int32_t breath_pct;
  int32_t breath_valid;
} gtavi_readings;
#define GTAVI_BREATH_UNDER 1u
#define GTAVI_BREATH_SURFACED 2u
extern gtavi_readings gtavi_menu_readings;
#define GTAVI_VPARTS_DEFER_MAX 8u  // at most this many ticks in a row deferred, then run anyway

#define GTAVI_SP_PERIOD 60u  // ...ticks between its passes
#define GTAVI_SFX_NONE 0     // not sampled yet
#define GTAVI_SFX_READ 1     // sfx_raw and the decoded fields hold the read
#define GTAVI_SFX_REFUSED 2  // no actor, no slot-51 row or no effect component: nothing read
// Aim diagnostic getters (aim_* arrays), and its period in frames.
#define GTAVI_AIM_G_FREE_AIMING_AT 0  // 0xF47CF152597E83EE GET_ENTITY_PLAYER_IS_FREE_AIMING_AT
#define GTAVI_AIM_G_TARGET 1          // 0x6637598F5199C222 GET_PLAYER_TARGET_ENTITY
#define GTAVI_AIM_G_CLOSEST 2         // 0x13EB5E998516C3BA free-aim closest entity
#define GTAVI_AIM_G_C60B 3            // 0xC60B3730990C83E4 (entity type 2 only)
#define GTAVI_AIM_DIAG_PERIOD 6u
#define GTAVI_AIM_S_VEHICLE 1u  // state bit: the player is in a vehicle
#define GTAVI_AIM_S_L2 2u       // state bit: L2 held past GTAVI_AIM_L2_MIN (aiming, or a focus)
#define GTAVI_AIM_L2_MIN 0x40u

enum {
  GTAVI_PREVIEW_UNAVAILABLE = 0,  // no draw route in this build: show no frame
  GTAVI_PREVIEW_NONE,             // not wanted
  GTAVI_PREVIEW_LOADING,          // requested, not resident
  GTAVI_PREVIEW_READY,            // resident: drawn in the presenter's published frame
  GTAVI_PREVIEW_FAILED,           // could not be loaded (or key 0)
};
#define GTAVI_PREVIEW_KEEPALIVE_TICKS 30u
// The picture on a card (preview_on). A card calls gtavi_preview_request on every scene build while
// it wants one.
// - Only a key wanted for GTAVI_PREVIEW_SETTLE_TICKS is looked at, so a fast scroll requests
//   nothing. It must resolve and not be resident already.
// - It is then requested pinned with the frame's type token, and once ready drawn every tick into
//   the presenter's published frame.
// - Another key, a lapse of GTAVI_PREVIEW_KEEPALIVE_TICKS or release_all stops the drawing. The
//   texture is released only after GTAVI_TEX2_UNDRAW_TICKS without it, and the next key may be
//   requested then.
//
// GTAVI_HELD_PREVIEW is set while a key is held, so unloading waits for it. Turn Off All does not
// wait, since the open card asks again.
#define GTAVI_PREVIEW_SETTLE_TICKS 6u  // about 0.2 s on one card before its picture is requested
enum { GTAVI_PV_IDLE = 0, GTAVI_PV_WAITING, GTAVI_PV_READY, GTAVI_PV_RELEASING };
enum {
  GTAVI_PV_F_NONE = 0,
  GTAVI_PV_F_UNBOUND,   // natives, script holder or a diagnostic texture run in the way
  GTAVI_PV_F_KEY,       // the key does not resolve (no picture for this model)
  GTAVI_PV_F_RESIDENT,  // already resident before our request (someone else's)
  GTAVI_PV_F_TOKEN,     // no type token from the current frame
  GTAVI_PV_F_TIMEOUT,   // never ready (released)
};
// The key probe's keys (diagnostic): 5 vehicle pictures (cheetah2, emerus, buffalo, sanchez,
// blista2), the vehicles category tile, a UI glyph that must resolve and a key that must not.
#define GTAVI_TEX_PROBE_KEYS 8
#define GTAVI_TEX_PROBE_TICK 300u
enum {  // picture request step (diagnostic)
  GTAVI_TEX2_IDLE = 0,
  GTAVI_TEX2_WAITING,   // requested; polling the handle
  GTAVI_TEX2_HOLDING,   // ready; held GTAVI_TEX2_HOLD_TICKS
  GTAVI_TEX2_RELEASED,  // released; checking the handle after
  GTAVI_TEX2_DONE,      // finished (results recorded)
  GTAVI_TEX2_REFUSED,   // not requested (tex2_fail says why)
  GTAVI_TEX2_TIMEOUT,   // never ready; released
};
#define GTAVI_TEX2_TICK (GTAVI_TEX_PROBE_TICK + 90u)
#define GTAVI_TEX2_WAIT_TICKS 300u  // about 10 s for the tile to stream in
#define GTAVI_TEX2_HOLD_TICKS 60u   // without drawing
#define GTAVI_TEX2_DRAW_TICKS 150u  // about 5 s
#define GTAVI_TEX2_UNDRAW_TICKS 2u  // frames without a draw before the release
// Placement: screen centre, 0.25 of the width; the 512x256 tile at 16:9 is 0.25 * 9/16 * 2 tall.
#define GTAVI_TEX2_DRAW_X 0.5f
#define GTAVI_TEX2_DRAW_Y 0.5f
#define GTAVI_TEX2_DRAW_W 0.25f
#define GTAVI_TEX2_DRAW_H 0.2222f
#define GTAVI_TEX2_AFTER_TICKS 2u
#define GTAVI_TEX2_KEY 0x3e135f3f74f00dc4ull  // grid_sml_l_veh_cheetah2 (resolves)
// The type token the engine would resolve for a texture request made from the current VM frame, or
// 0 (with *fail set) when the frame, import or check descriptors are not as expected. Reads only.
uint32_t gtavi_tex_token(gtavi_worker_mem* m, uint32_t* fail);
extern const uint64_t gtavi_tex_probe_keys[GTAVI_TEX_PROBE_KEYS];
int gtavi_preview_request(void* user, uint64_t key);  // 1 = accepted (always 0 while UNAVAILABLE)
int32_t gtavi_preview_state(const void* user, uint64_t key);

// System keyboard: a result answers only the token that asked, and a newer request makes an older
// token read NONE for ever.
enum {
  GTAVI_SK_S_IDLE = 0,
  GTAVI_SK_S_OPEN,        // Init returned 0; polling (held)
  GTAVI_SK_S_ABORTING,    // Abort sent; polling for the finish (held)
  GTAVI_SK_S_UNRESOLVED,  // Term answered busy (0x80bc0106): still ours, held and retried
  GTAVI_SK_S_STRANDED,    // Term failed otherwise: 12.60 frees the local controller anyway, so a
                          // retry could close a replacement, even the game's: held, never retried
};
enum {
  GTAVI_SK_R_NONE = 0,         // nothing yet for this token (pending, or a stale token)
  GTAVI_SK_R_ACCEPTED,         // the player confirmed; sk_text holds the text (may be empty)
  GTAVI_SK_R_CANCELLED,        // the player backed out
  GTAVI_SK_R_ABORTED,          // we aborted it (menu cancel, timeout, retirement)
  GTAVI_SK_R_REFUSED_UNBOUND,  // the loader did not resolve the functions (or not this build)
  GTAVI_SK_R_REFUSED_STOCK,    // the game's own keyboard is open
  GTAVI_SK_R_REFUSED_BUSY,     // another system dialog is in use
  GTAVI_SK_R_REFUSED_USER,     // no foreground user
  GTAVI_SK_R_REFUSED_PANEL,    // the panel size query failed (stock skips Init then too)
  GTAVI_SK_R_INIT_FAILED,      // Init returned an error (sk_rc_init)
  GTAVI_SK_R_RESULT_FAILED,    // finished, but GetResult failed: no text is trusted
  GTAVI_SK_R_LOST,             // status 0 past the grace; our Term released it or found none
  GTAVI_SK_R_TERM_FAILED,      // Term did not release it: held (busy retried; otherwise stranded)
};
enum {
  GTAVI_SK_CAUSE_NONE = 0,
  GTAVI_SK_CAUSE_MENU,
  GTAVI_SK_CAUSE_TIMEOUT,
  GTAVI_SK_CAUSE_RETIRE
};
#define GTAVI_SK_TIMEOUT_TICKS 9000u   // about 5 minutes at 30 fps, then Abort
#define GTAVI_SK_ABORT_TICKS 300u      // an Abort must finish within about 10 s, else unresolved
#define GTAVI_SK_TERM_RETRY_TICKS 60u  // while unresolved, Term is retried this often
// Status 0 is not proof the dialog is gone (12.60 forwards a service 0 with the controller still
// present: 0x3de0 / 0x188a): only after this many consecutive 0 reads does Term decide.
#define GTAVI_SK_ZERO_GRACE_TICKS 90u
#define GTAVI_SK_RC_NO_DIALOG \
  ((int32_t)0x80bc0107)                         // Term / GetResult: no controller (12.60 0x1b6c)
#define GTAVI_SK_RC_BUSY ((int32_t)0x80bc0106)  // Term: the service is still running (0x1a73)
// 1 = the loader tried to resolve the keyboard's functions; 0 = not in this build.
int gtavi_syskb_enabled(const void* user);
// 0 when the system keyboard can be asked for; else why not (for a locked row).
const char* gtavi_syskb_unavailable(const void* user);
// Ask for text: a UTF-8 title and initial text (NULL = empty) and whether it is an amount.
// Returns the request's token (0 = refused at once, sk_result says why). The worker opens it on
// this tick.
uint32_t gtavi_syskb_open(void* user, const char* title, const char* initial, int digits);
// The outcome for `token` (GTAVI_SK_R_*; NONE while pending or for a stale token). On ACCEPTED the
// text (NUL-terminated, at most cap - 1 characters) is copied to out.
int gtavi_syskb_result(const void* user, uint32_t token, char* out, int cap);
void gtavi_syskb_cancel(void* user, uint32_t token);  // abort `token` if it is the open one
int gtavi_syskb_status(const void* user, char* buf, int cap);  // a short live note; its length
// 1 while what keeps the keyboard from opening passes by itself (an earlier one still closing, the
// menu stopping); 0 when it lasts (stranded, not found, not in this build).
GTAVI_SHARED int gtavi_syskb_passing(const void* user);
// 1 when the last Init answered the firmware's busy code (another dialog in use); with `settled`,
// only once nothing is running or asked and that refusal is the last result.
GTAVI_SHARED int gtavi_syskb_init_busy(const void* user, int settled);
void gtavi_worker_syskb(gtavi_worker_mem* m);  // the per-tick step
GTAVI_SHARED gtavi_job_phase gtavi_syskb_job_state(const gtavi_worker_mem* m);
GTAVI_SHARED void gtavi_syskb_job_stop(gtavi_worker_mem* m);

// The character sampled for the current played identity, or GTAVI_CHAR_ANY when uncertain.
GTAVI_SHARED uint32_t gtavi_cs_character(const gtavi_worker_mem* m);

#ifdef __cplusplus
}
#endif
