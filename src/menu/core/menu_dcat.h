// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#pragma once

// Catalogs served by the daemon. The largest lists taken from the game's files (people, animations,
// clothing) are kept in the resident daemon, because the worker's memory region has no room for
// them. The menu asks for one page at a time through a small window in worker memory, and the
// daemon writes the page into the same window.
//
// Protocol (GTAVI_DCAT_VERSION):
// - The menu fills `req` and bumps req.seq last.
// - The daemon polls. When req.seq differs from resp.seq it writes the response fields and entries,
//   then sets resp.seq = req.seq last.
// - A page is valid only while resp.seq == req.seq; a newer request makes it stale.
// - Both sides write their GTAVI_DCAT_VERSION. The daemon answers a request of another version with
//   GTAVI_DCAT_S_BAD_VERSION, no entries and its own version. The menu reads entries only from an
//   OK response of its own version.
//
// Ids are identities the game itself uses and keeps (a ped's 64-bit model id), names are the game's
// own identifiers, groups are the catalog's categories.

#include "menu/core/names_rt.h"

#include <stdint.h>

// Layout 1 had no version field or keys. Layout 2 has the version in req and resp, label keys in
// the entries, and the learn window. The low half is the layout. The high half is a tag: a layout 1
// answer has a page's entry count where layout 2 reads the version, and no count can equal this.
#define GTAVI_DCAT_VERSION 0x44430002u

#ifdef __cplusplus
extern "C" {
#endif

enum {  // catalogs (append-only)
  GTAVI_DCAT_NONE = 0,
  GTAVI_DCAT_PEDS = 1,   // ped models (dcat_peds.c, generated)
  GTAVI_DCAT_ANIMS = 2,  // animation dictionaries (dcat_anims.c, generated): group = path prefix
  GTAVI_DCAT_WARDROBE =
      3,  // wardrobe items (dcat_wardrobe.c, generated): group = category, id = preset
  GTAVI_DCAT_COUNT,
};
enum {  // request kinds
  GTAVI_DCAT_KIND_ENTRIES =
      0,                   // entries of `group` (GTAVI_DCAT_ALL = every group) matching `query`
  GTAVI_DCAT_KIND_GROUPS,  // the catalog's groups: id = group index, name, flags = entry count
  // (not entry flags), group = the entry flags every entry of the group carries (0 when empty).
  // Names for known ids (People rows): `group` = how many ids (1..GTAVI_DCAT_IDS), packed as
  // little-endian u64s in `query` (not a string for this kind). The page answers each id in request
  // order (n = the count asked): a known one with its name, group and flags, an unknown one with
  // its id, an empty name and group GTAVI_DCAT_ALL. `total` = how many were known.
  GTAVI_DCAT_KIND_IDS,
};
#define GTAVI_DCAT_IDS 4u
enum {  // response status
  GTAVI_DCAT_S_OK = 0,
  GTAVI_DCAT_S_NO_CATALOG,  // not served by this daemon
  GTAVI_DCAT_S_BAD_REQUEST,
  GTAVI_DCAT_S_BAD_VERSION,  // the request's version is not the daemon's: resp.version says which
};
#define GTAVI_DCAT_ALL 0xffffffffu
#define GTAVI_DCAT_PAGE 24u     // entries per page
#define GTAVI_DCAT_NAME 96u     // name bytes per entry (cut on a byte boundary, NUL-terminated)
#define GTAVI_DCAT_QUERY 32u    // substring filter, case-insensitive ASCII
// Entry flags. Ped models: the body, animal, story. Wardrobe items: the bodies an item is made for.
#define GTAVI_DCAT_F_FEMALE 1u
#define GTAVI_DCAT_F_MALE 2u
#define GTAVI_DCAT_F_ANIMAL 4u
#define GTAVI_DCAT_F_STORY 8u
#define GTAVI_DCAT_F_NEW 16u  // in this build's files, never seen spawned in a run
#define GTAVI_DCAT_F_HAIR 32u  // a wardrobe item no list or Search offers; by id it has its name
// A name may be "label|game name" (ped catalog v3): the menu shows the label and gives the game
// name in the description; a search matches either part. "label|" has no game name.
#define GTAVI_DCAT_NAME_SEP '|'

// A wardrobe item's name as keys of the game's text tables: the garment and the colourway (0 =
// none). When several colourways of one garment under one heading read alike, `repeat` of `repeats`
// is its place among them ("Garment, Colourway (repeat of repeats)"; 0 = alone). `alike`: another
// item of the catalog reads the same even with that, so a name shown outside its list carries the
// item's number.
typedef struct {
  uint32_t key[2];
  uint8_t repeat;
  uint8_t repeats;
  uint8_t alike;
  uint8_t reserved;
} gtavi_dcat_keys;  // 12 bytes

typedef struct {
  uint64_t id;
  uint32_t group;
  uint32_t flags;
  gtavi_dcat_keys keys;  // zero outside the wardrobe
  uint32_t spare;        // 0
  union {
    char name[GTAVI_DCAT_NAME];
    // Garment names already fit one scene row. Keep the reference in the rest of the same
    // window, not in the id, fit flags or search result position.
    struct {
      char label[48];
      char heading[44];  // public category identifier for an unnamed item, or empty
      uint32_t number;   // 1-based source catalog position for unnamed or duplicate items
    } wardrobe;
  };
} gtavi_dcat_entry;  // 128 bytes

typedef struct {
  uint32_t seq;      // bumped last by the menu
  uint32_t version;  // GTAVI_DCAT_VERSION
  uint32_t catalog;  // GTAVI_DCAT_*
  uint32_t kind;     // GTAVI_DCAT_KIND_*
  uint32_t group;    // GTAVI_DCAT_ALL or a group index
  uint32_t start;    // first match to return
  uint32_t prefer;   // ENTRIES: flags whose rows are served first (0 = the table's order)
  char query[GTAVI_DCAT_QUERY];
} gtavi_dcat_req;

typedef struct {
  uint32_t seq;      // the request it answers; written last by the daemon
  uint32_t version;  // the daemon's GTAVI_DCAT_VERSION
  uint32_t status;   // GTAVI_DCAT_S_*
  uint32_t total;   // matches (entries) or groups
  uint32_t n;       // entries in this page
  uint32_t start;
  uint32_t served;  // pages served by this daemon run (telemetry)
  uint32_t reserved;
  gtavi_dcat_entry e[GTAVI_DCAT_PAGE];
} gtavi_dcat_resp;

typedef struct {
  gtavi_dcat_req req;
  gtavi_dcat_resp resp;
} gtavi_dcat_window;  // lives in gtavi_worker_mem

// The learn window. The daemon does not know the game's display texts; the worker can look them up.
// So the daemon names keys, the worker (names_rt) looks them up in the game and hands the texts
// back, and Search then matches against them. The texts stay in memory, for the armed worker only,
// never in a file.
//
// It is a second window so that a page request never replaces a learning exchange or the reverse.
// The menu writes the request and bumps req.seq last, once the previous exchange was answered. The
// daemon stores the texts, chooses the next keys and writes resp.seq = req.seq last.
#define GTAVI_DCAT_LEARN_KEYS 64u     // keys asked per exchange
#define GTAVI_DCAT_LEARN_BYTES 2048u  // packed results per exchange
#define GTAVI_DCAT_LEARN_TEXT 255u    // bytes of one result's text at most
#define GTAVI_DCAT_LEARN_RESET 1u     // req.flags: forget what was learned and start again
#define GTAVI_DCAT_LEARN_RETRY 2u     // req.flags: ask the settled misses once more
typedef struct {
  uint32_t seq;      // bumped last by the menu
  uint32_t version;  // GTAVI_DCAT_VERSION
  uint32_t catalog;  // GTAVI_DCAT_WARDROBE
  uint32_t flags;    // GTAVI_DCAT_LEARN_*
  uint32_t n;        // results in buf, in the order resp.keys asked them
  uint32_t used;     // bytes of buf they take
  // Each result: the key (4 bytes, little-endian), the text's length (1 byte, 0 = the game gave no
  // text) and the text (UTF-8, no NUL). Keys asked but left out are asked again.
  uint8_t buf[GTAVI_DCAT_LEARN_BYTES];
} gtavi_dcat_learn_req;
typedef struct {
  uint32_t seq;      // the request it answers; written last by the daemon
  uint32_t version;  // the daemon's GTAVI_DCAT_VERSION
  uint32_t status;   // GTAVI_DCAT_S_*
  uint32_t total;    // distinct keys of the catalog
  uint32_t learned;  // of them, keys with text
  uint32_t missed;   // keys settled without text (asked twice)
  uint32_t n;        // keys to look up next; 0 = nothing left to ask
  uint32_t reserved;
  uint32_t keys[GTAVI_DCAT_LEARN_KEYS];
} gtavi_dcat_learn_resp;
typedef struct {
  gtavi_dcat_learn_req req;
  gtavi_dcat_learn_resp resp;
} gtavi_dcat_learn_window;  // lives in gtavi_worker_mem

// One generated catalog (dcat_*.c): entries with 16-bit offsets into a name blob.
typedef struct {
  uint64_t id;
  uint32_t name_off;  // into the table's name blob (NUL-terminated; "" = unnamed)
  uint16_t group;
  uint8_t flags;
  uint8_t pad;
} gtavi_dcat_row;
typedef struct {
  const gtavi_dcat_row* rows;
  uint32_t count;
  const char* names;  // NUL-terminated names
  const char* const* groups;
  uint32_t group_count;
  // The flags a request may prefer: a row whose flags meet prefer, or carry none of these, comes
  // first, the rest after it, each part in table order. 0 = prefer is ignored.
  uint32_t prefer_mask;
  const gtavi_dcat_keys* keys;  // indexed like rows; NULL = no keys (every entry's are 0)
} gtavi_dcat_table;

// The Language setting's stored code: a wardrobe Search matches the headings as the menu shows them
// in that language. A code without words of its own reads as English, as in the menu.
void gtavi_dcat_language(int code);

// Serve `req` from `tables` (indexed by catalog id; NULL = not served) into `resp` (not its seq).
void gtavi_dcat_serve(const gtavi_dcat_table* const* tables, uint32_t table_count,
                      const gtavi_dcat_req* req, gtavi_dcat_resp* resp);

// The daemon's store of learned text (BSS of a names_rt daemon; game text in memory only, for the
// armed worker, cleared when another is armed). Every distinct key of the learned catalog, sorted,
// each with its state and, once learned, its text in the arena.
#define GTAVI_DCAT_LEARN_MAX 5120u             // distinct keys (the wardrobe has 4,094)
#define GTAVI_DCAT_LEARN_ARENA (192u * 1024u)  // text bytes (es-ES needs about 98 KB)
enum {
  GTAVI_DCAT_L_NEW = 0,  // not asked yet
  GTAVI_DCAT_L_ASKED,    // handed out, no answer yet
  GTAVI_DCAT_L_LEARNED,
  GTAVI_DCAT_L_MISSED,   // missed once: asked again after the sweep
  GTAVI_DCAT_L_ASKED2,   // asked again
  GTAVI_DCAT_L_SETTLED,  // missed twice (or no room): the row keeps its fallback
};
typedef struct {
  uint32_t catalog;  // 0 = not built
  uint32_t total, learned, missed, used, cursor, asked_n;
  uint32_t asked[GTAVI_DCAT_LEARN_KEYS];
  uint32_t keys[GTAVI_DCAT_LEARN_MAX];
  uint32_t off[GTAVI_DCAT_LEARN_MAX];
  uint8_t state[GTAVI_DCAT_LEARN_MAX];
  char arena[GTAVI_DCAT_LEARN_ARENA];
} gtavi_dcat_learned;
// As gtavi_dcat_serve; a wardrobe Search also matches the rows' learned text (NULL = none).
void gtavi_dcat_serve_learned(const gtavi_dcat_table* const* tables, uint32_t table_count,
                              const gtavi_dcat_learned* learned, const gtavi_dcat_req* req,
                              gtavi_dcat_resp* resp);
// Serve one learn exchange into `resp` (not its seq): take the results, choose the next keys.
void gtavi_dcat_learn_serve(const gtavi_dcat_table* const* tables, uint32_t table_count,
                            gtavi_dcat_learned* l, const gtavi_dcat_learn_req* req,
                            gtavi_dcat_learn_resp* resp);
void gtavi_dcat_learned_clear(gtavi_dcat_learned* l);  // a new worker was armed
// The text learned for `key`, or NULL.
const char* gtavi_dcat_learned_text(const gtavi_dcat_learned* l, uint32_t key);

// The menu's side of the window, served by the worker (worker_daemon_catalogs.c). Ask for one page;
// poll gtavi_dcat_page with the returned seq until it is non-NULL. A request unanswered for
// GTAVI_DCAT_WAIT_TICKS means the resident daemon is not serving.
#define GTAVI_DCAT_WAIT_TICKS 90u  // about 3 s
// prefer: gtavi_dcat_req.prefer (0 everywhere but a view that orders by it).
uint32_t gtavi_dcat_ask(void* user, uint32_t catalog, uint32_t kind, uint32_t group,
                        const char* query, uint32_t start, uint32_t prefer);
// GTAVI_DCAT_KIND_IDS: names for n (1..GTAVI_DCAT_IDS) known ids, packed for the daemon; the seq as
// gtavi_dcat_ask (it supersedes any outstanding page request: the window is shared).
uint32_t gtavi_dcat_ask_ids(void* user, uint32_t catalog, const uint64_t* ids, uint32_t n);
const gtavi_dcat_resp* gtavi_dcat_page(const void* user, uint32_t seq);  // NULL while not answered
// "Catalog service not running", "Catalog service out of date" (it answers with another
// GTAVI_DCAT_VERSION; no page of it is read) or NULL.
const char* gtavi_dcat_unavailable(const void* user);

// The worker's learning pass: where it stands, for the Search note and the readout.
enum {
  GTAVI_DCAT_LEARN_S_OFF = 0,  // not started (names_rt off, or not armed yet)
  GTAVI_DCAT_LEARN_S_RUNNING,
  GTAVI_DCAT_LEARN_S_DONE,     // every key learned or settled as missed
  GTAVI_DCAT_LEARN_S_REFUSED,  // the daemon refused it (another version, or no keys): not retried
  GTAVI_DCAT_LEARN_S_SILENT,   // no answer within GTAVI_DCAT_WAIT_TICKS (it waits on)
};
#if GTAVI_WITH_NAMES_RT
// The game's text for a label key while names_rt is on (the worker's bounded text cache; NULL while
// it is not known), and whether a key without text has settled (a miss asked twice, not a spent
// budget).
const char* gtavi_dcat_key_text(void* user, uint32_t key);
int gtavi_dcat_key_settled(void* user, uint32_t key);
// Whether game labels are enabled, and the number of menu opens and changes of the game's language.
// Each clears the text cache.
uint32_t gtavi_dcat_key_epoch(const void* user, int* enabled);
uint32_t gtavi_dcat_search_revision(const void* user);
// The pass's state (GTAVI_DCAT_LEARN_S_*) and the daemon's last counts.
uint32_t gtavi_dcat_learn_progress(const void* user, uint32_t* learned, uint32_t* missed,
                                   uint32_t* total);
#endif

#ifdef __cplusplus
}
#endif
