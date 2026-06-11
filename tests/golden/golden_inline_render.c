/*
  tests/golden/golden_inline_render.c — Golden tests for inline-mode emission.

  Why: Inline mode positions with relative motion (CR/CUU/CUD/CHA/LF) and a
  scrollback-safe baseline (CSI J). These fixtures pin the exact byte streams
  so emission stays deterministic across refactors.
*/

#include "zr_test.h"

#include "golden/zr_golden.h"

#include "core/zr_diff.h"
#include "core/zr_framebuffer.h"
#include "platform/zr_platform.h"

#include "unit/zr_vt_model.h"

#include <string.h>

static zr_style_t zr_style_default(void) {
  zr_style_t s;
  s.fg_rgb = 0u;
  s.bg_rgb = 0u;
  s.attrs = 0u;
  s.reserved = 0u;
  s.underline_rgb = 0u;
  s.link_ref = 0u;
  return s;
}

/*
  Inline-mode initial state helpers.

  Why: Unlike ALT fixtures (zr_term_default with VALID_ALL), inline scenarios
  pin specific validity/claim combinations: first frame (nothing claimed),
  steady state, and post-resize desync.
*/
static zr_term_state_t zr_term_inline(uint8_t flags, uint32_t cursor_x, uint32_t cursor_y, uint32_t claimed) {
  zr_term_state_t t;
  memset(&t, 0, sizeof(t));
  t.screen_mode = ZR_SCREEN_MODE_INLINE;
  t.flags = flags;
  t.cursor_x = cursor_x;
  t.cursor_y = cursor_y;
  t.inline_rows_claimed = claimed;
  t.style = zr_style_default();
  return t;
}

static plat_caps_t zr_caps_rgb_all_attrs(void) {
  plat_caps_t c;
  memset(&c, 0, sizeof(c));
  c.color_mode = PLAT_COLOR_MODE_RGB;
  c.sgr_attrs_supported = 0xFFFFFFFFu;
  return c;
}

static void zr_fb_set_ascii(zr_fb_t* fb, uint32_t x, uint32_t y, uint8_t ch, zr_style_t style) {
  zr_cell_t* c = zr_fb_cell(fb, x, y);
  if (!c) {
    return;
  }
  memset(c->glyph, 0, sizeof(c->glyph));
  c->glyph[0] = ch;
  c->glyph_len = 1u;
  c->width = 1u;
  c->style = style;
}

static void zr_assert_inline_vt_model_applies(zr_test_ctx_t* ctx, const zr_fb_t* prev, const zr_fb_t* next,
                                              const zr_term_state_t* initial_ts, const uint8_t* out, size_t out_len,
                                              const zr_term_state_t* final_ts) {
  zr_vt_model_t m;
  ZR_ASSERT_TRUE(zr_vt_model_init(&m, next->cols, next->rows) == ZR_OK);
  ZR_ASSERT_TRUE(zr_vt_model_reset(&m, prev, initial_ts) == ZR_OK);
  ZR_ASSERT_TRUE(zr_vt_model_apply(&m, out, out_len) == ZR_OK);

  const zr_term_state_t* model_ts = zr_vt_model_term_state(&m);
  ZR_ASSERT_TRUE(model_ts != NULL);
  ZR_ASSERT_EQ_U32(model_ts->cursor_x, final_ts->cursor_x);
  ZR_ASSERT_EQ_U32(model_ts->cursor_y, final_ts->cursor_y);
  ZR_ASSERT_EQ_U32(model_ts->flags, final_ts->flags);

  const zr_fb_t* screen = zr_vt_model_screen(&m);
  ZR_ASSERT_TRUE(screen != NULL);
  for (uint32_t y = 0u; y < next->rows; y++) {
    for (uint32_t x = 0u; x < next->cols; x++) {
      const zr_cell_t* a = zr_fb_cell_const(screen, x, y);
      const zr_cell_t* b = zr_fb_cell_const(next, x, y);
      ZR_ASSERT_TRUE(a != NULL && b != NULL);
      ZR_ASSERT_EQ_U32((uint32_t)a->glyph_len, (uint32_t)b->glyph_len);
      ZR_ASSERT_TRUE(a->glyph_len == 0u || memcmp(a->glyph, b->glyph, (size_t)a->glyph_len) == 0);
    }
  }
  zr_vt_model_release(&m);
}

/*
 * Test: inline_001_first_frame
 *
 * Scenario: First inline present onto an untrusted primary screen.
 *           Baseline = CR + baseline SGR + erase-below (CSI J), then sparse
 *           paint; the bottom row is claimed with CR + LF + LF (no CUP).
 *
 * Arrange: 6x3 viewport, prev=blank, next="Hi" row 0 + "Lo" row 2,
 *          nothing claimed, cursor/style/screen invalid.
 */
ZR_TEST_GOLDEN(inline_001_first_frame) {
  zr_fb_t prev;
  zr_fb_t next;
  ZR_ASSERT_TRUE(zr_fb_init(&prev, 6u, 3u) == ZR_OK);
  ZR_ASSERT_TRUE(zr_fb_init(&next, 6u, 3u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&prev, &s) == ZR_OK);
  ZR_ASSERT_TRUE(zr_fb_clear(&next, &s) == ZR_OK);
  zr_fb_set_ascii(&next, 0u, 0u, (uint8_t)'H', s);
  zr_fb_set_ascii(&next, 1u, 0u, (uint8_t)'i', s);
  zr_fb_set_ascii(&next, 0u, 2u, (uint8_t)'L', s);
  zr_fb_set_ascii(&next, 1u, 2u, (uint8_t)'o', s);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  const zr_term_state_t initial = zr_term_inline(ZR_TERM_STATE_CURSOR_VIS_VALID, 0u, 0u, 0u);
  zr_limits_t lim = zr_limits_default();
  lim.diff_max_damage_rects = 64u;
  zr_damage_rect_t damage[64];

  uint8_t out[128];
  size_t out_len = 0u;
  zr_term_state_t final_state;
  zr_diff_stats_t stats;
  const zr_result_t rc = zr_diff_render(&prev, &next, &caps, &initial, NULL, &lim, damage, 64u, 0u, out, sizeof(out),
                                        &out_len, &final_state, &stats);
  ZR_ASSERT_TRUE(rc == ZR_OK);

  ZR_ASSERT_TRUE(zr_golden_compare_fixture("inline_001_first_frame", out, out_len) == 0);
  ZR_ASSERT_EQ_U32(final_state.inline_rows_claimed, 3u);
  zr_assert_inline_vt_model_applies(ctx, &prev, &next, &initial, out, out_len, &final_state);

  zr_fb_release(&prev);
  zr_fb_release(&next);
}

/*
 * Test: inline_002_partial_repaint
 *
 * Scenario: Steady-state single-cell update one row above the cursor.
 *           Expected bytes are exactly CUU + glyph: no CUP, no column move
 *           (target column equals the tracked column).
 */
ZR_TEST_GOLDEN(inline_002_partial_repaint) {
  zr_fb_t prev;
  zr_fb_t next;
  ZR_ASSERT_TRUE(zr_fb_init(&prev, 6u, 3u) == ZR_OK);
  ZR_ASSERT_TRUE(zr_fb_init(&next, 6u, 3u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&prev, &s) == ZR_OK);
  ZR_ASSERT_TRUE(zr_fb_clear(&next, &s) == ZR_OK);
  zr_fb_set_ascii(&prev, 0u, 0u, (uint8_t)'H', s);
  zr_fb_set_ascii(&prev, 1u, 0u, (uint8_t)'i', s);
  zr_fb_set_ascii(&next, 0u, 0u, (uint8_t)'H', s);
  zr_fb_set_ascii(&next, 1u, 0u, (uint8_t)'i', s);
  zr_fb_set_ascii(&next, 2u, 1u, (uint8_t)'X', s);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  const uint8_t steady_flags = (uint8_t)(ZR_TERM_STATE_CURSOR_VIS_VALID | ZR_TERM_STATE_CURSOR_POS_VALID |
                                         ZR_TERM_STATE_STYLE_VALID | ZR_TERM_STATE_SCREEN_VALID);
  const zr_term_state_t initial = zr_term_inline(steady_flags, 2u, 2u, 3u);
  zr_limits_t lim = zr_limits_default();
  lim.diff_max_damage_rects = 64u;
  zr_damage_rect_t damage[64];

  uint8_t out[64];
  size_t out_len = 0u;
  zr_term_state_t final_state;
  zr_diff_stats_t stats;
  const zr_result_t rc = zr_diff_render(&prev, &next, &caps, &initial, NULL, &lim, damage, 64u, 0u, out, sizeof(out),
                                        &out_len, &final_state, &stats);
  ZR_ASSERT_TRUE(rc == ZR_OK);

  ZR_ASSERT_TRUE(zr_golden_compare_fixture("inline_002_partial_repaint", out, out_len) == 0);
  zr_assert_inline_vt_model_applies(ctx, &prev, &next, &initial, out, out_len, &final_state);

  zr_fb_release(&prev);
  zr_fb_release(&next);
}

/*
 * Test: inline_003_rebaseline_after_desync
 *
 * Scenario: Screen validity lost (e.g. terminal resize) with rows already
 *           claimed. Baseline re-anchors with CR + CUU to the region top,
 *           erases below, resets the claim, and full-redraws because prev
 *           was not blank.
 */
ZR_TEST_GOLDEN(inline_003_rebaseline_after_desync) {
  zr_fb_t prev;
  zr_fb_t next;
  ZR_ASSERT_TRUE(zr_fb_init(&prev, 6u, 3u) == ZR_OK);
  ZR_ASSERT_TRUE(zr_fb_init(&next, 6u, 3u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&prev, &s) == ZR_OK);
  ZR_ASSERT_TRUE(zr_fb_clear(&next, &s) == ZR_OK);
  zr_fb_set_ascii(&prev, 0u, 0u, (uint8_t)'A', s);
  zr_fb_set_ascii(&next, 0u, 1u, (uint8_t)'B', s);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  /* Cursor row 1 was tracked before desync; position/style no longer valid. */
  const zr_term_state_t initial = zr_term_inline(ZR_TERM_STATE_CURSOR_VIS_VALID, 3u, 1u, 2u);
  zr_limits_t lim = zr_limits_default();
  lim.diff_max_damage_rects = 64u;
  zr_damage_rect_t damage[64];

  uint8_t out[128];
  size_t out_len = 0u;
  zr_term_state_t final_state;
  zr_diff_stats_t stats;
  const zr_result_t rc = zr_diff_render(&prev, &next, &caps, &initial, NULL, &lim, damage, 64u, 0u, out, sizeof(out),
                                        &out_len, &final_state, &stats);
  ZR_ASSERT_TRUE(rc == ZR_OK);

  ZR_ASSERT_TRUE(zr_golden_compare_fixture("inline_003_rebaseline_after_desync", out, out_len) == 0);
  ZR_ASSERT_EQ_U32(final_state.inline_rows_claimed, 3u);
  zr_assert_inline_vt_model_applies(ctx, &prev, &next, &initial, out, out_len, &final_state);

  zr_fb_release(&prev);
  zr_fb_release(&next);
}
