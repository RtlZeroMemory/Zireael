/*
  examples/inline_status.c — Inline screen mode status/progress demo.

  Why: Demonstrates ZR_SCREEN_MODE_INLINE: the engine renders a small region
  on the primary screen (scrollback above stays visible), repaints it with
  relative cursor motion, and leaves the final frame in scrollback on exit
  with the shell prompt restored below it.
*/

#include "zr_example_common.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <zr/zr_config.h>
#include <zr/zr_drawlist.h>
#include <zr/zr_engine.h>
#include <zr/zr_event.h>
#include <zr/zr_result.h>
#include <zr/zr_version.h>

/* 'ZRDL' little-endian u32. */
#define ZR_EX_DL_MAGIC (0x4C44525Au)
#define ZR_EX_DL_HEADER_SIZE (64u)

enum {
  ZR_EX_INLINE_ROWS = 4u,
  ZR_EX_PROGRESS_CELLS = 24u,
  ZR_EX_POLL_TIMEOUT_MS = 50,
  ZR_EX_TICKS_PER_PERCENT = 2u,
  /* Alternate per-frame string ids so the previous frame's can be freed. */
  ZR_EX_DYNAMIC_STRING_ID_A = 100u,
  ZR_EX_DYNAMIC_STRING_ID_B = 101u,
};

typedef struct zr_ex_dl_writer_t {
  uint8_t* out;
  uint32_t at;
  uint32_t cmd_count;
} zr_ex_dl_writer_t;

static void zr_ex_dl_begin(zr_ex_dl_writer_t* w, uint8_t* out, uint32_t out_cap) {
  if (!w) {
    return;
  }
  /* Zero first so a NULL `out` leaves a writer that later helpers reject. */
  memset(w, 0, sizeof(*w));
  if (!out) {
    return;
  }
  memset(out, 0, out_cap);
  w->out = out;
  w->at = ZR_EX_DL_HEADER_SIZE;
  w->cmd_count = 0u;
}

static void zr_ex_dl_cmd_header(zr_ex_dl_writer_t* w, uint16_t opcode, uint32_t size) {
  if (!w || !w->out) {
    return;
  }
  zr_ex_le16_write(w->out + w->at + 0u, opcode);
  zr_ex_le16_write(w->out + w->at + 2u, 0u);
  zr_ex_le32_write(w->out + w->at + 4u, size);
  w->at += 8u;
  w->cmd_count += 1u;
}

static void zr_ex_dl_clear(zr_ex_dl_writer_t* w) {
  zr_ex_dl_cmd_header(w, (uint16_t)ZR_DL_OP_CLEAR, 8u);
}

static void zr_ex_dl_def_string(zr_ex_dl_writer_t* w, uint32_t id, const char* s) {
  if (!w || !w->out || !s) {
    return;
  }
  const uint32_t len = (uint32_t)strlen(s);
  const uint32_t padded = zr_ex_align4_u32(len);
  zr_ex_dl_cmd_header(w, (uint16_t)ZR_DL_OP_DEF_STRING, 8u + 8u + padded);
  zr_ex_le32_write(w->out + w->at + 0u, id);
  zr_ex_le32_write(w->out + w->at + 4u, len);
  memcpy(w->out + w->at + 8u, s, len);
  w->at += 8u + padded;
}

static void zr_ex_dl_free_string(zr_ex_dl_writer_t* w, uint32_t id) {
  if (!w || !w->out) {
    return;
  }
  zr_ex_dl_cmd_header(w, (uint16_t)ZR_DL_OP_FREE_STRING, 8u + 4u);
  zr_ex_le32_write(w->out + w->at + 0u, id);
  w->at += 4u;
}

static void zr_ex_dl_draw_text(zr_ex_dl_writer_t* w, int32_t x, int32_t y, uint32_t string_id, uint32_t byte_len,
                               uint32_t fg_rgb) {
  if (!w || !w->out) {
    return;
  }
  zr_ex_dl_cmd_header(w, (uint16_t)ZR_DL_OP_DRAW_TEXT, 60u);
  zr_ex_le32_write(w->out + w->at + 0u, (uint32_t)x);
  zr_ex_le32_write(w->out + w->at + 4u, (uint32_t)y);
  zr_ex_le32_write(w->out + w->at + 8u, string_id);
  zr_ex_le32_write(w->out + w->at + 12u, 0u); /* byte_off */
  zr_ex_le32_write(w->out + w->at + 16u, byte_len);
  zr_ex_le32_write(w->out + w->at + 20u, fg_rgb);
  zr_ex_le32_write(w->out + w->at + 24u, 0u); /* bg */
  zr_ex_le32_write(w->out + w->at + 28u, 0u); /* attrs */
  zr_ex_le32_write(w->out + w->at + 32u, 0u); /* reserved */
  zr_ex_le32_write(w->out + w->at + 36u, 0u); /* underline_rgb */
  zr_ex_le32_write(w->out + w->at + 40u, 0u); /* link_uri_ref */
  zr_ex_le32_write(w->out + w->at + 44u, 0u); /* link_id_ref */
  zr_ex_le32_write(w->out + w->at + 48u, 0u); /* reserved0 */
  w->at += 52u;
}

static int zr_ex_dl_finish(zr_ex_dl_writer_t* w) {
  if (!w || !w->out) {
    return -1;
  }
  zr_ex_le32_write(w->out + 0u, ZR_EX_DL_MAGIC);
  zr_ex_le32_write(w->out + 4u, ZR_DRAWLIST_VERSION_V1);
  zr_ex_le32_write(w->out + 8u, ZR_EX_DL_HEADER_SIZE);
  zr_ex_le32_write(w->out + 12u, w->at);
  zr_ex_le32_write(w->out + 16u, ZR_EX_DL_HEADER_SIZE);
  zr_ex_le32_write(w->out + 20u, w->at - ZR_EX_DL_HEADER_SIZE);
  zr_ex_le32_write(w->out + 24u, w->cmd_count);
  return (int)w->at;
}

/* Compose "<spinner> [####....] NN%  (q or Esc quits)" into out. */
static void zr_ex_format_progress(char* out, size_t out_cap, uint32_t tick, uint32_t percent) {
  static const char kSpinner[4] = {'|', '/', '-', '\\'};
  char bar[ZR_EX_PROGRESS_CELLS + 1u];
  const uint32_t filled = (percent * ZR_EX_PROGRESS_CELLS) / 100u;

  for (uint32_t i = 0u; i < ZR_EX_PROGRESS_CELLS; i++) {
    bar[i] = (i < filled) ? '#' : '.';
  }
  bar[ZR_EX_PROGRESS_CELLS] = '\0';

  (void)snprintf(out, out_cap, "%c [%s] %3u%%", kSpinner[tick % 4u], bar, (unsigned)percent);
}

static int zr_ex_build_frame(uint8_t* out, uint32_t out_cap, bool first_frame, uint32_t dynamic_id, uint32_t freed_id,
                             const char* progress_line) {
  static const char kTitle[] = "Zireael inline mode: scrollback stays above this region";
  static const char kHint[] = "press q or Esc to quit (the final frame stays in scrollback)";

  zr_ex_dl_writer_t w;
  zr_ex_dl_begin(&w, out, out_cap);

  zr_ex_dl_clear(&w);
  if (first_frame) {
    zr_ex_dl_def_string(&w, 1u, kTitle);
    zr_ex_dl_def_string(&w, 2u, kHint);
  } else {
    zr_ex_dl_free_string(&w, freed_id);
  }
  zr_ex_dl_def_string(&w, dynamic_id, progress_line);

  zr_ex_dl_draw_text(&w, 0, 0, 1u, (uint32_t)strlen(kTitle), zr_ex_rgb_u32(0xFFu, 0xFFu, 0xFFu));
  zr_ex_dl_draw_text(&w, 0, 1, dynamic_id, (uint32_t)strlen(progress_line), zr_ex_rgb_u32(0xA0u, 0xFFu, 0xA0u));
  zr_ex_dl_draw_text(&w, 0, 3, 2u, (uint32_t)strlen(kHint), zr_ex_rgb_u32(0x80u, 0x80u, 0x80u));

  return zr_ex_dl_finish(&w);
}

/* Build a one-row commit drawlist: a finished log line for scrollback. */
static int zr_ex_build_commit_line(uint8_t* out, uint32_t out_cap, const char* line) {
  zr_ex_dl_writer_t w;
  zr_ex_dl_begin(&w, out, out_cap);
  zr_ex_dl_def_string(&w, 1u, line);
  zr_ex_dl_draw_text(&w, 0, 0, 1u, (uint32_t)strlen(line), zr_ex_rgb_u32(0x6Au, 0xC2u, 0x6Au));
  return zr_ex_dl_finish(&w);
}

/* Scan a packed batch for quit input: Esc key down, or 'q' text. */
static bool zr_ex_batch_has_quit(const uint8_t* bytes, uint32_t len) {
  if (!bytes || len < (uint32_t)sizeof(zr_evbatch_header_t)) {
    return false;
  }
  if (zr_ex_le32_read(bytes + 0u) != ZR_EV_MAGIC) {
    return false;
  }
  const uint32_t total_size = zr_ex_le32_read(bytes + 8u);
  if (total_size > len) {
    return false;
  }

  uint32_t off = (uint32_t)sizeof(zr_evbatch_header_t);
  while (off + (uint32_t)sizeof(zr_ev_record_header_t) <= total_size) {
    const uint32_t type = zr_ex_le32_read(bytes + off + 0u);
    const uint32_t size = zr_ex_le32_read(bytes + off + 4u);
    if (size < (uint32_t)sizeof(zr_ev_record_header_t) || (off + size) > total_size) {
      return false;
    }
    const uint32_t payload_off = off + (uint32_t)sizeof(zr_ev_record_header_t);

    if (type == (uint32_t)ZR_EV_KEY && size >= (uint32_t)(sizeof(zr_ev_record_header_t) + sizeof(zr_ev_key_t))) {
      const uint32_t key = zr_ex_le32_read(bytes + payload_off + 0u);
      const uint32_t action = zr_ex_le32_read(bytes + payload_off + 8u);
      if (key == (uint32_t)ZR_KEY_ESCAPE && action == (uint32_t)ZR_KEY_ACTION_DOWN) {
        return true;
      }
    }
    if (type == (uint32_t)ZR_EV_TEXT && size >= (uint32_t)(sizeof(zr_ev_record_header_t) + sizeof(zr_ev_text_t))) {
      const uint32_t codepoint = zr_ex_le32_read(bytes + payload_off + 0u);
      if (codepoint == (uint32_t)'q' || codepoint == (uint32_t)'Q') {
        return true;
      }
    }

    off += zr_ex_align4_u32(size);
  }

  return false;
}

int main(void) {
  /* --- Setup: inline-mode engine --- */
  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.plat.requested_color_mode = PLAT_COLOR_MODE_RGB;
  cfg.plat.screen_mode = ZR_SCREEN_MODE_INLINE;
  cfg.inline_rows = ZR_EX_INLINE_ROWS;

  zr_engine_t* e = NULL;
  zr_result_t rc = engine_create(&e, &cfg);
  if (rc != ZR_OK) {
    fprintf(stderr, "engine_create failed: %d\n", (int)rc);
    return 1;
  }

  uint8_t event_buf[4096];
  uint8_t dl_buf[4096];
  char progress_line[96];
  uint32_t tick = 0u;
  uint32_t last_committed_percent = 0u;
  bool quit = false;

  /* --- Event loop: poll, build frame, submit, present --- */
  while (!quit) {
    const int n = engine_poll_events(e, ZR_EX_POLL_TIMEOUT_MS, event_buf, (int)sizeof(event_buf));
    if (n < 0) {
      fprintf(stderr, "engine_poll_events failed: %d\n", n);
      break;
    }
    if (n > 0 && zr_ex_batch_has_quit(event_buf, (uint32_t)n)) {
      quit = true;
    }

    uint32_t percent = tick / ZR_EX_TICKS_PER_PERCENT;
    if (percent > 100u) {
      percent = 100u;
    }
    zr_ex_format_progress(progress_line, sizeof(progress_line), tick, percent);

    /*
      Commit a finished log line into terminal scrollback at each quarter.

      Why: Demonstrates engine_commit_scrollback(): the line scrolls into
      history above the live region and survives after the app exits.
    */
    if (percent != 0u && percent % 25u == 0u && percent != last_committed_percent) {
      char log_line[64];
      (void)snprintf(log_line, sizeof(log_line), "[sync] checkpoint reached: %u%%", (unsigned)percent);
      uint8_t commit_buf[512];
      const int commit_len = zr_ex_build_commit_line(commit_buf, (uint32_t)sizeof(commit_buf), log_line);
      if (commit_len > 0) {
        (void)engine_commit_scrollback(e, commit_buf, commit_len, 1u);
      }
      last_committed_percent = percent;
    }

    const bool first_frame = (tick == 0u);
    const uint32_t dynamic_id = (tick % 2u == 0u) ? ZR_EX_DYNAMIC_STRING_ID_A : ZR_EX_DYNAMIC_STRING_ID_B;
    const uint32_t freed_id = (tick % 2u == 0u) ? ZR_EX_DYNAMIC_STRING_ID_B : ZR_EX_DYNAMIC_STRING_ID_A;
    const int dl_len =
        zr_ex_build_frame(dl_buf, (uint32_t)sizeof(dl_buf), first_frame, dynamic_id, freed_id, progress_line);
    if (dl_len < 0) {
      fprintf(stderr, "drawlist build failed\n");
      break;
    }

    rc = engine_submit_drawlist(e, dl_buf, dl_len);
    if (rc != ZR_OK) {
      fprintf(stderr, "engine_submit_drawlist failed: %d\n", (int)rc);
      break;
    }
    rc = engine_present(e);
    if (rc != ZR_OK) {
      fprintf(stderr, "engine_present failed: %d\n", (int)rc);
      break;
    }

    tick++;
  }

  /* --- Cleanup --- */
  /* Inline mode parks the cursor below the region; the frame stays visible. */
  engine_destroy(e);
  return 0;
}
