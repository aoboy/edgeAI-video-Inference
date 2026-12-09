# person-guard

GOOUUU ESP32-S3-CAM (ESP32-S3-N16R8) + Zephyr RTOS security sentinel: an AM312
Mini PIR trips the DVP camera (OV5640 on the connected unit), an on-device neural detector (person + 5
common objects) runs on the captured frame, and the KY-012 active buzzer sounds
for **4 seconds** when a **person** is seen.

Two interchangeable detection stacks are built from one codebase:

| Image | Backend | Model | Notes |
|---|---|---|---|
| `build/tflite`    | TensorFlow Lite for Microcontrollers | COCO SSD int8 (`voc6_ssd_int8.tflite`) | runs on the ESP32-S3 target |
| `build/executorch`| ExecuTorch (portable kernels)        | `.pte` exported from the same graph  | phase 1: real 1.5.1 runtime in a standalone host harness, portable stub + mock on target — see `docs/executorch.md` |
| `build/mock`      | Mock detector + synthetic frames     | none                                 | no-model CI/demo path, always green |

**Phase 1 (this repo):** everything is visible on the console as tagged log
lines (`[PG][IR]`, `[PG][CAM]`, `[PG][DET]`, `[PG][BUZ]`, `[PG][SYS]`).
JPEG/MP4 capture and streaming come in phase 2 (see `docs/roadmap.md`).

---

## Hardware

| Part | Choice | Interface |
|---|---|---|
| MCU/board | GOOUUU ESP32-S3-CAM, ESP32-S3-N16R8 (Xtensa LX7, 16 MB flash, 8 MB octal PSRAM) | `esp32s3_eye` base + `goouuu_esp32s3_cam.overlay` |
| PIR | AM312 Mini PIR (VCC / OUT / GND) | **OUT → GPIO47**, interrupt, active HIGH |
| Camera | OV5640 (connected unit, DVP 8-bit + SCCB) | Zephyr `video` API; GOOUUU pin map matches `esp32s3_eye`, `CONFIG_VIDEO_OV5640=y`; OV2640 variant also supported |
| Buzzer | KY-012 active buzzer module | **S → GPIO21**, 250 ms pattern for 4 s |
| Serial | CH340 USB-UART | UART0 GPIO43/44, `/dev/ttyUSB0`, 115200 8N1 |

Pinout, power and wiring details are in [`docs/wiring.md`](docs/wiring.md).
Board adaptation lives in
[`app/overlays/goouuu_esp32s3_cam.overlay`](app/overlays/goouuu_esp32s3_cam.overlay)
(16 MB flash layout + UART0 console); sensor/peripheral pins live in
[`app/overlays/pg_hardware.overlay`](app/overlays/pg_hardware.overlay).

## Repository layout

```
person-guard/
├── Makefile               # one-shim entry point: make setup / tflite / executorch / demo / flash
├── AGENTS.md              # instructions for AI coding agents working on this repo
├── app/                   # the Zephyr application (single app, Kconfig-selected backend)
│   ├── CMakeLists.txt     # picks detector_*.c(pp) source set from CONFIG_PG_BACKEND_*
│   ├── Kconfig            # backend choice, buzzer timing, thresholds
│   ├── prj.conf           # common config (logging, GPIO, libc, C++)
│   ├── cfg/               # tflite.conf / executorch.conf / mock.conf / hw.conf
│   ├── include/pg/        # public headers (detector vtable, events, camera, ...)
│   ├── src/               # main.c state machine + hardware + detectors
│   └── overlays/          # GOOUUU board, AM312/KY-012 wiring, OV5640 sensor overlay
├── env/
│   ├── setup_env.sh       # fresh-machine fallback; reuses active west/SDK
│   └── download_models.sh # fetches/verifies the COCO SSD int8 model
├── tools/
│   ├── blobify.py         # .tflite / .pte -> 16-byte-aligned C array for embedding
│   ├── export_executorch.py  # torch.export -> ExecuTorch .pte (host)
│   ├── executorch_smoke.cpp  # real 1.5.1 C++ runtime + decoder probe
│   └── run_executorch_smoke.sh
├── tests/host/            # pure-C pipeline and C++ SSD decoder tests, no hardware
├── skills/                # agent skills: build, flash-monitor, models, bench, graphify
├── memory/                # project-state.md, decisions.md, constraints.md (agent memory)
├── docs/                  # architecture, wiring, model-pipeline, executorch, graphify, known-issues, roadmap
└── models/                # downloaded/embedded model blobs (git-ignored)
```

## Quickstart (Xubuntu 26.04 LTS)

```bash
# 1. Reuse the installed Zephyr environment (see docs/environment.md).
#    `make setup` is only a fresh-machine fallback.
workon zephyr_rtos
make env-check

# 2. Model A (one-time): fetch the pinned TF1 graph and export the validated
#    6.0 MB full-integer SSD with the existing TensorFlow environment.
make models          # fetches the TF1 graph (required by the export)
make export-tflite   # INPUT_SIZE=224 by default
make blob

# 3a. No hardware? Full pipeline demo in the console (native_sim).
#     Runs for 20 s by default; Ctrl-C stops early.
make demo
DEMO_TIMEOUT=45 make demo   # any positive seconds, fractions allowed

# 3b. Hardware diagnostic: real OV5640 + simulated motion + I2C/GPIO shell
make bringup-ov5640
make flash-bringup-ov5640

# 3c. Real camera + real TFLM with a simulated PIR trigger (no warm-up).
#     Repeated 320x240 captures + inferences are verified (K18 resolved).
make tflite-ov5640-sim
make flash-tflite-ov5640-sim

# 3d. Verify real ExecuTorch 1.5.1 runtime + four-output model contract:
make execu-host

# 3e. Firmware images
make tflite          # -> build/tflite/zephyr/zephyr.elf  (TFLM, OV2640 variant)
make tflite-ov5640   # -> build/tflite-ov5640/zephyr/zephyr.elf (production sensor)
make executorch      # -> build/executorch/zephyr/zephyr.elf (ExecuTorch backend)
make all             # both, plus the mock image used by CI

# 3f. Release gate (no board): host tests + demo + every target image
make check

# 4. Flash + monitor (flash targets build their image first if needed)
make flash-tflite    # CH340 on /dev/ttyUSB0
make monitor         # 115200 8N1; override with MONITOR_PORT=...
```

Everything the user asked to be visible in phase 1 lands on the console:

```text
[00:00:02.104,000] <inf> person_guard: [PG][SYS] person-guard v0.1.0 backend=tflite-micro board=esp32s3_eye/esp32s3/procpu hw="GOOUUU ESP32-S3-CAM (ESP32-S3-N16R8)"
[00:00:02.110,000] <inf> person_guard: [PG][SYS] model voc6_ssd_int8.tflite 2957296 B, arena 2457600 B
[00:00:02.120,000] <inf> person_guard: [PG][IR ] armed, waiting for motion (warm-up up to 60 s on power-on)
[00:00:19.412,000] <inf> person_guard: [PG][IR ] motion detected
[00:00:19.413,000] <inf> person_guard: [PG][CAM] capture start 320x240 RGB565
[00:00:19.531,000] <inf> person_guard: [PG][CAM] frame ok: 153600 B in 118 ms
[00:00:19.532,000] <inf> person_guard: [PG][DET] inference start (300x300 int8)
[00:00:19.944,000] <inf> person_guard: [PG][DET] person 0.94 bbox=[64,28,190,220] 412 ms
[00:00:19.945,000] <inf> person_guard: [PG][DET] bottle 0.71 bbox=[210,150,268,236] (not a person: no alarm)
[00:00:19.946,000] <inf> person_guard: [PG][BUZ] person detected -> buzzer ON 4000 ms (250 ms pattern)
[00:00:23.950,000] <inf> person_guard: [PG][BUZ] off
[00:00:23.951,000] <inf> person_guard: [PG][SYS] loop 4539 ms | det: person 1/1 | avg inf 412 ms
```

## Classes

VOC-6 subset of COCO (requested): `person`(0), `bicycle`(1), `car`(2),
`cat`(16), `dog`(17), `bottle`(39). Any other COCO id is reported as
`object`; only `person` above `CONFIG_PG_DET_THRESHOLD_PCT` (default 60 %)
triggers the 4-second buzzer.

ExecuTorch has two host paths: `make execu-host` verifies the installed 1.5.1
runtime and four-output contract without downloading weights; `make export-pte`
is the experimental full torchvision export.

```bash
workon pytorch_cu132
make execu-host
make export-pte
deactivate
```

The wheel ships shared x86-64 libraries, so real ExecuTorch runs in the
standalone harness rather than inside Zephyr's static `native_sim` image. See
[`docs/executorch.md`](docs/executorch.md) and
[`docs/environment.md`](docs/environment.md) for contracts and versions.

## Agent tooling in this repo

- [`AGENTS.md`](AGENTS.md) — start every agent session here.
- [`skills/`](skills/) — build, flash-monitor, models, bench, graphify recipes.
- [`memory/`](memory/) — durable agent memory: current state, decisions (with
  rationale), hard constraints.
- `graphify` — assessed in [`docs/graphify.md`](docs/graphify.md): a local-first
  knowledge-graph index for coding agents that can cut context/token spend on
  larger repos; the short verdict and an integration recipe live there.

## License

MIT — see [LICENSE](LICENSE).
