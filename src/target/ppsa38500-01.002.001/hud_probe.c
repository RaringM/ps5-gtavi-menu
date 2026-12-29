// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) RaringM
#include "hud_probe.h"

#if GTAVI_WITH_HUD_PROBE

// ok_bits: one pb_bit per engine step (1 = the call reported success / the value was readable).
enum {
  PB_OK_FIND_ROOT = 1u << 0,
  PB_OK_CHILDREN_BEFORE = 1u << 1,
  PB_OK_CREATE = 1u << 2,
  PB_OK_EMBED = 1u << 3,
  PB_OK_SELECTABLE = 1u << 4,
  PB_OK_HTML = 1u << 5,
  PB_OK_FRAME = 1u << 6,
  PB_OK_ADD = 1u << 7,
  PB_OK_CHILDREN_ADDED = 1u << 8,
  PB_OK_TEXT_WIDTH = 1u << 9,
  PB_OK_MOVE = 1u << 10,
  PB_OK_REMOVE = 1u << 11,
  PB_OK_CHILDREN_REMOVED = 1u << 12,
  PB_OK_RELEASE_TF = 1u << 13,
  PB_OK_RELEASE_ROOT = 1u << 14,
};

#define PB_PROBE_X 200.0
#define PB_PROBE_Y 200.0
#define PB_PROBE_W 1400.0
#define PB_PROBE_H 120.0
static const char pb_k_html[] =
    "<p align=\"left\"><font face=\"$font30\" size=\"64\" color=\"#EDA5C1\">GTAVI S2</font></p>";

static void pb_bit(gtavi_hud_probe* pr, uint32_t b, int ok) {
  if (ok) {
    pr->ok_bits |= b;
  }
}

static int32_t pb_children(gtavi_hud_probe* pr, uint32_t b) {
  const double n = gtavi_sf_get_number(&pr->sf, &pr->root, "numChildren", -1.0);
  pb_bit(pr, b, n >= 0);
  return n >= 0 ? (int32_t)n : -1;
}

// Release one handle; with verify_unlink, check that the value's list neighbours (recorded before
// release: node {next at +0, prev at +8}, S0) no longer point at it afterwards.
static int pb_rel(gtavi_hud_probe* pr, gtavi_sf_value* v) {
  if (!gtavi_sf_is_managed(v)) {
    gtavi_sf_empty(v);
    return 1;
  }
  const uint64_t self = (uint64_t)(uintptr_t)v;
  const uint64_t next = v->head0;
  const uint64_t prev = v->head1;
  const uint32_t before = pr->sf.releases;
  if (!gtavi_sf_release(&pr->sf, v)) {
    return 0;
  }
  pr->releases += pr->sf.releases - before;
  if (pr->verify_unlink && next && prev && next != ~(uint64_t)0 && prev != ~(uint64_t)0) {
    pr->unlink_checked++;
    const uint64_t next_prev = *(const volatile uint64_t*)(uintptr_t)(next + 8);
    const uint64_t prev_next = *(const volatile uint64_t*)(uintptr_t)prev;
    if (next_prev != self && prev_next != self) {
      pr->unlink_ok++;
    }
  }
  return 1;
}

// Remove (if added) and release everything; latch `state`.
static void pb_teardown(gtavi_hud_probe* pr, int added, int32_t state, uint32_t frame) {
  if (added) {
    const int ok = gtavi_sf_remove_child(&pr->sf, &pr->root, &pr->tf);
    pb_bit(pr, PB_OK_REMOVE, ok);
    pr->children_removed = pb_children(pr, PB_OK_CHILDREN_REMOVED);
    if (!ok && state == GTAVI_PROBE_DONE) {
      state = GTAVI_PROBE_E_REMOVE;
    }
  }
  const int rt = pb_rel(pr, &pr->tf);
  const int rr = pb_rel(pr, &pr->root);
  pb_bit(pr, PB_OK_RELEASE_TF, rt);
  pb_bit(pr, PB_OK_RELEASE_ROOT, rr);
  if ((!rt || !rr) && state == GTAVI_PROBE_DONE) {
    state = GTAVI_PROBE_E_RELEASE;
  }
  pr->frame_removed = frame;
  pr->held = 0;
  pr->state = state;
}

static void pb_create(gtavi_hud_probe* pr, uint32_t frame) {
  gtavi_sf* sf = &pr->sf;
  gtavi_sf_empty(&pr->root);
  gtavi_sf_empty(&pr->tf);
  const int root_ok = gtavi_sf_find(sf, &pr->root, "root");
  pr->root_type = pr->root.type;
  pb_bit(pr, PB_OK_FIND_ROOT, root_ok);
  if (!root_ok) {
    pb_teardown(pr, 0, GTAVI_PROBE_E_ROOT, frame);
    return;
  }
  pr->children_before = pb_children(pr, PB_OK_CHILDREN_BEFORE);
  const int tf_ok = gtavi_sf_create(sf, &pr->tf, "flash.text.TextField", 0, 0);
  pr->tf_type = pr->tf.type;
  pr->tf_value = pr->tf.value;
  pb_bit(pr, PB_OK_CREATE, tf_ok);
  if (!tf_ok) {
    pb_teardown(pr, 0, GTAVI_PROBE_E_CREATE, frame);
    return;
  }
  pb_bit(pr, PB_OK_EMBED, gtavi_sf_set_bool(sf, &pr->tf, "embedFonts", 1));
  pb_bit(pr, PB_OK_SELECTABLE, gtavi_sf_set_bool(sf, &pr->tf, "selectable", 0));
  pb_bit(pr, PB_OK_HTML, gtavi_sf_set_string(sf, &pr->tf, "htmlText", pb_k_html));
  int frame_ok = gtavi_sf_set_number(sf, &pr->tf, "x", PB_PROBE_X);
  frame_ok &= gtavi_sf_set_number(sf, &pr->tf, "y", PB_PROBE_Y);
  frame_ok &= gtavi_sf_set_number(sf, &pr->tf, "width", PB_PROBE_W);
  frame_ok &= gtavi_sf_set_number(sf, &pr->tf, "height", PB_PROBE_H);
  pb_bit(pr, PB_OK_FRAME, frame_ok);
  const int added = gtavi_sf_add_child(sf, &pr->root, &pr->tf);
  pb_bit(pr, PB_OK_ADD, added);
  if (!added) {
    pb_teardown(pr, 0, GTAVI_PROBE_E_ADD, frame);
    return;
  }
  pr->held = 1;  // from here the element is in the movie and must be removed
  pr->movie = sf->movie;
  pr->frame0 = frame;
  pr->children_added = pb_children(pr, PB_OK_CHILDREN_ADDED);
  const double w = gtavi_sf_get_number(sf, &pr->tf, "textWidth", -1.0);
  pb_bit(pr, PB_OK_TEXT_WIDTH, w >= 0);
  pr->text_width = w >= 0 ? (int32_t)w : -1;
  pr->state = GTAVI_PROBE_SHOWN;
}

// --------------------------------------------------------------------------------- S3 layout

enum {
  PB_S3_STAGE = 1u << 0,       // root.stage read
  PB_S3_STAGE_SIZE = 1u << 1,  // stageWidth / stageHeight read
  PB_S3_ROOT_XFORM = 1u << 2,  // root x, y, scaleX, scaleY read
  PB_S3_ROOT_SIZE = 1u << 3,   // root width / height read
  PB_S3_FRAME = 1u << 4,       // outline shape created and drawn
  PB_S3_FRAME_ADD = 1u << 5,
  PB_S3_MARKER = 1u << 6,
  PB_S3_MARKER_ADD = 1u << 7,
  PB_S3_PANEL = 1u << 8,
  PB_S3_PANEL_ADD = 1u << 9,
  PB_S3_TEXT = 1u << 10,      // TextField created
  PB_S3_TEXT_SET = 1u << 11,  // its properties set
  PB_S3_TEXT_ADD = 1u << 12,
  PB_S3_MOVE = 1u << 13,
  PB_S3_REMOVE_ALL = 1u << 14,   // every removeChild succeeded
  PB_S3_RELEASE_ALL = 1u << 15,  // every handle released
};

typedef struct {
  double rx, ry, sx, sy;  // root transform (stage -> root: (v - r) / s)
  double w, h;            // stage size
} pb_s3_xf;

static void pb_s3bit(gtavi_hud_probe* pr, uint32_t b, int ok) {
  if (ok) {
    pr->s3_bits |= b;
  }
}

static double pb_num(gtavi_hud_probe* pr, const gtavi_sf_value* o, const char* name, int* ok) {
  const double v = gtavi_sf_get_number(&pr->sf, o, name, -1e30);
  if (v <= -1e29) {
    *ok = 0;
    return 0;
  }
  return v;
}

static void pb_gcall(gtavi_hud_probe* pr, const gtavi_sf_value* g, const char* m, int n, double a0,
                     double a1, double a2, double a3, double a4, double a5) {
  gtavi_sf_value args[6];
  const double v[6] = {a0, a1, a2, a3, a4, a5};
  for (int i = 0; i < n; ++i) {
    gtavi_sf_number(&args[i], v[i]);
  }
  gtavi_sf_invoke(&pr->sf, g, m, args, n);
}

static int pb_s3_shape(gtavi_hud_probe* pr, gtavi_sf_value* sh, gtavi_sf_value* g) {
  gtavi_sf_empty(sh);
  gtavi_sf_empty(g);
  return gtavi_sf_create(&pr->sf, sh, "flash.display.Shape", 0, 0) &&
         gtavi_sf_get(&pr->sf, sh, "graphics", g);
}

static void pb_s3_measure(gtavi_hud_probe* pr, pb_s3_xf* x) {
  x->w = 3840;
  x->h = 2160;
  x->rx = x->ry = 0;
  x->sx = x->sy = 1;
  gtavi_sf_empty(&pr->stage);
  if (gtavi_sf_get(&pr->sf, &pr->root, "stage", &pr->stage) && gtavi_sf_is_object(&pr->stage)) {
    pr->s3_bits |= PB_S3_STAGE;
    int ok = 1;
    const double w = pb_num(pr, &pr->stage, "stageWidth", &ok);
    const double h = pb_num(pr, &pr->stage, "stageHeight", &ok);
    if (ok && w > 0 && h > 0) {
      pr->s3_bits |= PB_S3_STAGE_SIZE;
      x->w = w;
      x->h = h;
      pr->stage_w = (int32_t)w;
      pr->stage_h = (int32_t)h;
    }
  }
  pb_rel(pr, &pr->stage);
  int ok = 1;
  const double rx = pb_num(pr, &pr->root, "x", &ok);
  const double ry = pb_num(pr, &pr->root, "y", &ok);
  const double sx = pb_num(pr, &pr->root, "scaleX", &ok);
  const double sy = pb_num(pr, &pr->root, "scaleY", &ok);
  if (ok) {
    pr->s3_bits |= PB_S3_ROOT_XFORM;
    pr->root_x100 = (int32_t)(rx * 100);
    pr->root_y100 = (int32_t)(ry * 100);
    pr->root_sx100 = (int32_t)(sx * 100);
    pr->root_sy100 = (int32_t)(sy * 100);
    if (sx > 0.01 && sy > 0.01) {
      x->rx = rx;
      x->ry = ry;
      x->sx = sx;
      x->sy = sy;
    }
  }
  ok = 1;
  const double rw = pb_num(pr, &pr->root, "width", &ok);
  const double rh = pb_num(pr, &pr->root, "height", &ok);
  if (ok) {
    pr->s3_bits |= PB_S3_ROOT_SIZE;
    pr->root_w = (int32_t)rw;
    pr->root_h = (int32_t)rh;
  }
}

#define PB_LX(v) (((v) - x.rx) / x.sx)
#define PB_LY(v) (((v) - x.ry) / x.sy)

static const char pb_k_s3_html_head[] = "<p align=\"left\"><font face=\"$font30\" size=\"";
static const char pb_k_s3_html_tail[] = "\" color=\"#EDA5C1\">GTAVI S3</font></p>";

static void pb_s3_create(gtavi_hud_probe* pr, uint32_t frame) {
  gtavi_sf* sf = &pr->sf;
  gtavi_sf_empty(&pr->root);
  const int root_ok = gtavi_sf_find(sf, &pr->root, "root");
  pr->root_type = pr->root.type;
  pb_bit(pr, PB_OK_FIND_ROOT, root_ok);
  if (!root_ok) {
    pb_rel(pr, &pr->root);
    pr->state = GTAVI_PROBE_E_ROOT;
    return;
  }
  pr->children_before = pb_children(pr, PB_OK_CHILDREN_BEFORE);
  pb_s3_xf x;
  pb_s3_measure(pr, &x);
  const double W = x.w;
  const double H = x.h;
  pr->held = 1;  // conservatively from the first add attempt on
  pr->movie = sf->movie;
  pr->frame0 = frame;

  // Outline 24 px inside the stage edges, 4 px wide.
  if (pb_s3_shape(pr, &pr->frame, &pr->frame_gfx)) {
    pb_gcall(pr, &pr->frame_gfx, "lineStyle", 3, 4.0 / x.sx, 0xEDA5C1, 0.9, 0, 0, 0);
    pb_gcall(pr, &pr->frame_gfx, "drawRect", 4, PB_LX(24), PB_LY(24), (W - 48) / x.sx,
             (H - 48) / x.sy, 0, 0);
    pb_s3bit(pr, PB_S3_FRAME, 1);
    pb_s3bit(pr, PB_S3_FRAME_ADD, gtavi_sf_add_child(sf, &pr->root, &pr->frame));
  }
  // Translucent square over the bottom-left (minimap) corner.
  if (pb_s3_shape(pr, &pr->marker, &pr->marker_gfx)) {
    pb_gcall(pr, &pr->marker_gfx, "beginFill", 2, 0xEDA5C1, 0.45, 0, 0, 0, 0);
    pb_gcall(pr, &pr->marker_gfx, "drawRect", 4, PB_LX(0.03 * W), PB_LY(0.74 * H), 0.16 * W / x.sx,
             0.22 * H / x.sy, 0, 0);
    pb_gcall(pr, &pr->marker_gfx, "endFill", 0, 0, 0, 0, 0, 0, 0);
    pb_s3bit(pr, PB_S3_MARKER, 1);
    pb_s3bit(pr, PB_S3_MARKER_ADD, gtavi_sf_add_child(sf, &pr->root, &pr->marker));
  }
  // Rounded Vice panel at the menu position (top right) with an accent keyline.
  const double pw = 0.22 * W, ph = 0.10 * H;
  const double px = W * (1.0 - 0.04) - pw, py = 0.12 * H;
  if (pb_s3_shape(pr, &pr->panel, &pr->panel_gfx)) {
    pb_gcall(pr, &pr->panel_gfx, "beginFill", 2, 0x302337, 0.9, 0, 0, 0, 0);
    pb_gcall(pr, &pr->panel_gfx, "drawRoundRect", 6, PB_LX(px), PB_LY(py), pw / x.sx, ph / x.sy,
             16.0 / x.sx, 16.0 / x.sy);
    pb_gcall(pr, &pr->panel_gfx, "endFill", 0, 0, 0, 0, 0, 0, 0);
    pb_gcall(pr, &pr->panel_gfx, "beginFill", 2, 0xEDA5C1, 0.8, 0, 0, 0, 0);
    pb_gcall(pr, &pr->panel_gfx, "drawRect", 4, PB_LX(px + 0.02 * W), PB_LY(py + 0.66 * ph),
             0.12 * W / x.sx, 3.0 / x.sy, 0, 0);
    pb_gcall(pr, &pr->panel_gfx, "endFill", 0, 0, 0, 0, 0, 0, 0);
    pb_s3bit(pr, PB_S3_PANEL, 1);
    pb_s3bit(pr, PB_S3_PANEL_ADD, gtavi_sf_add_child(sf, &pr->root, &pr->panel));
  }
  // Its text.
  gtavi_sf_empty(&pr->tf);
  if (gtavi_sf_create(sf, &pr->tf, "flash.text.TextField", 0, 0)) {
    pr->tf_type = pr->tf.type;
    pr->tf_value = pr->tf.value;
    pb_s3bit(pr, PB_S3_TEXT, 1);
    char html[160];
    int n = 0;
    for (const char* c = pb_k_s3_html_head; *c; ++c) {
      html[n++] = *c;
    }
    int size = (int)(0.035 * H / x.sy + 0.5);
    char d[8];
    int k = 0;
    do {
      d[k++] = (char)('0' + size % 10);
      size /= 10;
    } while (size && k < 7);
    while (k) {
      html[n++] = d[--k];
    }
    for (const char* c = pb_k_s3_html_tail; *c && n < (int)sizeof(html) - 1; ++c) {
      html[n++] = *c;
    }
    html[n] = 0;
    int ok = gtavi_sf_set_bool(sf, &pr->tf, "embedFonts", 1);
    ok &= gtavi_sf_set_bool(sf, &pr->tf, "selectable", 0);
    ok &= gtavi_sf_set_string(sf, &pr->tf, "htmlText", html);
    ok &= gtavi_sf_set_number(sf, &pr->tf, "x", PB_LX(px + 0.02 * W));
    ok &= gtavi_sf_set_number(sf, &pr->tf, "y", PB_LY(py + 0.14 * ph));
    ok &= gtavi_sf_set_number(sf, &pr->tf, "width", (pw - 0.04 * W) / x.sx);
    ok &= gtavi_sf_set_number(sf, &pr->tf, "height", 0.5 * ph / x.sy);
    pb_s3bit(pr, PB_S3_TEXT_SET, ok);
    pb_s3bit(pr, PB_S3_TEXT_ADD, gtavi_sf_add_child(sf, &pr->root, &pr->tf));
    const double w = gtavi_sf_get_number(sf, &pr->tf, "textWidth", -1.0);
    pr->text_width = w >= 0 ? (int32_t)w : -1;
  }
  pr->children_added = pb_children(pr, PB_OK_CHILDREN_ADDED);
  pr->state = GTAVI_PROBE_SHOWN;
}

static void pb_s3_move(gtavi_hud_probe* pr, uint32_t frame) {
  const double sy = pr->root_sy100 > 1 ? pr->root_sy100 / 100.0 : 1.0;
  const double dy = pr->move_dy / sy;
  int ok = gtavi_sf_set_number(&pr->sf, &pr->panel, "y", dy);
  const double ty = gtavi_sf_get_number(&pr->sf, &pr->tf, "y", 0.0);
  ok &= gtavi_sf_set_number(&pr->sf, &pr->tf, "y", ty + dy);
  pb_s3bit(pr, PB_S3_MOVE, ok);
  pr->frame_moved = frame;
  pr->state = GTAVI_PROBE_MOVED;
}

static void pb_s3_teardown(gtavi_hud_probe* pr, uint32_t frame) {
  gtavi_sf_value* kids[] = {&pr->tf, &pr->panel, &pr->marker, &pr->frame};
  static const uint32_t added[] = {PB_S3_TEXT_ADD, PB_S3_PANEL_ADD, PB_S3_MARKER_ADD,
                                   PB_S3_FRAME_ADD};
  int removed = 1;
  for (unsigned i = 0; i < sizeof(kids) / sizeof(kids[0]); ++i) {
    if (pr->s3_bits & added[i]) {  // only what is actually in the movie
      removed &= gtavi_sf_remove_child(&pr->sf, &pr->root, kids[i]);
    }
  }
  pb_s3bit(pr, PB_S3_REMOVE_ALL, removed);
  pr->children_removed = pb_children(pr, PB_OK_CHILDREN_REMOVED);
  gtavi_sf_value* all[] = {&pr->tf,        &pr->panel_gfx, &pr->panel, &pr->marker_gfx, &pr->marker,
                           &pr->frame_gfx, &pr->frame,     &pr->stage, &pr->root};
  int released = 1;
  for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); ++i) {
    released &= pb_rel(pr, all[i]);
  }
  pb_s3bit(pr, PB_S3_RELEASE_ALL, released);
  pr->frame_removed = frame;
  pr->held = 0;
  pr->state = removed && released ? GTAVI_PROBE_DONE
                                  : (removed ? GTAVI_PROBE_E_RELEASE : GTAVI_PROBE_E_REMOVE);
}

static int pb_still_managed(gtavi_hud_probe* pr) {
  gtavi_sf_value* all[] = {&pr->tf,        &pr->panel_gfx, &pr->panel, &pr->marker_gfx, &pr->marker,
                           &pr->frame_gfx, &pr->frame,     &pr->stage, &pr->root};
  for (unsigned i = 0; i < sizeof(all) / sizeof(all[0]); ++i) {
    if (gtavi_sf_is_managed(all[i])) {
      return 1;
    }
  }
  return 0;
}

int32_t gtavi_hud_probe_tick(gtavi_hud_probe* pr, const gtavi_sf* fns, void* movie,
                             uint32_t frame) {
  if (!pr || !fns) {
    return GTAVI_PROBE_IDLE;
  }
  pr->calls++;
  pr->sf.fn_create = fns->fn_create;
  pr->sf.fn_set = fns->fn_set;
  pr->sf.fn_get = fns->fn_get;
  pr->sf.fn_invoke = fns->fn_invoke;
  pr->sf.fn_find = fns->fn_find;
  pr->sf.fn_release = fns->fn_release;
  if (pr->held && (movie != pr->movie || pr->state == GTAVI_PROBE_E_MOVIE)) {
    // Latch the loss, leaving the list intact for the movie's destructor.
    pr->state = GTAVI_PROBE_E_MOVIE;
    pr->held = pb_still_managed(pr);
    return pr->state;
  }
  pr->sf.movie = movie;
  if (!movie) {
    return pr->state;
  }
  const uint32_t age = frame - pr->frame0;
  if (pr->mode == 3) {
    if (pr->state == GTAVI_PROBE_IDLE && !pr->release) {
      pb_s3_create(pr, frame);
    } else if (pr->state == GTAVI_PROBE_SHOWN || pr->state == GTAVI_PROBE_MOVED) {
      if (pr->release || (pr->remove_frames && age >= pr->remove_frames)) {
        pb_s3_teardown(pr, frame);
      } else if (pr->state == GTAVI_PROBE_SHOWN && pr->move_frames && age >= pr->move_frames) {
        pb_s3_move(pr, frame);
      }
    }
    return pr->state;
  }
  switch (pr->state) {
    case GTAVI_PROBE_IDLE:
      if (!pr->release) {
        pb_create(pr, frame);
      }
      break;
    case GTAVI_PROBE_SHOWN:
    case GTAVI_PROBE_MOVED:
      if (pr->release || (pr->remove_frames && age >= pr->remove_frames)) {
        pb_teardown(pr, 1, GTAVI_PROBE_DONE, frame);
      } else if (pr->state == GTAVI_PROBE_SHOWN && pr->move_frames && age >= pr->move_frames) {
        const int ok = gtavi_sf_set_number(&pr->sf, &pr->tf, "y", PB_PROBE_Y + pr->move_dy);
        pb_bit(pr, PB_OK_MOVE, ok);
        pr->frame_moved = frame;
        pr->state = ok ? GTAVI_PROBE_MOVED : GTAVI_PROBE_SHOWN;
        if (!ok) {
          pb_teardown(pr, 1, GTAVI_PROBE_E_MOVE, frame);
        }
      }
      break;
    default:
      break;  // DONE or a latched failure: nothing more
  }
  return pr->state;
}

#endif  // GTAVI_WITH_HUD_PROBE
