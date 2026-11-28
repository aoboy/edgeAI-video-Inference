# Roadmap

## Phase 1 — console detection (this repo) ✅
- [x] AM312 PIR → camera trigger (GPIO, debounce, warm-up suppression)
- [x] OV2640/DVP capture path via Zephyr video API (+ mock camera)
- [x] TFLite-Micro backend (COCO SSD int8, PSRAM arena, 3 output layouts)
- [x] ExecuTorch backend (portable runtime on host; documented target stub)
- [x] Mock backend + native_sim demo (`make demo`) + host unit test
- [x] Buzzer 4000 ms pattern, cooldown, tagged console lines, stats heartbeat
- [x] One Makefile shim over two CMake builds + agent infra (AGENTS.md,
      skills/, memory/, graphify assessment)

## Phase 2 — evidence capture
- [ ] JPEG capture path (OV2640 JPEG mode or RGB→JPEG encode) on person alarm
- [ ] Save last alarm frame(s) to SD card (SPI) / LittleFS partition
- [ ] Snapshot push over Wi-Fi (esp-wifi → HTTPS POST / MQTT)
- [ ] Proper SSD anchor decode + NMS for layout C (or migrate to a layout-A
      model) — removes the centered-box placeholder
- [ ] Passive-buzzer option via PWM (per-alarm melody)

## Phase 3 — runtime consolidation
- [ ] Pin an ExecuTorch revision; CI job: `make export-pte` + native_sim
      executorch run + artifacts
- [ ] Track/adopt an Xtensa ExecuTorch backend if/when it lands; keep TFLM as
      the production path until ExecuTorch matches its latency
- [ ] Model eval harness: fixed synthetic + real-image set, per-class mAP vs
      threshold sweep

## Phase 4 — hardening
- [ ] 1 Hz heartbeat + watchdog; brown-out safe alarm state
- [ ] OTA firmware update (MCUboot on esp32s3)
- [ ] Power: PIR-cycled light sleep (battery profile), AM312 option
- [ ] Signed model blobs (sha256 verified at boot, refuses mismatch)

## Phase 5 — productization
- [ ] Multi-zone (several PIRs, camera mux)
- [ ] Event log + web UI
- [ ] Out-of-tree GOOUUU ESP32-S3-CAM board definition replacing the
      pin-compatible `esp32s3_eye` base plus overlay
