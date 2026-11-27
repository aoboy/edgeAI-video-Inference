---
name: pg-flash-monitor
description: Flash a person-guard image over USB and watch the phase-1 console (tagged log lines), including 115200 fallback and PIR warm-up expectations.
---

# Flash & monitor person-guard

## Steps

1. Flash the image you built:
   - `make flash-tflite` / `make flash-execu` / `make flash-mock`
   - Machine-readable: `west flash -d build/tflite`
   - If the runner fails, set the esptool port explicitly:
     `west build -d build/tflite -t menuconfig` → check `BOARD_RUNNER`/esptool
     options, or flash `build/tflite/zephyr/zephyr.bin` manually with esptool
     at 460800 baud (boot 115200), offset 0x0.
2. Watch the console:
   - `make monitor` (runner monitor) or `minicom -D /dev/ttyUSB0 -b 115200`
   - Expect the tag format: `[PG][SYS] [PG][IR ] [PG][CAM] [PG][DET] [PG][BUZ] [PG][STAT]`
3. Interpret the first minute correctly (HC-SR501):
   - PIR is unreliable for ~60 s after power-on; `[PG][IR ] motion during PIR
     warm-up ignored` is EXPECTED, not a bug.
   - Wave a hand at ~1 m after the warm-up line; you should see motion →
     frame → detections → (person) buzzer lines.
4. Exit minicom: `Ctrl-A x`. Exit runner monitor: `Ctrl-]`.

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| No console at all | wrong port (`ls /dev/ttyUSB* /dev/ttyACM*`), wrong baud (115200 8N1), or console routed to USB-CDC — check board overlay |
| `[PG][CAM] dequeue timeout` | DVP wiring/pinctrl mismatch on your carrier board; compare with `$ZEPHYR_BASE/boards/espressif/esp32s3_eye/esp32s3_eye.dts` |
| `[PG][DET] Invoke failed` | model uses an op not in the resolver or TFLite_Detection_PostProcess — docs/model-pipeline.md |
| Motion lines never appear | PIR pins wrong in `app/overlays/pg_hardware.overlay` (placeholders!) or OUT/VCC swapped — see docs/wiring.md |
