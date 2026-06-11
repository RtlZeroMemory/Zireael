/*
  tests/unit/test_engine_commit_scrollback.c — Scrollback-commit staging + emission.

  Why: engine_commit_scrollback() stages drawlist-rendered rows that the next
  present must emit above the inline region (FIFO, single flush) before the
  live region re-establishes its baseline. These tests pin the byte stream,
  mode/bounds validation, pending caps, and retry-after-failed-present
  semantics.
*/

#include "zr_test.h"

#include "core/zr_config.h"
#include "core/zr_engine.h"

#include "zr/zr_drawlist.h"
#include "zr/zr_version.h"

#include "unit/mock_platform.h"

#include <stdbool.h>
#include <string.h>

enum {
  ZR_TEST_TERM_COLS = 10u,
  ZR_TEST_TERM_ROWS = 4u,
  ZR_TEST_INLINE_ROWS = 3u,
  ZR_TEST_OUT_CAP = 8192u,
};

/* Drawlist v1 wire-format constants used by the local builder. */
enum {
  ZR_TEST_DL_MAGIC = 0x4C44525Au, /* 'ZRDL' little-endian */
  ZR_TEST_DL_HEADER_SIZE = 64u,
  ZR_TEST_DL_DEF_RESOURCE_FIXED_SIZE = 16u, /* cmd header + id + byte_len */
  ZR_TEST_DL_DRAW_TEXT_SIZE = 60u,          /* cmd header + pos/ref fields + v1 style */
};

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

static zr_engine_config_t zr_test_inline_engine_cfg(void) {
  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.plat.screen_mode = ZR_SCREEN_MODE_INLINE;
  cfg.inline_rows = ZR_TEST_INLINE_ROWS;
  cfg.limits.out_max_bytes_per_frame = ZR_TEST_OUT_CAP;
  return cfg;
}

static zr_engine_t* zr_test_create_inline_engine(void) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  const zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  zr_engine_t* e = NULL;
  if (engine_create(&e, &cfg) != ZR_OK) {
    return NULL;
  }
  return e;
}

static zr_result_t zr_test_commit_text(zr_engine_t* e, const char* text, uint32_t rows) {
  uint8_t dl[256];
  const size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, text);
  return engine_commit_scrollback(e, dl, (int)dl_len, rows);
}

static void zr_test_assert_write_eq(zr_test_ctx_t* ctx, const char* expected, size_t expected_len) {
  uint8_t out[ZR_TEST_OUT_CAP];
  const size_t out_len = mock_plat_last_write_copy(out, sizeof(out));
  ZR_ASSERT_EQ_U32((uint32_t)out_len, (uint32_t)expected_len);
  ZR_ASSERT_TRUE(memcmp(out, expected, expected_len) == 0);
}

static bool zr_test_write_contains(const char* needle) {
  uint8_t out[ZR_TEST_OUT_CAP];
  const size_t out_len = mock_plat_last_write_copy(out, sizeof(out));
  const size_t n = strlen(needle);
  if (n == 0u || n > out_len) {
    return false;
  }
  for (size_t i = 0u; i + n <= out_len; i++) {
    if (memcmp(out + i, needle, n) == 0) {
      return true;
    }
  }
  return false;
}

ZR_TEST_UNIT(engine_commit_scrollback_rejected_in_alt_mode) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.limits.out_max_bytes_per_frame = ZR_TEST_OUT_CAP;
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  uint8_t dl[256];
  const size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, "x");
  ZR_ASSERT_TRUE(engine_commit_scrollback(e, dl, (int)dl_len, 1u) == ZR_ERR_UNSUPPORTED);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_commit_scrollback_validates_rows_bounds) {
  zr_engine_t* e = zr_test_create_inline_engine();
  ZR_ASSERT_TRUE(e != NULL);

  ZR_ASSERT_TRUE(zr_test_commit_text(e, "x", 0u) == ZR_ERR_INVALID_ARGUMENT);
  ZR_ASSERT_TRUE(zr_test_commit_text(e, "x", ZR_COMMIT_ROWS_MAX + 1u) == ZR_ERR_INVALID_ARGUMENT);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_commit_scrollback_emits_block_then_rebaselines) {
  zr_engine_t* e = zr_test_create_inline_engine();
  ZR_ASSERT_TRUE(e != NULL);

  uint8_t dl[256];
  size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, "Hi");
  ZR_ASSERT_TRUE(engine_submit_drawlist(e, dl, (int)dl_len) == ZR_OK);
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);

  dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 2u, "done");
  ZR_ASSERT_TRUE(engine_commit_scrollback(e, dl, (int)dl_len, 1u) == ZR_OK);

  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);
  ZR_ASSERT_EQ_U32(mock_plat_write_call_count(), 1u);

  /*
    One flush carrying:
      commit block: CR re-anchor, "done" + tail blanks, baseline EL, CR,
                    fresh-line claim (CR LF)
      live region:  inline baseline (SGR reset + erase below) + full repaint
                    ("Hi" row plus two blank claimed rows)
  */
  static const char expected[] = "\r"
                                 "done      \x1b[K\r"
                                 "\r\n"
                                 "\x1b[0;38;2;0;0;0;48;2;0;0;0m\x1b[J"
                                 "Hi        "
                                 "\r\n          "
                                 "\r\n          ";
  zr_test_assert_write_eq(ctx, expected, sizeof(expected) - 1u);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_commit_scrollback_fifo_order_and_release) {
  zr_engine_t* e = zr_test_create_inline_engine();
  ZR_ASSERT_TRUE(e != NULL);
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);

  ZR_ASSERT_TRUE(zr_test_commit_text(e, "one", 1u) == ZR_OK);
  ZR_ASSERT_TRUE(zr_test_commit_text(e, "two", 1u) == ZR_OK);

  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);
  ZR_ASSERT_TRUE(zr_test_write_contains("one"));
  ZR_ASSERT_TRUE(zr_test_write_contains("two"));

  /* FIFO: "one" must appear before "two". */
  {
    uint8_t out[ZR_TEST_OUT_CAP];
    const size_t out_len = mock_plat_last_write_copy(out, sizeof(out));
    size_t pos_one = 0u;
    size_t pos_two = 0u;
    for (size_t i = 0u; i + 3u <= out_len; i++) {
      if (pos_one == 0u && memcmp(out + i, "one", 3u) == 0) {
        pos_one = i + 1u;
      }
      if (pos_two == 0u && memcmp(out + i, "two", 3u) == 0) {
        pos_two = i + 1u;
      }
    }
    ZR_ASSERT_TRUE(pos_one != 0u && pos_two != 0u && pos_one < pos_two);
  }

  /* Released after the successful present: next present emits no commits. */
  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);
  ZR_ASSERT_TRUE(!zr_test_write_contains("one"));
  ZR_ASSERT_TRUE(!zr_test_write_contains("two"));

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_commit_scrollback_pending_entry_cap) {
  zr_engine_t* e = zr_test_create_inline_engine();
  ZR_ASSERT_TRUE(e != NULL);

  for (uint32_t i = 0u; i < 32u; i++) {
    ZR_ASSERT_TRUE(zr_test_commit_text(e, "x", 1u) == ZR_OK);
  }
  ZR_ASSERT_TRUE(zr_test_commit_text(e, "x", 1u) == ZR_ERR_LIMIT);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_commit_scrollback_pending_rows_cap) {
  zr_engine_t* e = zr_test_create_inline_engine();
  ZR_ASSERT_TRUE(e != NULL);

  for (uint32_t i = 0u; i < 4u; i++) {
    ZR_ASSERT_TRUE(zr_test_commit_text(e, "x", ZR_COMMIT_ROWS_MAX) == ZR_OK);
  }
  ZR_ASSERT_TRUE(zr_test_commit_text(e, "x", 1u) == ZR_ERR_LIMIT);

  engine_destroy(e);
}

ZR_TEST_UNIT(engine_commit_scrollback_survives_failed_present) {
  mock_plat_reset();
  mock_plat_set_size(ZR_TEST_TERM_COLS, ZR_TEST_TERM_ROWS);

  zr_engine_config_t cfg = zr_test_inline_engine_cfg();
  cfg.limits.out_max_bytes_per_frame = 8u; /* too small for any present */
  zr_engine_t* e = NULL;
  ZR_ASSERT_TRUE(engine_create(&e, &cfg) == ZR_OK);

  uint8_t dl[256];
  const size_t dl_len = zr_test_make_text_drawlist(dl, sizeof(dl), 0, 0, 1u, "done");
  ZR_ASSERT_TRUE(engine_commit_scrollback(e, dl, (int)dl_len, 1u) == ZR_OK);

  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_ERR_LIMIT);
  ZR_ASSERT_EQ_U32(mock_plat_write_call_count(), 0u);

  /* Raise the output budget at runtime; the staged block must still emit. */
  zr_engine_runtime_config_t rt;
  memset(&rt, 0, sizeof(rt));
  rt.limits = cfg.limits;
  rt.limits.out_max_bytes_per_frame = ZR_TEST_OUT_CAP;
  rt.plat = cfg.plat;
  rt.tab_width = cfg.tab_width;
  rt.width_policy = cfg.width_policy;
  rt.target_fps = cfg.target_fps;
  rt.enable_scroll_optimizations = cfg.enable_scroll_optimizations;
  rt.inline_rows = cfg.inline_rows;
  ZR_ASSERT_TRUE(engine_set_config(e, &rt) == ZR_OK);

  mock_plat_clear_writes();
  ZR_ASSERT_TRUE(engine_present(e) == ZR_OK);
  ZR_ASSERT_EQ_U32(mock_plat_write_call_count(), 1u);
  ZR_ASSERT_TRUE(zr_test_write_contains("done"));

  engine_destroy(e);
}
