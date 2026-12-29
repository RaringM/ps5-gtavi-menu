// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
// Worker unit: Player > Money and Player > Stats (PPSA38500 01.002.001). The money readout (Pocket
// Cash, BuckMe Checking, Family Savings, Bank Frozen), Add / Set Pocket Cash (money_edit_enabled)
// and the Stats capacity readout and Raise (stats_edit_enabled).

#include "menu/core/worker_internal.h"
#include "menu/features/player/player.h"
#include "menu/features/weapons/weapons.h"

// --- Money readout (Player > Money; read-only) ---
// Pocket Cash is the currency_cash row under the wallet in the character's own inventory. BuckMe
// Checking, Family Savings and the frozen account are such rows in the boxes under their root
// items, in the inventory that holds the accounts. Which inventory id that is, is not known. So the
// player's own is tried first, then the id found last time, then GTAVI_MONEY_INV_FIRST..LAST.
//
// A balance counts only when everything about it is right: the number of rows equals the
// container's own child count, every row is keyed currency_cash with a quantity in range, and the
// row's slot comes from the item database. Anything else leaves it unknown (a dash), never a
// partial sum.

static void gtavi_money_reset(gtavi_money_balance* b, int32_t status) {
  gtavi_zero_u32((volatile uint32_t*)(void*)b, (unsigned)(sizeof(*b) / 4u));
  b->status = status;
}

static int gtavi_money_refuse(gtavi_money_balance* b, int32_t status, uint32_t why,
                              uint32_t children, uint32_t n) {
  b->status = status;
  b->why = why;
  b->why_n = (children << 16) | (n & 0xffffu);
  return 0;
}

// The quantity of the last item read (info +0x30, 64-bit).
static int64_t gtavi_money_qty(const gtavi_worker_mem* m) {
  return (int64_t)((uint64_t)m->inv_info[GTAVI_INV_INFO_QTY] |
                   ((uint64_t)m->inv_info[GTAVI_INV_INFO_QTY + 1] << 32));
}

// The currency_cash rows of one container (the wallet or a box) with GUID g, item key `key` and
// `children` children: the rows in the database slot for currency_cash under `key`, added to b.
// *max = that slot's max count. 0 = refused (b says why).
static int gtavi_money_rows(gtavi_worker_mem* m, uint32_t inv, const uint32_t g[4], uint32_t key,
                            uint32_t children, gtavi_money_balance* b, int32_t* max) {
  m->world_call.args[0] = GTAVI_ITEM_CURRENCY_CASH;
  m->world_call.args[1] = key;
  m->world_call.args[2] = 0;  // unread; stock passes 0
  uint32_t slot = (uint32_t)gtavi_invoke(m, GTAVI_N_ITEMDATABASE_DEFAULT_ITEM_SLOT, 3, GTAVI_PLAIN);
  // The database may name no slot for currency_cash under the wallet, though it does for every
  // account box. The wallet row's slot is then the known slotid_currency_cash_20000, held to the
  // same checks below.
  if ((!slot || slot == GTAVI_SLOT_NONE) && key == GTAVI_ITEM_CASH_WALLET) {
    slot = GTAVI_SLOT_CASH_POCKET;
  }
  if (!slot || slot == GTAVI_SLOT_NONE) {
    return gtavi_money_refuse(b, GTAVI_MONEY_S_LAYOUT, GTAVI_MONEY_W_SLOT, children, 0);
  }
  if (!b->slot) {
    b->slot = slot;
  }
  m->world_call.args[0] = GTAVI_ITEM_CURRENCY_CASH;
  m->world_call.args[1] = slot;
  m->world_call.args[2] = 0;  // unread
  *max = gtavi_ret_i32(gtavi_invoke(m, GTAVI_N_ITEM_SLOT_MAX_COUNT, 3, GTAVI_PLAIN));
  const uint32_t n = gtavi_inv_children(m, inv, g, slot);
  if (n > GTAVI_MONEY_ROWS_MAX || n != children) {
    return gtavi_money_refuse(b, GTAVI_MONEY_S_LAYOUT, GTAVI_MONEY_W_ROWS, children, n);
  }
  for (uint32_t i = 0; i < n; ++i) {
    if (!gtavi_inv_item_in_slot(m, inv, g, slot, i) ||
        m->inv_info[GTAVI_INV_INFO_KEY] != GTAVI_ITEM_CURRENCY_CASH) {
      return gtavi_money_refuse(b, GTAVI_MONEY_S_LAYOUT, GTAVI_MONEY_W_ROW_READ, children, i);
    }
    const int64_t q = gtavi_money_qty(m);
    if (q < 0 || q > GTAVI_MONEY_QTY_MAX) {
      return gtavi_money_refuse(b, GTAVI_MONEY_S_QTY, GTAVI_MONEY_W_ROW_QTY, children, i);
    }
    b->balance += q;
    b->rows++;
  }
  return 1;
}

// The root item `key` in `inv` into b->guid, checked by GET_ITEM: its child count, or -1 (b says
// why).
static int64_t gtavi_money_root(gtavi_worker_mem* m, uint32_t inv, uint32_t key,
                                gtavi_money_balance* b) {
  b->inv = inv;
  if (!gtavi_inv_guid_from_key(m, inv, key, b->guid)) {
    b->status = GTAVI_MONEY_S_NOT_FOUND;
    return -1;
  }
  if (!gtavi_inv_get_item(m, inv, b->guid) || m->inv_info[GTAVI_INV_INFO_KEY] != key) {
    gtavi_money_refuse(b, GTAVI_MONEY_S_LAYOUT, GTAVI_MONEY_W_ROOT_INFO, 0, 0);
    return -1;
  }
  return m->inv_info[GTAVI_INV_INFO_CHILDREN];
}

// The final checks of a summed balance: the sum in range; the capacity known only when every
// container's slot reported one (any negative = unlimited).
static void gtavi_money_done(gtavi_money_balance* b, int64_t cap, int unknown, int unlimited) {
  if (b->balance > GTAVI_MONEY_QTY_MAX) {
    gtavi_money_refuse(b, GTAVI_MONEY_S_QTY, GTAVI_MONEY_W_SUM, 0, 0);
    return;
  }
  b->capacity = unknown ? 0 : (unlimited ? -1 : (cap > GTAVI_MONEY_QTY_MAX ? 0 : cap));
  b->status = GTAVI_MONEY_S_OK;
}

// Pocket Cash: the rows under the wallet. When no slot holds any of them, the game's own cash count
// of the character's inventory is used. It counts the wallet only: it matches the cash on the HUD
// exactly while the account boxes hold far more. The capacity is then unknown. If only some of the
// rows can be read, the balance is still refused.
static void gtavi_money_pocket(gtavi_worker_mem* m, uint32_t inv, gtavi_money_balance* b) {
  const int64_t children = gtavi_money_root(m, inv, GTAVI_ITEM_CASH_WALLET, b);
  int32_t max = 0;
  if (children < 0) {
    return;
  }
  if (!gtavi_money_rows(m, inv, b->guid, GTAVI_ITEM_CASH_WALLET, (uint32_t)children, b, &max)) {
    const int none = b->why == GTAVI_MONEY_W_SLOT ||
                     (b->why == GTAVI_MONEY_W_ROWS && !(b->why_n & 0xffffu) && children > 0);
    if (!none || !GTAVI_NAT(m, INVENTORY_ITEM_COUNT)) {
      return;
    }
    const int64_t n = (int64_t)gtavi_inv_count(m, inv, GTAVI_ITEM_CURRENCY_CASH, 1);
    if (n < 0 || n > GTAVI_MONEY_QTY_MAX) {
      gtavi_money_refuse(b, GTAVI_MONEY_S_QTY, GTAVI_MONEY_W_SUM, (uint32_t)children, 0);
      return;
    }
    b->balance = n;
    b->rows = 0;
    b->boxes = 1;
    b->why = GTAVI_MONEY_W_COUNT;
    b->capacity = 0;
    b->status = GTAVI_MONEY_S_OK;
    return;
  }
  b->boxes = 1;
  gtavi_money_done(b, max, max == 0, max < 0);
}

// An account: the rows of every box under its root (boxes in GTAVI_SLOT_CASH_CONTAINER).
static void gtavi_money_account(gtavi_worker_mem* m, uint32_t inv, uint32_t key,
                                gtavi_money_balance* b) {
  const int64_t children = gtavi_money_root(m, inv, key, b);
  if (children < 0) {
    return;
  }
  const uint32_t n = gtavi_inv_children(m, inv, b->guid, GTAVI_SLOT_CASH_CONTAINER);
  if (n > GTAVI_MONEY_BOXES_MAX || n != (uint32_t)children) {
    gtavi_money_refuse(b, GTAVI_MONEY_S_LAYOUT, GTAVI_MONEY_W_BOXES, (uint32_t)children, n);
    return;
  }
  int64_t cap = 0;
  int unknown = 0;
  int unlimited = 0;
  for (uint32_t i = 0; i < n; ++i) {
    if (!gtavi_inv_item_in_slot(m, inv, b->guid, GTAVI_SLOT_CASH_CONTAINER, i)) {
      gtavi_money_refuse(b, GTAVI_MONEY_S_LAYOUT, GTAVI_MONEY_W_BOX_READ, (uint32_t)children, i);
      return;
    }
    gtavi_guid_copy(m->money_box_guid, &m->inv_info[GTAVI_INV_INFO_GUID]);
    const uint32_t box_key = m->inv_info[GTAVI_INV_INFO_KEY];
    const uint32_t box_children = m->inv_info[GTAVI_INV_INFO_CHILDREN];
    int32_t max = 0;
    if (!gtavi_money_rows(m, inv, m->money_box_guid, box_key, box_children, b, &max)) {
      return;
    }
    b->boxes++;
    if (max < 0) {
      unlimited = 1;
    } else if (max == 0) {
      unknown = 1;
    } else {
      cap += max;
    }
  }
  gtavi_money_done(b, cap, unknown, unlimited);
}

// The inventory holding the accounts (bank_checking found there): the player's own, the id found
// last time, else every candidate (the scan records where it was found). 0 = none.
static uint32_t gtavi_money_accounts_inv(gtavi_worker_mem* m, uint32_t own) {
  if (own && gtavi_inv_guid_from_key(m, own, GTAVI_ITEM_BANK_CHECKING, m->inv_guid)) {
    return own;
  }
  const uint32_t last = m->money_acct_inv;
  if (last && last != own &&
      gtavi_inv_guid_from_key(m, last, GTAVI_ITEM_BANK_CHECKING, m->inv_guid)) {
    return last;
  }
  m->money_scans++;
  uint32_t mask = 0;
  uint32_t found = 0;
  for (uint32_t id = GTAVI_MONEY_INV_FIRST; id <= GTAVI_MONEY_INV_LAST; ++id) {
    if (id == own || id == last) {
      continue;  // just missed
    }
    if (gtavi_inv_guid_from_key(m, id, GTAVI_ITEM_BANK_CHECKING, m->inv_guid)) {
      mask |= 1u << (id - GTAVI_MONEY_INV_FIRST);
      found = found ? found : id;
    }
  }
  m->money_scan_mask = mask;
  return found;
}

static void gtavi_money_sample(gtavi_worker_mem* m) {
  m->money_samples++;
  m->money_player_inv = 0;
  m->money_count_own = 0;
  m->money_count_acct = 0;
  int32_t status = GTAVI_MONEY_S_NONE;
  uint64_t h[2];
  if (!GTAVI_NAT(m, INVENTORY_GET_INVENTORY_ID_FROM_PED) ||
      !GTAVI_NAT(m, INVENTORY_GUID_FROM_ITEMID) || !GTAVI_NAT(m, INVENTORY_GET_ITEM) ||
      !GTAVI_NAT(m, INVENTORY_CHILDREN_IN_SLOT_COUNT) || !GTAVI_NAT(m, INVENTORY_ITEM_IN_SLOT) ||
      !GTAVI_NAT(m, ITEMDATABASE_DEFAULT_ITEM_SLOT) || !GTAVI_NAT(m, ITEM_SLOT_MAX_COUNT)) {
    status = GTAVI_MONEY_S_UNBOUND;
  } else if (!gtavi_player_ped_ptr(m) || !gtavi_player_handle(m, h)) {
    status = GTAVI_MONEY_S_NO_PLAYER;
  }
  for (int k = 0; k < GTAVI_MONEY_BALANCES; ++k) {
    gtavi_money_reset(&m->money[k], status);
  }
  if (status != GTAVI_MONEY_S_NONE) {
    return;
  }
  const uint32_t inv =
      (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, h, GTAVI_PLAIN);
  m->money_player_inv = inv;
  // Pocket Cash only from a character inventory: in a stock mission's inventory the wallet there is
  // not the character's.
  const uint32_t own = (inv >= GTAVI_INV_CHAR_FIRST && inv <= GTAVI_INV_CHAR_LAST) ? inv : 0u;
  if (own) {
    gtavi_money_pocket(m, own, &m->money[GTAVI_MONEY_POCKET]);
    m->money_count_own = (int64_t)gtavi_inv_count(m, own, GTAVI_ITEM_CURRENCY_CASH, 1);
  } else {
    m->money[GTAVI_MONEY_POCKET].status = GTAVI_MONEY_S_NOT_OWN;
    m->money[GTAVI_MONEY_POCKET].inv = inv;
  }
  const uint32_t acct = gtavi_money_accounts_inv(m, own);
  m->money_acct_inv = acct;
  if (!acct) {
    for (int k = GTAVI_MONEY_CHECKING; k < GTAVI_MONEY_BALANCES; ++k) {
      m->money[k].status = GTAVI_MONEY_S_NOT_FOUND;
    }
    return;
  }
  gtavi_money_account(m, acct, GTAVI_ITEM_BANK_CHECKING, &m->money[GTAVI_MONEY_CHECKING]);
  gtavi_money_account(m, acct, GTAVI_ITEM_BANK_SAVINGS, &m->money[GTAVI_MONEY_SAVINGS]);
  gtavi_money_account(m, acct, GTAVI_ITEM_BANK_FROZEN, &m->money[GTAVI_MONEY_FROZEN]);
  m->money_count_acct = (int64_t)gtavi_inv_count(m, acct, GTAVI_ITEM_CURRENCY_CASH, 1);
}

// The Money page on top: sample on its open edge, then every GTAVI_READINGS_PERIOD frames; when it
// leaves, the readings go back to NONE (unknown), so a later open never shows an old value.
GTAVI_SHARED void gtavi_worker_money(gtavi_worker_mem* m) {
  const int32_t d = m->core.state.depth;
  const gtavi_menu_page* top = (m->core.state.open && d > 0 && d <= GTAVI_MENU_MAX_DEPTH)
                                   ? m->core.state.stack[d - 1].page
                                   : 0;
  const int on = top && top->id == GTAVI_MONEY_PAGE_ID;
  const int was = m->money_open_prev;
  m->money_open_prev = on;
  if (!on) {
    if (was) {
      for (int k = 0; k < GTAVI_MONEY_BALANCES; ++k) {
        gtavi_money_reset(&m->money[k], GTAVI_MONEY_S_NONE);
      }
    }
    m->money_frames = 0;
    return;
  }
  if (was && ++m->money_frames < GTAVI_READINGS_PERIOD) {
    return;
  }
  m->money_frames = 0;
  gtavi_money_sample(m);
}

// --- Player > Money > Add / Set Pocket Cash (money_edit_enabled) ---
// The menu writes one request (gtavi_cash_request) and the worker takes it in the same tick. It
// reads the three balances, runs every check, then submits one add-item operation of currency_cash,
// as the home script. From the next frame it reads the balances back.
//
// Whether the game applies the operation, puts it in the wallet, enforces the slot's maximum and
// counts it as earned is not known, so only the balances decide. Nothing is ever sent twice.
// Nothing is held either: the game copies the operation during the call.

// Money's and Stats' reason when the character a question was asked for cannot be read.
static const char k_unclear[] = "Not confirmed: your character could not be read";
static const char k_away[] = "Not while you are dead or the game is loading";

static const char* const k_cash_why[] = {
    0,
    0,
    "Not in this build",
    "Another cash change is running",
    "No player",
    "Character changed",
    "Stopped",
    "A balance could not be read",
    "Choose an amount above $0",
    "That is more than the wallet holds",
    "Pocket Cash is already at or above that",
    "Not while a mission inventory is in use",
    "Not available for this character",
    "Cash is not in this build's item database",
    "The game refused it",
    "Not applied",
    0,
    "An account changed too (not a credit)",
    "Stopped before the result showed: check Pocket Cash",
    "No final reading. Check Pocket Cash before retrying",
    "Check previous character's cash before retrying",
    0,
    k_unclear,
};
_Static_assert(sizeof(k_cash_why) / sizeof(k_cash_why[0]) == GTAVI_CASH_R_LAST + 1,
               "one reason per GTAVI_CASH_R_* result");

static int gtavi_cash_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, INV_SUBMIT_ADD_OP) && GTAVI_NAT(m, INVENTORY_GET_INVENTORY_ID_FROM_PED) &&
         GTAVI_NAT(m, INVENTORY_IS_CHARACTER) && GTAVI_NAT(m, INVENTORY_IS_MISSION) &&
         GTAVI_NAT(m, ITEMDATABASE_GET_ITEM_PATHSET) && GTAVI_NAT(m, PLAYER_IN_MISSION_INVENTORY) &&
         GTAVI_NAT(m, MISSION_INVENTORY_PENDING) && GTAVI_NAT(m, GET_PLAYER_PED) &&
         GTAVI_NAT(m, GET_ENTITY_MODEL) && GTAVI_NAT(m, INVENTORY_GUID_FROM_ITEMID) &&
         GTAVI_NAT(m, INVENTORY_GET_ITEM) && GTAVI_NAT(m, INVENTORY_CHILDREN_IN_SLOT_COUNT) &&
         GTAVI_NAT(m, INVENTORY_ITEM_IN_SLOT) && GTAVI_NAT(m, ITEMDATABASE_DEFAULT_ITEM_SLOT) &&
         GTAVI_NAT(m, ITEM_SLOT_MAX_COUNT) && m->inv_fail_value_addr && m->player_ped_global;
}

static int gtavi_cash_busy(const gtavi_worker_mem* m) {
  return m->cash_state != GTAVI_CASH_IDLE || m->cash_req_kind;
}

int gtavi_cash_request(gtavi_worker_mem* m, int32_t kind, int32_t value) {
  if (!m || !m->money_edit_enabled || m->release_all || gtavi_cash_busy(m) ||
      (kind != GTAVI_CASH_ADD && kind != GTAVI_CASH_SET)) {
    return 0;
  }
  // For the character the question was asked for, never whoever is played as it is answered.
  m->cash_req_kind = kind;
  m->cash_req_value = value;
  m->cash_asked = m->confirm_asked;
  return 1;
}

static int32_t gtavi_cash_status(const gtavi_worker_mem* m) {
  switch (m->cash_result) {
    case GTAVI_CASH_R_DONE:
      return GTAVI_STATUS_DONE;
    case GTAVI_CASH_R_CHANGED:
    case GTAVI_CASH_R_STOPPED:
      return GTAVI_STATUS_CANCELLED;
    case GTAVI_CASH_R_UNRESOLVED:
    case GTAVI_CASH_R_NO_EVIDENCE:
    case GTAVI_CASH_R_SWITCHED:
    case GTAVI_CASH_R_UNCONFIRMED:
      return GTAVI_STATUS_PARTIAL;
    case GTAVI_CASH_R_OTHER_AMOUNT:
      return m->cash_after[GTAVI_CASH_POCKET_K] > m->cash_before[GTAVI_CASH_POCKET_K]
                 ? GTAVI_STATUS_PARTIAL
                 : GTAVI_STATUS_FAILED;
    default:
      return GTAVI_STATUS_FAILED;
  }
}

// Only the last request has a result row. The toast copies its text immediately.
static const char* gtavi_cash_receipt(const gtavi_worker_mem* m, int32_t status) {
  const int32_t r = m->cash_result;
  const int64_t delta =
      gtavi_cash_after(m, GTAVI_CASH_POCKET_K) - gtavi_cash_before(m, GTAVI_CASH_POCKET_K);
  if (r != GTAVI_CASH_R_DONE && r != GTAVI_CASH_R_OTHER_AMOUNT &&
      !(status == GTAVI_STATUS_PARTIAL && m->cash_reads && delta > 0)) {
    return 0;
  }
  static char text[GTAVI_TOAST_TEXT];
  char change[16], other[16];
  gtavi_writer w;
  gtavi_writer_init(&w, change, sizeof(change));
  gtavi_put_money(&w, delta);
  gtavi_writer_init(&w, other, sizeof(other));
  gtavi_put_money(&w, r == GTAVI_CASH_R_DONE ? gtavi_cash_verified(m) : gtavi_cash_amount(m));
  const gtavi_arg a[] = {gtavi_arg_raw(change, GTAVI_RAW_NUMBER_TEXT),
                         gtavi_arg_raw(other, GTAVI_RAW_NUMBER_TEXT)};
  gtavi_writer_init(&w, text, sizeof(text));
  if (r == GTAVI_CASH_R_DONE) {
    gtavi_put_fmt(&w, "Added {0}. Pocket Cash now {1}", a, 2);
  } else if (r == GTAVI_CASH_R_OTHER_AMOUNT) {
    gtavi_put_fmt(&w, "Cash change {0}, expected {1}", a, 2);
  } else if (r == GTAVI_CASH_R_SWITCHED) {
    gtavi_put_fmt(&w, "Saw +{0}. Check old wallet before retrying", a, 1);
  } else {
    gtavi_put_fmt(&w, "Unverified +{0}. Check cash before retrying", a, 1);
  }
  return text;
}

void gtavi_cash_op(const gtavi_worker_mem* m, int32_t kind, gtavi_op_state* out) {
  if (!m || !out || !m->money_edit_enabled) {
    return;
  }
  if (m->cash_req_kind) {
    out->status = m->cash_req_kind == kind ? GTAVI_STATUS_PENDING : GTAVI_STATUS_NONE;
    return;
  }
  if (kind != m->cash_kind) {
    return;
  }
  if (m->cash_state == GTAVI_CASH_VERIFY) {
    out->status = GTAVI_STATUS_LOADING;  // submitted; the balances decide
    out->text = "Checking Pocket Cash";
    return;
  }
  const int32_t r = m->cash_result;
  if (r == GTAVI_CASH_R_NONE || r > GTAVI_CASH_R_LAST || !gtavi_recent(m, m->cash_result_tick)) {
    return;
  }
  out->status = gtavi_cash_status(m);
  const char* receipt = gtavi_cash_receipt(m, out->status);
  out->text = receipt ? receipt : k_cash_why[r];
}

const char* gtavi_cash_unavailable(const gtavi_worker_mem* m, int32_t kind) {
  if (!m || !m->money_edit_enabled || !gtavi_cash_natives(m)) {
    return k_cash_why[GTAVI_CASH_R_DISABLED];
  }
  if (gtavi_cash_busy(m)) {
    // The pressed row shows its own progress (its op blocks a repeat); the other waits.
    const int mine = m->cash_req_kind ? m->cash_req_kind == kind : m->cash_kind == kind;
    return mine ? 0 : k_cash_why[GTAVI_CASH_R_BUSY];
  }
  if (m->release_all) {
    return k_cash_why[GTAVI_CASH_R_STOPPED];
  }
  return gtavi_player_ped_ptr(m) ? 0 : k_cash_why[GTAVI_CASH_R_NOT_READY];
}

GTAVI_SHARED void gtavi_cash_finish(gtavi_worker_mem* m, int32_t r, int toast) {
  m->cash_state = GTAVI_CASH_IDLE;
  m->cash_wait = 0;
  m->cash_result = r;
  m->cash_result_tick = m->tick_count ? m->tick_count : 1u;
  if (toast) {
    const int32_t status = gtavi_cash_status(m);
    const int kind = status == GTAVI_STATUS_DONE      ? GTAVI_TOAST_SUCCESS
                     : status == GTAVI_STATUS_PARTIAL ? GTAVI_TOAST_WARN
                                                      : GTAVI_TOAST_ERROR;
    const char* receipt = gtavi_cash_receipt(m, status);
    if (receipt) {
      gtavi_worker_toast_formatted(m, kind, receipt);
    } else {
      gtavi_worker_toast(m, kind, k_cash_why[r]);
    }
  }
}

// The player's identity: CPed*, handle words and model. 0 when there is no player.
static int gtavi_cash_identity(gtavi_worker_mem* m, uint64_t* ped, uint64_t h[2], uint64_t* model) {
  *ped = gtavi_player_ped_ptr(m);
  if (!*ped || !gtavi_player_handle(m, h)) {
    return 0;
  }
  *model = GTAVI_ECALL0(m, GET_ENTITY_MODEL, h, GTAVI_PLAIN);
  return 1;
}

// Whether the character a question was asked for is still played: ASKED_SAME, or why not. Every
// part is read again. A key of 0 both times is the same (a player without a character record). A
// model or key that is 0 on one side only could not be read on that side.
enum { ASKED_SAME, ASKED_NO_PLAYER, ASKED_UNCLEAR, ASKED_OTHER };
static int gtavi_asked_now(gtavi_worker_mem* m, const gtavi_asked* a) {
  uint64_t ped = 0, h[2] = {0, 0}, model = 0;
  if (!gtavi_cash_identity(m, &ped, h, &model)) {
    return ASKED_NO_PLAYER;
  }
  const uint32_t key = (uint32_t)GTAVI_CALL0(m, CURRENT_CHARACTER_KEY, GTAVI_PLAIN);
  if (!a->who.ped) {
    return ASKED_UNCLEAR;
  }
  if (ped != a->who.ped || h[0] != a->who.h[0] || h[1] != a->who.h[1]) {
    return ASKED_OTHER;
  }
  if (model == a->model && key == a->key) {
    return ASKED_SAME;
  }
  return (!model) == (!a->model) && (!key) == (!a->key) ? ASKED_OTHER : ASKED_UNCLEAR;
}

// Whether the character is somewhere else now (more than GTAVI_CLEAR_MOVED_M from where it was
// asked, height included): 1 yes, 0 no, -1 one of the two places was not read.
static int gtavi_asked_moved(gtavi_worker_mem* m, const gtavi_asked* a) {
  float p[3];
  if (!a->placed || !gtavi_entity_xyz(m, a->who.h, p)) {
    return -1;
  }
  return gtavi_dist3_sq(p, a->at) > GTAVI_CLEAR_MOVED_M * GTAVI_CLEAR_MOVED_M;
}

GTAVI_SHARED int gtavi_still_them(gtavi_worker_mem* m, const gtavi_asked* a, int place) {
  if (!gtavi_game_ready(m)) {
    return GTAVI_STILL_AWAY;
  }
  const int who = gtavi_asked_now(m, a);
  if (who == ASKED_OTHER) {
    return GTAVI_STILL_OTHER;
  }
  // Asked for nobody: say so when it is because they are dead.
  if ((who == ASKED_SAME || (!a->who.ped && m->played_identity.coherent)) &&
      !gtavi_player_alive(m)) {
    return GTAVI_STILL_AWAY;
  }
  if (who != ASKED_SAME) {
    return GTAVI_STILL_UNCLEAR;
  }
  const int moved = place ? gtavi_asked_moved(m, a) : 0;
  return moved > 0 ? GTAVI_STILL_MOVED : moved < 0 ? GTAVI_STILL_NOWHERE : GTAVI_STILL_THEM;
}

GTAVI_SHARED const char* gtavi_still_why(int still) {
  return still == GTAVI_STILL_OTHER     ? "Character changed"
         : still == GTAVI_STILL_UNCLEAR ? k_unclear
         : still == GTAVI_STILL_AWAY    ? k_away
         : still == GTAVI_STILL_MOVED   ? "You moved away"
                                        : 0;
}

GTAVI_SHARED const char* gtavi_asked_over(gtavi_worker_mem* m, const gtavi_asked* a, int clear) {
  if (!a->who.ped) {
    return 0;
  }
  return clear || !gtavi_game_ready(m) ? gtavi_still_why(gtavi_still_them(m, a, 1)) : 0;
}

// Fresh reads of Pocket Cash, Checking and Savings (the readout's own readers, which also refresh
// the Money page's rows) into out[GTAVI_CASH_*_K], and Bank Frozen into *frozen (-1 = unknown).
// 1 when the three read cleanly and the pocket is the wallet of inventory `inv`; out is written
// only then (a failed read never overwrites the last good one).
static int gtavi_cash_read(gtavi_worker_mem* m, uint32_t inv, int64_t out[3], int64_t* frozen) {
  static const int k[3] = {GTAVI_MONEY_POCKET, GTAVI_MONEY_CHECKING, GTAVI_MONEY_SAVINGS};
  gtavi_money_sample(m);
  int64_t v[3];
  int ok = m->money[GTAVI_MONEY_POCKET].inv == inv;
  for (int i = 0; i < 3; ++i) {
    const gtavi_money_balance* b = &m->money[k[i]];
    v[i] = b->status == GTAVI_MONEY_S_OK ? b->balance : -1;
    ok &= v[i] >= 0;
  }
  if (ok) {
    for (int i = 0; i < 3; ++i) {
      out[i] = v[i];
    }
    const gtavi_money_balance* f = &m->money[GTAVI_MONEY_FROZEN];
    *frozen = f->status == GTAVI_MONEY_S_OK ? f->balance : -1;
  }
  return ok;
}

// Prechecks, then the one pinned submit. Every refusal happens before the call.
static void gtavi_cash_start(gtavi_worker_mem* m, int32_t kind, int32_t value) {
  m->cash_kind = kind;
  m->cash_requested = value;
  m->cash_amount = 0;
  for (int i = 0; i < 3; ++i) {
    m->cash_before[i] = -1;
    m->cash_after[i] = -1;
  }
  m->cash_verified = -1;
  m->cash_cap = 0;
  m->cash_ped = 0;
  m->cash_handle[0] = 0;
  m->cash_handle[1] = 0;
  m->cash_model = 0;
  m->cash_inv = 0;
  m->cash_pathset = 0;
  m->cash_op_addr = 0;
  m->cash_ret = 0;
  m->cash_fail_value = 0;
  m->cash_frames = 0;
  if (!gtavi_cash_natives(m)) {
    gtavi_cash_finish(m, GTAVI_CASH_R_DISABLED, 0);
    return;
  }
  if (value <= 0) {
    gtavi_cash_finish(m, GTAVI_CASH_R_AMOUNT, 0);
    return;
  }
  const int who = gtavi_asked_now(m, &m->cash_asked);
  if (who != ASKED_SAME) {  // never applied to another character
    gtavi_cash_finish(m,
                      who == ASKED_NO_PLAYER ? GTAVI_CASH_R_NOT_READY
                      : who == ASKED_UNCLEAR ? GTAVI_CASH_R_UNCLEAR
                                             : GTAVI_CASH_R_CHANGED,
                      0);
    return;
  }
  m->cash_ped = m->cash_asked.who.ped;
  m->cash_handle[0] = m->cash_asked.who.h[0];
  m->cash_handle[1] = m->cash_asked.who.h[1];
  m->cash_model = m->cash_asked.model;
  if (gtavi_ret_bool(GTAVI_CALL0(m, PLAYER_IN_MISSION_INVENTORY, GTAVI_PLAIN)) ||
      gtavi_ret_bool(GTAVI_CALL0(m, MISSION_INVENTORY_PENDING, GTAVI_PLAIN))) {
    gtavi_cash_finish(m, GTAVI_CASH_R_MISSION, 0);
    return;
  }
  const uint32_t inv =
      (uint32_t)GTAVI_ECALL0(m, INVENTORY_GET_INVENTORY_ID_FROM_PED, m->cash_handle, GTAVI_PLAIN);
  m->cash_inv = inv;
  if (gtavi_wgive_mission_inv(inv)) {
    gtavi_cash_finish(m, GTAVI_CASH_R_MISSION, 0);
    return;
  }
  if (!gtavi_wgive_char_inv(inv) ||
      !gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_CHARACTER, GTAVI_PLAIN, inv))) {
    gtavi_cash_finish(m, GTAVI_CASH_R_CHARACTER, 0);
    return;
  }
  if (gtavi_ret_bool(GTAVI_CALL1(m, INVENTORY_IS_MISSION, GTAVI_PLAIN, inv))) {
    gtavi_cash_finish(m, GTAVI_CASH_R_MISSION, 0);
    return;
  }
  m->cash_frozen_before = -1;
  m->cash_frozen_after = -1;
  m->cash_settle = 0;
  m->cash_reads = 0;
  m->cash_last_ok = 0;
  if (!gtavi_cash_read(m, inv, m->cash_before, &m->cash_frozen_before)) {
    gtavi_cash_finish(m, GTAVI_CASH_R_UNKNOWN, 0);  // unknown is not 0
    return;
  }
  const int64_t before = m->cash_before[GTAVI_CASH_POCKET_K];
  m->cash_cap = m->money[GTAVI_MONEY_POCKET].capacity;
  if (kind == GTAVI_CASH_SET && (int64_t)value <= before) {
    gtavi_cash_finish(m, GTAVI_CASH_R_LOWER, 0);
    return;
  }
  const int64_t credit = kind == GTAVI_CASH_SET ? (int64_t)value - before : (int64_t)value;
  if ((m->cash_cap > 0 && before + credit > m->cash_cap) || before + credit > GTAVI_MONEY_QTY_MAX) {
    gtavi_cash_finish(m, GTAVI_CASH_R_CAP, 0);
    return;
  }
  m->cash_amount = credit;
  const uint32_t pathset = gtavi_wgive_pathset(m, GTAVI_ITEM_CURRENCY_CASH);
  m->cash_pathset = pathset;
  if (!gtavi_pathset_ok(pathset)) {
    gtavi_cash_finish(m, GTAVI_CASH_R_NO_PATHSET, 0);
    return;
  }
  // Stock's pathset form (func_219DB1 with an empty parent): slot 0, the default pathset. Reason
  // and tag as the weapon give's (their meaning for cash is open).
  const gtavi_inv_add a = {GTAVI_INV_REASON_LOADOUT,
                           GTAVI_INV_TAG_PROGRESSION,
                           GTAVI_ITEM_CURRENCY_CASH,
                           (int32_t)credit,
                           0,
                           0,
                           pathset};
  gtavi_inv_add_op_build(m->cash_op, m->cash_desc, &a);
  m->cash_op_addr = (uint64_t)(uintptr_t)m->cash_op;
  m->cash_calls++;
  m->cash_ret = gtavi_inv_add_op_submit(m, inv, m->cash_op, &m->cash_fail_value);
  if ((uint32_t)m->cash_ret == m->cash_fail_value) {
    gtavi_cash_finish(m, GTAVI_CASH_R_REFUSED, 1);
    return;
  }
  m->cash_state = GTAVI_CASH_VERIFY;  // the apply is asynchronous: read from the next frame
  m->cash_wait = GTAVI_CASH_VERIFY_FRAMES;
}

// Once submitted, a switch ends verification without saying the credit was cancelled.
// A missing player only spends the window. Never retry a credit that may still land.
static void gtavi_cash_verify(gtavi_worker_mem* m) {
  m->cash_frames++;
  uint64_t ped = 0, h[2] = {0, 0}, model = 0;
  const int have = gtavi_cash_identity(m, &ped, h, &model);
  if (ped &&
      (ped != m->cash_ped || (have && (h[0] != m->cash_handle[0] || h[1] != m->cash_handle[1] ||
                                       model != m->cash_model)))) {
    gtavi_cash_finish(m, GTAVI_CASH_R_SWITCHED, 1);
    return;
  }
  // Any change to an account is a transfer, not a credit. An exact match in Pocket Cash counts only
  // once it has held for GTAVI_CASH_SETTLE_FRAMES readbacks. If the credit comes in parts, it is
  // judged at the end of the window, not at its first step. A window without a readable balance is
  // unknown, never "not applied".
  m->cash_last_ok = 0;
  if (have && gtavi_cash_read(m, m->cash_inv, m->cash_after, &m->cash_frozen_after)) {
    m->cash_reads++;
    m->cash_last_ok = 1;
    const int64_t* b = m->cash_before;
    const int64_t* a = m->cash_after;
    const int frozen_moved = m->cash_frozen_before >= 0 && m->cash_frozen_after >= 0 &&
                             m->cash_frozen_after != m->cash_frozen_before;
    if (a[GTAVI_CASH_CHECKING_K] != b[GTAVI_CASH_CHECKING_K] ||
        a[GTAVI_CASH_SAVINGS_K] != b[GTAVI_CASH_SAVINGS_K] || frozen_moved) {
      gtavi_cash_finish(m, GTAVI_CASH_R_ACCOUNT, 1);
      return;
    }
    if (a[GTAVI_CASH_POCKET_K] == b[GTAVI_CASH_POCKET_K] + m->cash_amount) {
      if (++m->cash_settle >= GTAVI_CASH_SETTLE_FRAMES) {
        m->cash_verified = a[GTAVI_CASH_POCKET_K];
        gtavi_cash_finish(m, GTAVI_CASH_R_DONE, 1);
        return;
      }
    } else {
      m->cash_settle = 0;
    }
  }
  if (m->cash_wait) {
    m->cash_wait--;
  }
  if (m->cash_wait ||
      (m->cash_settle && m->cash_frames < GTAVI_CASH_VERIFY_FRAMES + GTAVI_CASH_SETTLE_FRAMES)) {
    return;  // still in the window, or an exact match is settling (bounded)
  }
  // The verdict needs the terminal sample (an unchanged early read followed by a credit that
  // settled while the player was unreadable is not "not applied").
  if (!m->cash_reads || !m->cash_last_ok) {
    gtavi_cash_finish(m, GTAVI_CASH_R_NO_EVIDENCE, 1);
  } else if (m->cash_settle) {
    gtavi_cash_finish(m, GTAVI_CASH_R_UNCONFIRMED, 1);
  } else if (m->cash_after[GTAVI_CASH_POCKET_K] == m->cash_before[GTAVI_CASH_POCKET_K]) {
    gtavi_cash_finish(m, GTAVI_CASH_R_NOT_APPLIED, 1);
  } else {
    gtavi_cash_finish(m, GTAVI_CASH_R_OTHER_AMOUNT, 1);
  }
}

GTAVI_SHARED void gtavi_worker_cash(gtavi_worker_mem* m) {
  if (!m->money_edit_enabled) {
    return;  // an artifact without the presenter or the money arm: inert
  }
  if (m->cash_state == GTAVI_CASH_VERIFY) {
    gtavi_cash_verify(m);
    return;
  }
  const int32_t kind = m->cash_req_kind;
  if (!kind) {
    return;
  }
  const int32_t value = m->cash_req_value;
  m->cash_req_kind = 0;
  m->cash_req_value = 0;
  gtavi_cash_start(m, kind, value);
}

// --- Player > Stats ---
// Reading works in every build; Raise needs stats_edit_enabled. Getter and setter take the key of
// the current Story character (joaat of the name), never a ped. The key comes from the game's own
// current-character native and must agree with the player's model, so no other person's record is
// ever touched. The setter stores the value at once and may post an event, so both values are
// written in one frame, as the game does at 3dcecf; the window afterwards only checks that they
// stay.

static const char* const k_stats_why[] = {
    0,
    "Level verified",
    "Not in this build",
    "Another change is running",
    "No player",
    "Character changed",
    "Stopped",
    "Only for Lucia or Jason",
    "Already at the game's maximum",
    "Level out of range",
    "The level is not as asked",
    k_away,
    "The level is as asked, its paired value is not",
    "Stopped before the result showed: check the level",
    "No final reading. Check level before retry",
    "Reads 0, so there may be no record to raise",
    "Character changed: check the level",
    k_unclear,
};
_Static_assert(sizeof(k_stats_why) / sizeof(k_stats_why[0]) == GTAVI_STATS_R_LAST + 1,
               "one reason per GTAVI_STATS_R_* result");
static const int32_t k_stats_cap_attr[GTAVI_STATS_COUNT] = {
    GTAVI_ATTR_MAX_HEALTH, GTAVI_ATTR_MAX_STAMINA, GTAVI_ATTR_MAX_FOCUS};
static const int32_t k_stats_pair_attr[GTAVI_STATS_COUNT] = {
    GTAVI_ATTR_HEALTH_PAIR, GTAVI_ATTR_STAMINA_PAIR, GTAVI_ATTR_FOCUS_PAIR};
_Static_assert(GTAVI_ATTR_MAX_FOCUS <= GTAVI_ATTR_INDEX_MAX,
               "attributes within the native's bound");

static int gtavi_stats_read_natives(const gtavi_worker_mem* m) {
  return GTAVI_NAT(m, CHAR_ATTR_GET) && GTAVI_NAT(m, CURRENT_CHARACTER_KEY) &&
         GTAVI_NAT(m, GET_PLAYER_PED) && GTAVI_NAT(m, GET_ENTITY_MODEL) && m->player_ped_global;
}

// The key of model `model`'s character (Lucia or Jason), 0 for anyone else.
static uint32_t gtavi_stats_model_key(uint64_t model) {
  return model == GTAVI_MODEL_LUCIA   ? GTAVI_CHAR_KEY_LUCIA
         : model == GTAVI_MODEL_JASON ? GTAVI_CHAR_KEY_JASON
                                      : 0u;
}

// The key for the player with model `model`: the current-character native's value, only when it is
// the key of that model's character. 0 otherwise.
static uint32_t gtavi_stats_key(gtavi_worker_mem* m, uint64_t model) {
  const uint32_t want = gtavi_stats_model_key(model);
  if (!want) {
    return 0;
  }
  const uint32_t key = (uint32_t)GTAVI_CALL0(m, CURRENT_CHARACTER_KEY, GTAVI_PLAIN);
  return key == want ? key : 0u;
}

static int32_t gtavi_stats_get(gtavi_worker_mem* m, uint32_t key, int32_t attr) {
  return gtavi_ret_i32(GTAVI_CALL2(m, CHAR_ATTR_GET, GTAVI_PLAIN, key, (uint64_t)(uint32_t)attr));
}

// The readout: every build, read-only.
static void gtavi_stats_sample(gtavi_worker_mem* m) {
  m->stats_samples++;
  m->stats_key = 0;
  uint64_t ped = 0, h[2] = {0, 0}, model = 0;
  if (!gtavi_stats_read_natives(m)) {
    m->stats_status = GTAVI_STATS_S_UNBOUND;
    return;
  }
  if (!gtavi_cash_identity(m, &ped, h, &model)) {  // the player's identity (shared helper)
    m->stats_status = GTAVI_STATS_S_NO_PLAYER;
    return;
  }
  const uint32_t key = gtavi_stats_key(m, model);
  if (!key) {
    m->stats_status = GTAVI_STATS_S_CHARACTER;
    return;
  }
  for (int i = 0; i < GTAVI_STATS_COUNT; ++i) {
    m->stats_level[i] = gtavi_stats_get(m, key, k_stats_cap_attr[i]);
    m->stats_paired[i] = gtavi_stats_get(m, key, k_stats_pair_attr[i]);
  }
  m->stats_key = key;
  m->stats_status = GTAVI_STATS_S_OK;
}

// The Stats page on top: sample on its open edge, then every GTAVI_READINGS_PERIOD frames; when it
// leaves, the reading goes back to NONE, so a later open never shows an old level.
static void gtavi_worker_stats_readout(gtavi_worker_mem* m) {
  const int32_t d = m->core.state.depth;
  const gtavi_menu_page* top = (m->core.state.open && d > 0 && d <= GTAVI_MENU_MAX_DEPTH)
                                   ? m->core.state.stack[d - 1].page
                                   : 0;
  const int on = top && top->id == GTAVI_STATS_PAGE_ID && !m->release_all;
  const int was = m->stats_open_prev;
  m->stats_open_prev = on;
  if (!on) {
    if (was) {
      m->stats_status = GTAVI_STATS_S_NONE;
      m->stats_key = 0;
    }
    m->stats_frames = 0;
    return;
  }
  if (was && ++m->stats_frames < GTAVI_READINGS_PERIOD) {
    return;
  }
  m->stats_frames = 0;
  gtavi_stats_sample(m);
}

const char* gtavi_stats_reading_unavailable(const gtavi_worker_mem* m) {
  switch (m ? m->stats_status : GTAVI_STATS_S_NONE) {
    case GTAVI_STATS_S_OK:
      return 0;
    case GTAVI_STATS_S_UNBOUND:
      return "Not in this build";
    case GTAVI_STATS_S_NO_PLAYER:
      return "No player";
    case GTAVI_STATS_S_CHARACTER:
      return k_stats_why[GTAVI_STATS_R_CHARACTER];
    default:
      return "No reading yet";
  }
}

static int gtavi_stats_natives(const gtavi_worker_mem* m) {
  return gtavi_stats_read_natives(m) && GTAVI_NAT(m, CHAR_ATTR_SET);
}

static int gtavi_stats_busy(const gtavi_worker_mem* m) {
  return m->stats_state != GTAVI_STATS_IDLE || m->stats_req_kind;
}

int gtavi_stats_request(gtavi_worker_mem* m, int32_t kind) {
  if (!m || !m->stats_edit_enabled || m->release_all || gtavi_stats_busy(m) ||
      kind < GTAVI_STATS_RAISE_HEALTH || kind > GTAVI_STATS_RAISE_FOCUS) {
    return 0;
  }
  m->stats_req_kind = kind;
  m->stats_asked = m->confirm_asked;  // as Add Cash: the character the question was asked for
  return 1;
}

// Why a capacity of `level` with its paired value cannot go up by one (0 = it can). The getter
// answers 0 when the game has no record too, so a 0 in either is never raised. The setter stores
// what it is given, so the raised paired value must be within the game's 0..100 as well.
static int32_t gtavi_stats_refusal(int32_t level, int32_t paired) {
  if (level == GTAVI_STATS_LEVEL_CAP) {
    return GTAVI_STATS_R_CAP;
  }
  if (!level || !paired) {
    return GTAVI_STATS_R_UNREAD;
  }
  return level < 0 || level > GTAVI_STATS_LEVEL_CAP || paired < 0 || paired >= GTAVI_STATS_LEVEL_CAP
             ? GTAVI_STATS_R_RANGE
             : GTAVI_STATS_R_NONE;
}

// FAILED only when nothing was written.
static int32_t gtavi_stats_result_status(int32_t r) {
  switch (r) {
    case GTAVI_STATS_R_DONE:
      return GTAVI_STATUS_DONE;
    case GTAVI_STATS_R_CHANGED:
    case GTAVI_STATS_R_STOPPED:
      return GTAVI_STATUS_CANCELLED;  // nothing was written
    case GTAVI_STATS_R_UNRESOLVED:
    case GTAVI_STATS_R_NO_EVIDENCE:
    case GTAVI_STATS_R_SWITCHED:
    case GTAVI_STATS_R_PAIR:
    case GTAVI_STATS_R_OTHER:
      return GTAVI_STATUS_PARTIAL;  // written, but not read back as asked
    default:
      return GTAVI_STATUS_FAILED;
  }
}

void gtavi_stats_op(const gtavi_worker_mem* m, int32_t kind, gtavi_op_state* out) {
  if (!m || !out || !m->stats_edit_enabled) {
    return;
  }
  if (m->stats_req_kind) {
    out->status = m->stats_req_kind == kind ? GTAVI_STATUS_PENDING : GTAVI_STATUS_NONE;
    return;
  }
  if (kind != m->stats_kind) {
    return;
  }
  if (m->stats_state == GTAVI_STATS_VERIFY) {
    out->status = GTAVI_STATUS_LOADING;  // written; the rereads decide
    out->text = "Checking the level";
    return;
  }
  const int32_t r = m->stats_result;
  if (r == GTAVI_STATS_R_NONE || r > GTAVI_STATS_R_LAST || !gtavi_recent(m, m->stats_result_tick)) {
    return;
  }
  out->status = gtavi_stats_result_status(r);
  out->text = (r == GTAVI_STATS_R_DONE || r == GTAVI_STATS_R_OTHER) ? 0 : k_stats_why[r];
}

const char* gtavi_stats_unavailable(const gtavi_worker_mem* m, int32_t kind) {
  if (!m || !m->stats_edit_enabled || !gtavi_stats_natives(m)) {
    return k_stats_why[GTAVI_STATS_R_DISABLED];
  }
  if (gtavi_stats_busy(m)) {
    const int mine = m->stats_req_kind ? m->stats_req_kind == kind : m->stats_kind == kind;
    return mine ? 0 : k_stats_why[GTAVI_STATS_R_BUSY];
  }
  if (m->release_all) {
    return k_stats_why[GTAVI_STATS_R_STOPPED];
  }
  if (!gtavi_player_ped_ptr(m)) {
    return k_stats_why[GTAVI_STATS_R_NOT_READY];
  }
  // The page's last reading, so the row says why before it asks; the start reads again.
  const char* why = gtavi_stats_reading_unavailable(m);
  return why ? why
             : k_stats_why[gtavi_stats_refusal(m->stats_level[kind - 1],
                                               m->stats_paired[kind - 1])];
}

GTAVI_SHARED void gtavi_stats_finish(gtavi_worker_mem* m, int32_t r, int toast) {
  m->stats_state = GTAVI_STATS_IDLE;
  m->stats_wait = 0;
  m->stats_result = r;
  m->stats_result_tick = m->tick_count ? m->tick_count : 1u;
  if (toast) {
    const int32_t status = gtavi_stats_result_status(r);
    gtavi_worker_toast(m,
                       status == GTAVI_STATUS_DONE      ? GTAVI_TOAST_SUCCESS
                       : status == GTAVI_STATUS_PARTIAL ? GTAVI_TOAST_WARN
                                                        : GTAVI_TOAST_ERROR,
                       k_stats_why[r]);
  }
}

// The one setter call site: {key, attribute, value}, plain, three cells.
static void gtavi_stats_set(gtavi_worker_mem* m, uint32_t key, int32_t attr, int32_t value) {
  m->world_call.args[0] = key;
  m->world_call.args[1] = (uint64_t)(uint32_t)attr;
  m->world_call.args[2] = (uint64_t)(uint32_t)value;
  m->stats_writes++;
  (void)gtavi_invoke(m, GTAVI_N_CHAR_ATTR_SET, 3, GTAVI_PLAIN);
}

// Prechecks, then stock's paired update. Every refusal happens before the first write.
static void gtavi_stats_start(gtavi_worker_mem* m, int32_t kind) {
  const int i = kind - 1;
  const gtavi_asked* asked = &m->stats_asked;
  m->stats_kind = kind;
  m->stats_key_used = 0;
  m->stats_cap_before = m->stats_pair_before = m->stats_diff = 0;
  m->stats_cap_target = m->stats_cap_reread = m->stats_pair_target = m->stats_pair_reread = 0;
  m->stats_cap_after = m->stats_pair_after = 0;
  m->stats_pair_written = 0;
  m->stats_ped = 0;
  m->stats_handle[0] = 0;
  m->stats_handle[1] = 0;
  m->stats_model = 0;
  m->stats_reads = 0;
  m->stats_last_ok = 0;
  m->stats_frames_used = 0;
  if (!gtavi_stats_natives(m)) {
    gtavi_stats_finish(m, GTAVI_STATS_R_DISABLED, 0);
    return;
  }
  if (!gtavi_player_ped_ptr(m)) {
    gtavi_stats_finish(m, GTAVI_STATS_R_NOT_READY, 0);
    return;
  }
  const uint32_t key = gtavi_stats_model_key(asked->model);
  if (!key || asked->key != key) {
    gtavi_stats_finish(m, asked->model ? GTAVI_STATS_R_CHARACTER : GTAVI_STATS_R_UNCLEAR, 0);
    return;
  }
  m->stats_ped = asked->who.ped;
  m->stats_handle[0] = asked->who.h[0];
  m->stats_handle[1] = asked->who.h[1];
  m->stats_model = asked->model;
  m->stats_key_used = key;
  const int32_t cap_attr = k_stats_cap_attr[i];
  const int32_t pair_attr = k_stats_pair_attr[i];
  const int32_t c = gtavi_stats_get(m, key, cap_attr);
  const int32_t v = gtavi_stats_get(m, key, pair_attr);
  m->stats_cap_before = c;
  m->stats_pair_before = v;
  // The character is read last, so nothing runs in the game between this and the first write: still
  // the one the question was asked for, alive, in a running game.
  const int ready = gtavi_player_alive(m);
  const int who = gtavi_asked_now(m, asked);
  const int32_t refused = who == ASKED_NO_PLAYER ? GTAVI_STATS_R_NOT_READY
                          : who == ASKED_UNCLEAR ? GTAVI_STATS_R_UNCLEAR
                          : who == ASKED_OTHER   ? GTAVI_STATS_R_CHANGED
                          : !ready               ? GTAVI_STATS_R_AWAY
                                                 : gtavi_stats_refusal(c, v);
  if (refused) {
    gtavi_stats_finish(m, refused, 0);
    return;
  }
  m->stats_diff = c - v;
  m->stats_cap_target = c + 1;
  m->stats_pair_target = v + 1;  // (C + 1) - d
  // Stock's order (3dcecf): the new absolute capacity, its reread, then the paired value at the
  // remembered difference. Unlike stock, the paired write is made only when the reread matches.
  gtavi_stats_set(m, key, cap_attr, m->stats_cap_target);
  m->stats_cap_reread = gtavi_stats_get(m, key, cap_attr);
  if (m->stats_cap_reread == m->stats_cap_target) {
    gtavi_stats_set(m, key, pair_attr, m->stats_pair_target);
    m->stats_pair_written = 1;
    m->stats_pair_reread = gtavi_stats_get(m, key, pair_attr);
  }
  m->stats_state = GTAVI_STATS_VERIFY;  // watch it hold from the next frame
  m->stats_wait = GTAVI_STATS_VERIFY_FRAMES;
}

// One readback frame. Another CPed, handle, model or key -> SWITCHED. A null ped (loading) only
// uses up the window. The last sample decides; no valid reading -> NO_EVIDENCE. Neither value was 0
// before or after the write, so a 0 means the getter found no record, not a level.
static void gtavi_stats_verify(gtavi_worker_mem* m) {
  m->stats_frames_used++;
  uint64_t ped = 0, h[2] = {0, 0}, model = 0;
  const int have = gtavi_cash_identity(m, &ped, h, &model);
  if (ped &&
      (ped != m->stats_ped || (have && (h[0] != m->stats_handle[0] || h[1] != m->stats_handle[1] ||
                                        model != m->stats_model)))) {
    gtavi_stats_finish(m, GTAVI_STATS_R_SWITCHED, 1);
    return;
  }
  m->stats_last_ok = 0;
  if (have) {
    const uint32_t key = gtavi_stats_key(m, model);
    if (key && key != m->stats_key_used) {
      gtavi_stats_finish(m, GTAVI_STATS_R_SWITCHED, 1);
      return;
    }
    if (key) {
      const int i = m->stats_kind - 1;
      m->stats_cap_after = gtavi_stats_get(m, key, k_stats_cap_attr[i]);
      m->stats_pair_after = gtavi_stats_get(m, key, k_stats_pair_attr[i]);
      m->stats_last_ok = m->stats_cap_after && m->stats_pair_after;
      m->stats_reads += m->stats_last_ok;
    }
  }
  if (m->stats_wait) {
    m->stats_wait--;
  }
  if (m->stats_wait) {
    return;
  }
  if (!m->stats_reads || !m->stats_last_ok) {
    gtavi_stats_finish(m, GTAVI_STATS_R_NO_EVIDENCE, 1);
  } else {  // what both values read, never what made them read so
    gtavi_stats_finish(m,
                       m->stats_cap_after != m->stats_cap_target     ? GTAVI_STATS_R_OTHER
                       : m->stats_pair_after != m->stats_pair_target ? GTAVI_STATS_R_PAIR
                                                                     : GTAVI_STATS_R_DONE,
                       1);
  }
}

GTAVI_SHARED void gtavi_worker_stats(gtavi_worker_mem* m) {
  gtavi_worker_stats_readout(m);  // every build: plain reads while the page is on top
  if (!m->stats_edit_enabled) {
    return;  // an artifact without the presenter or the stats arm: the Raise is inert
  }
  if (m->stats_state == GTAVI_STATS_VERIFY) {
    gtavi_stats_verify(m);
    return;
  }
  const int32_t kind = m->stats_req_kind;
  if (!kind) {
    return;
  }
  m->stats_req_kind = 0;
  gtavi_stats_start(m, kind);
}

GTAVI_SHARED const gtavi_money_balance* gtavi_money_of(const void* user, int k) {
  return &((const gtavi_worker_mem*)user)->money[k];
}
GTAVI_SHARED int64_t gtavi_cash_before(const void* user, int k) {
  return ((const gtavi_worker_mem*)user)->cash_before[k];
}
GTAVI_SHARED int64_t gtavi_cash_after(const void* user, int k) {
  return ((const gtavi_worker_mem*)user)->cash_after[k];
}
GTAVI_SHARED int64_t gtavi_cash_verified(const void* user) {
  return ((const gtavi_worker_mem*)user)->cash_verified;
}
GTAVI_SHARED int64_t gtavi_cash_amount(const void* user) {
  return ((const gtavi_worker_mem*)user)->cash_amount;
}
GTAVI_SHARED int32_t gtavi_stats_status(const void* user) {
  return ((const gtavi_worker_mem*)user)->stats_status;
}
GTAVI_SHARED int32_t gtavi_stats_level(const void* user, int k) {
  return ((const gtavi_worker_mem*)user)->stats_level[k];
}
GTAVI_SHARED int32_t gtavi_stats_cap_before(const void* user) {
  return ((const gtavi_worker_mem*)user)->stats_cap_before;
}
GTAVI_SHARED int32_t gtavi_stats_cap_after(const void* user) {
  return ((const gtavi_worker_mem*)user)->stats_cap_after;
}
GTAVI_SHARED int32_t gtavi_stats_cap_target(const void* user) {
  return ((const gtavi_worker_mem*)user)->stats_cap_target;
}

GTAVI_SHARED void gtavi_player_money_drop(gtavi_worker_mem* m) {
  if (m->cash_req_kind) {
    m->cash_kind = m->cash_req_kind;
    m->cash_req_kind = 0;
    m->cash_req_value = 0;
    gtavi_cash_finish(m, GTAVI_CASH_R_STOPPED, 0);
  }
  if (m->release_all && m->cash_state == GTAVI_CASH_VERIFY) {
    // The readback stops and nothing is resubmitted; whether the op applied is not known.
    gtavi_cash_finish(m, GTAVI_CASH_R_UNRESOLVED, 0);
  }
  if (m->stats_req_kind) {
    m->stats_kind = m->stats_req_kind;
    m->stats_req_kind = 0;
    gtavi_stats_finish(m, GTAVI_STATS_R_STOPPED, 0);
  }
  if (m->stats_state == GTAVI_STATS_VERIFY) {
    // The check ends here and nothing is written again. The raise was sent and is not taken back;
    // whether the level held is not known.
    gtavi_stats_finish(m, m->release_all ? GTAVI_STATS_R_UNRESOLVED : GTAVI_STATS_R_NO_EVIDENCE,
                       !m->release_all);
  }
}
