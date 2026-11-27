# Architecture

## Block diagram

```
                 ┌──────────────────────────────────────────────────────────┐
                 │                      ESP32-S3 (Zephyr 4.5)               │
 HC-SR501  OUT ──┤ GPIO IRQ                                                 │
  (3-pin)  VCC ──┤ 5V                       ┌────────────────────────────┐  │
           GND ──┤ GND                      │        main.c              │  │
                 │                          │  state machine (single     │  │
 OV5640 DVP ────┤ esp32-dvp  ── video API ──┤  thread, event queue)      │  │
 OV5640 SCCB ───┤ i2c0 (ovti,ov5640)        │                            │  │
                 │                          │  MOTION → capture → detect │  │
 Buzzer ─────────┤ GPIO (NPN)               │  → person? buzzer 4000 ms  │  │
                 │                          └───────┬───────────┬────────┘  │
                 │                    events.c (msgq) │           │ vtable    │
                 │                    pir.c  buzzer.c │    ┌──────┴─────────┐ │
                 │                                    │    │ detector backend│ │
                 │                                    │    │ mock | tflite  │ │
                 │  8 MB PSRAM: TFLM arena (~2.4 MB)  │    │ | executorch   │ │
                 │  Flash (XIP): pg_model_blob[]      │    └────────────────┘ │
                 └──────────────────────────────────────────────────────────┘
                                            │ console (UART 115200, tagged lines)
                                            ▼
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
| Backend: TFLM | `app/src/detector_tflite.cpp` | interpreter, ops, quantization, PSRAM arena |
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
5. **Model input contract**: RGB565 captures are resized to interleaved NHWC
   RGB888 (`RGBRGB...`), then quantized or converted by the selected backend.
   Planar CHW buffers are never passed directly to an NHWC model tensor.

## Memory layout (ESP32-S3 target)

| Region | Used for |
|---|---|
| Flash (XIP via cache) | code, `pg_model_blob[]` (~3 MB int8 SSD) |
| PSRAM (8 MB, `CONFIG_ESP_SPIRAM`) | static `.ext_ram.bss`: TFLM arena `PG_TFLM_ARENA_BYTES` (2.4 MB), detector scratch (270–288 KB) |
| SRAM | threads, stacks (main 16 KB for backends with C++), msgq, video buffer pool |
