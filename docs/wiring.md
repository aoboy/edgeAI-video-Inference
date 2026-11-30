# Wiring — GOOUUU ESP32-S3-CAM

The target is the **GOOUUU ESP32-S3-CAM** carrier with an
**ESP32-S3-N16R8** module: 16 MB flash, 8 MB octal PSRAM, OV camera connector,
microSD and two USB-C ports.

Reference pinout:
<https://forum.arduino.cc/t/chinese-esp32-s3-cam/1318290>

Firmware overlays:

| File | Purpose |
|---|---|
| `app/overlays/goouuu_esp32s3_cam.overlay` | 16 MB flash/partition layout, UART0 console |
| `app/overlays/pg_hardware.overlay` | AM312 GPIO47, KY-012 GPIO21 |

## 1. AM312 Mini PIR — GPIO47

| AM312 pin | Connect to | Notes |
|---|---|---|
| VCC | 3.3 V | module supports 2.7–12 V; use the board's 3.3 V rail |
| OUT | **GPIO47** | actively driven 3.3 V logic, active HIGH on motion |
| GND | GND | common ground with the board |

The overlay enables an internal pull-down on GPIO47 so the input remains defined
during sensor startup. AM312 has no sensitivity/time trimmers; its output pulse
width is fixed by the module. Keep the 60 s firmware warm-up
(`PG_WARMUP_MS`): early motion events are ignored and logged once.

## 2. KY-012 Active Buzzer Module — GPIO21

| KY-012 pin | Connect to | Notes |
|---|---|---|
| `S` / I/O | **GPIO21** | active HIGH; firmware toggles a 250 ms pattern for 4 s |
| middle / VCC | 3.3 V or module-rated 5 V | follow the module's silkscreen/rating |
| `-` / GND | GND | common ground |

KY-012 is a **module**, not a bare buzzer, and is driven directly from GPIO21.
Do not substitute a bare buzzer without adding an NPN transistor and base
resistor. GPIO21 is SPI3 MOSI/SCLK on the borrowed `esp32s3_eye` board, but SPI
and display support are disabled in this application.

## 3. Camera — OV2640/DVP

The fitted camera is the **OV2640 2 MP** sensor. The GOOUUU camera connector
uses the same DVP/SCCB mapping as Zephyr's `esp32s3_eye` reference board:

| Signal | GPIO | Signal | GPIO |
|---|---|---|---|
| SIOD | 4 | SIOC | 5 |
| VSYNC | 6 | HREF | 7 |
| XCLK | 15 | PCLK | 13 |
| Y9 | 16 | Y8 | 17 |
| Y7 | 18 | Y6 | 12 |
| Y5 | 10 | Y4 | 8 |
| Y3 | 9 | Y2 | 11 |

The fitted module answers at 7-bit SCCB address **`0x3c`** on `i2c1`, verified
with `i2c scan i2c1`; the board overlay overrides the base devicetree's `0x30`
address. Both target fragments enable `CONFIG_VIDEO_OV2640=y`. Power/enable
pins are controlled by the camera carrier circuitry.

The DVP data/clock pins do not overlap GPIO21 or GPIO47.

### Optional OV5640 upgrade (not target hardware)

`app/overlays/ov5640_template.overlay` remains as an unsupported starting point
for an OV5640 swap. It requires the sensor overlay, verification of its SCCB
address (`0x3c` typical) and enable pins, plus switching the driver from
`CONFIG_VIDEO_OV2640` to `CONFIG_VIDEO_OV5640`.

## 4. Serial, flashing and console

The board's CH340 USB-UART bridge appears as:

```text
/dev/ttyUSB0
```

Zephyr uses **UART0 GPIO43 (TX) / GPIO44 (RX)** at 115200 8N1. The separate
native USB-C port is USB Serial/JTAG and normally appears as `/dev/ttyACM0`; it
is not the phase-1 console.

```bash
make flash-tflite                 # /dev/ttyUSB0
MONITOR_PORT=/dev/ttyUSB0 make monitor
make monitor MONITOR_PORT=/dev/ttyUSB1
```

Exit picocom with **Ctrl-A Ctrl-X**. If flashing cannot open the port, check
group membership (`dialout`) and disconnect anything else using the port.

## 5. Power and pin safety

- Budget ~350–500 mA peaks on 5 V for camera + PSRAM + inference.
- Use a known-good GND pin; some ESP32-CAM clones label EN/reset near GND.
- Avoid strapping pins GPIO0/3/45/46 for external peripherals.
- The exact assignment is fixed: AM312 = GPIO47, KY-012 signal = GPIO21.
