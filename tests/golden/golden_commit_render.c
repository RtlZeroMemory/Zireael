/*
  tests/golden/golden_commit_render.c — Golden tests for scrollback-commit bytes.

  Why: zr_diff_render_commit() emits committed rows with relative motion and
  LF claims, then re-anchors the region below the block. These fixtures pin
  the exact byte streams and the re-anchored terminal state.
*/

#include "zr_test.h"

#include "golden/zr_golden.h"

#include "core/zr_diff.h"
#include "core/zr_framebuffer.h"
#include "platform/zr_platform.h"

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

/*
 * Test: commit_001_single_row
 *
 * Scenario: One committed row from a steady 3-row region with the cursor at
 *           (2,2). Expect CUU+CR re-anchor, the row with tail EL, and the
 *           fresh-line claim; final state rebased to one claimed row with
 *           SCREEN_VALID cleared.
 */
ZR_TEST_GOLDEN(commit_001_single_row) {
  zr_fb_t content;
  ZR_ASSERT_TRUE(zr_fb_init(&content, 6u, 1u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&content, &s) == ZR_OK);
  zr_fb_set_ascii(&content, 0u, 0u, (uint8_t)'L', s);
  zr_fb_set_ascii(&content, 1u, 0u, (uint8_t)'o', s);
  zr_fb_set_ascii(&content, 2u, 0u, (uint8_t)'g', s);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  const uint8_t steady_flags = (uint8_t)(ZR_TERM_STATE_CURSOR_VIS_VALID | ZR_TERM_STATE_CURSOR_POS_VALID |
                                         ZR_TERM_STATE_STYLE_VALID | ZR_TERM_STATE_SCREEN_VALID);
  const zr_term_state_t initial = zr_term_inline(steady_flags, 2u, 2u, 3u);

  uint8_t out[128];
  size_t out_len = 0u;
  zr_term_state_t final_state;
  const zr_result_t rc = zr_diff_render_commit(&content, &caps, &initial, 6u, out, sizeof(out), &out_len, &final_state);
  ZR_ASSERT_TRUE(rc == ZR_OK);

  ZR_ASSERT_TRUE(zr_golden_compare_fixture("commit_001_single_row", out, out_len) == 0);
  ZR_ASSERT_EQ_U32(final_state.cursor_x, 0u);
  ZR_ASSERT_EQ_U32(final_state.cursor_y, 0u);
  ZR_ASSERT_EQ_U32(final_state.inline_rows_claimed, 1u);
  ZR_ASSERT_EQ_U32((uint32_t)(final_state.flags & ZR_TERM_STATE_SCREEN_VALID), 0u);
  ZR_ASSERT_EQ_U32((uint32_t)(final_state.flags & ZR_TERM_STATE_CURSOR_POS_VALID),
                   (uint32_t)ZR_TERM_STATE_CURSOR_POS_VALID);

  zr_fb_release(&content);
}

/*
 * Test: commit_002_two_rows_styled
 *
 * Scenario: Two committed rows, the second starting with a styled (red) cell.
 *           Expect per-row tail EL + CR, an LF claim between rows, SGR
 *           transitions into and out of the styled cell, and the final
 *           fresh-line claim.
 */
ZR_TEST_GOLDEN(commit_002_two_rows_styled) {
  zr_fb_t content;
  ZR_ASSERT_TRUE(zr_fb_init(&content, 6u, 2u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&content, &s) == ZR_OK);
  zr_fb_set_ascii(&content, 0u, 0u, (uint8_t)'A', s);
  zr_style_t red = s;
  red.fg_rgb = 0x00FF0000u;
  zr_fb_set_ascii(&content, 0u, 1u, (uint8_t)'B', red);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  const uint8_t steady_flags = (uint8_t)(ZR_TERM_STATE_CURSOR_VIS_VALID | ZR_TERM_STATE_CURSOR_POS_VALID |
                                         ZR_TERM_STATE_STYLE_VALID | ZR_TERM_STATE_SCREEN_VALID);
  const zr_term_state_t initial = zr_term_inline(steady_flags, 0u, 0u, 1u);

  uint8_t out[192];
  size_t out_len = 0u;
  zr_term_state_t final_state;
  const zr_result_t rc = zr_diff_render_commit(&content, &caps, &initial, 6u, out, sizeof(out), &out_len, &final_state);
  ZR_ASSERT_TRUE(rc == ZR_OK);

  ZR_ASSERT_TRUE(zr_golden_compare_fixture("commit_002_two_rows_styled", out, out_len) == 0);
  ZR_ASSERT_EQ_U32(final_state.inline_rows_claimed, 1u);

  zr_fb_release(&content);
}

static void zr_fb_set_wide(zr_fb_t* fb, uint32_t x, uint32_t y, const uint8_t glyph[3], zr_style_t style) {
  zr_cell_t* lead = zr_fb_cell(fb, x, y);
  zr_cell_t* cont = zr_fb_cell(fb, x + 1u, y);
  if (!lead || !cont) {
    return;
  }
  memset(lead->glyph, 0, sizeof(lead->glyph));
  memcpy(lead->glyph, glyph, 3u);
  lead->glyph_len = 3u;
  lead->width = 2u;
  lead->style = style;
  memset(cont->glyph, 0, sizeof(cont->glyph));
  cont->glyph_len = 0u;
  cont->width = 0u;
  cont->style = style;
}

/*
 * Test: commit_004_wide_glyph_reanchors_tail
 *
 * Scenario: A committed row ending on a width-2 CJK glyph invalidates the
 *           tracked cursor (drift guard). The row close must re-anchor to the
 *           painted edge with absolute-column CHA before erasing the tail,
 *           so drifting terminals cannot leave or eat tail content.
 */
ZR_TEST_GOLDEN(commit_004_wide_glyph_reanchors_tail) {
  zr_fb_t content;
  ZR_ASSERT_TRUE(zr_fb_init(&content, 4u, 1u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&content, &s) == ZR_OK);
  zr_fb_set_ascii(&content, 0u, 0u, (uint8_t)'a', s);
  zr_fb_set_ascii(&content, 1u, 0u, (uint8_t)'b', s);
  static const uint8_t kCjk[3] = {0xE4u, 0xBDu, 0xA0u}; /* U+4F60 (width 2) */
  zr_fb_set_wide(&content, 2u, 0u, kCjk, s);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  const uint8_t steady_flags = (uint8_t)(ZR_TERM_STATE_CURSOR_VIS_VALID | ZR_TERM_STATE_CURSOR_POS_VALID |
                                         ZR_TERM_STATE_STYLE_VALID | ZR_TERM_STATE_SCREEN_VALID);
  const zr_term_state_t initial = zr_term_inline(steady_flags, 0u, 0u, 1u);

  uint8_t out[128];
  size_t out_len = 0u;
  zr_term_state_t final_state;
  const zr_result_t rc = zr_diff_render_commit(&content, &caps, &initial, 4u, out, sizeof(out), &out_len, &final_state);
  ZR_ASSERT_TRUE(rc == ZR_OK);

  ZR_ASSERT_TRUE(zr_golden_compare_fixture("commit_004_wide_glyph_reanchors_tail", out, out_len) == 0);

  zr_fb_release(&content);
}

/*
 * Test: commit_003_rejects_alt_mode
 *
 * Scenario: The pure emitter must refuse ALT-mode terminal states.
 */
ZR_TEST_GOLDEN(commit_003_rejects_alt_mode) {
  zr_fb_t content;
  ZR_ASSERT_TRUE(zr_fb_init(&content, 2u, 1u) == ZR_OK);
  const zr_style_t s = zr_style_default();
  ZR_ASSERT_TRUE(zr_fb_clear(&content, &s) == ZR_OK);

  const plat_caps_t caps = zr_caps_rgb_all_attrs();
  zr_term_state_t initial = zr_term_inline(ZR_TERM_STATE_VALID_ALL, 0u, 0u, 1u);
  initial.screen_mode = ZR_SCREEN_MODE_ALT;

  uint8_t out[64];
  size_t out_len = 1u;
  zr_term_state_t final_state;
  const zr_result_t rc = zr_diff_render_commit(&content, &caps, &initial, 2u, out, sizeof(out), &out_len, &final_state);
  ZR_ASSERT_TRUE(rc == ZR_ERR_UNSUPPORTED);
  ZR_ASSERT_EQ_U32((uint32_t)out_len, 0u);

  zr_fb_release(&content);
}
