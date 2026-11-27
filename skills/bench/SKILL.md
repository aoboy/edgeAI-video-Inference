---
name: pg-bench
description: Measure capture/inference latency and memory on target or native_sim from the [PG][STAT] lines, and how to record results into memory/.
---

# Benchmark person-guard

## What to collect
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
- If inference exceeds target: drop to 192x192 input model (re-export) before
  touching the runtime — see docs/model-pipeline.md §"smaller inputs".
