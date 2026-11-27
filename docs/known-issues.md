# Known issues & gotchas

## K1 — video driver Kconfig symbol names
`app/cfg/tflite.conf` / `app/cfg/executorch.conf` set
`CONFIG_VIDEO_ESPRESSIF_DVP=y` and `CONFIG_VIDEO_OV5640=y`.
If your pinned Zephyr tree renamed these (driver Kconfig files occasionally
do), the build fails with "unknown symbol". Fix: grep
`$ZEPHYR_BASE/drivers/video/Kconfig*` for `ESP32.*DVP` / `OV5640` and update
the two lines. One-minute fix, flagged here so it's not a mystery.

## K2 — ESP32-S3 DVP capture bug (upstream, fixed)
Zephyr issue #101995: OV2640 driver initialized but `video_dequeue()` timed out
on ESP32-S3 (sensor never streamed). Fixed upstream (PR #102875, landed on the
4.5-era tree). We pin **Zephyr v4.5.0** precisely so this fix is included. If
you move to an older release, capture will hang with `-11` timeouts.

## K3 — HC-SR501 warm-up
The PIR fires garbage for ~60 s after power-on. Firmware suppresses and logs
once. Do not "fix" the code when you see `[PG][IR ] motion during PIR warm-up
ignored` — that is the design working.

## K4 — TFLM lacks TFLite_Detection_PostProcess
The stock Google SSD tflite cannot run on tflite-micro as-is (custom op not
implemented). docs/model-pipeline.md is the mandatory recipe. Until a real
model exists, `make tflite` fails at the missing-blob check with a pointer to
that doc — deliberate, so nobody burns an hour on a mysterious link error.

## K5 — TFLM arena needs PSRAM
`AllocateTensors()` needs ~2.4 MB; ESP32-S3 SRAM is ~512 KB. Board must enable
`CONFIG_SPIRAM=y` (esp32s3_eye does). Symptom if missing: `[PG][DET] arena
alloc ... failed`. The buffer comes from the kernel heap at runtime — increasing
`CONFIG_PG_TFLM_ARENA_BYTES` beyond ~3 MB may exhaust PSRAM alongside the video
buffer pool; tune both together.

## K6 — ExecuTorch on target is a stub (phase 1)
No mainline Xtensa backend. Target image logs `[PG][EXECU] ... stub` and runs
mock detections. Real execution is host-only this phase. See
docs/executorch.md for the phase-3 plan. Don't remove the stub logs — they are
the honesty contract.

## K7 — OV5640 SCCB address variance
Most OV5640 modules answer at 7-bit `0x3c`; some boards (ID/SID pin strapping)
expose `0x36`/`0x3d`. If sensor init fails, scan the i2c bus and adjust
`reg = <...>` in the overlay.

## K8 — Carrier-board DVP pin maps differ
`esp32s3_eye`'s DVP pinctrl is not necessarily your carrier's. If capture
times out on hardware, diff your board's camera wiring against
`$ZEPHYR_BASE/boards/espressif/esp32s3_eye/esp32s3_eye.dts` and adjust the
overlay (docs/wiring.md §3). The firmware's error lines (`no zephyr,camera
chosen node`, `dequeue timeout`) are designed to tell you which side failed.

## K9 — Xubuntu 26.04 package drift
`env/setup_env.sh` pins behavior by *checking for tools* rather than assuming
package names never change. If an apt package name changed in 26.04, edit the
`APT_PKGS` array — nothing else in the project depends on distro specifics.

## K10 — `make demo` needs ~200 MB host RAM and SDL2 optional
native_sim builds with `libsdl2-dev` present can attach a display; without it,
the simulator runs headless — console output is the deliverable either way.
