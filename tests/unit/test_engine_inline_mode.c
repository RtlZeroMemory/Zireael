/*
  tests/unit/test_engine_inline_mode.c — Inline screen mode engine behavior.

  Why: Inline mode renders on the primary screen with relative cursor motion.
  These tests pin the wrapper-visible contract: clamped viewport reporting,
  scrollback-safe present bytes (no alt screen, no 2J, no CUP), LF row claims,
  runtime viewport changes, capability suppression, and the destroy farewell.
*/

#include "zr_test.h"

#include "core/zr_config.h"
#include "core/zr_engine.h"
#include "core/zr_event.h"

#include "zr/zr_drawlist.h"
#include "zr/zr_version.h"

#include "unit/mock_platform.h"

#include "util/zr_bytes.h"

#include <stdbool.h>
#include <string.h>

enum {
  ZR_TEST_TERM_COLS = 10u,
  ZR_TEST_TERM_ROWS = 4u,
  ZR_TEST_INLINE_ROWS = 3u,
  ZR_TEST_OUT_CAP = 4096u,
};

/* Drawlist v1 wire-format constants used by the local builder. */
enum {
  ZR_TEST_DL_MAGIC = 0x4C44525Au, /* 'ZRDL' little-endian */
  ZR_TEST_DL_HEADER_SIZE = 64u,
  ZR_TEST_DL_DEF_RESOURCE_FIXED_SIZE = 16u, /* cmd header + id + byte_len */
  ZR_TEST_DL_DRAW_TEXT_SIZE = 60u,          /* cmd header + pos/ref fields + v1 style */
};

static zr_engine_config_t zr_test_inline_engine_cfg(void) {
  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.plat.screen_mode = ZR_SCREEN_MODE_INLINE;
  cfg.inline_rows = ZR_TEST_INLINE_ROWS;
  cfg.limits.out_max_bytes_per_frame = ZR_TEST_OUT_CAP;
  return cfg;
}

static zr_engine_runtime_config_t zr_test_runtime_cfg_from_create(const zr_engine_config_t* cfg) {
  zr_engine_runtime_config_t rt;
  memset(&rt, 0, sizeof(rt));
  rt.limits = cfg->limits;
  rt.plat = cfg->plat;
  rt.tab_width = cfg->tab_width;
  rt.width_policy = cfg->width_policy;
  rt.target_fps = cfg->target_fps;
  rt.enable_scroll_optimizations = cfg->enable_scroll_optimizations;
  rt.enable_debug_overlay = cfg->enable_debug_overlay;
  rt.enable_replay_recording = cfg->enable_replay_recording;
  rt.wait_for_output_drain = cfg->wait_for_output_drain;
  rt.cap_force_flags = cfg->cap_force_flags;
  rt.cap_suppress_flags = cfg->cap_suppress_flags;
  rt.inline_rows = cfg->inline_rows;
  return rt;
}

/* Scan a packed event batch for the last ZR_EV_RESIZE record. */
static bool zr_test_last_resize(const uint8_t* bytes, size_t len, uint32_t* out_cols, uint32_t* out_rows) {
  /* Resize payload prefix decoded below: cols + rows (two u32 fields). */
  const size_t resize_min_size = sizeof(zr_ev_record_header_t) + 8u;

  if (!bytes || !out_cols || !out_rows) {
    return false;
  }
  if (len < sizeof(zr_evbatch_header_t) || zr_load_u32le(bytes) != ZR_EV_MAGIC) {
    return false;
  }

  const uint32_t event_count = zr_load_u32le(bytes + 12u);
  size_t off = sizeof(zr_evbatch_header_t);
  bool found = false;
  for (uint32_t i = 0u; i < event_count; i++) {
    if (off + sizeof(zr_ev_record_header_t) > len) {
      return found;
    }
    const uint32_t rec_type = zr_load_u32le(bytes + off);
    const uint32_t rec_size = zr_load_u32le(bytes + off + 4u);
    /* Decode only when the full payload prefix is inside this record. */
    if (rec_type == (uint32_t)ZR_EV_RESIZE && (size_t)rec_size >= resize_min_size && off + (size_t)rec_size <= len) {
      *out_cols = zr_load_u32le(bytes + off + sizeof(zr_ev_record_header_t));
      *out_rows = zr_load_u32le(bytes + off + sizeof(zr_ev_record_header_t) + 4u);
      found = true;
    }
    if (rec_size < (uint32_t)sizeof(zr_ev_record_header_t)) {
      return found;
    }
    off += rec_size;
  }
  return found;
}

/* --- Minimal v1 drawlist builder (DEF_STRING + DRAW_TEXT) --- */

typedef struct zr_test_dl_t {
  uint8_t* out;
  size_t at;
  uint32_t cmd_count;
} zr_test_dl_t;

static void zr_test_w16(uint8_t* p, size_t* at, uint16_t v) {
  p[(*at)++] = (uint8_t)(v & 0xFFu);
  p[(*at)++] = (uint8_t)((v >> 8u) & 0xFFu);
}

static void zr_test_w32(uint8_t* p, size_t* at, uint32_t v) {
  p[(*at)++] = (uint8_t)(v & 0xFFu);
  p[(*at)++] = (uint8_t)((v >> 8u) & 0xFFu);
  p[(*at)++] = (uint8_t)((v >> 16u) & 0xFFu);
  p[(*at)++] = (uint8_t)((v >> 24u) & 0xFFu);
}

static void zr_test_dl_begin(zr_test_dl_t* b, uint8_t* out, size_t out_cap) {
  memset(out, 0, out_cap);
  b->out = out;
  b->at = ZR_TEST_DL_HEADER_SIZE;
  b->cmd_count = 0u;
}

static void zr_test_dl_cmd_header(zr_test_dl_t* b, uint16_t opcode, uint32_t size) {
  zr_test_w16(b->out, &b->at, opcode);
  zr_test_w16(b->out, &b->at, 0u);
  zr_test_w32(b->out, &b->at, size);
  b->cmd_count += 1u;
}

static void zr_test_dl_def_string(zr_test_dl_t* b, uint32_t id, const char* s) {
  const uint32_t len = (uint32_t)strlen(s);
  const uint32_t padded = (len + 3u) & ~3u;
  zr_test_dl_cmd_header(b, ZR_DL_OP_DEF_STRING, ZR_TEST_DL_DEF_RESOURCE_FIXED_SIZE + padded);
  zr_test_w32(b->out, &b->at, id);
  zr_test_w32(b->out, &b->at, len);
  memcpy(b->out + b->at, s, len);
  b->at += len;
  for (uint32_t i = len; i < padded; i++) {
    b->out[b->at++] = 0u;
  }
}

static void zr_test_dl_draw_text(zr_test_dl_t* b, int32_t x, int32_t y, uint32_t string_id, uint32_t byte_len) {
  zr_test_dl_cmd_header(b, ZR_DL_OP_DRAW_TEXT, ZR_TEST_DL_DRAW_TEXT_SIZE);
  zr_test_w32(b->out, &b->at, (uint32_t)x);
  zr_test_w32(b->out, &b->at, (uint32_t)y);
  zr_test_w32(b->out, &b->at, string_id);
  zr_test_w32(b->out, &b->at, 0u);       /* byte_off */
  zr_test_w32(b->out, &b->at, byte_len); /* byte_len */
  for (uint32_t i = 0u; i < 8u; i++) {
    zr_test_w32(b->out, &b->at, 0u); /* baseline style + v1 ext + reserved */
  }
}

static size_t zr_test_dl_finish(zr_test_dl_t* b) {
  size_t h = 0u;
  zr_test_w32(b->out, &h, ZR_TEST_DL_MAGIC);
  zr_test_w32(b->out, &h, ZR_DRAWLIST_VERSION_V1);
  zr_test_w32(b->out, &h, ZR_TEST_DL_HEADER_SIZE);
  zr_test_w32(b->out, &h, (uint32_t)b->at);
  zr_test_w32(b->out, &h, ZR_TEST_DL_HEADER_SIZE);
  zr_test_w32(b->out, &h, (uint32_t)(b->at - ZR_TEST_DL_HEADER_SIZE));
  zr_test_w32(b->out, &h, b->cmd_count);
  return b->at;
}

static size_t zr_test_make_text_drawlist(uint8_t* out, size_t out_cap, int32_t x, int32_t y, uint32_t string_id,
                                         const char* s) {
  zr_test_dl_t b;
  zr_test_dl_begin(&b, out, out_cap);
  zr_test_dl_def_string(&b, string_id, s);
  zr_test_dl_draw_text(&b, x, y, string_id, (uint32_t)strlen(s));
  return zr_test_dl_finish(&b);
}

static void zr_test_assert_write_eq(zr_test_ctx_t* ctx, const char* expected, size_t expected_len) {
  uint8_t out[ZR_TEST_OUT_CAP];
  const size_t out_len = mock_plat_last_write_copy(out, sizeof(out));
  ZR_ASSERT_EQ_U32((uint32_t)out_len, (uint32_t)expected_len);
  ZR_ASSERT_TRUE(memcmp(out, expected, expected_len) == 0);
}

ZR_TEST_UNIT(engine_inline_initial_resize_reports_clamped_viewport) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  /* Request more rows than the terminal has: viewport must clamp. */
  zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  cfg.inline_rows = 10u;

  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  uint8_t out[256] = {0};
  const int n = engine_poll_events(e, 0, out, (int)sizeof(out));
  ZR_ASSERT_TRUE(n > 0);

  uint32_t cols = 0u;
  uint32_t rows = 0u;
  ZR_ASSERT_TRUE(zr_test_last_resize(out, (size_t)n, &cols, &rows));
  ZR_ASSERT_EQ_U32(cols, ZR_TEST_TERM_COLS);
  ZR_ASSERT_EQ_U32(rows, ZR_TEST_TERM_ROWS);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_inline_first_present_establishes_scrollback_safe_baseline) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  uint8_t dl[256];
  const size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, "Hi");
  ZR_ASSERT_TRUE(engine_submit_drawlist(e, dl, (int)dl_len) == ZR_OK);

  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);
  ZR_ASSERT_EQ_U32(mock_plat_write_call_count(), 1u);

  /* CR re-anchor + baseline SGR + erase-below + sparse paint; never 2J/CUP. */
  static const char expected[] = "\r\x1b[0;38;2;0;0;0;48;2;0;0;0m\x1b[JHi";
  zr_test_assert_write_eq(ctx, expected, sizeof(expected) - 1u);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_inline_claims_rows_with_lf_and_relative_motion) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  uint8_t dl[256];
  size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, "Hi");
  ZR_ASSERT_TRUE(engine_submit_drawlist(e, dl, (int)dl_len) == ZR_OK);
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);

  /* Frame 2 paints the viewport's bottom row: claimed via CR + LF + LF. */
  dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 2, 2u, "Lo");
  ZR_ASSERT_TRUE(engine_submit_drawlist(e, dl, (int)dl_len) == ZR_OK);

  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);

  static const char expected[] = "\r\n\nLo";
  zr_test_assert_write_eq(ctx, expected, sizeof(expected) - 1u);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_inline_suppresses_absolute_row_capabilities) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  zr_terminal_caps_t caps;
  memset(&caps, 0, sizeof(caps));
  ZR_ASSERT_TRUE(engine_get_caps(e, &caps) == ZR_OK);

  /* The mock backend reports scroll-region support; inline must mask it. */
  ZR_ASSERT_EQ_U32((uint32_t)caps.supports_scroll_region, 0u);
  ZR_ASSERT_EQ_U32(caps.cap_flags & (ZR_TERM_CAP_SCROLL_REGION | ZR_TERM_CAP_SIXEL | ZR_TERM_CAP_KITTY_GRAPHICS |
                                     ZR_TERM_CAP_ITERM2_IMAGES),
                   0u);
  engine_destroy(e);

  /* Same backend in ALT mode keeps the capability. */
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);
  zr_engine_config_t alt_cfg = zr_engine_config_default();
  alt_cfg.limits.out_max_bytes_per_frame = ZR_TEST_OUT_CAP;
  zr_engine_t* e_alt = NULL;
  ZR_ASSERT_TRUE(engine_create(&e_alt, &alt_cfg) == ZR_OK);
  ZR_ASSERT_TRUE(engine_get_caps(e_alt, &caps) == ZR_OK);
  ZR_ASSERT_EQ_U32((uint32_t)caps.supports_scroll_region, 1u);
  engine_destroy(e_alt);
}

ZR_TEST_UNIT(engine_inline_runtime_viewport_change_resizes_and_rebaselines) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  uint8_t dl[256];
  const size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, "Hi");
  ZR_ASSERT_TRUE(engine_submit_drawlist(e, dl, (int)dl_len) == ZR_OK);
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);

  zr_engine_runtime_config_t rt = zr_test_runtime_cfg_from_create(&cfg);
  rt.inline_rows = 2u;
  ZR_ASSERT_TRUE(engine_set_config(e, &rt) == ZR_OK);

  uint8_t out[256] = {0};
  const int n = engine_poll_events(e, 0, out, (int)sizeof(out));
  ZR_ASSERT_TRUE(n > 0);
  uint32_t cols = 0u;
  uint32_t rows = 0u;
  ZR_ASSERT_TRUE(zr_test_last_resize(out, (size_t)n, &cols, &rows));
  ZR_ASSERT_EQ_U32(cols, ZR_TEST_TERM_COLS);
  ZR_ASSERT_EQ_U32(rows, 2u);

  /* The resize dropped screen validity: the next present re-baselines. */
  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);
  static const char expected[] = "\r\x1b[0;38;2;0;0;0;48;2;0;0;0m\x1b[J";
  zr_test_assert_write_eq(ctx, expected, sizeof(expected) - 1u);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_inline_screen_mode_is_create_time_only) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  zr_engine_runtime_config_t rt = zr_test_runtime_cfg_from_create(&cfg);
  rt.plat.screen_mode = ZR_SCREEN_MODE_ALT;
  rt.inline_rows = 0u;
  ZR_ASSERT_TRUE(engine_set_config(e, &rt) == ZR_ERR_UNSUPPORTED);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_inline_destroy_parks_cursor_below_region) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);

  mock_plat_clear_writes();
  engine_destroy(e);

  /* One claimed row, cursor on it: farewell is CR + LF onto a fresh line. */
  uint8_t out[64];
  const size_t out_len = mock_plat_last_write_copy(out, sizeof(out));
  ZR_ASSERT_EQ_U32((uint32_t)out_len, 2u);
  ZR_ASSERT_TRUE(out[0] == (uint8_t)'\r' && out[1] == (uint8_t)'\n');
}
