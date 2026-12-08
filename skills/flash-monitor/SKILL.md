---
name: pg-flash-monitor
description: Flash a person-guard image to the GOOUUU ESP32-S3-CAM over the CH340 UART and watch the tagged console, including AM312 warm-up expectations.
---

# Flash & monitor person-guard

## Steps

1. Connect the CH340 USB-C port; confirm the device:
   `ls -l /dev/ttyUSB0`. Native USB Serial/JTAG normally appears as
   `/dev/ttyACM0` and is not the phase-1 console.
2. Flash the image:
   - `make flash-tflite` / `make flash-execu` / `make flash-mock`
   - Defaults to `FLASH_PORT=/dev/ttyUSB0`; override with
     `make flash-tflite FLASH_PORT=/dev/ttyUSB1`.
   - Machine-readable:
     `west flash -d build/tflite --esp-device /dev/ttyUSB0`
3. Watch the console:
   - `make monitor` opens `/dev/ttyUSB0` at 115200 8N1.
   - Override with `make monitor MONITOR_PORT=/dev/ttyUSB1`.
   - Expected tags: `[PG][SYS] [PG][IR ] [PG][CAM] [PG][DET] [PG][BUZ]
     [PG][STAT]`.
4. Interpret the first minute correctly (AM312):
   - PIR is unreliable during its startup window; `[PG][IR ] motion during PIR
     warm-up ignored` is EXPECTED.
   - After warm-up, motion should produce frame → detections → (person) buzzer.
5. Exit picocom with `Ctrl-A Ctrl-X` (minicom equivalent: `Ctrl-A X`).

## Hardware bring-up image

`make bringup-ov5640 && make flash-bringup-ov5640` builds a diagnostic image
with the connected OV5640, mock detector and simulated motion. It exposes I2C
and GPIO shells plus sensor/DMA diagnostics. Expected boot: PSRAM 8 MB, sensor
16-bit ID `0x56/0x40`, then repeated valid frames. Buffers must be 16-byte
aligned; occasional starvation is recovered by enqueue re-arm (K18 resolved).

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| No console at all | wrong port (`/dev/ttyUSB0` vs `/dev/ttyACM0`), wrong baud, or board overlay missing UART0 chosen node |
| Permission denied on `/dev/ttyUSB0` | add the user to `dialout` and re-login |
| `[PG][CAM] dequeue timeout` | Recovery should log `stream restarted`; if it persists, inspect DMA buffer alignment and EOF status (K18) |
| Image does not fit / flash geometry warning | board overlay missing or 16 MB flash-size config missing |
| `[PG][DET] Invoke failed` | model uses an op absent from the resolver or TFLite_Detection_PostProcess — docs/model-pipeline.md |
| Motion lines never appear | AM312 OUT must be GPIO47, VCC 3.3 V, common GND — docs/wiring.md |
