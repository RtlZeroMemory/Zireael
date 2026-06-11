# Changelog

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project follows [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## Unreleased

## 1.5.0 - 2026-06-11

### Added

- core/engine: `engine_commit_scrollback()` (engine ABI 1.4.0) — stage drawlist-rendered rows for emission into terminal scrollback above the inline region on the next present. Blocks are validated and executed into isolated framebuffers at submit time (no-partial-effects), emitted FIFO inside the present's single flush and synchronized-update wrap, survive failed presents, and are bounded by `ZR_COMMIT_ROWS_MAX` / `ZR_COMMIT_PENDING_ROWS_MAX`. The live region re-anchors below each emitted block. This is the Ink `<Static>` / Bubble Tea `Println` primitive for agent-style inline CLIs.
- core/diff: `zr_diff_render_commit()` pure emitter — relative re-anchor, per-row baseline tail erase (EL) and LF claims, fresh-line re-anchor with SCREEN_VALID cleared.
- examples: `inline_status.c` now commits checkpoint log lines into scrollback at each progress quarter.

### Tests

- tests: engine-level commit coverage (byte-exact present stream, ALT-mode rejection, rows bounds, FIFO + release, pending entry/row caps, staged-block retry after failed present) and golden fixtures for the pure commit emitter; VT model gained EL (CSI K) support.

## 1.4.0 - 2026-06-11

### Added

- core/engine: inline screen mode (`ZR_SCREEN_MODE_INLINE`) — render a bounded region on the primary screen with scrollback preserved above it. New `plat_config_t.screen_mode` selector (occupies former required-zero padding; zero-initialized configs keep ALT behavior) and `inline_rows` viewport field on both engine config structs (engine ABI 1.3.0).
- core/diff: inline emission strategy — relative cursor motion only (CR/CUU/CUD/CHA), LF-based viewport row claims with baseline-SGR-before-claim for BCE-safe scrolled-in lines, and a scrollback-safe baseline (`CSI J` erase-below instead of `2J`/DECSTBM).
- core/engine: runtime `inline_rows` changes via `engine_set_config()` resize framebuffers atomically and enqueue a `ZR_EV_RESIZE` with the new viewport; `ZR_EV_RESIZE` reports the presentable surface (clamped viewport in inline mode).
- core/engine: inline destroy farewell parks the cursor on a fresh line below the region so the final frame stays in scrollback and the shell prompt resumes cleanly.
- examples: `inline_status.c` — inline-mode spinner/progress demo with persistent string resource lifecycle.

### Changed

- core/engine: inline mode suppresses absolute-row capabilities (Kitty/Sixel/iTerm2 image protocols, scroll-region optimization); `DRAW_IMAGE` deterministically falls back to the sub-cell blitter and `engine_get_caps()` reflects the suppression.
- platform/posix, platform/win32: raw-mode enter/leave skip `?1049h`/`?1049l` and the scroll-margin reset in inline mode.
- docs/versioning: clarified that the current public drawlist pins are v1 and v2 only; older alpha entries below do not override the current pins in `include/zr/zr_version.h`.

### Tests

- tests: inline config validation matrix, engine-level inline behavior (clamped viewport reporting, byte-exact baseline/claim/rebaseline output, capability suppression, create-time-only mode, destroy farewell), and three pinned golden fixtures for inline emission.
- tests/vt-model: added CR/LF/CUU/CUD/CHA and ED-0 support so golden tests verify inline output against a modeled terminal; model reset no longer homes the cursor over a non-origin initial state.

## 1.3.14 - 2026-04-14

### Added

- input/parser: added explicit CSI-u coverage for ctrl+shift letters so shifted and unshifted bindings remain distinct.

### Fixed

- core/engine: cleanup paths now reliably unwind kitty keyboard push/pop state after assert and exit hooks.

### Tests

- tests: added/updated unit coverage for shifted CSI-u parsing and restore-hook cleanup behavior.

## 1.3.8-alpha.8 — 2026-02-26

### Fixed

- util/macros: made `ZR_ARRAYLEN` portable to MSVC by using a size-based fallback while preserving GNU/Clang compile-time pointer-argument rejection.

### Added

- core/framebuffer: added `zr_fb_copy_damage_rects()` for allocation-free damage-based framebuffer cell copying.
- core/drawlist: added `zr_dl_preflight_resources()` for drawlist-side preflight validation and staging-capacity planning.
- core/image: added `zr_image_frame_reserve()` for up-front image frame command/blob capacity reservation.

### Changed

- core/engine: `engine_submit_drawlist()` now executes in-place on `fb_next` with rollback-to-`fb_prev` safety on failure.

## 1.3.8-alpha.6 — 2026-02-20

### Changed

- detect: updated WezTerm known-cap defaults to advertise sixel support and made DA1 authoritative when present, so `supports_sixel` is explicitly cleared when DA1 responds without `Ps=4`.

### Added

- tests: added WezTerm profile regressions ensuring DA1 without `Ps=4` clears sixel support and DA1 with `Ps=4` preserves it.

## 1.3.8-alpha.5 — 2026-02-20

### Added

- core/blit: sub-cell blitter infrastructure (`ASCII`, `HALFBLOCK`, `QUADRANT`, `SEXTANT`, `BRAILLE`) with deterministic nearest-neighbor scaling, integer color distance, BT.709 luma thresholding, and AUTO selector policy.
- drawlist: added v4 opcode `ZR_DL_OP_DRAW_CANVAS` with validated RGBA blob slicing and clip-aware framebuffer execution through the blitter pipeline.
- drawlist/core: added v5 opcode `ZR_DL_OP_DRAW_IMAGE` with protocol selection (`kitty`, `sixel`, `iterm2`), engine-owned image staging, and deterministic RGBA fallback when protocols are unavailable.
- core/image: added deterministic protocol emitters (`zr_image_kitty_*`, `zr_image_sixel_emit_rgba`, `zr_image_iterm2_*`), fit-mode scaling helpers, and bounded kitty cache lifecycle management.
- tests: added unit coverage for blitter selection, color/luma helpers, sampling math, per-blitter algorithms, and DRAW_CANVAS validation/execution paths.
- tests: added deterministic unit coverage for base64, image selector, kitty/sixel/iTerm2 emitters, fit modes, cache/lifecycle, sixel quantization behavior, and drawlist v5 `DRAW_IMAGE`.
- golden: added byte-exact sub-cell fixtures for halfblock/quadrant/sextant/braille and full DRAW_CANVAS execution.
- golden: added protocol-byte fixtures under `tests/golden/fixtures/image_*` plus a dedicated golden runner for kitty/sixel/iTerm2 emission.
- perf: added `zireael_perf_blit_bench` for 320x192 -> 160x48 braille-path sanity measurement.
- perf: added `zireael_perf_image_encode_bench` for repeatable base64/kitty/sixel/iTerm2 encode timing.
- core/diff + framebuffer: OSC 8 hyperlink support with framebuffer-owned link interning (`uri` + optional `id`) and deterministic open/close transitions during span rendering.
- drawlist: added v3 style extension payload support (underline color + hyperlink URI/ID refs) while preserving v1/v2 framing/opcode compatibility.
- tests: added unit coverage for underline variants, colored-underlines, hyperlink transitions/capability gating, and v3 drawlist validate/execute paths.
- tests: added golden fixtures for mixed underline variants, colored underline transitions, and hyperlink span transitions.
- core/platform: startup terminal probing for XTVERSION, DA1/DA2, DECRQM (2026/2027/1016/2004), and cell/text-area pixel metrics with bounded detection timeouts.
- abi: new terminal identity/profile surface (`zr_terminal_id_t`, `zr_terminal_profile_t`) and `engine_get_terminal_profile()` getter.
- config: capability override masks (`cap_force_flags`, `cap_suppress_flags`) with deterministic precedence (`suppress` wins).
- tests/docs: new parser/profile/override/timed-read unit coverage and detection golden fixtures (`detect_*`).
- docs: added `docs/modules/IMAGE_PROTOCOLS.md` and updated drawlist/ABI/diff references for drawlist v5 image behavior.

### Changed

- config/versioning: engine negotiation now accepts drawlist format `v4` in addition to existing versions.
- config/versioning: engine negotiation now accepts drawlist format `v5` for protocol image commands.
- docs: added module spec for sub-cell blitters and updated drawlist/ABI/versioning references for DRAW_CANVAS and v4 negotiation.
- diff renderer: underline style variants now emit colon-subparameter SGR forms (`4:1..4:5`) with legacy `4` fallback for variant `0`.
- diff renderer: colored underline emission now supports `58`/`59`, capability-gated and color-mode-aware (RGB/256 downgrade).
- platform caps: POSIX/Win32 capability snapshots now expose `supports_underline_styles`, `supports_colored_underlines`, and `supports_hyperlinks`, including environment override knobs.
- config negotiation: `engine_create()` now accepts `ZR_DRAWLIST_VERSION_V3` as a supported drawlist version.
- abi: engine ABI minor bumped to `1.2.0` to account for extended capability/profile surface.
- engine: `engine_get_caps()` now includes terminal-id and capability-flag metadata while preserving legacy capability fields.
- docs: added `docs/modules/TERMINAL_DETECTION.md` and updated platform/ABI/versioning references for detection behavior.

## 1.3.8-alpha.4 — 2026-02-19

### Fixed

- unicode/width: grapheme width policy is now presentation-aware; text-default pictographs remain text-width unless emoji presentation is explicit (e.g. VS16/ZWJ/keycap), preventing cross-terminal cell-width drift and rendering artifacts.

## 1.3.8-alpha.3 — 2026-02-19

### Fixed

- core/engine: keep `fb_next` synchronized with the last committed frame after present so incremental drawlists stage from the latest framebuffer baseline (prevents stale-baseline oscillation/flicker under animation-heavy updates).

## 1.3.8-alpha.1 — 2026-02-18

### Changed

- core/diff: when screen validity is unknown, renderer now establishes a deterministic blank baseline and forces full redraw if `prev` is not baseline-blank, avoiding stale/blank mismatch artifacts.
- core/diff: baseline-clear overflow now falls back gracefully under very small per-frame output caps instead of entering a persistent `ZR_ERR_LIMIT` loop.
- core/framebuffer: grapheme writes now sanitize invalid UTF-8 and C0/DEL/C1 control scalars to `U+FFFD` before storage to prevent control-byte emission in terminal output.

### Added

- tests: expanded diff terminal-state regressions for screen-invalid redraw correctness and low-cap fallback behavior.
- tests: added golden/VT-model coverage for baseline-clear synchronization and strict terminal-state invariants.

## 1.3.7 — 2026-02-18

### Changed

- core/framebuffer: `zr_fb_put_grapheme()` now normalizes empty width-1/2 payloads (`len == 0`) into drawable ASCII space cells (width `1`) to avoid non-drawable width-1 state.
- core/diff: non-continuation empty cells now emit spaces for their display width, preventing terminal/internal cursor desynchronization on strict renderers.
- docs: updated framebuffer/versioning documentation for the empty-cell normalization contract.

### Added

- tests: added framebuffer invariant coverage for empty width-1 grapheme normalization.
- tests: added diff renderer regression coverage that requires emitting a space for empty width-1 cells.

## 1.3.6 — 2026-02-18

### Changed

- core/framebuffer: codified a bounded paired-cell invariant-repair exception for clip-edge overwrites, permitting cleanup of only the immediate wide pair cell (`x-1` or `x+1`) to avoid orphan continuation/lead artifacts.
- core/diff: added conservative cursor re-anchoring after non-ASCII or non-width-1 cell emission to prevent terminal cursor drift across mixed-width/font stacks.

### Added

- tests: added clip-edge regressions that prove paired-cell cleanup remains strictly bounded to adjacent pair cells.
- tests: added diff regression coverage ensuring CUP re-anchor occurs after non-ASCII width-1 cells.

## 1.3.3 — 2026-02-12

### Changed

- core/init: added best-effort terminal restore hooks for assert-abort cleanup and process-exit paths in addition to normal destroy lifecycle.
- platform/posix: output writes now suppress SIGPIPE termination and return `ZR_ERR_PLATFORM` on broken-pipe failures.
- platform/posix: added explicit non-TTY mode (`ZIREAEL_POSIX_PIPE_MODE=1`) with deterministic raw-mode no-op behavior and fixed `80x24` size reporting.
- platform/win32: output-writability capability/runtime behavior is now deterministic across handle classes and manual override states.

### Added

- tests: added `unit/test_engine_restore_hooks.c` to lock abort/exit restore wiring behavior.
- tests: expanded POSIX integration coverage for broken-pipe output and explicit non-TTY pipe-mode scenarios.
- tests: expanded Win32 capability integration coverage for output-writable parity across char/pipe/file handle classes.

## 1.3.2 — 2026-02-12

### Changed

- core/drawlist: `engine_submit_drawlist()` now enforces create-time negotiated drawlist version and returns `ZR_ERR_UNSUPPORTED` on mismatches before any staging mutation.
- unicode: GB11 boundary handling is anchored to the immediate `ZWJ` boundary; `EP ZWJ Extend EP` now breaks before trailing `EP` per pinned boundary policy.

### Added

- tests: added/updated regression coverage for negotiated drawlist-version mismatch no-partial-effects and GB11 `EP ZWJ Extend EP` boundary behavior.

## 1.3.1 — 2026-02-12

### Added

- tests: expanded terminal edge-case coverage for higher CSI-tilde function keys, additional SGR mouse variants, unicode ZWJ/VS16 width policy vectors, wrap/tab boundary behavior, and mixed invalid/valid UTF-8 progression.
- tests: added Win32 ConPTY integration coverage for capability overrides (color clamp matrix, focus/output-writable overrides, and SGR attribute-mask parsing/precedence).

### Changed

- core: focus key events (`ZR_KEY_FOCUS_IN` / `ZR_KEY_FOCUS_OUT`) are now gated by runtime config and backend capability before event packing.
- tests: strengthened drawlist/diff limit and terminal-state assertions, including ANSI16 SGR emission and cursor-hide VT output vectors.

## 1.3.0 — 2026-02-12

### Added

- input: normalized focus-in/focus-out handling via `ESC [ I` / `ESC [ O` and new public key enums for focus events.
- input: CSI-u and modifyOtherKeys parsing coverage with deterministic fallback behavior for malformed/partial sequences.
- platform: new `ZIREAEL_CAP_FOCUS_EVENTS` and `ZIREAEL_CAP_SGR_ATTRS_MASK` capability overrides.

### Changed

- platform: expanded truecolor and terminal capability heuristics across POSIX and Win32 backends.
- platform: focus event mode is now enabled/disabled with raw-mode enter/leave when supported.
- diff: attribute emission now respects backend-reported `sgr_attrs_supported` instead of assuming all SGR attrs.

## 1.2.5 — 2026-02-12

### Changed

- core/platform: tightened terminal-state and capability handling across diff, input parsing, and backend capability reporting for edge-case resilience.
- platform: raw-mode leave now performs explicit scroll-region and SGR resets on POSIX and Win32 paths.

### Fixed

- core: force cursor-position re-sync (`CUP`) when cursor position validity is unknown, including no-damage frames with cursor position set to “do not change”.
- core: bracketed paste parsing now respects runtime config and backend capability gates.
- platform: `color_mode` is backend-detected and clamped against wrapper request instead of mirroring requested mode.

## 1.2.4 — 2026-02-11

### Changed

- core: refactored drawlist `DRAW_TEXT_RUN` validation into focused helpers for span-table reads, blob framing checks, and per-segment slice validation (no behavior change).
- docs: synchronized drawlist module/ABI pages with the deterministic three-phase `DRAW_TEXT_RUN` blob validation flow.

### Fixed

- unicode: treat keycap emoji sequences (`[0-9#*] U+FE0F? U+20E3`) as emoji in grapheme width policy so wide terminals stay cell-aligned.

## 1.2.3 — 2026-02-06

### Added

- core: added targeted unit coverage for diff hotpath telemetry (sweep vs damage selection, scroll-opt attempt/hit, and collision-guard counters).

### Changed

- core: phase 2 diff hotpath tuning now reuses row hashes across committed frames, uses deterministic adaptive sweep thresholds, and applies row-indexed damage coalescing to reduce coalescing scan cost.
- docs: expanded diff renderer module documentation with row-hash reuse lifecycle, adaptive threshold policy, and internal telemetry semantics.

### Fixed

- core: invalidates reused row-hash cache state on present failure paths (render/write error before commit) so failure recovery cannot reuse transient indexed-coalescing scratch state.
- core: paste enqueue allocation now returns `ZR_ERR_LIMIT` instead of asserting when payload storage cannot be reserved, preserving deterministic bounded failure behavior.

## 1.2.2 — 2026-02-06

### Added

- Perf benchmark target `zireael_perf_diff_hotpath` for repeatable diff/write/bytes measurements across sparse, dense, scroll-like, and style-churn scenarios.

### Changed

- core: diff renderer now supports per-line hash/dirty cache, adaptive sparse-vs-sweep selection, and improved scroll detection heuristics to reduce hot-path work.
- core: present path now records diff and write timing metrics to make regressions observable in CI and local profiling.
- win32: output writable waiting now handles pipe-like handles conservatively and reports unsupported wait capability explicitly.

### Fixed

- core: damage-span coalescing now preserves correctness when incoming dirty spans are not x-sorted.
- core: SGR delta emission now falls back cleanly so style-only transitions never emit partial `ESC[` control prefixes.
- tests/perf: removed 128-bit division usage that broke clang-cl linking (`__udivti3`) and replaced it with overflow-safe integer mean math.

## 1.2.1 — 2026-02-06

### Added

- Integration coverage for cross-thread `engine_post_user_event()` wake behavior on POSIX PTY and Win32 ConPTY paths.
- Optional ThreadSanitizer support in build/CI (`ZIREAEL_SANITIZE_THREAD`, `posix-clang-tsan` presets, and Linux TSan workflow job).

### Changed

- Clarified teardown/threading contract docs for `engine_destroy()` and `engine_post_user_event()` across ABI reference and FAQ pages.
- Logger sink installation/write path now snapshots sink state under internal synchronization before calling callbacks.

### Fixed

- core: closed `engine_destroy()` vs `engine_post_user_event()` lifetime race by gating new post calls during teardown and draining in-flight post calls before free.
- posix: removed cross-thread data races in SIGWINCH/self-pipe global state (`wake_write_fd`, pending flag) using C11 atomics.
- integration tests: stabilized posted-user-event detection under unrelated resize/tick noise for deterministic CI behavior.

## 1.2.0 — 2026-02-06

### Added

- Release automation SemVer/tag guard script and workflow validation to enforce tag/version/changelog consistency before publish.

### Changed

- Documented project lifecycle status as **alpha** in wrapper-facing docs and release guidance.
- Hardened fuzz smoke corpus coverage and warning-as-error parity across Linux and Windows CI toolchains.

### Fixed

- posix: signal-safety UB in SIGWINCH handler — previous-handler chaining now uses only `sig_atomic_t` and async-signal-safe state.
- core: `engine_create()` now rejects `wait_for_output_drain=1` early when the backend lacks `supports_output_wait_writable`, instead of failing every `engine_present()` call.
- core: `engine_set_config()` now also rejects enabling `wait_for_output_drain` on unsupported backends, preserving no-partial-effects runtime behavior.
- win32: mouse tracking now enables drag (`?1002h`) and any-motion (`?1003h`) modes for parity with POSIX backend.
- debug trace: hardened counter overflow handling and expanded tests/docs for trace record query behavior.

## 1.2.0-rc5 — 2026-02-03

### Fixed

- posix: fall back to `/dev/tty` when stdio isn't a tty (#17)

## 1.2.0-rc4 — 2026-02-03

### Fixed

- posix: decode function keys and enable richer mouse tracking (#16)

## 1.2.0-rc3 — 2026-02-03

### Fixed

- core: treat SGR mouse motion-without-buttons (e.g. `b=35` with any-event tracking) as `ZR_MOUSE_MOVE` rather than a spurious `ZR_MOUSE_UP`.

## 1.2.0-rc2 — 2026-02-03

### Fixed

- core: parse common CSI/SS3 key sequences (including parameterized arrows like `ESC [ 1 ; 5 A`) so ArrowUp/Down/Left/Right work reliably across terminals.
- core: parse SGR mouse (`DECSET ?1006`) sequences into `ZR_EV_MOUSE` events (down/up/drag/wheel) for interactive UIs.
- win32: honor `KEY_EVENT_RECORD.wRepeatCount` when translating console input records into the byte stream consumed by the core parser.

## 1.2.0-rc1 — 2026-02-03

### Added

- engine: debug trace system (`engine_debug_*`) for capturing and querying diagnostic records (frames, drawlists, and optional drawlist byte capture) via a bounded ring buffer.
- engine: bump Engine ABI pins to `1.1.0` for the new debug API surface (wrappers must request the updated ABI in `zr_engine_config_t`).

## 1.1.1-rc4 — 2026-02-03

### Fixed

- engine: enqueue an initial `ZR_EV_RESIZE` during `engine_create()` so wrappers can size their viewport correctly on the first frame (avoids stale wrapper-side terminal size at startup).
- posix: enable synchronized output (`DEC ?2026`) in Rio terminal for tear-free full-screen updates.

## 1.1.1-rc3 — 2026-02-03

### Fixed

- engine: detect terminal resize even when `engine_poll_events(0, ...)` times out (best-effort size check on timeout to avoid missed resizes when SIGWINCH delivery is disrupted).

## 1.1.1-rc2 — 2026-02-03

### Fixed

- engine: emit `ZR_EV_TICK` periodically from `engine_poll_events()` (bounded by `target_fps`) so wrappers can rely on non-zero `dt_ms` ticks even without input.
- engine: when a tick is due, drain immediately-available input before emitting the tick so input is not delayed by one poll.

## 1.1.1-rc1 — 2026-02-02

### Fixed

- Go PoC: sync `zr_engine_config_t` mirror with `zr_limits_t.diff_max_damage_rects` and `wait_for_output_drain`.
- Go PoC runner: force a rebuild (`go run -a`) to avoid stale cgo builds after header/ABI changes.

## 1.1.0 — 2026-02-02

### Added

**Drawlist v2**
- `SET_CURSOR` opcode for explicit cursor control (position, shape, visibility, blink)
- Cursor shapes: block (0), underline (1), bar (2)
- Backward compatible: v1 drawlists still accepted

**Synchronized Output**
- Frames wrapped in `CSI ?2026h` / `CSI ?2026l` for tear-free rendering
- Auto-enabled when terminal supports it (`supports_sync_update` capability)

**Scroll Region Optimization**
- Detects vertical scroll patterns in framebuffer changes
- Uses `DECSTBM + SU/SD` terminal sequences for bulk scrolling
- Reduces output from O(rows) to O(1) for scroll operations
- Controlled via `enable_scroll_optimizations` config flag

**Damage Rectangle Tracking**
- Tracks changed regions as coalesced rectangles
- Diff renderer skips unchanged areas
- Configurable via `diff_max_damage_rects` limit
- Metrics: `damage_rects_last_frame`, `damage_cells_last_frame`, `damage_full_frame`

**Enhanced Capability Detection**
- `supports_sync_update` — synchronized output protocol
- `supports_scroll_region` — DECSTBM scroll regions
- `supports_cursor_shape` — DECSCUSR cursor shapes
- `supports_output_wait_writable` — non-blocking output readiness

**Metrics Additions**
- `damage_rects_last_frame` — rectangle count in last frame
- `damage_cells_last_frame` — total damaged cells
- `damage_full_frame` — flag indicating full redraw

### Changed

- `zr_diff_render()` signature extended for damage tracking and cursor state
- `zr_limits_t` now includes `diff_max_damage_rects`
- `plat_caps_t` extended with new capability fields

## 1.0.0-rc1 — 2026-02-02

- Initial public preview release (Engine ABI v1; Drawlist v1; Event Batch v1).
- Multi-platform release artifacts for Linux/macOS/Windows.

## 1.0.0 — 2026-02-01

- Initial public engine ABI v1 (drawlist v1, event batch v1).
