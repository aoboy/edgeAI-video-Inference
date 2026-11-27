# AGENTS.md — how AI agents should work in this repository

Read this file first in every session. It is short on purpose; the deep
context lives in `memory/` and `docs/`.

## Mission

ESP32-S3-CAM + Zephyr RTOS: HC-SR501 PIR triggers the OV5640 camera, a neural
detector classifies the frame (person + bicycle/car/cat/dog/bottle), and the
buzzer beeps 4 s when a person is detected. Phase 1 = detection is visible on
the console only. Two firmware variants from one app: **TFLite-Micro** and
**ExecuTorch** (phase 1: real runtime in a standalone host harness,
portable+mock on target).

## Commands

| Task | Command |
|---|---|
| Bootstrap env | `make setup` (fresh machines only; reuses active west + installed SDK) |
| Fetch model | `make models` |
| Build TFLM image | `make tflite` |
| Build ExecuTorch image | `make executorch` (target stub) |
| Verify source ExecuTorch runtime | `make execu-host` (real 1.5.1 C++ harness) |
| Build mock image | `make mock` |
| Run console demo, no hardware | `make demo` (native_sim, `DEMO_TIMEOUT=20`, Ctrl-C stops) |
| Host unit path | `make test-host` (pure-C pipeline + C++ SSD decoder suites) |
| Flash / monitor | `make flash-tflite`, `make monitor` |

Never run `west init/update` by hand; `env/setup_env.sh` owns fresh workspace
layout (`~/zephyrproject`, manifest repo = zephyr v4.5.0, tflite-micro enabled
via `manifest.project-filter`). On the configured workstation, activate the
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
- `app/overlays/pg_hardware.overlay` — PIR + buzzer GPIOs (user-editable).
- `app/src/` — `main.c` state machine; pure/portable logic must stay in
  `labels.c`, `stats.c`, `preprocess.c`, `detector_mock.c` (compiled unchanged
  by `tests/host/`).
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
- Devicetree nodes: PIR under `gpio-keys` (nodelabel `pir`), buzzer under
  `gpio-leds` (nodelabel `buzzer`). Guard all DT use with
  `DT_NODE_EXISTS()` so mock/host builds compile without them.
- Model blobs are generated: never hand-edit `app/src/generated/`; regenerate
  with `make blob`.

## Guardrails

1. **`make demo` and `make test-host` must stay green** — they are the
   no-hardware contract. If your change breaks them, fix before committing.
2. Never commit model weights (`.tflite`, `.pte`, tarballs); `models/` and
   `app/src/generated/` are git-ignored by size/content patterns.
3. Do not "fix" the HC-SR501 warm-up: the PIR is unreliable for ~60 s after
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

## Definition of done for a code change

- [ ] `make demo` runs end-to-end on native_sim, console shows IR → CAM → DET → BUZ.
- [ ] `make test-host` passes.
- [ ] `make tflite` (and `make executorch`) still build for
  `BOARD=esp32s3_eye/esp32s3/procpu`.
- [ ] New Kconfig options documented in `app/Kconfig` help text.
- [ ] `memory/project-state.md` updated (one line: what changed, date).
