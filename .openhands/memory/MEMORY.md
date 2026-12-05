# open-broadcast-encoder — project memory

## Build / test
- Branch worktree: `open-broadcast-encoder-liveobs` (branch `fix/live-observability`).
  Main checkout is NOT branch-switched per AGENTS.md.
- `cmake -S . -B build` then `cmake --build build -j$(nproc)`. Full suite:
  `ctest --test-dir build -j$(nproc)` → 468 tests, all pass. One test
  (`a leg going down does not end the stream`) SKIPs by design — it needs
  two live legs armed via `OBC_LEGDOWN_ADDRESS` / `OBC_LEGDOWN_LEGS`.
- New pkg-config target `gstreamer-pbutils` added in top CMakeLists for
  GstDiscoverer (used by test/source/basic_function_test.cpp).

## Codec / profile facts (expensive to rediscover)
- Encoder templates live in `source/encode/video_encoder.cpp`
  (`kEncoderTemplates[encoder][codec]`). H.264 must be pinned to
  `video/x-h264,profile=high` (4:2:0) on EVERY software/hardware path:
  x264enc defaults to high-4:4:4 and the raw testsrc path negotiates 4:4:4,
  which RTMP ingest + hardware decoders refuse. Profile is a CAPS field,
  not an x264enc property — pin it *after* the encoder element.
  VAAPI path on this box emits H.264 High Profile on all render nodes.
- `test/source/basic_function_test.cpp` is the E2E gate: drives the real
  `encode` class on `input_mode::testsrc` (no bridge/RIST), pulls buffers,
  validates MPEG-TS + H.264 profile with GstDiscoverer. It catches the
  4:4:4 regression (fails with "high-4:4:4").

## Timing/defect register mapping (video/research/*.md)
- The encoder ALREADY handles the livestream timing shapes well:
  - L1 absolute time kept: `apply_sync_clock` sets base_time=0, start-time NONE.
  - L4/L5: `raw_local.cpp` counts+logs wire ts rewinds / epoch resets / clamps
    (`ts_rewinds`, `ts_epochs`, `ts_clamped`) with rate-limited live status.
  - L10: explicit video-stall detection ("VIDEO STALLED" status while audio flows).
  - L8: `sync_clock` refuses a net clock >threshold from REALTIME and logs the
    fallback loudly; clock_trust.h holds the pure accept/refuse logic.
- Remaining production gap (shape 4 = "no gate"): no operator-facing preflight
  / self-test CLI in the encoder. Sync-across-units (L9) needs a hand clap/flash
  on the actual cameras — not derivable from code.

## RIST chain E2E (test/source/rist_chain_e2e_test.cpp)
- Full send chain on loopback in one test: real `encode` (testsrc, software H.264)
  -> production `transport` sender (setup_rist_sender + send_buffer, same calls
  run_loop makes) -> real `RISTNetReceiver` (Advanced profile, unconditional
  validateConnectionCallback) -> GstDiscoverer on delivered bytes. Asserts H.264
  High (4:2:0)+AAC survive the wire and encoder reaches `streaming`.
- Tagged [chain][live][integration]; needs transport_lib + encode_lib +
  open-broadcast-encoder_lib + gstreamer-pbutils. ~0.3s, ~250KB delivered.
- IMPORTANT: run_loop promotes starting->streaming on the first SENDBUF, not on
  pull. A test that pulls+sends must do that promotion itself or state stays
  `starting` (assert fails 1==2). Same contract basic_function_test mirrors.
