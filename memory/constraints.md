# constraints.md — hard constraints an agent must respect

## Product constraints (from the user)
1. Buzzer sounds **4 seconds** when a **person** is detected (Kconfig
   `PG_BUZZ_MS=4000` — do not change semantics).
2. Detection must be visible via **console** in phase 1; do not add streaming/
   storage features ahead of roadmap sign-off.
3. Two deliverables must keep existing: the **TFLite-Micro** image and the
   **ExecuTorch** image, plus a **CMake** build and a top-level **Makefile**.
4. Exact hardware is the **GOOUUU ESP32-S3-CAM / ESP32-S3-N16R8** (16 MB
   flash, 8 MB octal PSRAM). Do not change board assumptions without a new
   decision entry.
5. PIR is the **AM312 Mini PIR**, OUT on **GPIO47**. Buzzer is the **KY-012
   active buzzer module**, signal on **GPIO21**. Do not reassign these pins.
6. The connected camera identifies as **OV5640** (`0x300a=0x56`, `0x300b=0x40`)
   at 7-bit SCCB address **`0x3c`** on `i2c1`, superseding the original OV2640
   assumption. Keep the OV2640 variant for that module, but use the OV5640
   overlay/driver for this unit. Video buffers must be allocated with
   `video_buffer_aligned_alloc(..., 16, ...)`; unaligned buffers caused K18.
7. Console/flashing uses UART0 through the CH340 bridge on **`/dev/ttyUSB0`**
   at 115200 8N1 by default; keep the port overrideable.
8. Host machine is **Xubuntu 26.04 LTS**; scripts may assume apt + systemd,
   but must stay idempotent.

## Platform constraints
- ESP32-S3: SRAM is tiny (~512 KB) — the TFLM arena (~2.4 MB) and detector
  scratch must come from PSRAM (`CONFIG_ESP_SPIRAM=y`, `.ext_ram.bss`), never
  the 64 KiB internal system heap or ordinary internal-SRAM BSS.
- Devicetree GPIO references must be guarded with `DT_NODE_EXISTS()` so
  mock/host builds compile without hardware nodes.
- Zephyr pinned to **v4.5.0**; tflite-micro comes from Zephyr's manifest
  (`manifest.project-filter -- +tflite-micro`), not a hand-rolled module entry.
- Console is UART0 GPIO43/44 at 115200 8N1, exposed as `/dev/ttyUSB0`; boot
  banner disabled in prj.conf (tag lines are the banner).
- The board overlay must keep the N16R8 16 MB flash/partition geometry; the
  default esp32s3_eye 4 MB layout cannot hold the model image.

## Code constraints
- Pure logic (labels, stats, preprocess, mock schedule) must stay Zephyr-free
  (compiled unchanged by `tests/host`).
- All C headers included by C++ carry `extern "C"` guards.
- New Kconfig options get help text; new console tags go in `log_tags.h`.
- Never commit model weights or `app/src/generated/` output.
- `make demo` + `make test-host` must stay green at every commit.

## Honesty constraints
- The ExecuTorch target image is a stub in phase 1; docs and logs must say so.
- The stock Google SSD model is NOT TFLM-runnable as-is; the conversion recipe
  is mandatory before `make tflite` works with a real model.
- Camera capture and sensor identity are not yet verified on the GOOUUU
  carrier; do not claim a working real-image path before hardware bring-up.
