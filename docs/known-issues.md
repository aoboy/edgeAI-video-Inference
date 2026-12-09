# Known issues & gotchas

## K1 — video driver Kconfig symbol names (resolved 2026-11-27)
Current Zephyr uses `CONFIG_VIDEO_ESP32`, `CONFIG_VIDEO_BUFFER_POOL_NUM_MAX`
and `CONFIG_VIDEO_BUFFER_POOL_HEAP_SIZE`; the older
`VIDEO_ESPRESSIF_DVP`/`VIDEO_BUFFER_POOL_NUM_VBUFS`/`SZ_MAX` names are gone.
The target fragments now use the current names. The connected GOOUUU unit was
later identified as OV5640 (K7), so its images append `cfg/ov5640.conf` and the
sensor overlay; the OV2640 variant keeps `CONFIG_VIDEO_OV2640`.

## K2 — ESP32-S3 DVP capture bug (upstream, fixed)
Zephyr issue #101995: OV2640 driver initialized but `video_dequeue()` timed out
on ESP32-S3 (sensor never streamed). Fixed upstream (PR #102875, landed on the
4.5-era tree). We pin **Zephyr v4.5.0** precisely so this fix is included. If
you move to an older release, capture will hang with `-11` timeouts.

## K3 — AM312 warm-up
The PIR fires garbage for ~60 s after power-on. Firmware suppresses and logs
once. Do not "fix" the code when you see `[PG][IR ] motion during PIR warm-up
ignored` — that is the design working.

## K4 — TFLM lacks TFLite_Detection_PostProcess
The stock Google SSD tflite cannot run on tflite-micro as-is (custom op not
implemented). docs/model-pipeline.md is the mandatory recipe. Until a real
model exists, `make tflite` fails at the missing-blob check with a pointer to
that doc — deliberate, so nobody burns an hour on a mysterious link error.

## K5 — TFLM arena needs PSRAM
`AllocateTensors()` needs ~2.4 MB; ESP32-S3 SRAM is ~512 KB. The GOOUUU N16R8
enables `CONFIG_ESP_SPIRAM=y` with 8 MB octal PSRAM. The arena and preprocessing scratch
are static `.ext_ram.bss` buffers, not system-heap allocations. Symptom if the
section is unavailable: a link-time overflow or `AllocateTensors` failure.
Increasing `CONFIG_PG_TFLM_ARENA_BYTES` beyond ~3 MB may exhaust PSRAM alongside
the video buffer pool; tune both together.

## K6 — ExecuTorch on target is a stub (phase 1)
No mainline Xtensa backend. Target image logs `[PG][EXECU] ... stub` and runs
mock detections. Real execution is limited to the standalone host harness this
phase (`make execu-host`). See docs/executorch.md for the phase-3 plan. Don't
remove the stub logs — they are the honesty contract.

## K7 — The connected camera is OV5640, not OV2640 (identified 2026-12-04)
The sensor responds at `i2c1` address `0x3c`. Its 8-bit OV2640 ID reads return
zero, but the 16-bit `0x300a/0x300b` registers return **`0x56/0x40` = OV5640**.
This explains why the OV2640 driver initialized but never produced video. Use
`cfg/ov5640.conf` plus `ov5640_template.overlay` (`make bringup-ov5640`,
`make tflite-ov5640`, `make tflite-ov5640-sim`). The original OV2640 variant
remains available for a carrier actually fitted with that sensor.

## K8 — First DVP capture works after sensor and EOF corrections (2026-12-05)
With the OV5640 driver, PCLK/HREF/data are active and DMA writes RGB565 frames.
`env/patches/zephyr_esp32_dvp_eof.patch` latches XCLK before sensor probing and
uses byte-length EOF for frames up to 65,536 bytes; larger frames keep VSYNC
EOF. Verified first captures: **38,400 B at 160x120** and **153,600 B at
320x240**. The simulated-trigger TFLM image then completed a real-camera
inference in **5,958 ms** (no detections in the presented scene). Repeated
capture still fails; see K18. The endpoint `hsync-active`/`vsync-active`
properties do not affect this ESP32 driver; its `invert-*` node properties are
the effective controls. GPIO15 is output-only by default, so a zero GPIO-shell
read is not proof that XCLK is stopped.

## K9 — Xubuntu 26.04 package drift
`env/setup_env.sh` pins behavior by *checking for tools* rather than assuming
package names never change. If an apt package name changed in 26.04, edit the
`APT_PKGS` array — nothing else in the project depends on distro specifics.

## K10 — `make demo` needs ~200 MB host RAM and SDL2 optional
native_sim builds with `libsdl2-dev` present can attach a display; without it,
the simulator runs headless — console output is the deliverable either way.
`make demo` is bounded by `DEMO_TIMEOUT` (default 20 s); Ctrl-C stops it earlier.
The host-only config shortens PIR warm-up to 1 s so the default run shows the
full pipeline, while target builds retain the AM312 60 s warm-up.

## K11 — C++17 is mandatory for current TFLite-Micro
`CONFIG_STD_CPP17=y` is set in both backend fragments. Current TFLM headers use
`if constexpr` and `std::is_integral_v`; Zephyr otherwise defaults to C++11 and
the module fails to compile.

## K12 — Board flash geometry is not the stock esp32s3_eye default
The GOOUUU uses an N16R8 (16 MB flash / 8 MB PSRAM). The stock board defaults to
a 4 MB partition table, so `goouuu_esp32s3_cam.overlay` deletes and replaces it
with the 16 MB layout and sets `CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y`. Phase 1 is
single-image: `slot0_partition` is 15,744 KiB and unused OTA/appcpu/lpcore
slots are removed, because the model plus app exceeds the stock 5952 KiB
slot. Do not remove the board overlay or shrink that partition.

## K13 — `/dev/ttyUSB0` is UART0 through CH340
The GOOUUU has two USB-C ports. Phase-1 console/flashing uses UART0 GPIO43/44
behind the CH340 bridge (`/dev/ttyUSB0`), not native USB Serial/JTAG
(`/dev/ttyACM0`). Use `FLASH_PORT` / `MONITOR_PORT` to override the device.
The UART0 TX pinctrl group must set `output-high`; without it the console is
silent on this board.

## K14 — Camera buffers need an explicit input type
`video_buffer_alloc()` leaves `struct video_buffer.type` at zero. Current
Zephyr rejects `video_enqueue()` with `-EINVAL` unless the application sets
`buf->type = VIDEO_BUF_TYPE_INPUT`. `camera.c` now does this.

## K15 — RGB565 camera frames need more GDMA descriptors
At 320x240 RGB565, a 153,600-byte frame becomes 76 descriptors after the DMA
driver splits 4095-byte video blocks into 4-byte-aligned transfers. The 64
descriptor default fails at stream start; target and bring-up configs set
`CONFIG_DMA_ESP32_MAX_DESCRIPTOR_NUM=192`.

## K16 — Real TFLM inference works, but the 300x300 SSD is not real-time
The reference TFLM kernels need more than 10 minutes for the original graph.
ESP-NN SIMD, QIO flash, 80 MHz PSRAM, a 48 KiB internal-SRAM preferred scratch,
the int8 LOGISTIC LUT, class-head pruning and ESP-NN fast requantization
reduce the measured invoke to **5182 ms** (plus 65 ms preprocess and 5–15 ms
decode) at 240 MHz with the 300x300 input (1099 MMAC). `INPUT_SIZE=224`
reaches 2908 ms (592 MMAC) but detected a person only intermittently in the
field, so it is opt-in.
TFLM's stock int8 LOGISTIC alone took 885 ms; the LUT is bit-exact because
Prepare evaluates the reference kernel for all 256 input bytes. Pruning the
class heads to VOC-6 cut ~0.5 s of decode/class-head work and 1.3 MB of flash
while leaving person scores unchanged. A larger 80 KiB ESP-NN scratch measured
only 13 ms better and was reverted. Per-op profiling still shows expensive
large convolutions, including the 3x3 256-to-512 backbone layer (~960 ms).
`CONFIG_ESP_NN_SKIP_NUDGE` trades bit-exactness for a documented ~20% faster
requantization; device scores were unchanged on the synthetic and real scenes.
Treat ~5.2 s as the current functional baseline at 300. A narrower backbone is
the next meaningful lever; smaller inputs (`INPUT_SIZE=224`) trade detection
consistency for speed.

## K17 — ROM SHA-256 warning is expected for the current esptool image
The ROM loader prints `SHA-256 comparison failed ... Attempting to boot anyway`
because esptool reports that the SHA256 digest is not appended to this image.
The application still boots and runs; this warning is distinct from flash write
verification, which reports `Hash of data verified`.

## K18 — Repeated DVP capture required aligned buffers and enqueue re-arm (resolved 2026-12-08)
The one-frame stall was caused by **8-byte-aligned video buffers**: the first
16-byte-aligned buffer completed, but the next 8-byte-aligned buffer received
only 8 bytes and never produced EOF. The application now uses
`video_buffer_aligned_alloc(..., 16, ...)`. The Zephyr patch also re-arms DMA
from `video_esp32_enqueue()` when a late consumer returns a buffer after
starvation. Verified: continuous 160x120 captures with dropped-frame recovery,
and three consecutive real 320x240 TFLM inferences at 15/30/45 s (each 5958 ms,
no detections in the presented scene). `pg_camera_restart()` remains as a
stop/drain/restart fallback for unexpected dequeue stalls.

## K19 — No buzzer does not imply a buzzer fault: check detection and exposure
`bringup-ov5640` uses a mock detector with scheduled person results and always
exercises the buzzer. Production TFLM only alarms after a real person detection
above 60%. On 2026-12-09 the production PIR triggered correctly and real camera
frames completed, but the model reported no detections and the ASCII frame
preview was completely black, so no alarm was correct. Remove the lens cap,
illuminate the scene and point the camera at the person before changing the
alarm code. `tflite-ov5640-sim` logs the best person score, a one-shot ASCII
frame preview and a numeric `frame luma: mean/max` line. In the 2026-12-09
retest the luma was **mean 2 / max 32 of 255** with a person in front: the
frame was black, so zero detections was correct. Fix lighting/lens first and
re-check that line; a mean above ~15 is needed for detection.

## K21 — Analyse a fresh frame, not one queued during the last inference
Inference takes ~5 s, during which the camera keeps filling the buffer FIFO. The
next capture used to dequeue the oldest completed frame, so it could analyse a
scene from seconds earlier; detection then looked intermittent even though the
person was in view at trigger time. `pg_camera_capture()` now drains completed
frames back to the input queue and waits for the frame that completes after the
trigger. Verified with a 0.85 person detection on a real frame; stale frames
were the remaining explanation for misses while the subject stayed still.

## K20 — Alarm completion must ignore unrelated motion events (fixed 2026-12-09)
The main loop used a single `pg_events_wait()` for `ALARM_DONE`. If a new PIR
motion event arrived while the buzzer was active, that event was returned first
and the code incorrectly cancelled the alarm with `alarm-done event missed`.
The wait now discards unrelated events and continues until `ALARM_DONE` or the
actual timeout. Verified with simulated motion every 2 s during a 4 s alarm:
the buzzer completes and logs `off (alarm complete)` without cancellation.
