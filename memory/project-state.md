# project-state.md — what is done, what is next (agent memory)

## Status snapshot (updated 2026-12-05)

- 2026-12-04: real on-device model-A inference works on the GOOUUU through the
  canonical 7.3 MB int8 SSD + TFLM + ESP-NN path. `make tflite-simcam` measures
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
  in 5,958 ms (no detections). Only the first frame per boot completes (K18);
  failed DMA/CAM/sensor restart experiments were reverted. Production keeps
  the physical PIR and 60 s warm-up.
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

- G1: resolved 2026-12-04 — `models/voc6_ssd_int8.tflite` is a validated 7.3 MB
  full-integer model (SHA-256 in docs/model-pipeline.md) and runs on target;
  weights remain git-ignored. The stock Google SSD is reference-only.
- G2: ExecuTorch executes for real in the standalone C++ host harness only;
  target build is a documented stub (no mainline Xtensa backend). The wheel's
  shared x86-64 libraries cannot link into native_sim. Phase 3 item.
- G3: resolved 2026-11-27 — exact GOOUUU pins wired: AM312 GPIO47, KY-012
  GPIO21; board overlay selects UART0 `/dev/ttyUSB0` and 16 MB flash.
- G4: the connected OV5640 produces one valid DVP frame per boot (K8), including
  a real-camera TFLM inference, but the second frame times out (K18). Continuous
  capture is not yet solved; the original OV2640 driver mismatch is resolved.
- G5: resolved 2026-11-27 — target fragments use the installed Zephyr video
  symbols and CPU-cluster board target; both images link.

## Benchmarks

- 2026-12-04, GOOUUU TFLM simcam, 240 MHz + QIO + 80 MHz octal PSRAM:
  preprocess 65 ms, invoke 5856 ms, decode 76 ms. Progression: 14.3 s reference
  kernels/40 MHz PSRAM/DIO → 9.3 s ESP-NN/80 MHz/QIO → 6.7 s internal scratch →
  5.856 s with int8 LOGISTIC LUT. Production latency with real camera input is
  not yet measurable (K8).
- 2026-12-05, real OV5640 320x240 frame + TFLM simulated trigger: capture
  153,600 B, end-to-end detect 5,958 ms, no detections in the presented scene.
  This is one real-camera inference per boot until K18 is fixed.

## Next actions (phase 2 candidates)

1. Fix repeat capture (K18): compare Zephyr's GDMA/LCD_CAM EOF/reload sequence
   with Espressif's `esp32-camera` implementation or validate the sensor in that
   reference runtime; do not retry the already-reverted restart experiments.
2. Reduce the 5.9 s invoke time with a smaller/faster SSD export; preserve the
   validated layout-C/host-parity checks when changing the graph.
3. JPEG capture → save/stream (phase 2, docs/roadmap.md).
4. Wi-Fi snapshot push (phase 2).
5. Pin ExecuTorch revision + CI job that runs `make execu-host`, `make
   export-pte`, and real-image eager-vs-PTE parity (phase 3).
