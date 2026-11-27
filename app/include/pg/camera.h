/**
 * @file camera.h
 * @brief Camera abstraction: one API, two implementations chosen by Kconfig.
 *        camera.c      - Zephyr video API over the ESP32 DVP + OV5640
 *        camera_mock.c - deterministic synthetic frames (no hardware)
 */
#ifndef PG_CAMERA_H
#define PG_CAMERA_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

struct pg_frame {
	uint8_t *data;   /* RGB565 pixels, little-endian, row-major */
	size_t size;     /* bytes used */
	uint16_t width;
	uint16_t height;
};

/**
 * Bring up the camera source. Returns 0 on success; the mock always succeeds.
 * On hardware, logs the negotiated format and fails fast with a clear
 * [PG][CAM] error line if the devicetree/video stack is misconfigured.
 */
int pg_camera_init(void);

/**
 * Capture one frame into *out. Blocking; safe to call again immediately.
 * The returned buffer is owned by the camera module and valid until the next
 * call to pg_camera_capture() or pg_camera_deinit().
 */
int pg_camera_capture(struct pg_frame *out);

void pg_camera_deinit(void);

#ifdef __cplusplus
}
#endif
#endif /* PG_CAMERA_H */
