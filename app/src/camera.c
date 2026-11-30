/**
 * @file camera.c
 * @brief Hardware camera: Zephyr video API over the ESP32-S3 DVP controller +
 *        sensor (OV2640 on the GOOUUU ESP32-S3-CAM). Negotiates RGB565
 *        320x240 — the detector is sensor-agnostic. An optional OV5640
 *        template exists, but OV2640 is the target hardware.
 *
 * Buffer flow (input streaming): N pre-allocated buffers are enqueued before
 * stream start; on each capture the previous buffer is re-enqueued and a full
 * buffer is dequeued. The frame handed to the caller stays valid until the
 * next capture (single-consumer pipeline in main.c).
 */
#include "pg/camera.h"
#include "pg/log_tags.h"

#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/drivers/video.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(pg_camera, CONFIG_LOG_DEFAULT_LEVEL);

#define CAM_WIDTH     CONFIG_PG_CAMERA_WIDTH
#define CAM_HEIGHT    CONFIG_PG_CAMERA_HEIGHT
#define CAM_BYTES     (CAM_WIDTH * CAM_HEIGHT * 2) /* RGB565 */
#define CAM_BUF_COUNT 3
#define CAM_TIMEOUT_MS 2000

#if DT_NODE_EXISTS(DT_CHOSEN(zephyr_camera))
#define CAM_HAS_DT 1
static const struct device *const g_cam = DEVICE_DT_GET(DT_CHOSEN(zephyr_camera));
#else
#define CAM_HAS_DT 0
static const struct device *g_cam;
#endif

static struct video_buffer *g_last;
static uint16_t g_width, g_height;

int pg_camera_init(void)
{
#if !CAM_HAS_DT
	LOG_ERR("[PG][CAM] no zephyr,camera chosen node: add the camera devicetree "
		"(see docs/wiring.md) or build with CONFIG_PG_CAMERA_MOCK=y");
	return -ENODEV;
#else
	if (!device_is_ready(g_cam)) {
		LOG_ERR("[PG][CAM] video device %s not ready", g_cam->name);
		return -ENODEV;
	}

	struct video_format fmt = {
		.pixelformat = VIDEO_PIX_FMT_RGB565,
		.width = CAM_WIDTH,
		.height = CAM_HEIGHT,
		.pitch = CAM_WIDTH * 2,
	};
	int rc = video_set_format(g_cam, &fmt);

	if (rc != 0) {
		LOG_ERR("[PG][CAM] set_format RGB565 %dx%d failed: %d",
			CAM_WIDTH, CAM_HEIGHT, rc);
		return rc;
	}
	g_width = CAM_WIDTH;
	g_height = CAM_HEIGHT;

	/* Pre-queue the buffer pool so DMA has somewhere to write. */
	for (int i = 0; i < CAM_BUF_COUNT; i++) {
		struct video_buffer *buf = video_buffer_alloc(CAM_BYTES, K_FOREVER);

		if (!buf) {
			LOG_ERR("[PG][CAM] buffer alloc failed (i=%d)", i);
			return -ENOMEM;
		}
		/* video_buffer_alloc() leaves type at 0; video_enqueue() rejects
		 * that on current Zephyr. Declare these as capture buffers. */
		buf->type = VIDEO_BUF_TYPE_INPUT;
		rc = video_enqueue(g_cam, buf);
		if (rc != 0) {
			LOG_ERR("[PG][CAM] enqueue failed (i=%d): %d", i, rc);
			return rc;
		}
	}

	rc = video_stream_start(g_cam, VIDEO_BUF_TYPE_INPUT);
	if (rc != 0) {
		LOG_ERR("[PG][CAM] stream_start failed: %d", rc);
		return rc;
	}
	LOG_INF("[PG][CAM] hw camera ready: %dx%d RGB565, %d buffers", g_width, g_height, CAM_BUF_COUNT);
	return 0;
#endif
}

int pg_camera_capture(struct pg_frame *out)
{
#if !CAM_HAS_DT
	return -ENODEV;
#else
	/* Recycle the previously returned buffer, then take the next full one. */
	if (g_last) {
		int rc = video_enqueue(g_cam, g_last);

		g_last = NULL;
		if (rc != 0) {
			LOG_ERR("[PG][CAM] recycle enqueue failed: %d", rc);
			return rc;
		}
	}

	struct video_buffer *buf;

	int rc = video_dequeue(g_cam, &buf, K_MSEC(CAM_TIMEOUT_MS));

	if (rc != 0) {
		LOG_ERR("[PG][CAM] dequeue timeout/error: %d", rc);
		return rc;
	}
	g_last = buf;

	out->data = buf->buffer;
	out->size = buf->bytesused;
	out->width = g_width;
	out->height = g_height;
	return 0;
#endif
}

void pg_camera_deinit(void)
{
#if CAM_HAS_DT
	video_stream_stop(g_cam, VIDEO_BUF_TYPE_INPUT);
	g_last = NULL;
#endif
}
