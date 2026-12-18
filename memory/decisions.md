# decisions.md — decision log with rationale (agent memory)

Append-only. Each entry: id, date, decision, why, alternatives rejected.

## D-01 (2026-11-24) — PIR = HC-SR501, 3-pin
User-confirmed hardware. OUT actively driven (3.3 V logic), ~60 s warm-up.
Firmware consequence: edge-triggered GPIO input + warm-up suppression window
(`PG_WARMUP_MS=60000`) instead of trying to "read" the analog settle.
Alternatives: AM312 (chosen against — user picked HC-SR501), break-beam, MLX90614.

## D-02 (2026-11-24) — Camera = OV5640 5 MP on DVP
User's board carries OV5640. Zephyr mainline has `ovti,ov5640` driver +
ESP32 DVP controller (capture bug fixed upstream in v4.5-era PR #102875).
Firmware negotiates RGB565 320x240 — the detector is sensor-agnostic; 5 MP
is used only if we raise capture resolution later. Default board = in-tree
`esp32s3_eye` (camera reference board); OV5640 swap ships as a template
overlay because node labels differ per carrier.

## D-03 (2026-11-24) — Class set = VOC-6
person, bicycle, car, cat, dog, bottle (COCO ids 0,1,2,16,17,39). User choice.
Mapping lives in `app/src/labels.c`; unmapped ids report as "object".
Only person triggers the alarm.

## D-04 (2026-11-24) — TFLM model = COCO SSD int8 300x300
User choice. Consequence: stock graph has `TFLite_Detection_PostProcess`,
which tflite-micro does NOT implement → conversion recipe required
(docs/model-pipeline.md). `pg_ssd::decode()` supports three output layouts so
the firmware is robust to whichever variant the recipe produces.

## D-05 (2026-11-24) — Build system: pure CMake app + Makefile shim
User asked for "CMake and Makefile". The app is a standard Zephyr CMake app;
the top-level Makefile only orchestrates (setup/models/demo/tflite/executorch/
flash/monitor) and passes `EXTRA_CONF_FILE`/`EXTRA_DTC_OVERLAY_FILE`. No
invented build logic in the Makefile; all logic stays in CMake/Kconfig.

## D-06 (2026-11-24) — Two "projects" = two firmware images, one codebase
Instead of duplicating the whole app into app-tflite/ and app-execu/, one
Zephyr app selects the backend via Kconfig choice; the Makefile produces
build/tflite and build/executorch. Rationale: shared state machine, shared
console contract, zero drift between the two; backend sources are physically
separate files (`detector_tflite.cpp`, `detector_execu.cpp`) so they CAN be
split into separate apps later with a two-line CMake change.

## D-07 (2026-11-24) — ExecuTorch phase 1 = portable + mock
ExecuTorch has no mainline Xtensa/ESP32-S3 backend. Phase-1 contract: real
portable runtime on host (native_sim) when headers are found; target build
runs a documented stub with mock schedule and honest `[PG][EXECU]` notices.
Never advertise target-side ExecuTorch execution. Phase 3 re-evaluates.

## D-08 (2026-11-24) — Console = tagged log lines
User chose log lines over JSON. Fixed tags `[PG][SYS]/[IR ]/[CAM]/[DET]/[BUZ]/
[STAT]/[EXECU]` defined once in log_tags.h; single-line only, so a later
parser (phase 2) can parse without regex surprises.

## D-09 (2026-11-24) — Buzzer = GPIO + work-queue beep pattern
Active buzzer via NPN transistor; 4000 ms total at 250 ms 50 % duty (both
Kconfig-tunable). Alarm timing runs even without the DT node (console-only
builds) and posts ALARM_DONE so the pipeline contract never depends on
hardware presence. Passive-buzzer PWM is a phase-2 option.

## D-10 (2026-11-24) — graphify is opt-in
Assessment (docs/graphify.md): real, local-first, token-saving in bigger
repos; at phase-1 size the benefit is moderate. Integrated as a skill +
git-ignored `.graphify/`; no build step depends on it.

## D-11 (2026-11-27) — reuse task-specific virtualenvwrapper environments
`zephyr_rtos` owns West/Zephyr builds, `pytorch_cu132` owns ExecuTorch export,
and `tensorflow` owns TFLite conversion. OpenCV and the older espdet/ONNX stack
remain separate tools. This avoids dependency conflicts and redundant installs.
`make setup` is now a fresh-machine fallback that reuses active West and SDK
installations. The existing dirty Zephyr workspace and its local ESP-NN changes
must be preserved rather than reset to the original v4.5.0 baseline.

## D-12 (2026-11-27) — canonical preprocessing layout is NHWC RGB888
Both model pipelines document `[1,H,W,3]` input tensors. The original helper
produced planar CHW data while both backends copied it directly into NHWC
inputs, corrupting channel/pixel ordering. The shared helper now emits
interleaved `RGBRGB...` and its name and host tests make that contract explicit.
Backends that need CHW must permute inside their export graph.

## D-13 (2026-11-27) — SSD decoder uses int32 dimensions and shared host tests
TFLM `TfLiteIntArray` and portable ExecuTorch tensor shapes both use 32-bit
dimensions, so `pg_ssd::TensorRef` no longer assumes `int64_t`. Quantized output
dequantization is `(q - zero_point) * scale`, rank-3 `[1,N,...]` tensors are
indexed by N, and normalized boxes are scaled to the capture frame. A dedicated
C++ host suite covers layouts A/C, quantization, batching, empty output and
capacity limits; it runs from `make test-host`.

## D-14 (2026-11-27) — large detector buffers use static PSRAM .ext_ram.bss
The original backends requested a 2.4 MB TFLM arena and ~270 KB scratch from a
64 KiB system heap, so target initialization could never succeed. ESP32-S3
builds now place static, 16-byte-aligned arena/scratch buffers in the Espressif
`.ext_ram.bss` NOLOAD section via `pg/ext_ram.h`. Host and non-Espressif builds
fall back to aligned BSS. The board uses `CONFIG_ESP_SPIRAM`, not the stale
`CONFIG_SPIRAM` name in earlier docs.

## D-15 (2026-11-27) — target builds follow the installed Zephyr APIs
The target board target is `esp32s3_eye/esp32s3/procpu`; the bare board name is
no longer accepted by this Zephyr tree. Target configs use `VIDEO_ESP32`,
`VIDEO_BUFFER_POOL_NUM_MAX`, `VIDEO_BUFFER_POOL_HEAP_SIZE` and the board's
OV2640 reference sensor. TFLM requires `CONFIG_STD_CPP17`. PIR/buzzer include
the GPIO API explicitly, generated model C files live under `src/generated/`,
and `PG_CAMERA_HW` is a prompted Kconfig option because target fragments assign
it. Empty one-byte model fixtures were used only to compile/link both images and
were not committed.

## D-16 (2026-11-27) — real ExecuTorch validation is standalone, not native_sim
The installed ExecuTorch 1.5.1 wheel provides x86-64 shared libraries. Zephyr's
native_sim configures a Generic/static platform and produces a relocatable image,
so CMake cannot link those shared objects into it. Real runtime validation now
uses `tools/executorch_smoke.cpp` (`make execu-host`): it loads the probe `.pte`,
executes the 320x320 uint8 NHWC input, maps four layout-A outputs through the
firmware's shared decoder, and asserts four detections. The target image remains
an honest stub. The exporter uses the 1.5.1 `to_edge_transform_and_lower` API and
emits fixed top-K without NMS; full torchvision export remains experimental.

## D-17 (2026-11-27) — demo is time-bounded, warm-up override is host-only
`make demo` runs native_sim through GNU `timeout` for `DEMO_TIMEOUT` seconds
(default 20, fractional values allowed); Ctrl-C remains an immediate stop.
Because the real AM312 needs a settling window, the host mock fragment overrides
`PG_WARMUP_MS` to 1000 ms so a default run demonstrates the full pipeline.
Target builds keep the production 60 s suppression; the hardware warm-up is not
changed or "fixed".

## D-18 (2026-11-27) — exact hardware locked to GOOUUU ESP32-S3-CAM
The target is a GOOUUU ESP32-S3-CAM with an ESP32-S3-N16R8 (16 MB flash, 8 MB
octal PSRAM). Its OV camera DVP/SCCB pin map matches Zephyr's esp32s3_eye, so
that board remains the base, but `goouuu_esp32s3_cam.overlay` overrides flash
size/partitioning and routes the console to UART0 GPIO43/44 (CH340,
`/dev/ttyUSB0`) instead of native USB. PIR is an AM312 Mini PIR with OUT on
GPIO47; buzzer is a KY-012 active-buzzer module with signal on GPIO21. This
supersedes D-01 (HC-SR501) and the raw-NPN wiring in D-10. The 60 s boot
suppression remains as a conservative universal PIR warm-up.

## D-19 (2026-11-28) — exact camera is OV2640, not OV5640
The GOOUUU ESP32-S3-CAM's fitted camera is an OV2640 2 MP at 7-bit SCCB
address `0x30` on `i2c1`. Target images keep the base devicetree OV2640 node
and `CONFIG_VIDEO_OV2640=y`. This supersedes D-02. The OV5640 overlay remains
available only as an optional, unsupported sensor-upgrade starting point and is
not applied by any project build. Correction: live bring-up (D-20) found this
carrier's OV2640 at address `0x3c`, not `0x30`.

## D-20 (2026-11-30) — live GOOUUU bring-up findings
On the connected board, UART0/CH340 `/dev/ttyUSB0` flashes and logs correctly.
The image needs explicit TX `output-high` pinctrl. OV2640 SCCB responds at
address `0x3c` (base devicetree says `0x30`), detects, accepts RGB565 320x240,
and starts DMA. Zephyr requires `buf->type = VIDEO_BUF_TYPE_INPUT` before
enqueue, and 320x240 RGB565 needs 192 GDMA descriptors. The diagnostic
`make bringup` image (real camera + simulated PIR + mock detector + I2C shell)
supports repeatable validation. DVP frames still do not complete and dequeue
times out; this is tracked as K8/G4 and is not claimed working. Capture also
fails at 160x120, at both 10 and 20 MHz XCLK, and with explicit DVP endpoint
polarity, so frame size/timing and the installed upstream driver are not the
remaining explanation. Next diagnostic step is physical: reseat/replace the
camera FPC/module or inspect PCLK/D0-D7 with a logic analyzer.

## D-21 (2026-12-04) — model A uses the Zenodo graph and full-integer MLIR export
The canonical TFLM path is the TF1 SSD-MobileNetV1 frozen graph from Zenodo
record 3361502, pruned before preprocessing/NMS and converted with modern MLIR
full-integer quantization (`make models && make export-tflite`; the re-export
is byte-identical to the validated model). The resulting 6.0 MB model has uint8 NHWC
[1,300,300,3] input (scale 1/128, zero point 128), float boxes [1917,4] and
background-free float scores [1,1917,90]. Host int8/float score parity was
checked on three images. Legacy frozen-graph conversion left float weights and
is rejected; TFLite_Detection_PostProcess remains absent.

## D-22 (2026-12-04) — ESP-NN is an extra module, never a Zephyr-tree patch
TFLM target builds use sylvioalves/zephyr-esp-nn at 34e2631 through
ZEPHYR_EXTRA_MODULES, fetched by env/fetch_esp_nn.sh. Its TFLM replacements and
S3 SIMD kernels are mandatory because reference convolutions exceed 10 minutes
for this graph. The local Zephyr tflite-micro patch was reverted. QIO flash and
80 MHz PSRAM are required for acceptable bandwidth, and the app supplies a
48 KiB internal-SRAM preferred scratch for hot 1x1-conv buffers.

## D-23 (2026-12-04) — int8 LOGISTIC is a bit-exact 256-entry LUT
TFLM's reference int8 LOGISTIC evaluates fixed-point gemmlowp code for each of
174447 values and took 885 ms. The application builds a table during Prepare by
running that same reference kernel over every possible input byte; Eval is one
indexed load per element. Scores are unchanged and invoke falls from ~6.7 s to
5.856 s. The int8 EXP shim and extended resolver stay in the app rather than in
upstream TFLM.

## D-24 (2026-12-04) — simcam validates inference without weakening production
`make tflite-simcam` combines the real TFLM backend with the synthetic camera
and PIR, zero warm-up, score/timing traces and slow-op profiling. It exists to
prove on-device model execution while OV2640 capture is blocked. Production
`make tflite` retains the physical camera/PIR, the 60 s AM312 settling window
and quiet logs. No real-camera detection is claimed until a DMA frame completes.

## D-25 (2026-12-05) — connected sensor is OV5640, superseding D-19
SCCB identification on the fitted module returns 0x56/0x40 from 16-bit
0x300a/0x300b; the 8-bit OV2640 ID reads return zero. The camera is therefore
OV5640 despite the carrier's earlier OV2640 documentation. Use cfg/ov5640.conf
and ov5640_template.overlay via make bringup-ov5640 / tflite-ov5640 /
tflite-ov5640-sim. Keep the OV2640 configuration for a module that actually
returns 0x26/0x42. This is a probe-based correction, not a board/pin change.

## D-26 (2026-12-05) — carry only the minimal DVP EOF fixes
env/patches/zephyr_esp32_dvp_eof.patch latches XCLK before sensor probing and
uses byte-length EOF for frames <=65536 bytes (larger frames use VSYNC EOF).
The first 160x120 and 320x240 captures and the first real-camera inference are
verified. Only the first frame per boot completes (K18). DMA reload, full DMA
reconfiguration, CAM/LCD_CAM reset and sensor restart experiments did not yield
a second EOF and were reverted; do not reintroduce them as an unverified fix.

## D-36 (2026-12-18) — preprocessing A/B: nearest full-frame stretch wins
Three real 320x240 frames were captured with the snapshot image and scored on
the host with the same int8 model under four preprocessings (person score):

    frame  nearest-stretch  bilinear-stretch  letterbox
    real1  0.863            0.805             0.750
    real2  0.680            0.543             0.480
    real3  0.891            0.562             0.562

Nearest stretch won on every frame; letterbox (D-32) and bilinear (D-31) had
lowered scores. The detector now uses nearest stretch again, which also cuts
preprocess from 112 ms to ~65 ms. `pg_letterbox_*`/decode mapping stay tested
but unused. This supersedes the preprocessing choice in D-31/D-32.

## D-35 (2026-12-18) — person threshold lowered to 40% on measured scores
Trace runs with a person in front measured raw person scores of 0.375, 0.500
and 0.301 at ~2 m (well lit, luma 78/255), while empty-scene scores were <=0.09
(0.031-0.086). The 60% threshold therefore explained the intermittent misses.
Default PG_DET_THRESHOLD_PCT is now 40: safely above the background floor and
catching common 0.4-0.5 frames. Keep NMS+retry; re-evaluate if false alarms
appear.

## D-34 (2026-12-18) — per-class NMS in firmware and retry-on-miss
Field testing still showed intermittent misses. Two changes: (1) layout C now
thresholds, sorts and applies greedy per-class NMS (IoU 0.45, up to 48
candidates) so one person yields one box; the "no baked-in NMS" log is now
informational. (2) With CONFIG_PG_RETRY_ON_MISS (default y for the TFLM
backend), a motion event that produces no person above the threshold captures
and analyses one more fresh frame before re-arming. Hits keep ~5.3 s latency;
misses cost a second ~5 s inference. The option is off for mock/ExecuTorch so
the demo schedule is unchanged. Implemented after the 2026-12-18 field report
that detection worked but was not reliable.

## D-33 (2026-12-09) — capture must discard frames queued during inference
A 300x300 inference takes ~5 s while the OV5640 streams at ~30 fps, so the
driver's FIFO fills with frames captured during that window. Dequeuing the
oldest completed buffer analysed a scene from seconds earlier, which made
detection look intermittent (a real 0.85 person hit proved the model path was
fine). pg_camera_capture() now drains all completed frames back into the input
queue before blocking for the next completion, so analysis sees the trigger
moment. Logged at debug level (`recycled N stale frame(s)`).

## D-32 (2026-12-09) — letterbox preprocessing keeps the 4:3 aspect
The capture is 320x240 but the model input is square; stretching it distorted
people and cost detections. pg_letterbox_rgb565_to_nhwc_rgb888 scales to fit,
centres the content and fills the border with grey 114, returning the content
rect. Both backends pass that rect to pg_ssd::decode(), which maps normalised
boxes back to frame pixels (clamped). Host tests pin the rect (0,37,300,225), the
grey border, the blob position and the box mapping. This supersedes the stretch
behaviour; bilinear (D-31) remains.

## D-31 (2026-12-09) — bilinear preprocessing; 300 is the accuracy default
Field testing showed intermittent person detection. Two causes were found in
preprocessing: nearest-neighbour scaling (severe aliasing when 320x240 is
scaled to a square model input) and the 224 size itself. pg_resize_* now uses
clamped, center-aligned bilinear interpolation in 8-bit fixed point, and
INPUT_SIZE defaults back to 300 (the validated configuration); 224 remains
opt-in for latency. Host suites still pass, including the corner-exactness
checks. The 4:3 to 1:1 aspect stretch is still present; letterboxing is the
next accuracy lever if 300 + bilinear is not enough. If detections are still
marginal, PG_DET_THRESHOLD_PCT (default 60) is the operating-point knob.

## D-30 (2026-12-09) — 224x224 was tried as the default, anchors regenerated
The SSD anchors are a meshgrid expression baked for 300x300, so a smaller input
is not a converter flag. tools/export_tflite_int8.py now ports TF's
MultipleGridAnchorGenerator, replaces the anchor tensor with a constant and
rewrites the six predictor reshape constants. The port reproduces the graph's
own 1917 300x300 anchors to 4e-5, which validates it; at 224 the grids are
14/7/4/2/1/1 with 1014 anchors. Measured: 592 vs 1099 MMAC, invoke 2908 vs
5182 ms, preprocess 37 vs 65 ms, total detect 2953 vs 5252 ms. Host person
scores 0.84->0.76 (Grace Hopper) and 0.82->0.81 (image2); boxes can move
because a different anchor wins, which is acceptable while the alarm is
score-based. Makefile default is INPUT_SIZE=224; INPUT_SIZE=300 keeps the
previous behaviour for small/distant subjects.

## D-29 (2026-12-09) — enable ESP-NN fast requantization (not bit-exact)
CONFIG_ESP_NN_SKIP_NUDGE compiles the ESP32-S3 multiply-by-quantized-mult
routine with SKIP_NUDGE, which the vendored module documents as ~20% faster
but not bit-exact. Measured on the device: invoke 5351 -> 5187 ms and raw
person scores unchanged (0.035/0.031 synthetic, 0.043/0.086 real camera), so
the rounding difference is below the int8 output step on our scenes. Keep the
standard exact path available by clearing the option if a future model shows
score drift. This supersedes nothing; it complements the exact LOGISTIC LUT,
which remains bit-exact because it is built from the reference kernel.

## D-28 (2026-12-09) — class heads are pruned to VOC-6 at export time
tools/export_tflite_int8.py slices every SSD class head to background plus the
six reported classes (labelmap ids 1,2,3,17,18,44) and rewrites the reshape
constants, so the model emits six score columns in VOC-6 order. This removes
unused classes the firmware never reports and the dominant 546-channel head.
Measured: invoke 5856 -> 5351 ms, decode 76 -> 6 ms, flash 7.31 -> 6.00 MB,
MAC 1.237 -> 1.099 GMAC, with person scores unchanged (host and device).
pg_ssd::class_for_column() maps the six columns to COCO ids; 90-column models
keep the identity mapping. Bottle was corrected to 43 (COCO labelmap 44 - 1);
the previous 39 was wrong.

## D-27 (2026-12-08) — K18 root cause is buffer alignment, not camera hardware
`video_buffer_alloc()` returns 8-byte-aligned buffers in this pool. The first
16-byte-aligned buffer completed, while the next 8-byte-aligned buffer received
only 8 bytes and never generated EOF. All DVP video buffers must therefore use
`video_buffer_aligned_alloc(..., 16, ...)`. The Zephyr DVP patch additionally
re-arms DMA from `video_esp32_enqueue()` when a late consumer returns a buffer.
Continuous 160x120 capture, starvation recovery and three consecutive real
320x240 TFLM inferences are verified. The stop/drain/restart application
fallback remains for unexpected stalls; the unsuccessful register-level
restart experiments stay reverted.
