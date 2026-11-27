# constraints.md — hard constraints an agent must respect

## Product constraints (from the user)
1. Buzzer sounds **4 seconds** when a **person** is detected (Kconfig
   `PG_BUZZ_MS=4000` — do not change semantics).
2. Detection must be visible via **console** in phase 1; do not add streaming/
   storage features ahead of roadmap sign-off.
3. Two deliverables must keep existing: the **TFLite-Micro** image and the
   **ExecuTorch** image, plus a **CMake** build and a top-level **Makefile**.
4. PIR hardware is the **HC-SR501 with 3 pins (VCC / OUT / GND)** — do not
   design for other PIRs without a new decision entry.
5. Host machine is **Xubuntu 26.04 LTS**; scripts may assume apt + systemd,
   but must stay idempotent.

## Platform constraints
- ESP32-S3: SRAM is tiny (~512 KB) — the TFLM arena (~2.4 MB) and detector
  scratch must come from PSRAM (`CONFIG_ESP_SPIRAM=y`, `.ext_ram.bss`), never
  the 64 KiB internal system heap or ordinary internal-SRAM BSS.
- Devicetree GPIO references must be guarded with `DT_NODE_EXISTS()` so
  mock/host builds compile without hardware nodes.
- Zephyr pinned to **v4.5.0**; tflite-micro comes from Zephyr's manifest
  (`manifest.project-filter -- +tflite-micro`), not a hand-rolled module entry.
- Console UART 115200 8N1; boot banner disabled in prj.conf (tag lines are the
  banner).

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
- Placeholder GPIOs in `pg_hardware.overlay` must not be shipped in any
  "hardware ready" claim.
