#!/usr/bin/env python3
"""Measure on-device TFLM inference timings over the serial console.

Reads the diagnostic lines printed by the `tflite-simcam` / `tflite-ov5640-sim`
images (`tflm time:`, `tflm raw:`, `frame ok:`), waits for the requested number
of completed inferences, and prints min/avg/max. Exits non-zero if fewer runs
complete, so it can gate a release check.

The board must already run an image built with CONFIG_PG_TFLM_TRACE_SCORES.
"""
import argparse
import re
import statistics
import sys
import time

ANSI = re.compile(r"\x1b\[[0-9;]*m")
TIME_RE = re.compile(
    r"tflm time: preprocess (\d+) ms, invoke (\d+) ms, decode (\d+) ms")
RAW_RE = re.compile(r"tflm raw: person ([\d.]+), best (?:person|object) ([\d.]+)")
FRAME_RE = re.compile(r"frame ok: (\d+) B, (\d+)x(\d+), (\d+) ms")


def strip_ansi(text: str) -> str:
    return ANSI.sub("", text)


def run(port: str, baud: int, runs: int, idle_timeout: float, reset: bool) -> int:
    try:
        import serial
    except ImportError:
        print("bench: pyserial missing; use the zephyr_rtos environment "
              "(workon zephyr_rtos)", file=sys.stderr)
        return 2

    try:
        ser = serial.Serial(port, baud, timeout=0.2)
    except serial.SerialException as exc:
        print(f"bench: cannot open {port}: {exc}", file=sys.stderr)
        return 2

    if reset:
        ser.dtr = False
        ser.rts = True
        time.sleep(0.15)
        ser.rts = False

    results = []
    payload = None
    score = None
    deadline = time.time() + idle_timeout
    buffer = ""

    print(f"[bench] {port} @ {baud}, {runs} inference(s), "
          f"idle timeout {idle_timeout:.0f}s")

    try:
        while len(results) < runs and time.time() < deadline:
            chunk = ser.read(4096)

            if not chunk:
                continue
            text = strip_ansi(chunk.decode("utf-8", "replace"))
            buffer += text
            deadline = time.time() + idle_timeout

            for line in buffer.splitlines(keepends=True):
                if not line.endswith("\n"):
                    continue

                # The production image waits for the physical PIR and has no
                # trace lines, so a bench run can never complete on it.
                if "armed, waiting for motion" in line or "warm-up up to" in line:
                    print("[bench] production image detected (physical PIR, "
                          "trace disabled); flash tflite-simcam or "
                          "tflite-ov5640-sim first", file=sys.stderr)
                    return 1

                frame = FRAME_RE.search(line)
                if frame:
                    payload = (int(frame.group(1)), int(frame.group(2)),
                               int(frame.group(3)), int(frame.group(4)))

                raw = RAW_RE.search(line)
                if raw:
                    score = float(raw.group(1))

                timing = TIME_RE.search(line)
                if timing:
                    pre, invoke, decode = (int(timing.group(i)) for i in (1, 2, 3))
                    results.append({
                        "preprocess": pre,
                        "invoke": invoke,
                        "decode": decode,
                        "total": pre + invoke + decode,
                        "score": score,
                        "payload": payload,
                    })
                    total = pre + invoke + decode
                    extra = ""
                    if score is not None:
                        extra += f", person {score:.3f}"
                    if payload:
                        extra += (f", frame {payload[1]}x{payload[2]}"
                                  f" {payload[0]} B")
                    print(f"[bench] run {len(results)}: preprocess {pre} ms, "
                          f"invoke {invoke} ms, decode {decode} ms, "
                          f"total {total} ms{extra}", flush=True)

            buffer = buffer[buffer.rfind("\n") + 1:]
    finally:
        ser.close()

    if not results:
        print("[bench] FAIL: no inference captured; is a trace-enabled image "
              "flashed and motion occurring?", file=sys.stderr)
        return 1

    print()
    for field in ("preprocess", "invoke", "decode", "total"):
        values = [r[field] for r in results]
        print(f"[bench] {field:10s} ms: min {min(values)}  "
              f"avg {statistics.mean(values):.0f}  max {max(values)}  "
              f"(n={len(values)})")

    if len(results) < runs:
        print(f"[bench] FAIL: captured {len(results)}/{runs} runs",
              file=sys.stderr)
        return 1

    print(f"[bench] PASS: {len(results)} inference(s)")
    return 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="/dev/ttyUSB0")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--runs", type=int, default=3)
    parser.add_argument("--idle-timeout", type=float, default=45.0,
                        help="abort when no console output arrives for this long")
    parser.add_argument("--no-reset", action="store_true",
                        help="do not pulse RTS to reset the board")
    args = parser.parse_args()

    if args.runs < 1:
        parser.error("--runs must be positive")

    return run(args.port, args.baud, args.runs, args.idle_timeout,
               not args.no_reset)


if __name__ == "__main__":
    sys.exit(main())
