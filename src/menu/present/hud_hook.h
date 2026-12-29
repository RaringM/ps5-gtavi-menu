// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

#include "hud_present.h"
#include "target/ppsa38500-01.002.001/hud_probe.h"
#include "platform/perf_tsc.h"

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The hook that lets the menu draw. The game calls the virtual function "OnAcquire" (slot 8 of the
// vtable) of a movie object whenever a thread starts to use that movie, from several job threads
// and also while the game is paused. The loader puts our function into that slot.
//
// Our function runs the original first, because it installs the per-thread context that the
// engine's calls need. Then it acts only for the movie the main HUD's window holds at that moment,
// at most once per game frame, and under a try-lock, because two threads can come at the same time.
//
// The game may give that window a new movie. Each movie object carries a number, which tells the
// new one from the old one even when it lies at the same address. The old movie ends some frames
// later, and the engine then empties the values handed out from it by following the links in them.
// Until it has done so our handles stay untouched and nothing is built (gtavi_hud_present_release).
//
// Everything is reached through one global context the loader fills. The loader installs the hook
// only when the slot holds the expected original, and puts the original back when the menu unloads.
//
// Unloading: the presenter's objects must be removed on THIS thread, so three sides take part:
//   1. The worker's release_all sets presenter->release_request. 2. The next HUD call removes the
//      panel and clears presenter->held (published as held). 3. The loader waits for held == 0 with
//      a timeout, then restores the slot and reads it back.
//
// After a timeout (the game stopped using the HUD) it is not known whether the panel is gone, and
// that must be reported. Restoring the slot is still safe, but the panel may remain in the movie.

#define GTAVI_HUD_THREADS 4
#define GTAVI_HUD_RING 32  // power of two

// One recorded OnAcquire call. `seq` is written last: (call number << 1) | is_hud. A reader rejects
// an entry whose seq does not match the slot it expects (torn or overwritten).
typedef struct {
  uint64_t object;  // the acquired movie object
  uint64_t thread;  // caller thread tag (%fs:0)
  uint64_t ret;     // return address into the game (the dispatch site)
  uint32_t frame;   // game frame counter at the call (ctx.frame_addr; 0 if unset)
  volatile uint32_t seq;
} gtavi_hud_call;
_Static_assert(sizeof(gtavi_hud_call) == 32, "ring entry layout is read by the S1 tool");

typedef struct {
  uint64_t orig;                   // original OnAcquire (0 => refuse: nothing is called)
  uint64_t hud_at;                 // where the HUD's window keeps its movie (0 => never present)
  gtavi_hud_presenter* presenter;  // the presenter (0 = only count the calls)
  volatile int32_t enabled;        // presenter allowed to run (diagnostic gate; release still runs)
  uint32_t holder_off;             // hud -> movie holder offset (0xc0)
  uint32_t movie_off;              // holder -> movie offset (0x18)
  uint32_t movie_id_off;           // hud -> its number (0xc8; 0 = none, one movie for good)
  uint64_t fn_create;              // GFx engine entry points (live 0x214f9b0 / 0x214c170 /
  uint64_t fn_set;                 //   0x2149810 / 0x21516d0 / 0x91df110), bound into
  uint64_t fn_get;                 //   the presenter on every HUD call
  uint64_t fn_invoke;
  uint64_t fn_find;
  uint64_t fn_release;  // live 0x21513d0: release a managed value (Value*, payload)
  uint64_t timer_ms;    // address of the game timer in ms (live 0x0eb99610; 0 => 33 ms per call)
  uint64_t frame_addr;  // address of the game frame counter (live 0x0eb99614; 0 = not recorded)
  uint64_t ui_ms_addr;  // presenter animation clock: the worker's real-time UI clock in ms
                        // (gtavi_worker_mem.ui_ms); 0 = timer_ms, which slow motion slows. The
                        // frame gate and cadence telemetry keep frame_addr and timer_ms.
  uint32_t movie_kind_off;    // movie sanity: byte at movie+this must be 2 (0x20; 0 = no check)
  uint32_t movie_holder_off;  // movie sanity: qword at movie+this must be the holder (0x10; 0 = no
                              // check)

  // Written by the worker (gtavi_hud_publish): the published scene the presenter reads.
  const gtavi_scene* volatile scene;

  // Telemetry (this hook writes; the worker/disarm read).
  volatile uint32_t calls;       // every call (any object)
  volatile uint32_t hud_calls;   // calls for the HUD object
  volatile uint32_t no_movie;    // HUD calls where the holder or movie was missing
  volatile uint32_t nested;      // calls skipped because another call held the lock
  volatile uint32_t same_frame;  // HUD calls skipped as a repeat within one game frame
  volatile uint32_t bad_movie;   // HUD calls whose movie failed the sanity check
  volatile uint32_t presented;   // HUD calls where the panel was shown
  gtavi_perf present_perf;       // cycles spent in gtavi_hud_present_tick per HUD call (perf_tsc.h)
  volatile uint32_t movie_id;    // the movie object the presenter builds in, by its number
  volatile uint64_t last_movie;
  volatile uint32_t last_frame_ms;  // gate key of the last presented call (frame, else timer ms)

  // The threads that used the HUD: the control-block pointer (%fs:0, unique per live thread; not
  // the OS thread id) of the first GTAVI_HUD_THREADS distinct threads, with their call counts.
  // Later threads only count in thread_other. Recorded under the lock.
  volatile uint64_t thread_tag[GTAVI_HUD_THREADS];
  volatile uint32_t thread_calls[GTAVI_HUD_THREADS];
  volatile uint32_t thread_other;
  volatile uint32_t last_call_ms;  // game timer at the last HUD call (cadence)

  // Per-frame cadence of HUD calls (lock-free, approximate under contention).
  volatile uint32_t hud_frame;          // frame of the latest HUD call
  volatile uint32_t hud_in_frame;       // HUD calls seen in that frame
  volatile uint32_t hud_max_per_frame;  // most HUD calls seen in one frame

  // What the HUD's movie looked like. In count-only mode it is recorded and nothing acts on it.
  volatile uint64_t obs_holder;      // *(hud + holder_off)
  volatile uint64_t obs_movie;       // *(holder + movie_off)
  volatile uint32_t obs_movie_kind;  // byte at movie + movie_kind_off (0x20; expected 2)
  volatile uint32_t obs_holder_ok;   // qword at movie + movie_holder_off == holder (0x10)

  // Ring of the latest calls (any object): slot = (n - 1) & (GTAVI_HUD_RING - 1) for call n.
  volatile uint32_t ring_next;  // calls recorded so far (atomic)
  uint32_t ring_pad;
  gtavi_hud_call ring[GTAVI_HUD_RING];

  // A probe that draws a single element (hud_probe.h): used only when presenter == 0, and only in a
  // build with GTAVI_WITH_HUD_PROBE. The loader points it at gtavi_hud_probe_g and sets after how
  // many frames it moves and goes. 0 keeps count-only mode.
  gtavi_hud_probe* probe;
  volatile int32_t busy;  // atomic try-lock

  // Loader config for the presenter, copied into it on every HUD call (the presenter itself is
  // initialized on the hook's thread, which would overwrite anything written into it directly).
  // 1 = check after every release that the value is no longer linked
  int32_t presenter_verify_unlink;

  // Hiding while paused. In a pause the frame counter stands still, but the HUD is still acquired,
  // about 475 times a second; in normal play there are about 13 calls per frame. After
  // pause_hide_calls calls in a row on one frame the panel is hidden, and the next frame brings it
  // back. 0 = off.
  uint32_t pause_hide_calls;
  volatile uint32_t same_key_run;  // consecutive HUD calls on the current frame key
  volatile uint32_t pause_hides;   // times the panel was suspended for a pause
} gtavi_hud_hook_ctx;

extern gtavi_hud_hook_ctx gtavi_hud_hook_ctx_g;

// The blob's presenter instance. Owned by the hook's thread (initialized there on first use);
// the worker only sets release_request and reads held, both through gtavi_hud_publish. The
// loader points gtavi_hud_hook_ctx_g.presenter here to leave count-only mode.
extern gtavi_hud_presenter gtavi_hud_presenter_g;
// Every blob keeps the probe's instance, because the loaders of the probe and of the presenter both
// look it up by name and refuse to start without it.
extern gtavi_hud_probe gtavi_hud_probe_g;

// The calling thread's tag (%fs:0). Exposed for tests.
uint64_t gtavi_hud_thread_tag(void);

// Replacement for OnAcquire(object).
void gtavi_hud_hook(uint64_t object);

// The worker's side, once per tick after the menu and the features ran. Builds the scene from the
// menu state into `build`, publishes it into `pub` (seqlock; only on a change), points the hook's
// context at `pub`, and passes on the request to release while `release_all` is set. Returns
// nonzero while the presenter still has objects in the HUD's movie (GTAVI_HELD_SCALEFORM).
int gtavi_hud_publish(gtavi_scene* pub, gtavi_scene* build, const gtavi_menu_state* st,
                      const gtavi_menu_theme* theme, void* user, const gtavi_format_opts* fmt,
                      int release_all);

// The movie for `hud`, or 0 (no holder / no movie / failed sanity check). Exposed for tests.
void* gtavi_hud_hook_movie(const gtavi_hud_hook_ctx* c, uint64_t hud);

#ifdef __cplusplus
}
#endif
