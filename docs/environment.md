# Development environments

The workstation already provides task-specific `virtualenvwrapper` environments.
Do not merge them or reinstall their packages for normal development.

| Task | Activate | Validated packages (2026-11-27) |
|---|---|---|
| Zephyr builds, native_sim, flashing | `workon zephyr_rtos` | Python 3.14.4, West 1.5.0 |
| ExecuTorch/PyTorch export | `workon pytorch_cu132` | torch 2.14.1+cu132, torchvision 0.29.1+cu132, executorch 1.5.1 |
| TensorFlow/TFLite conversion | `workon tensorflow` | TensorFlow 2.22.0rc0 |
| OpenCV image tooling | `workon opencv_50` | OpenCV 5.0.0.93 |
| Legacy ONNX/detection experiments | `workon espdet` | Python 3.11.17, torch 2.2.0, ONNX 1.17.0, ONNX Runtime 1.31.1 |

Use `deactivate` to leave an environment. Build commands must run from this
project directory; activating an interactive shell may otherwise select a
different working directory.

## Zephyr workspace

```bash
workon zephyr_rtos
make env-check
```

The existing installation uses:

- workspace: `/home/agonga/zephyrproject`
- Zephyr SDK: `/home/agonga/zephyr-sdk-1.0.1`, including the ESP32-S3 Xtensa
  toolchain and native_sim host tools
- TFLite-Micro: enabled through `manifest.project-filter=+tflite-micro`

The observed Zephyr tree is `v4.5.0-1406-gdecee24b4fb-dirty`, not a pristine
v4.5.0 checkout. It contains local TFLite-Micro ESP-NN integration changes and
an experimental ExecuTorch submanifest tracking `main`. Preserve those changes;
do not run `git reset`, change revisions, or perform a blanket `west update` as
part of project setup. The submanifest is not a validated or pinned firmware
integration.

`make setup` is a fresh-machine fallback. It reuses an active `west`, existing
Python requirements, and an installed ESP32-S3 SDK toolchain when available.
It never needs to be run for routine builds on this workstation.

## Backend tools

```bash
# Firmware and no-hardware validation
workon zephyr_rtos
make test-host
make demo

# ExecuTorch runtime probe / model export (host only)
deactivate
workon pytorch_cu132
make execu-host
make export-pte

# TensorFlow/TFLite conversion
deactivate
workon tensorflow
# Follow docs/model-pipeline.md
```

TFLite-Micro firmware headers and sources come from the Zephyr module, not from
a Python `tflite-runtime` package.
