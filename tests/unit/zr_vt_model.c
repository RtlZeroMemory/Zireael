/*
  tests/unit/zr_vt_model.c — Minimal VT/ANSI output model for renderer tests.

  Why: Applying renderer-emitted bytes in a tiny model lets tests catch state
  drift bugs (cursor/style mismatches, incomplete clears) without depending on
  a real terminal or timing.
*/

#include "unit/zr_vt_model.h"

#include "unicode/zr_grapheme.h"
#include "unicode/zr_width.h"

#include <stdbool.h>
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

static bool zr_vt_model_cursor_pos_is_valid(const zr_vt_model_t* m) {
  return m && ((m->ts.flags & ZR_TERM_STATE_CURSOR_POS_VALID) != 0u);
}

static void zr_vt_model_home_cursor(zr_vt_model_t* m) {
  if (!m) {
    return;
  }
  m->ts.cursor_x = 0u;
  m->ts.cursor_y = 0u;
  m->ts.flags |= ZR_TERM_STATE_CURSOR_POS_VALID;
}

static void zr_vt_model_set_scroll_region(zr_vt_model_t* m, uint32_t top, uint32_t bottom) {
  if (!m || m->rows == 0u) {
    return;
  }
  if (top >= m->rows) {
    top = m->rows - 1u;
  }
  if (bottom >= m->rows) {
    bottom = m->rows - 1u;
  }
  if (bottom < top) {
    top = 0u;
    bottom = m->rows - 1u;
  }
  m->scroll_top = top;
  m->scroll_bottom = bottom;

  /* xterm/VT behavior: DECSTBM homes cursor. */
  zr_vt_model_home_cursor(m);
}

static void zr_vt_model_reset_scroll_region(zr_vt_model_t* m) {
  if (!m || m->rows == 0u) {
    return;
  }
  zr_vt_model_set_scroll_region(m, 0u, m->rows - 1u);
}

static zr_result_t zr_vt_model_fill_rows(zr_vt_model_t* m, uint32_t y0, uint32_t y1_incl, zr_style_t style) {
  if (!m) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (m->cols == 0u || m->rows == 0u) {
    return ZR_OK;
  }
  if (y0 > y1_incl || y0 >= m->rows) {
    return ZR_OK;
  }
  if (y1_incl >= m->rows) {
    y1_incl = m->rows - 1u;
  }

  zr_rect_t r;
  r.x = 0;
  r.y = (int32_t)y0;
  r.w = (int32_t)m->cols;
  r.h = (int32_t)(y1_incl - y0 + 1u);
  return zr_fb_fill_rect(&m->painter, r, &style);
}

/*
  LF semantics: scroll up at the bottom margin, move down otherwise.

  Why: Inline-mode output claims viewport rows with LF and relies on the
  bottom-of-screen scroll to shift the whole region as one unit.
*/
static zr_result_t zr_vt_model_line_feed(zr_vt_model_t* m);

/* ED mode 0: erase from the cursor (inclusive) to the end of the screen. */
static zr_result_t zr_vt_model_erase_below(zr_vt_model_t* m) {
  if (!m) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (m->cols == 0u || m->rows == 0u) {
    return ZR_OK;
  }

  const uint32_t y = (m->ts.cursor_y < m->rows) ? m->ts.cursor_y : (m->rows - 1u);
  const uint32_t x = (m->ts.cursor_x < m->cols) ? m->ts.cursor_x : (m->cols - 1u);

  zr_rect_t tail;
  tail.x = (int32_t)x;
  tail.y = (int32_t)y;
  tail.w = (int32_t)(m->cols - x);
  tail.h = 1;
  const zr_result_t rc = zr_fb_fill_rect(&m->painter, tail, &m->ts.style);
  if (rc != ZR_OK) {
    return rc;
  }
  if (y + 1u >= m->rows) {
    return ZR_OK;
  }
  return zr_vt_model_fill_rows(m, y + 1u, m->rows - 1u, m->ts.style);
}

static zr_result_t zr_vt_model_scroll(zr_vt_model_t* m, bool up, uint32_t lines) {
  if (!m) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (m->cols == 0u || m->rows == 0u || !m->screen.cells) {
    return ZR_OK;
  }
  if (lines == 0u) {
    return ZR_OK;
  }
  if (m->scroll_top >= m->rows || m->scroll_bottom >= m->rows || m->scroll_bottom < m->scroll_top) {
    zr_vt_model_reset_scroll_region(m);
  }

  const uint32_t top = m->scroll_top;
  const uint32_t bottom = m->scroll_bottom;
  const uint32_t height = bottom - top + 1u;
  if (lines >= height) {
    return zr_vt_model_fill_rows(m, top, bottom, m->ts.style);
  }

  const size_t row_bytes = (size_t)m->cols * sizeof(zr_cell_t);
  if (row_bytes == 0u) {
    return ZR_OK;
  }

  zr_cell_t* const base = m->screen.cells;
  if (up) {
    zr_cell_t* dst = base + (size_t)top * (size_t)m->cols;
    zr_cell_t* src = base + (size_t)(top + lines) * (size_t)m->cols;
    const size_t move_rows = (size_t)(height - lines);
    memmove(dst, src, move_rows * row_bytes);
    return zr_vt_model_fill_rows(m, bottom - lines + 1u, bottom, m->ts.style);
  }

  zr_cell_t* dst = base + (size_t)(top + lines) * (size_t)m->cols;
  zr_cell_t* src = base + (size_t)top * (size_t)m->cols;
  const size_t move_rows = (size_t)(height - lines);
  memmove(dst, src, move_rows * row_bytes);
  return zr_vt_model_fill_rows(m, top, top + lines - 1u, m->ts.style);
}

static zr_result_t zr_vt_model_line_feed(zr_vt_model_t* m) {
  if (!m) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (m->rows == 0u) {
    return ZR_OK;
  }

  /* Reset can adopt stale rows; normalize before relative vertical motion. */
  const uint32_t max_y = m->rows - 1u;
  if (m->ts.cursor_y > max_y) {
    m->ts.cursor_y = max_y;
  }

  const uint32_t bottom = (m->scroll_bottom < m->rows) ? m->scroll_bottom : (m->rows - 1u);
  if (m->ts.cursor_y >= bottom) {
    return zr_vt_model_scroll(m, true, 1u);
  }
  m->ts.cursor_y++;
  return ZR_OK;
}

static bool zr_vt_model_glyph_may_drift_cursor(const uint8_t* bytes, size_t len, uint8_t width) {
  if (width != 1u) {
    return true;
  }
  if (!bytes || len == 0u) {
    return false;
  }
  for (size_t i = 0u; i < len; i++) {
    if (bytes[i] >= 0x80u) {
      return true;
    }
  }
  return false;
}

static zr_result_t zr_vt_model_print_utf8(zr_vt_model_t* m, const uint8_t* bytes, size_t len) {
  if (!m || (!bytes && len != 0u)) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (len == 0u) {
    return ZR_OK;
  }
  if (m->cols == 0u || m->rows == 0u) {
    return ZR_OK;
  }
  if (!zr_vt_model_cursor_pos_is_valid(m)) {
    /* Printing without an anchored cursor position is a renderer bug. */
    return ZR_ERR_FORMAT;
  }

  zr_grapheme_iter_t it;
  zr_grapheme_iter_init(&it, bytes, len);

  zr_grapheme_t g;
  while (zr_grapheme_next(&it, &g)) {
    if (!zr_vt_model_cursor_pos_is_valid(m)) {
      /* Cursor drift requires CUP before printing the next cell. */
      return ZR_ERR_FORMAT;
    }
    const uint8_t* gb = bytes + g.offset;
    const size_t gl = g.size;
    const uint8_t w = zr_width_grapheme_utf8(gb, gl, zr_width_policy_default());
    if (w == 0u) {
      continue;
    }

    (void)zr_fb_put_grapheme(&m->painter, (int32_t)m->ts.cursor_x, (int32_t)m->ts.cursor_y, gb, gl, w, &m->ts.style);

    m->ts.cursor_x += (uint32_t)w;
    if (zr_vt_model_glyph_may_drift_cursor(gb, gl, w)) {
      m->ts.flags &= (uint8_t)~ZR_TERM_STATE_CURSOR_POS_VALID;
    }
  }

  return ZR_OK;
}

static uint32_t zr_vt_parse_u32(const uint8_t* bytes, size_t len, size_t* inout_off, bool* out_any) {
  if (out_any) {
    *out_any = false;
  }
  if (!bytes || !inout_off) {
    return 0u;
  }

  uint32_t v = 0u;
  bool any = false;
  while (*inout_off < len) {
    const uint8_t ch = bytes[*inout_off];
    if (ch < (uint8_t)'0' || ch > (uint8_t)'9') {
      break;
    }
    any = true;
    const uint32_t digit = (uint32_t)(ch - (uint8_t)'0');
    if (v > (UINT32_MAX - digit) / 10u) {
      v = UINT32_MAX;
    } else {
      v = v * 10u + digit;
    }
    (*inout_off)++;
  }

  if (out_any) {
    *out_any = any;
  }
  return v;
}

static void zr_vt_model_apply_sgr(zr_vt_model_t* m, const uint32_t* params, const uint8_t* param_is_colon,
                                  size_t count) {
  if (!m) {
    return;
  }
  const uint32_t active_link_ref = m->ts.style.link_ref;

  if (!params || count == 0u) {
    /* Empty SGR is equivalent to reset. */
    m->ts.style = zr_style_default();
    m->ts.style.link_ref = active_link_ref;
    m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
    return;
  }

  size_t i = 0u;
  while (i < count) {
    const uint32_t p = params[i++];
    if (p == 0u) {
      m->ts.style = zr_style_default();
      m->ts.style.link_ref = active_link_ref;
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }

    /* --- Attributes (add-only; renderer uses reset for clears) --- */
    if (p == 1u) {
      m->ts.style.attrs |= (1u << 0);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 2u) {
      m->ts.style.attrs |= (1u << 4);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 3u) {
      m->ts.style.attrs |= (1u << 1);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 4u) {
      m->ts.style.attrs |= (1u << 2);
      m->ts.style.reserved &= ~0x07u;
      if (i < count && param_is_colon && param_is_colon[i] != 0u) {
        const uint32_t variant = params[i++];
        if (variant >= 1u && variant <= 5u) {
          m->ts.style.reserved |= (variant & 0x07u);
        }
      }
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 5u) {
      m->ts.style.attrs |= (1u << 7);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 7u) {
      m->ts.style.attrs |= (1u << 3);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 9u) {
      m->ts.style.attrs |= (1u << 5);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p == 53u) {
      m->ts.style.attrs |= (1u << 6);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }

    /* --- 16-color (ANSI) --- */
    if (p >= 30u && p <= 37u) {
      m->ts.style.fg_rgb = (uint32_t)(p - 30u);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p >= 90u && p <= 97u) {
      m->ts.style.fg_rgb = (uint32_t)(8u + (p - 90u));
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p >= 40u && p <= 47u) {
      m->ts.style.bg_rgb = (uint32_t)(p - 40u);
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }
    if (p >= 100u && p <= 107u) {
      m->ts.style.bg_rgb = (uint32_t)(8u + (p - 100u));
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }

    if (p == 58u) {
      if (i >= count) {
        break;
      }
      const uint32_t mode = params[i++];
      if (mode == 2u) {
        if (i + 2u >= count) {
          break;
        }
        const uint32_t r = params[i++] & 0xFFu;
        const uint32_t g = params[i++] & 0xFFu;
        const uint32_t b = params[i++] & 0xFFu;
        {
          const uint32_t rr = (r << 16u);
          const uint32_t gg = (g << 8u);
          const uint32_t bb = b;
          m->ts.style.underline_rgb = rr | gg | bb;
        }
        m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      } else if (mode == 5u) {
        if (i >= count) {
          break;
        }
        m->ts.style.underline_rgb = params[i++] & 0xFFu;
        m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      }
      continue;
    }
    if (p == 59u) {
      m->ts.style.underline_rgb = 0u;
      m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      continue;
    }

    /* --- Extended colors --- */
    if (p == 38u || p == 48u) {
      const bool fg = (p == 38u);
      if (i >= count) {
        break;
      }
      const uint32_t mode = params[i++];
      if (mode == 2u) {
        if (i + 2u >= count) {
          break;
        }
        const uint32_t r = params[i++];
        const uint32_t g = params[i++];
        const uint32_t b = params[i++];
        const uint32_t rr = ((r & 0xFFu) << 16u);
        const uint32_t gg = ((g & 0xFFu) << 8u);
        const uint32_t bb = (b & 0xFFu);
        const uint32_t rgb = rr | gg | bb;
        if (fg) {
          m->ts.style.fg_rgb = rgb;
        } else {
          m->ts.style.bg_rgb = rgb;
        }
        m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      } else if (mode == 5u) {
        if (i >= count) {
          break;
        }
        const uint32_t idx = params[i++] & 0xFFu;
        if (fg) {
          m->ts.style.fg_rgb = idx;
        } else {
          m->ts.style.bg_rgb = idx;
        }
        m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
      }
      continue;
    }
  }
}

static zr_result_t zr_vt_model_apply_osc8_payload(zr_vt_model_t* m, const uint8_t* payload, size_t payload_len) {
  if (!m || (!payload && payload_len != 0u)) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (!payload || payload_len < 3u || payload[0] != (uint8_t)'8' || payload[1] != (uint8_t)';') {
    return ZR_OK;
  }

  size_t params_start = 2u;
  size_t params_end = params_start;
  while (params_end < payload_len && payload[params_end] != (uint8_t)';') {
    params_end++;
  }
  if (params_end >= payload_len) {
    return ZR_OK;
  }

  const size_t uri_start = params_end + 1u;
  const uint8_t* uri = payload + uri_start;
  const size_t uri_len = payload_len - uri_start;
  if (uri_len == 0u) {
    m->ts.style.link_ref = 0u;
    m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
    return ZR_OK;
  }

  const uint8_t* id = NULL;
  size_t id_len = 0u;
  const size_t params_len = params_end - params_start;
  if (params_len >= 3u && payload[params_start] == (uint8_t)'i' && payload[params_start + 1u] == (uint8_t)'d' &&
      payload[params_start + 2u] == (uint8_t)'=') {
    id = payload + params_start + 3u;
    id_len = params_len - 3u;
  }

  uint32_t link_ref = 0u;
  const zr_result_t rc = zr_fb_link_intern(&m->screen, uri, uri_len, id, id_len, &link_ref);
  if (rc != ZR_OK) {
    return rc;
  }

  m->ts.style.link_ref = link_ref;
  m->ts.flags |= ZR_TERM_STATE_STYLE_VALID;
  return ZR_OK;
}

static zr_result_t zr_vt_model_apply_osc(zr_vt_model_t* m, const uint8_t* bytes, size_t len, size_t* inout_i) {
  if (!m || !bytes || !inout_i) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (*inout_i + 1u >= len || bytes[*inout_i] != 0x1Bu || bytes[*inout_i + 1u] != (uint8_t)']') {
    return ZR_ERR_FORMAT;
  }

  size_t j = *inout_i + 2u;
  while (j < len) {
    if (bytes[j] == 0x07u) {
      const zr_result_t rc = zr_vt_model_apply_osc8_payload(m, bytes + *inout_i + 2u, j - (*inout_i + 2u));
      if (rc != ZR_OK) {
        return rc;
      }
      *inout_i = j + 1u;
      return ZR_OK;
    }
    if (bytes[j] == 0x1Bu && (j + 1u) < len && bytes[j + 1u] == (uint8_t)'\\') {
      const zr_result_t rc = zr_vt_model_apply_osc8_payload(m, bytes + *inout_i + 2u, j - (*inout_i + 2u));
      if (rc != ZR_OK) {
        return rc;
      }
      *inout_i = j + 2u;
      return ZR_OK;
    }
    j++;
  }
  return ZR_ERR_FORMAT;
}

static void zr_vt_model_apply_cursor_vis(zr_vt_model_t* m, uint8_t visible) {
  if (!m) {
    return;
  }
  m->ts.cursor_visible = visible;
  m->ts.flags |= ZR_TERM_STATE_CURSOR_VIS_VALID;
}

static void zr_vt_model_apply_cursor_shape(zr_vt_model_t* m, uint32_t ps) {
  if (!m) {
    return;
  }

  uint8_t shape = 0u;
  uint8_t blink = 0u;
  switch (ps) {
  case 1u:
    shape = ZR_CURSOR_SHAPE_BLOCK;
    blink = 1u;
    break;
  case 2u:
    shape = ZR_CURSOR_SHAPE_BLOCK;
    blink = 0u;
    break;
  case 3u:
    shape = ZR_CURSOR_SHAPE_UNDERLINE;
    blink = 1u;
    break;
  case 4u:
    shape = ZR_CURSOR_SHAPE_UNDERLINE;
    blink = 0u;
    break;
  case 5u:
    shape = ZR_CURSOR_SHAPE_BAR;
    blink = 1u;
    break;
  case 6u:
    shape = ZR_CURSOR_SHAPE_BAR;
    blink = 0u;
    break;
  default:
    return;
  }

  m->ts.cursor_shape = shape;
  m->ts.cursor_blink = blink;
  m->ts.flags |= ZR_TERM_STATE_CURSOR_SHAPE_VALID;
}

zr_result_t zr_vt_model_init(zr_vt_model_t* m, uint32_t cols, uint32_t rows) {
  if (!m || cols == 0u || rows == 0u) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  memset(m, 0, sizeof(*m));

  zr_result_t rc = zr_fb_init(&m->screen, cols, rows);
  if (rc != ZR_OK) {
    return rc;
  }

  m->cols = cols;
  m->rows = rows;
  rc = zr_fb_painter_begin(&m->painter, &m->screen, m->clip_stack, 2u);
  if (rc != ZR_OK) {
    zr_fb_release(&m->screen);
    memset(m, 0, sizeof(*m));
    return rc;
  }

  zr_vt_model_reset_scroll_region(m);
  m->ts.style = zr_style_default();
  return ZR_OK;
}

void zr_vt_model_release(zr_vt_model_t* m) {
  if (!m) {
    return;
  }
  zr_fb_release(&m->screen);
  memset(m, 0, sizeof(*m));
}

zr_result_t zr_vt_model_reset(zr_vt_model_t* m, const zr_fb_t* screen, const zr_term_state_t* ts) {
  if (!m || !ts) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  if (m->cols == 0u || m->rows == 0u || !m->screen.cells) {
    return ZR_ERR_INVALID_ARGUMENT;
  }
  zr_fb_links_reset(&m->screen);
  if (screen) {
    if (screen->cols != m->cols || screen->rows != m->rows || !screen->cells) {
      return ZR_ERR_INVALID_ARGUMENT;
    }
    const size_t n = (size_t)m->cols * (size_t)m->rows * sizeof(zr_cell_t);
    memcpy(m->screen.cells, screen->cells, n);
    const zr_result_t clone_rc = zr_fb_links_clone_from(&m->screen, screen);
    if (clone_rc != ZR_OK) {
      return clone_rc;
    }
  } else {
    (void)zr_fb_clear(&m->screen, &ts->style);
  }

  /*
    Reset margins before adopting the caller's terminal state.

    Why: zr_vt_model_set_scroll_region() homes the cursor (DECSTBM semantics).
    Resetting afterwards would override a non-origin initial cursor, which
    inline-mode fixtures rely on for relative-motion verification.
  */
  zr_vt_model_reset_scroll_region(m);
  m->ts = *ts;
  return ZR_OK;
}

zr_result_t zr_vt_model_apply(zr_vt_model_t* m, const uint8_t* bytes, size_t len) {
  if (!m || (!bytes && len != 0u)) {
    return ZR_ERR_INVALID_ARGUMENT;
  }

  size_t i = 0u;
  while (i < len) {
    const uint8_t ch = bytes[i];
    if (ch == 0x0Du) {
      /* CR re-anchors the column; the tracked row becomes authoritative. */
      m->ts.cursor_x = 0u;
      m->ts.flags |= ZR_TERM_STATE_CURSOR_POS_VALID;
      i++;
      continue;
    }
    if (ch == 0x0Au) {
      const zr_result_t rc = zr_vt_model_line_feed(m);
      if (rc != ZR_OK) {
        return rc;
      }
      i++;
      continue;
    }
    if (ch != 0x1Bu) {
      /* Consume until next ESC/C0-motion byte as one printable run. */
      size_t j = i;
      while (j < len && bytes[j] != 0x1Bu && bytes[j] != 0x0Du && bytes[j] != 0x0Au) {
        j++;
      }
      const zr_result_t rc = zr_vt_model_print_utf8(m, bytes + i, j - i);
      if (rc != ZR_OK) {
        return rc;
      }
      i = j;
      continue;
    }

    if (i + 1u >= len) {
      return ZR_ERR_FORMAT;
    }
    if (bytes[i + 1u] == (uint8_t)']') {
      const zr_result_t rc = zr_vt_model_apply_osc(m, bytes, len, &i);
      if (rc != ZR_OK) {
        return rc;
      }
      continue;
    }
    if (bytes[i + 1u] != (uint8_t)'[') {
      return ZR_ERR_FORMAT;
    }
    i += 2u;

    bool priv = false;
    if (i < len && bytes[i] == (uint8_t)'?') {
      priv = true;
      i++;
    }

    uint32_t params[32];
    uint8_t param_is_colon[32];
    size_t param_count = 0u;
    bool in_params = true;
    bool last_was_sep = true;
    uint8_t next_is_colon = 0u;

    while (i < len && in_params) {
      const uint8_t c = bytes[i];
      if ((c >= (uint8_t)'0' && c <= (uint8_t)'9') || c == (uint8_t)';' || c == (uint8_t)':') {
        if (c == (uint8_t)';' || c == (uint8_t)':') {
          if (param_count < (sizeof(params) / sizeof(params[0]))) {
            if (last_was_sep) {
              params[param_count++] = 0u;
              param_is_colon[param_count - 1u] = next_is_colon;
            }
          }
          next_is_colon = (c == (uint8_t)':') ? 1u : 0u;
          last_was_sep = true;
          i++;
          continue;
        }

        bool any = false;
        const uint32_t v = zr_vt_parse_u32(bytes, len, &i, &any);
        if (any) {
          if (param_count < (sizeof(params) / sizeof(params[0]))) {
            params[param_count++] = v;
            param_is_colon[param_count - 1u] = next_is_colon;
          }
          next_is_colon = 0u;
          last_was_sep = false;
          continue;
        }
      }
      in_params = false;
    }

    uint8_t intermediate = 0u;
    if (i < len && bytes[i] >= 0x20u && bytes[i] <= 0x2Fu) {
      intermediate = bytes[i];
      i++;
    }
    if (i >= len) {
      return ZR_ERR_FORMAT;
    }
    const uint8_t final = bytes[i++];

    /* --- Dispatch supported sequences --- */
    if (!priv && intermediate == 0u && final == (uint8_t)'H') {
      const uint32_t row = (param_count >= 1u && params[0] != 0u) ? params[0] : 1u;
      const uint32_t col = (param_count >= 2u && params[1] != 0u) ? params[1] : 1u;
      m->ts.cursor_x = (col > 0u) ? (col - 1u) : 0u;
      m->ts.cursor_y = (row > 0u) ? (row - 1u) : 0u;
      m->ts.flags |= ZR_TERM_STATE_CURSOR_POS_VALID;
      continue;
    }

    if (!priv && intermediate == 0u && (final == (uint8_t)'A' || final == (uint8_t)'B')) {
      /* CUU/CUD clamp at the screen edges and never scroll. */
      const uint32_t n = (param_count >= 1u && params[0] != 0u) ? params[0] : 1u;
      const uint32_t max_y = (m->rows != 0u) ? (m->rows - 1u) : 0u;
      /* Reset can adopt stale rows; normalize before relative motion. */
      if (m->ts.cursor_y > max_y) {
        m->ts.cursor_y = max_y;
      }
      if (final == (uint8_t)'A') {
        m->ts.cursor_y = (m->ts.cursor_y > n) ? (m->ts.cursor_y - n) : 0u;
      } else {
        const uint32_t headroom = (max_y > m->ts.cursor_y) ? (max_y - m->ts.cursor_y) : 0u;
        m->ts.cursor_y += (n < headroom) ? n : headroom;
      }
      m->ts.flags |= ZR_TERM_STATE_CURSOR_POS_VALID;
      continue;
    }

    if (!priv && intermediate == 0u && final == (uint8_t)'G') {
      const uint32_t col = (param_count >= 1u && params[0] != 0u) ? params[0] : 1u;
      const uint32_t max_x = (m->cols != 0u) ? (m->cols - 1u) : 0u;
      m->ts.cursor_x = (col - 1u < max_x) ? (col - 1u) : max_x;
      m->ts.flags |= ZR_TERM_STATE_CURSOR_POS_VALID;
      continue;
    }

    if (!priv && intermediate == 0u && final == (uint8_t)'m') {
      zr_vt_model_apply_sgr(m, params, param_is_colon, param_count);
      continue;
    }

    if (!priv && intermediate == 0u && final == (uint8_t)'r') {
      if (param_count >= 2u && params[0] != 0u && params[1] != 0u) {
        zr_vt_model_set_scroll_region(m, params[0] - 1u, params[1] - 1u);
      } else {
        zr_vt_model_reset_scroll_region(m);
      }
      continue;
    }

    if (!priv && intermediate == 0u && (final == (uint8_t)'S' || final == (uint8_t)'T')) {
      const uint32_t lines = (param_count >= 1u && params[0] != 0u) ? params[0] : 1u;
      const zr_result_t rc = zr_vt_model_scroll(m, final == (uint8_t)'S', lines);
      if (rc != ZR_OK) {
        return rc;
      }
      continue;
    }

    if (!priv && intermediate == 0u && final == (uint8_t)'K') {
      const uint32_t mode = (param_count >= 1u) ? params[0] : 0u;
      if (mode == 0u && m->cols != 0u && m->rows != 0u) {
        /* EL 0: erase from the cursor (inclusive) to the end of the line. */
        const uint32_t y = (m->ts.cursor_y < m->rows) ? m->ts.cursor_y : (m->rows - 1u);
        const uint32_t x = (m->ts.cursor_x < m->cols) ? m->ts.cursor_x : (m->cols - 1u);
        zr_rect_t tail;
        tail.x = (int32_t)x;
        tail.y = (int32_t)y;
        tail.w = (int32_t)(m->cols - x);
        tail.h = 1;
        const zr_result_t rc = zr_fb_fill_rect(&m->painter, tail, &m->ts.style);
        if (rc != ZR_OK) {
          return rc;
        }
      }
      continue;
    }

    if (!priv && intermediate == 0u && final == (uint8_t)'J') {
      const uint32_t mode = (param_count >= 1u) ? params[0] : 0u;
      if (mode == 2u) {
        (void)zr_fb_clear(&m->screen, &m->ts.style);
        m->ts.flags |= ZR_TERM_STATE_SCREEN_VALID;
      } else if (mode == 0u) {
        const zr_result_t rc = zr_vt_model_erase_below(m);
        if (rc != ZR_OK) {
          return rc;
        }
        /* ED 0 at the origin covers the whole modeled grid (full clear). */
        if (m->ts.cursor_x == 0u && m->ts.cursor_y == 0u) {
          m->ts.flags |= ZR_TERM_STATE_SCREEN_VALID;
        }
      }
      continue;
    }

    if (priv && intermediate == 0u && (final == (uint8_t)'h' || final == (uint8_t)'l')) {
      if (param_count >= 1u && params[0] == 25u) {
        zr_vt_model_apply_cursor_vis(m, (final == (uint8_t)'h') ? 1u : 0u);
      }
      /* Ignore other private modes (sync update, etc.). */
      continue;
    }

    if (!priv && intermediate == (uint8_t)' ' && final == (uint8_t)'q') {
      if (param_count >= 1u) {
        zr_vt_model_apply_cursor_shape(m, params[0]);
      }
      continue;
    }

    /* Unknown CSI: ignore. */
  }

  return ZR_OK;
}
