# project-state.md — what is done, what is next (agent memory)

## Status snapshot (updated 2026-11-27)

- 2026-11-27: documented and integrated the existing virtualenvwrapper stacks;
  `make env-check` verifies `zephyr_rtos`, and setup now reuses active West/SDK.
- 2026-11-27: restored native_sim compilation and corrected shared preprocessing
  from planar CHW to the interleaved NHWC RGB888 contract used by both models.
- 2026-11-27: corrected SSD dequantization, batched tensor indexing and box
  scaling; added C++ decoder coverage to `make test-host`.

- **Phase 1 — console detection: COMPLETE in code.** Full pipeline:
  PIR (HC-SR501, 3-pin) → camera (OV5640/DVP via Zephyr video API, or mock) →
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
- G2: ExecuTorch executes for real on host only; target build is a documented
  stub (no mainline Xtensa backend). Phase 3 item.
- G3: `pg_hardware.overlay` ships with PLACEHOLDER PIR/buzzer pins — user must
  set the two GPIO numbers per docs/wiring.md.
- G4: ov5640_template.overlay is an untested template; node labels must be
  matched against the actual board dts.
- G5: video driver Kconfig symbol names in app/cfg/hw.conf may need a rename
  against the pinned Zephyr tree (one-line fix, known-issues #K1).

## Benchmarks

(none yet — run skills/bench after first hardware bring-up and append here)

## Next actions (phase 2 candidates)

1. Real-image bring-up on the user's ESP32-S3-CAM (pins + ov5640 overlay).
2. JPEG capture → save/stream (phase 2, docs/roadmap.md).
3. Wi-Fi snapshot push (phase 2).
4. Pin ExecuTorch revision + CI job that runs `make export-pte` and a
   native_sim executorch demo (phase 3).
