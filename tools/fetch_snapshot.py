#!/usr/bin/env python3
"""Fetch a raw RGB565 snapshot printed by the PG_SNAPSHOT_MODE image.

The firmware prints, on motion:

    [PG][CAM] snapshot begin <bytes> <width>x<height> rgb565
    [PG][CAM] <hex>
    ...
    [PG][CAM] snapshot end

This tool resets the board, decodes the hex and writes a PNG (Pillow) or a PPM
fallback. Exit code is non-zero when no complete snapshot arrives.
"""
import argparse
import re
import sys
import time

ANSI = re.compile(r"\x1b\[[0-9;]*m")
BEGIN = re.compile(r"snapshot begin (\d+) (\d+)x(\d+) rgb565")
HEX = re.compile(r"\[PG\]\[CAM\] ([0-9a-f]{4,8}) ([0-9a-f]+)$")
END = "[PG][CAM] snapshot end"


def write_image(raw: bytes, width: int, height: int, out: str) -> str:
    pixels = memoryview(raw).cast("H")
    rgb = bytearray(width * height * 3)

    for i, value in enumerate(pixels):
        red = (value >> 11) & 0x1F
        green = (value >> 5) & 0x3F
        blue = value & 0x1F
        rgb[3 * i + 0] = (red << 3) | (red >> 2)
        rgb[3 * i + 1] = (green << 2) | (green >> 4)
        rgb[3 * i + 2] = (blue << 3) | (blue >> 2)

    try:
        from PIL import Image
    except ImportError:
        path = out if out.endswith(".ppm") else out + ".ppm"
        header = f"P6\n{width} {height}\n255\n".encode()
        with open(path, "wb") as handle:
            handle.write(header + rgb)
        return path

    path = out if out.endswith(".png") else out.rsplit(".", 1)[0] + ".png"
    Image.frombytes("RGB", (width, height), bytes(rgb)).save(path)
    return path


def fetch(port: str, baud: int, out: str, timeout_s: float) -> int:
    try:
        import serial
    except ImportError:
        print("snapshot: pyserial missing; use the zephyr_rtos environment",
              file=sys.stderr)
        return 2

    try:
        ser = serial.Serial(port, baud, timeout=0.2)
    except serial.SerialException as exc:
        print(f"snapshot: cannot open {port}: {exc}", file=sys.stderr)
        return 2

    ser.dtr = False
    ser.rts = True
    time.sleep(0.15)
    ser.rts = False

    payload = bytearray()
    expected = None
    dims = None
    started = False
    deadline = time.time() + timeout_s
    buffer = ""

    print(f"[snapshot] {port} @ {baud}, waiting up to {timeout_s:.0f}s")

    try:
        while time.time() < deadline:
            chunk = ser.read(4096)

            if not chunk:
                continue
            buffer += chunk.decode("utf-8", "replace")

            for line in buffer.splitlines(keepends=True):
                if not line.endswith("\n"):
                    continue
                line = ANSI.sub("", line).rstrip("\r\n")

                begin = BEGIN.search(line)
                if begin:
                    expected = int(begin.group(1))
                    dims = (int(begin.group(2)), int(begin.group(3)))
                    payload = bytearray(expected)
                    seen = bytearray(expected)
                    started = True
                    print(f"[snapshot] begin: {expected} B {dims[0]}x{dims[1]}")
                    continue

                if started and END in line:
                    if expected is not None and len(payload) != expected:
                        print(f"[snapshot] FAIL: got {len(payload)} of "
                              f"{expected} bytes", file=sys.stderr)
                        return 1
                    missing = len(payload) - sum(seen)
                    if missing:
                        first = seen.index(0)
                        print(f"[snapshot] FAIL: {missing} byte(s) missing, "
                              f"first gap at offset {first}; re-run to retry",
                              file=sys.stderr)
                        return 1
                    path = write_image(bytes(payload), dims[0], dims[1], out)
                    print(f"[snapshot] PASS: wrote {path} "
                          f"({len(payload)} B, {dims[0]}x{dims[1]})")
                    return 0

                if started:
                    match = HEX.search(line)
                    if match:
                        offset = int(match.group(1), 16)
                        chunk = bytes.fromhex(match.group(2))
                        if offset + len(chunk) <= expected:
                            payload[offset:offset + len(chunk)] = chunk
                            seen[offset:offset + len(chunk)] = b"\x01" * len(chunk)

            buffer = buffer[buffer.rfind("\n") + 1:]
    finally:
        ser.close()

    state = "incomplete block" if started else "no snapshot block"
    print(f"[snapshot] FAIL: timed out ({state}); is the snapshot image "
          "flashed and the PIR firing?", file=sys.stderr)
    return 1


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="/dev/ttyUSB0")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--out", default="snapshot.png")
    parser.add_argument("--timeout", type=float, default=60.0)
    args = parser.parse_args()
    return fetch(args.port, args.baud, args.out, args.timeout)


if __name__ == "__main__":
    sys.exit(main())
