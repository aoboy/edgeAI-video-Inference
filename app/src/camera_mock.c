/**
 * @file camera_mock.c
 * @brief Synthetic frame source: 320x240 RGB565 with a deterministic scene
 *        (gradient sky, floor, a moving box and a static person-shaped blob),
 *        so the pipeline — and, on the demo path, even a real model — always
 *        has plausible input without hardware.
 */
#include "pg/camera.h"
#include "pg/ext_ram.h"
#include "pg/log_tags.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(pg_camera_mock, CONFIG_LOG_DEFAULT_LEVEL);

#define MOCK_W 320
#define MOCK_H 240

/* 153600 B: too large for the internal system heap, and the detector only
 * reads it, so keep it in PSRAM like the other full-frame buffers. */
static uint16_t frame_buf[MOCK_W * MOCK_H] PG_EXT_RAM_BSS;
static uint32_t frame_no;

/* RGB565 components. */
static inline uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b)
{
	return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static void render_scene(void)
{
	/* Vertical gradient sky + horizontal floor at y >= 180. */
	for (int y = 0; y < MOCK_H; y++) {
		for (int x = 0; x < MOCK_W; x++) {
			if (y >= 180) {
				frame_buf[y * MOCK_W + x] = rgb565(92, 74, 58); /* floor */
			} else {
				uint8_t v = (uint8_t)(40 + y / 4);
				frame_buf[y * MOCK_W + x] = rgb565(v / 2, v / 2, v);
			}
		}
	}

	/* Person-shaped blob: head circle + body rectangle, static at (60..90,
	 * 70..170) — matches the mock detector's alarm narrative. */
	for (int y = 70; y < 170; y++) {
		for (int x = 60; x < 92; x++) {
			frame_buf[y * MOCK_W + x] = rgb565(180, 40, 40);
		}
	}
	for (int y = 50; y < 70; y++) {
		for (int x = 64; x < 88; x++) {
			frame_buf[y * MOCK_W + x] = rgb565(224, 172, 140);
		}
	}

	/* Moving box: x offset cycles over the frame width. */
	int box_x = (int)(frame_no * 7) % (MOCK_W - 60);

	for (int y = 120; y < 170; y++) {
		for (int x = box_x; x < box_x + 40; x++) {
			frame_buf[y * MOCK_W + x] = rgb565(30, 120, 200);
		}
	}
	frame_no++;
}

int pg_camera_init(void)
{
	render_scene();
	LOG_INF("[PG][CAM] mock camera ready (synthetic %dx%d RGB565)", MOCK_W, MOCK_H);
	return 0;
}

int pg_camera_capture(struct pg_frame *out)
{
	if (!out) {
		return -EINVAL;
	}
	render_scene();
	out->data = (uint8_t *)frame_buf;
	out->size = sizeof(frame_buf);
	out->width = MOCK_W;
	out->height = MOCK_H;
	return 0;
}

void pg_camera_deinit(void)
{
}
