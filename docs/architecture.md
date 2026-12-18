# Architecture

## Block diagram

```
       GOOUUU ESP32-S3-CAM / ESP32-S3-N16R8 (Zephyr 4.5, 16 MB flash)
┌──────────────────────────────────────────────────────────────────────────┐
│                                                                          │
│  AM312 OUT (GPIO47) ── GPIO IRQ          ┌────────────────────────────┐  │
│  AM312 VCC ─────────── 3.3 V             │        main.c              │  │
│  AM312 GND ─────────── GND               │  state machine (single     │  │
│                                           │  thread, event queue)      │  │
│  OV camera DVP ─────── esp32-dvp ────────┤                            │  │
│  OV camera SCCB ────── i2c1 GPIO4/5 ─────┤  MOTION → capture → detect │  │
│                                           │  → person? buzzer 4000 ms  │  │
│  KY-012 S (GPIO21) ─── GPIO output       └───────┬───────────┬────────┘  │
│                                                  │           │ vtable    │
│                                  events.c (msgq) │           │           │
│                                  pir.c  buzzer.c │    ┌──────┴─────────┐ │
│                                                  │    │ detector backend│ │
│  8 MB octal PSRAM: TFLM arena, frame buffers     │    │ mock | tflite  │ │
│  16 MB flash (XIP): code, 6 MB model blob      │    │ | executorch   │ │
└──────────────────────────────────────────────────┴────┴────────────────┘
                                           │ UART0 GPIO43/44 → CH340
                                           ▼ /dev/ttyUSB0, 115200 tagged lines
                                 [PG][SYS] [PG][IR ] [PG][CAM]
                                 [PG][DET] [PG][BUZ] [PG][STAT]
```

## State machine (main.c)

```
        ┌─────────┐  motion (PG_EV_MOTION, debounced, warm-up-suppressed)
        │  IDLE   │◄───────────────────────────────────────────────┐
        └────┬────┘                                                │
             │ motion                                              │
        ┌────▼─────┐   frame ok                                     │
        │ CAPTURE  │──────────────┐                                 │
        └──────────┘              │                                 │
        ┌─────────┐  detections   │ capture fail: log, re-arm ──────┤
        │ DETECT  │◄──────────────┘                                 │
        └────┬────┘                                                 │
             │ person ≥ threshold?                                  │
     no ─────┼───── yes                                             │
      │   ┌──▼───────────┐  beep pattern 250 ms / 4000 ms total      │
      │   │ ALARM        │────────────┐                             │
      │   └──────────────┘            │                             │
      │   ┌───────────────┐ ALARM_DONE│                             │
      │   │ COOLDOWN      │◄──────────┘  (PG_COOLDOWN_MS)            │
      │   └──────┬────────┘                                          │
      │          └───────────────────────────────────────────────────┤
      └──────────────────────────────────────────────────────────────┘
```

## Module map

| Module | File(s) | Responsibility |
|---|---|---|
| State machine | `app/src/main.c` | event loop, timing, alarm decision, stats printing |
| Event queue | `app/src/events.c` | ISR-safe msgq: `PG_EV_MOTION`, `PG_EV_ALARM_DONE` |
| PIR | `app/src/pir.c` | GPIO edge + debounce + warm-up suppression; sim timer on host |
| Buzzer | `app/src/buzzer.c` | work-queue beep pattern; posts `ALARM_DONE`; console-only fallback |
| Camera | `app/src/camera.c` / `camera_mock.c` | Zephyr video API buffer pump; synthetic frames on mock |
| Detector dispatch | `app/src/detector_dispatch.c` | vtable registry, backend-agnostic entry points |
| Backend: TFLM | `app/src/detector_tflite.cpp` | interpreter, ops, int8 EXP/LOGISTIC kernels, PSRAM arena |
| SIMD kernels | `$(WORKSPACE)/modules/lib/esp-nn` | ESP32-S3 ESP-NN, supplied as `ZEPHYR_EXTRA_MODULES` |
| Backend: ExecuTorch | `app/src/detector_execu.cpp` | portable runtime on host; documented stub on target |
| Backend: mock | `app/src/detector_mock.c` | deterministic schedule, no model |
| Shared decode | `app/include/pg/ssd_decode.hpp` | SSD output layouts A/B/C → `pg_detection` |
| Pure core | `labels.c stats.c preprocess.c` | no Zephyr; shared with host tests |
| Generated | `app/src/generated/` | `pg_model_blob[]` via `tools/blobify.py` |

## Key contracts

1. **Backend vtable** (`include/pg/detector.h`): `init(cfg)` + `detect(rgb565,
   w, h, out, max, &count)`. main.c never includes backend headers.
2. **Frame ownership**: `pg_camera_capture()` result is valid until the next
   capture — single consumer, no copies.
3. **Event contract**: producers never block; main loop drains one event at a
   time; alarm completion is an event, not a sleep-loop, so timing works with
   or without the buzzer GPIO.
4. **Console contract**: one line per fact, tags from `log_tags.h`, Kconfig
   numbers only (no magic constants in messages).
5. **Model input contract**: RGB565 captures are nearest-neighbour resized
   (full-frame stretch) into interleaved NHWC RGB888 (`RGBRGB...`), then
   quantized or converted by the selected backend. An A/B on captured frames
   showed nearest stretch scored higher than bilinear or letterbox on this
   quantized SSD (0.891 vs 0.562); letterbox helpers remain in preprocess.c
   but are not used by the detector. Planar CHW buffers are never passed
   directly to an NHWC model tensor.

## Memory layout (ESP32-S3 target)

| Region | Used for |
|---|---|
| Flash (16 MB N16R8, XIP via cache, QIO) | code and embedded `pg_model_blob[]` (6.0 MB int8 SSD) inside the 15,744 KiB `image-0` partition |
| PSRAM (8 MB octal, 80 MHz) | static `.ext_ram.bss`: TFLM arena `PG_TFLM_ARENA_BYTES` (2.4 MB), RGB888 input, mock frame, video pool |
| SRAM | threads, stacks (main 16 KB for backends with C++), msgq, kernel data, 48 KiB ESP-NN preferred scratch |

## Firmware variants

All variants use the same application and detector vtable. `make tflite` is the
OV2640 production variant; the connected unit uses `make tflite-ov5640`
(AM312, 60 s warm-up). `make tflite-simcam` keeps the real TFLM backend but
substitutes the synthetic camera and PIR, disables warm-up, and enables
raw-score timing and slow-op profiling. `make bringup-ov5640` uses the real
OV5640 with a mock detector and I2C/GPIO/video diagnostics;
`make tflite-ov5640-sim` combines that real camera with real TFLM and a
simulated PIR trigger. `make executorch` remains the documented portable target
stub; the real ExecuTorch runtime check is `make execu-host`.
