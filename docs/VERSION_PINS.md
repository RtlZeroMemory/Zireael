# Zireael Version Pins

This file is the human-readable mirror of `include/zr/zr_version.h`.

## Status

Zireael is alpha. ABI and wire-format details may change between releases.

## Library

- `ZR_LIBRARY_VERSION_MAJOR = 1`
- `ZR_LIBRARY_VERSION_MINOR = 5`
- `ZR_LIBRARY_VERSION_PATCH = 0`

## Engine ABI

- `ZR_ENGINE_ABI_MAJOR = 1`
- `ZR_ENGINE_ABI_MINOR = 4`
- `ZR_ENGINE_ABI_PATCH = 0`

Engine ABI 1.3.0 adds inline screen mode: `plat_config_t.screen_mode`
(`ZR_SCREEN_MODE_ALT` / `ZR_SCREEN_MODE_INLINE`) and the `inline_rows`
viewport field on both engine config structs.

## Drawlist

- `ZR_DRAWLIST_VERSION_V1 = 1`
- `ZR_DRAWLIST_VERSION_V2 = 2`

Supported drawlist versions are v1 and v2. `ZR_DL_OP_BLIT_RECT` is a v2
opcode.
Drawlist v1 remains the baseline protocol; v2 is additive and only adds
`ZR_DL_OP_BLIT_RECT` (BLIT_RECT).

## Event Batch

- `ZR_EVENT_BATCH_VERSION_V1 = 1`

## Unicode

Pinned Unicode tables are `15.1.0`.
