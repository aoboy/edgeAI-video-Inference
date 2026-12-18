# project-state.md — what is done, what is next (agent memory)

## Status snapshot (updated 2026-12-05)

- 2026-12-04: real on-device model-A inference works on the GOOUUU through the
  canonical int8 SSD + TFLM + ESP-NN path. `make tflite-simcam` measures
  65 ms preprocess, 5856 ms invoke and 76 ms decode at 240 MHz/QIO/80 MHz PSRAM;
  synthetic-scene person score 0.035 matches host 0.031. The bit-exact int8
  LOGISTIC LUT removed ~0.84 s. Commits `a1d4a40`..`7a300a5` cover the enlarged
  partition, PSRAM mock frame, hardened runtime and ESP-NN build wiring.
- 2026-12-04: `make demo` and `make test-host` remain green; `make tflite` and
  `make executorch` build for the target. Added pinned, idempotent
  `env/fetch_esp_nn.sh` and hooked it into fresh-machine setup.
- 2026-12-04: model A is reproducible with `make models && make export-tflite`;
  the checked-in exporter regenerated the exact validated SHA-256, and the
  Zenodo downloader passed its pinned archive checksum/extraction test.
- 2026-12-05: the connected sensor is **OV5640** (`0x300a/0x300b = 0x56/0x40`),
  not OV2640. `make bringup-ov5640` captures the first 160x120 frame, and
  `make tflite-ov5640-sim` captures 320x240 then completes real TFLM inference
  in 5,958 ms (no detections). K18 is resolved by 16-byte-aligned buffers and
  enqueue re-arm: repeated 160x120 captures and three consecutive real 320x240
  TFLM inferences pass. Production keeps the physical PIR and 60 s warm-up.
- 2026-11-27: documented and integrated the existing virtualenvwrapper stacks;
  `make env-check` verifies `zephyr_rtos`, and setup now reuses active West/SDK.
- 2026-11-27: restored native_sim compilation and corrected shared preprocessing
  from planar CHW to the interleaved NHWC RGB888 contract used by both models.
- 2026-11-27: corrected SSD dequantization, batched tensor indexing and box
  scaling; added C++ decoder coverage to `make test-host`.
- 2026-11-27: moved TFLM arena and detector scratch from the small system heap
  to static 16-byte-aligned PSRAM `.ext_ram.bss` buffers on ESP32-S3.
- 2026-11-27: both target images now compile and link for
  `esp32s3_eye/esp32s3/procpu` (TFLM with temporary model fixture, ExecuTorch
  target stub); board/config/C++17/GPIO/include-path defects were fixed.
- 2026-11-27: ExecuTorch 1.5.1 exporter API and 320x320 uint8 NHWC/four-output
  contract fixed; `make execu-host` runs a real-runtime probe through the SSD
  decoder. Full torchvision export remains experimental and NMS-free.
- 2026-11-27: `make demo` is bounded by `DEMO_TIMEOUT` (default 20 s), stops on
  Ctrl-C, and uses a host-only 1 s PIR warm-up so the pipeline is visible.
- 2026-11-27: exact hardware fixed to GOOUUU ESP32-S3-CAM / ESP32-S3-N16R8:
  AM312 OUT on GPIO47, KY-012 signal on GPIO21, CH340 UART0 console on
  `/dev/ttyUSB0`, 16 MB flash layout and 8 MB PSRAM. A dedicated board overlay
  adapts the pin-compatible esp32s3_eye base.
- 2026-11-28: camera corrected to the fitted OV2640 2 MP. Live bring-up on
  2026-11-30 found it at `i2c1` address `0x3c`; the target uses
  `CONFIG_VIDEO_OV2640`. OV5640 is optional, non-target documentation only.
- 2026-11-30: live GOOUUU bring-up on `/dev/ttyUSB0`: UART0 CH340 works, flash
  verifies, OV2640 is detected/configured at `i2c1`/`0x3c`, PSRAM is 8 MB.
  Fixed buffer input type and DMA descriptor sizing. DVP capture still times
  out with no frame completion (K8), including 160x120, 10/20 MHz XCLK and
  explicit endpoint timing; camera data path/cable remains unresolved.

- **Phase 1 — console detection: COMPLETE in code.** Full pipeline:
  PIR (AM312, 3-pin) → camera (OV2640/DVP via Zephyr video API, or mock) →
  detector (TFLM COCO-SSD int8 | ExecuTorch portable+mock | mock) → buzzer
  4000 ms pattern → cooldown → re-arm. All output as tagged console lines.
- Two firmware images from one app: `make tflite`, `make executorch` (+ mock
  image), one Makefile shim over pure CMake/west builds. Both CMake and
  Makefile exist (user requirement).
- Host paths that need no hardware: `make demo` (native_sim full pipeline,
  simulated PIR) and `make test-host` (pure-C pipeline + C++ SSD decoder tests).
- Agent infra: AGENTS.md, 5 skills, this memory dir, graphify assessment +
  opt-in skill.

## Working / verified

- Repo structure, build plumbing, Kconfig choices, devicetree bindings
  (`pg,pir`, `pg,buzzer`), overlays.
- Pure core (labels/stats/preprocess/mock) is Zephyr-free and host-tested.
- Console tag contract in `include/pg/log_tags.h`.

## Known gaps (tracked, honest)

- G1: resolved 2026-12-04 — `models/voc6_ssd_int8.tflite` is a validated 6.0 MB
  full-integer model (SHA-256 in docs/model-pipeline.md) and runs on target;
  weights remain git-ignored. The stock Google SSD is reference-only.
- G2: ExecuTorch executes for real in the standalone C++ host harness only;
  target build is a documented stub (no mainline Xtensa backend). The wheel's
  shared x86-64 libraries cannot link into native_sim. Phase 3 item.
- G3: resolved 2026-11-27 — exact GOOUUU pins wired: AM312 GPIO47, KY-012
  GPIO21; board overlay selects UART0 `/dev/ttyUSB0` and 16 MB flash.
- G4: resolved 2026-12-08 — the connected OV5640 captures continuously, including
  starvation recovery, and repeated real-camera TFLM inferences pass (K18).
- G5: resolved 2026-11-27 — target fragments use the installed Zephyr video
  symbols and CPU-cluster board target; both images link.

## Benchmarks

- 2026-12-09, default 300x300 after bilinear resize: expect ~5182 ms invoke
  (same compute as before; bilinear adds <5 ms to preprocess).
- 2026-12-09, 224x224 input + class pruning + fast requantization, GOOUUU TFLM
  simcam, 240 MHz + QIO + 80 MHz octal PSRAM: preprocess **37 ms**, invoke
  **2908 ms**, decode 3–13 ms, total detect **2953 ms**; 592 MMAC; flash
  5.999 MB. Host person 0.84->0.76, 0.82->0.81.
- 2026-12-09, class-pruned model + ESP-NN fast requantization, GOOUUU TFLM
  simcam, 240 MHz + QIO + 80 MHz octal PSRAM: preprocess 65 ms, **invoke
  5187 ms** (5182 ms real camera), decode 5–15 ms; flash 6.00 MB; 1099 MMAC.
  Raw person scores unchanged by pruning and by SKIP_NUDGE.
- 2026-12-18: A/B on 3 captured real frames: nearest stretch scored 0.68-0.89
  vs bilinear 0.54-0.81 vs letterbox 0.48-0.75. Reverted detector preprocessing
  to nearest full-frame stretch (D-36); production reflashed.
- 2026-12-18: snapshot tooling fixes: 320x240 capture, PIR sim period 60 s and
  1 ms/line throttle so no log interleaves into the hex dump; driver
  'Frame dropped' warning demoted to debug.
- 2026-12-18: trace of a real person in front measured person scores 0.30-0.50
  (empty scene <=0.09, luma 78); threshold lowered 60 -> 40 and reflashed.
- 2026-12-18: reliability work: firmware per-class NMS (IoU 0.45) and
  PG_RETRY_ON_MISS (second fresh frame on a miss, TFLM only). Built, host
  suites pass, flashed production image; field retest pending.
- 2026-12-09: real detection confirmed (person 0.85); remaining misses traced
  to stale queued frames during 5 s inference. Capture now drains old frames
  and requires a fresh one (D-33/K21).
- 2026-12-09: preprocessing is now aspect-preserving letterbox (grey border,
  114) on top of bilinear, with the content rect used to map boxes back to the
  frame; host tests cover geometry and decoding. 300 stays the default input.
- 2026-12-09: field report of intermittent detection. Preprocessing now uses
  bilinear (not nearest) scaling, and INPUT_SIZE is back to 300 as default;
  224 is opt-in. Flashed and booting with the 300 model (sha 1192d21a...,
  arena 2278960 B). Aspect stretch (4:3 -> 1:1) remains; letterbox next.
- 2026-12-09: flash targets now depend on their build, so `make clean` followed
  by `make flash-<image>` builds instead of failing with "not a directory".
  The 224 model also shrinks the TFLM arena to 1323152 B (was 2301136 B).
- 2026-12-09: fixed `make models` short-circuiting when the final .tflite
  exists, which left `make export-tflite` with no source graph after a clean
  checkout; the script now always ensures the frozen graph, and the target
  fails with an actionable message. Re-export reproduces the 224 model
  byte-for-byte (sha f985c4f7...).
- 2026-12-09: model input reduced to 224x224 via regenerated anchors +
  predictor shapes: **invoke 2908 ms** (was 5182), preprocess 37 ms, total
  detect 2953 ms, 592 MMAC. Host person 0.84->0.76 / 0.82->0.81.
- 2026-12-09: added the RGB565 snapshot path (`make snapshot` /
  `flash-snapshot` / `fetch-snapshot`): 160x120 frame dumped with offsets,
  converted to snapshot.png. The vendored Zephyr OV5640 driver has no JPEG
  support, so JPEG was dropped in favour of a raw-dump + host-convert design;
  the log pipeline drops messages under the burst, hence printk + offsets.
- 2026-12-09: added `make check`, the automated Definition-of-Done gate: host
  suites, bounded demo, and all four target images, failing on the first
  error. Verified green in one run.
- 2026-12-09, `make bench` (tools/bench_serial.py) on the real-camera image:
  per-run total **5252 ms**, min=avg=max across runs; the harness resets the
  board, parses `tflm time:`/`tflm raw:`/`frame ok:` and exits non-zero on a
  short run or a trace-disabled production image.
- 2026-12-04, GOOUUU TFLM simcam, 240 MHz + QIO + 80 MHz octal PSRAM:
  preprocess 65 ms, invoke 5856 ms, decode 76 ms. Progression: 14.3 s reference
  kernels/40 MHz PSRAM/DIO → 9.3 s ESP-NN/80 MHz/QIO → 6.7 s internal scratch →
  5.856 s with int8 LOGISTIC LUT. Real-camera end-to-end detect is 5,958 ms.
- 2026-12-05, real OV5640 320x240 frame + TFLM simulated trigger: capture
  153,600 B, end-to-end detect 5,958 ms, no detections in the presented scene.
- 2026-12-08: three consecutive real-camera inferences at 15/30/45 s (each
  5,958 ms), plus repeated 160x120 captures and starvation recovery (K18 fixed).
- 2026-12-09: production PIR and buzzer initialization are verified, but the
  presented frame preview was black and the model had no detections, so the
  silent alarm was correct (K19). `tflite-ov5640-sim` now includes raw score
  traces and a one-shot ASCII frame preview for exposure/detection debugging.
- 2026-12-09: class heads pruned to VOC-6 in the exporter (5856→5351 ms,
  decode 76→6 ms, flash 7.31→6.00 MB) and `CONFIG_ESP_NN_SKIP_NUDGE` enabled
  (5351→5187 ms), all with unchanged device scores. Fixed
  PG_CLS_BOTTLE to 43 (COCO labelmap 44 − 1) while adding the column map.
- 2026-12-09: fixed premature alarm cancellation (K20) by waiting through
  unrelated PIR events for the real `ALARM_DONE`; a 2 s motion stress test now
  completes the full 4 s buzzer window instead of forcing idle.

## Next actions (phase 2 candidates)

1. Reduce the 5.19 s invoke time further: a smaller input needs the TF1
   object-detection API to regenerate the frozen graph (anchors are baked in),
   or a narrower backbone; gate every change with `make bench` and preserve
   layout-C/host-parity checks.
2. JPEG capture → save/stream (phase 2, docs/roadmap.md).
3. Wi-Fi snapshot push (phase 2).
4. Pin ExecuTorch revision + CI job that runs `make execu-host`, `make
   export-pte`, and real-image eager-vs-PTE parity (phase 3).
