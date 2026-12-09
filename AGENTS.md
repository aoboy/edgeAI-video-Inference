# AGENTS.md — how AI agents should work in this repository

Read this file first in every session. It is short on purpose; the deep
context lives in `memory/` and `docs/`.

## Mission

GOOUUU ESP32-S3-CAM (ESP32-S3-N16R8, 16 MB flash / 8 MB PSRAM) + Zephyr RTOS:
the AM312 PIR on GPIO47 triggers the DVP camera (the connected unit identifies
as **OV5640**, not the originally documented OV2640), a neural detector classifies
the frame (person + bicycle/car/cat/dog/bottle), and the KY-012 buzzer on GPIO21
beeps 4 s when a person is detected. Phase 1 = detection is visible on the CH340
UART0 console (`/dev/ttyUSB0`) only. Two firmware variants from one app:
**TFLite-Micro** and **ExecuTorch** (phase 1: real runtime in a standalone host
harness, portable+mock on target).

## Commands

| Task | Command |
|---|---|
| Bootstrap env | `make setup` (fresh machines only; reuses active west + installed SDK) |
| Fetch model | `make models` (Zenodo TF1 graph), `make export-tflite` (model A) |
| Build TFLM image | `make tflite` (requires ESP-NN, fetched by `make setup`) |
| Build TFLM diagnostic image | `make tflite-simcam` (real model, synthetic camera/PIR) |
| Build ExecuTorch image | `make executorch` (target stub) |
| Verify source ExecuTorch runtime | `make execu-host` (real 1.5.1 C++ harness) |
| Build mock image | `make mock` |
| Camera/hardware bring-up image | `make bringup-ov5640`, `make flash-bringup-ov5640` |
| Real OV5640 + real TFLM, simulated PIR | `make tflite-ov5640-sim`, `make flash-tflite-ov5640-sim` |
| Production OV5640 image | `make tflite-ov5640`, `make flash-tflite-ov5640` |
| Run console demo, no hardware | `make demo` (native_sim, `DEMO_TIMEOUT=20`, Ctrl-C stops) |
| Host unit path | `make test-host` (pure-C pipeline + C++ SSD decoder suites) |
| On-device timings | `make bench BENCH_RUNS=3` (needs a trace image + free serial port) |
| Camera snapshot | `make snapshot` + `make flash-snapshot` + `make fetch-snapshot` (PNG) |
| Release gate | `make check` (host tests + demo + every target image, no board) |
| Flash / monitor | `make flash-<image>` (builds it first if `build/` is missing), `make monitor` (`/dev/ttyUSB0`) |

Never run `west init/update` by hand; `env/setup_env.sh` owns fresh workspace
layout (`~/zephyrproject`, manifest repo = zephyr v4.5.0, tflite-micro enabled
via `manifest.project-filter`). It also runs `env/fetch_esp_nn.sh`, which pins
the ESP-NN extra module to `34e2631`; do not patch Zephyr's tflite-micro module
for ESP-NN. The reviewed GOOUUU DVP fixes are carried in `env/patches/` and
applied by `env/apply_zephyr_patches.sh`. On the configured workstation, activate the
existing environment with `workon zephyr_rtos` and verify it with
`make env-check`; do not run setup for routine builds. Use `pytorch_cu132` for
ExecuTorch export and `tensorflow` for TFLite conversion (`deactivate` to leave
an environment). See `docs/environment.md`.

## Layout map

- `app/` — the Zephyr application. One app, backend picked by Kconfig choice
  `PG_BACKEND_{MOCK,TFLITE,EXECUTORCH}`; `app/CMakeLists.txt` selects the
  matching `src/detector_*.c(pp)`.
- `app/cfg/*.conf` — Kconfig fragments per build; `Makefile` passes them via
  `EXTRA_CONF_FILE`.
- `app/overlays/goouuu_esp32s3_cam.overlay` — N16R8 flash partitions and UART0
  console; `pg_hardware.overlay` — AM312 GPIO47 and KY-012 GPIO21. Both are
  required for target builds; add `ov5640_template.overlay` for the connected
  OV5640 unit. Do not edit pins ad hoc.
- `app/src/` — `main.c` state machine; pure/portable logic must stay in
  `labels.c`, `stats.c`, `preprocess.c`, `detector_mock.c` (compiled unchanged
  by `tests/host/`).
- `env/` — fresh-machine setup, pinned ESP-NN fetch and reviewed Zephyr DVP
  patches; routine builds reuse the existing workspace instead of rerunning
  these scripts.
- `docs/` — architecture, wiring, model-pipeline, executorch, graphify,
  known-issues, roadmap. Update the relevant doc with any change that makes it
  stale.
- `memory/` — agent memory. **Read `memory/project-state.md` at session start;
  append decisions with rationale to `memory/decisions.md`; respect
  `memory/constraints.md`.**
- `skills/` — task recipes (build, flash-monitor, models, bench, graphify).

## Conventions

- Console lines use fixed tags so they are greppable:
  `[PG][SYS] [PG][IR ] [PG][CAM] [PG][DET] [PG][BUZ] [PG][STAT]`.
  Do not invent new tags; extend `include/pg/log_tags.h` instead.
- Times: buzzer duration/period come from Kconfig (`PG_BUZZ_MS` = 4000),
  never magic numbers.
- Detector code goes through the vtable in `include/pg/detector.h`
  (`pg_detector_register()` at init). `main.c` must not know which backend is
  compiled in.
- Devicetree nodes: `pg_pir` (`pg,pir`) and `pg_buzzer` (`pg,buzzer`) in
  `pg_hardware.overlay`. Guard all DT use with `DT_NODE_EXISTS()` so mock/host
  builds compile without them.
- Model blobs are generated: never hand-edit `app/src/generated/`; regenerate
  with `make blob`.

## Guardrails

1. **`make demo` and `make test-host` must stay green** — they are the
   no-hardware contract. If your change breaks them, fix before committing.
2. Never commit model weights (`.tflite`, `.pte`, tarballs); `models/` and
   `app/src/generated/` are git-ignored by size/content patterns.
3. Do not "fix" the AM312 warm-up: the PIR is unreliable for ~60 s after
   power-on; `pir.c` suppresses triggers during that window on purpose.
4. ExecuTorch on Xtensa has **no mainline backend** (phase 1 decision; see
   `memory/decisions.md` D-07 and `docs/executorch.md`). Do not advertise
   target-side ExecuTorch execution in docs or logs; the target image runs the
   portable stub and says so in `[PG][SYS]`. The installed wheel's shared
   x86-64 libraries cannot link into Zephyr `native_sim`; use `make execu-host`.
5. TFLM does not ship `TFLite_Detection_PostProcess`; the model pipeline must
   produce a graph whose post-processing is either baked in or replaced (see
   `docs/model-pipeline.md`). The stock Google SSD tarball is kept only for
   reference/EvalChk.
6. Keep log lines single-line (no multiline Kconfigs in output) — they feed a
   greppable phase-1 workflow and later a log parser.
7. Hardware is fixed: GOOUUU ESP32-S3-CAM, AM312 GPIO47, KY-012 GPIO21,
   UART0/CH340 `/dev/ttyUSB0`, DVP sensor identified as OV5640 (`0x56/0x40`).
   Preserve the 16 MB board overlay; the stock 4 MB partition table cannot
   hold the model image. Video buffers must use
   `video_buffer_aligned_alloc(..., 16, ...)` or DVP DMA stalls after frame 0.

## Definition of done for a code change

`make check` runs the first three items below and stops on the first failure.

- [ ] `make demo` runs end-to-end on native_sim, console shows IR → CAM → DET → BUZ.
- [ ] `make test-host` passes.
- [ ] `make tflite` and `make tflite-ov5640` (and `make executorch`) still build
  for `BOARD=esp32s3_eye/esp32s3/procpu` with the GOOUUU overlays.
- [ ] New Kconfig options documented in `app/Kconfig` help text.
- [ ] `memory/project-state.md` updated (one line: what changed, date).
