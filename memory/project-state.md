# project-state.md — what is done, what is next (agent memory)

## Status snapshot (updated 2026-11-27)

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
- 2026-11-28: camera corrected to the fitted OV2640 2 MP (`i2c1` address 0x30);
  it uses the base devicetree and `CONFIG_VIDEO_OV2640`. OV5640 is optional,
  non-target upgrade documentation only.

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

- G1: `voc6_ssd_int8.tflite` must be produced by the conversion recipe in
  docs/model-pipeline.md (stock Google SSD carries an op TFLM lacks).
- G2: ExecuTorch executes for real in the standalone C++ host harness only;
  target build is a documented stub (no mainline Xtensa backend). The wheel's
  shared x86-64 libraries cannot link into native_sim. Phase 3 item.
- G3: resolved 2026-11-27 — exact GOOUUU pins wired: AM312 GPIO47, KY-012
  GPIO21; board overlay selects UART0 `/dev/ttyUSB0` and 16 MB flash.
- G4: target camera is now confirmed as OV2640 and uses the base devicetree at
  `i2c1`/`0x30`; physical capture is still pending hardware bring-up. The
  OV5640 template is optional/non-target and unverified.
- G5: resolved 2026-11-27 — target fragments use the installed Zephyr video
  symbols and CPU-cluster board target; both images link.

## Benchmarks

(none yet — run skills/bench after first hardware bring-up and append here)

## Next actions (phase 2 candidates)

1. Real-image bring-up on the GOOUUU ESP32-S3-CAM: flash mock/TFLM image via
   `/dev/ttyUSB0`, verify UART console, AM312 GPIO47 and KY-012 GPIO21.
2. JPEG capture → save/stream (phase 2, docs/roadmap.md).
3. Wi-Fi snapshot push (phase 2).
4. Pin ExecuTorch revision + CI job that runs `make execu-host`, `make
   export-pte`, and real-image eager-vs-PTE parity (phase 3).
