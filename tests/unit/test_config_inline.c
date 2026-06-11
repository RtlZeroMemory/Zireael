/*
  tests/unit/test_config_inline.c — Screen-mode/inline-viewport config validation.

  Why: Inline screen mode pairs plat.screen_mode with inline_rows. Validation
  must reject ambiguous combinations deterministically so wrappers cannot
  create engines with an undefined viewport policy.
*/

#include "zr_test.h"

#include "core/zr_config.h"

#include "zr/zr_version.h"

#include <string.h>

static zr_engine_config_t zr_test_inline_cfg(uint32_t inline_rows) {
  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.plat.screen_mode = ZR_SCREEN_MODE_INLINE;
  cfg.inline_rows = inline_rows;
  return cfg;
}

ZR_TEST_UNIT(config_default_is_alt_mode_and_valid) {
  const zr_engine_config_t cfg = zr_engine_config_default();
  ZR_ASSERT_EQ_U32((uint32_t)cfg.plat.screen_mode, (uint32_t)ZR_SCREEN_MODE_ALT);
  ZR_ASSERT_EQ_U32(cfg.inline_rows, 0u);
  ZR_ASSERT_TRUE(zr_engine_config_validate(&cfg) == ZR_OK);
}

ZR_TEST_UNIT(config_inline_mode_requires_inline_rows) {
  const zr_engine_config_t cfg = zr_test_inline_cfg(0u);
  ZR_ASSERT_TRUE(zr_engine_config_validate(&cfg) == ZR_ERR_INVALID_ARGUMENT);
}

ZR_TEST_UNIT(config_inline_mode_accepts_row_bounds) {
  const zr_engine_config_t min_cfg = zr_test_inline_cfg(1u);
  ZR_ASSERT_TRUE(zr_engine_config_validate(&min_cfg) == ZR_OK);

  const zr_engine_config_t max_cfg = zr_test_inline_cfg(ZR_INLINE_ROWS_MAX);
  ZR_ASSERT_TRUE(zr_engine_config_validate(&max_cfg) == ZR_OK);
}

ZR_TEST_UNIT(config_inline_rows_above_max_rejected) {
  const zr_engine_config_t cfg = zr_test_inline_cfg(ZR_INLINE_ROWS_MAX + 1u);
  ZR_ASSERT_TRUE(zr_engine_config_validate(&cfg) == ZR_ERR_INVALID_ARGUMENT);
}

ZR_TEST_UNIT(config_alt_mode_rejects_nonzero_inline_rows) {
  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.inline_rows = 4u;
  ZR_ASSERT_TRUE(zr_engine_config_validate(&cfg) == ZR_ERR_INVALID_ARGUMENT);
}

ZR_TEST_UNIT(config_unknown_screen_mode_rejected) {
  zr_engine_config_t cfg = zr_engine_config_default();
  cfg.plat.screen_mode = 2u;
  ZR_ASSERT_TRUE(zr_engine_config_validate(&cfg) == ZR_ERR_INVALID_ARGUMENT);
}

ZR_TEST_UNIT(config_runtime_inline_rules_match_create_rules) {
  zr_engine_runtime_config_t rt;
  memset(&rt, 0, sizeof(rt));
  {
    const zr_engine_config_t base = zr_engine_config_default();
    rt.limits = base.limits;
    rt.plat = base.plat;
    rt.tab_width = base.tab_width;
    rt.width_policy = base.width_policy;
    rt.target_fps = base.target_fps;
    rt.enable_scroll_optimizations = base.enable_scroll_optimizations;
  }

  ZR_ASSERT_TRUE(zr_engine_runtime_config_validate(&rt) == ZR_OK);

  rt.inline_rows = 4u;
  ZR_ASSERT_TRUE(zr_engine_runtime_config_validate(&rt) == ZR_ERR_INVALID_ARGUMENT);

  rt.plat.screen_mode = ZR_SCREEN_MODE_INLINE;
  ZR_ASSERT_TRUE(zr_engine_runtime_config_validate(&rt) == ZR_OK);

  rt.inline_rows = 0u;
  ZR_ASSERT_TRUE(zr_engine_runtime_config_validate(&rt) == ZR_ERR_INVALID_ARGUMENT);
}
