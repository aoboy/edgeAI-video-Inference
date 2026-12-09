---
name: pg-bench
description: Measure capture/inference latency and memory on target or native_sim from the [PG][STAT] lines, and how to record results into memory/.
---

# Benchmark person-guard

## Preferred: `make bench`
Flash a trace-enabled image, free the serial port, then:
```bash
make flash-tflite-ov5640-sim     # or make tflite-simcam / flash-tflite-simcam
make bench BENCH_RUNS=3
```
`tools/bench_serial.py` resets the board, waits for completed inferences and
prints per-run preprocess/invoke/decode plus min/avg/max. It fails fast on the
production image (physical PIR, trace disabled) with a hint.

## Manual path: `[PG][STAT]` heartbeat
1. Run ≥ 10 motion cycles (real or `make demo` simulated).
2. Grab the periodic heartbeat:
   ```
   [PG][STAT] capture n=12 min=98 avg=114 max=131 ms
   [PG][STAT] inference n=12 min=398 avg=412 max=431 ms
   [PG][STAT] pipeline n=12 min=502 avg=526 max=548 ms
   [PG][STAT] motion=12 alarms=4 frames=12
   ```
3. Note build facts: backend, board, `CONFIG_PG_TFLM_ARENA_BYTES`, model sha256,
   Zephyr version.

## Where to record
Append a dated block to `memory/project-state.md` under "Benchmarks" — that
file is the agent-visible scoreboard; compare before/after any optimization PR.

## Budget targets (phase 1, guidance not contract)
- capture ≤ 150 ms (RGB565 320x240)
- inference ≤ 500 ms (SSD 300x300 int8, target), ≤ 900 ms acceptable on host
- end-to-end motion→alarm ≤ 700 ms
- If inference exceeds target: a smaller input needs the TF1 object-detection
  API to regenerate the frozen graph (the 300x300 anchors are baked in), not
  just a converter flag — see docs/model-pipeline.md §"smaller inputs".
  Measure every change with `make bench` before keeping it.
