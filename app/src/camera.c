/**
 * @file camera.c
 * @brief Hardware camera: Zephyr video API over the ESP32-S3 DVP controller +
 *        sensor. Negotiates RGB565 320x240; the detector is sensor-agnostic.
 *        The connected GOOUUU carrier identifies as OV5640, while the original
 *        OV2640 configuration remains available for that module variant.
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
#include <zephyr/video/video.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/sys_io.h>
#include <soc/gpio_reg.h>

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

#if CAM_HAS_DT
/* Recover from the ESP32 DVP driver's parked-after-starvation state. The
 * upstream recovery sequence is stop -> drain every buffer back to fifo_in ->
 * start. A plain stop/start does not restore the driver's buffer accounting. */
static int pg_camera_restart(void)
{
	int rc = video_stream_stop(g_cam, VIDEO_BUF_TYPE_INPUT);

	if (rc != 0) {
		return rc;
	}
	rc = video_driver_flush(g_cam, true);
	if (rc != 0) {
		return rc;
	}

	struct video_buffer *buf;
	int drained = 0;

	while ((rc = video_dequeue(g_cam, &buf, K_NO_WAIT)) == 0) {
		rc = video_enqueue(g_cam, buf);
		if (rc != 0) {
			return rc;
		}
		drained++;
	}
	if (rc != -EAGAIN) {
		return rc;
	}

	rc = video_stream_start(g_cam, VIDEO_BUF_TYPE_INPUT);
	LOG_INF("[PG][CAM] stream restarted after dequeue stall (%d buffers)", drained);
	return rc;
}
#endif

#if defined(CONFIG_PG_CAMERA_DIAGNOSTICS)
static struct video_buffer *g_diag_buf;
static struct video_buffer *g_diag_all[CAM_BUF_COUNT];
#endif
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
		struct video_buffer *buf = video_buffer_aligned_alloc(CAM_BYTES, 16,
								       K_FOREVER);

		if (!buf) {
			LOG_ERR("[PG][CAM] buffer alloc failed (i=%d)", i);
			return -ENOMEM;
		}
#if defined(CONFIG_PG_CAMERA_DIAGNOSTICS)
		g_diag_all[i] = buf;
		memset(buf->buffer, 0, CAM_BYTES);
		if (i == 0) {
			g_diag_buf = buf;
		}
#endif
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
	LOG_INF("[PG][CAM] hw camera ready: %dx%d RGB565, %d buffers", g_width, g_height,
		CAM_BUF_COUNT);
#if defined(CONFIG_PG_CAMERA_DIAGNOSTICS)
	/* Bring-up only: re-read the OV2640 identity after XCLK is running. */
	const struct i2c_dt_spec sensor =
		I2C_DT_SPEC_GET(DT_PHANDLE(DT_CHOSEN(zephyr_camera), source));
	uint8_t pid = 0, ver = 0;
	int bank_rc = i2c_reg_write_byte_dt(&sensor, 0xff, 0x01);
	int pid_rc = i2c_reg_read_byte_dt(&sensor, 0x0a, &pid);
	int ver_rc = i2c_reg_read_byte_dt(&sensor, 0x0b, &ver);

	LOG_INF("[PG][CAM] sensor probe: addr 0x%02x bank %d pid %d/0x%02x ver %d/0x%02x",
		sensor.addr, bank_rc, pid_rc, pid, ver_rc, ver);

	uint8_t reg_pid16[] = {0x30, 0x0a}, reg_ver16[] = {0x30, 0x0b};
	uint8_t pid16 = 0, ver16 = 0;
	int pid16_rc = i2c_write_read_dt(&sensor, reg_pid16, sizeof(reg_pid16),
					 &pid16, 1);
	int ver16_rc = i2c_write_read_dt(&sensor, reg_ver16, sizeof(reg_ver16),
					 &ver16, 1);

	LOG_INF("[PG][CAM] sensor 16-bit ID: pid %d/0x%02x ver %d/0x%02x",
		pid16_rc, pid16, ver16_rc, ver16);

	uint32_t edges[3] = {0};
	uint32_t prev = sys_read32(GPIO_IN_REG);

	for (int i = 0; i < 500000; i++) {
		uint32_t now = sys_read32(GPIO_IN_REG);
		uint32_t changed = now ^ prev;

		edges[0] += (changed >> 6) & 1;  /* VSYNC */
		edges[1] += (changed >> 7) & 1;  /* HREF */
		edges[2] += (changed >> 13) & 1; /* PCLK */
		prev = now;
	}
	LOG_INF("[PG][CAM] DVP edges: vsync %u href %u pclk %u",
		edges[0], edges[1], edges[2]);

#endif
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

	/* Frames completed while the previous inference ran are stale: analysing
	 * one reports who was in view seconds ago, which made detection look
	 * intermittent. Drain them and wait for the first frame completed after
	 * this trigger. */
	struct video_buffer *stale;
	int drained = 0;

	while (video_dequeue(g_cam, &stale, K_NO_WAIT) == 0) {
		if (video_enqueue(g_cam, stale) != 0) {
			break;
		}
		drained++;
	}
	if (drained > 0) {
		LOG_DBG("[PG][CAM] recycled %d stale frame(s)", drained);
	}

	struct video_buffer *buf;

	int rc = video_dequeue(g_cam, &buf, K_MSEC(CAM_TIMEOUT_MS));

	if (rc != 0) {
		LOG_ERR("[PG][CAM] dequeue timeout/error: %d", rc);
		int restart_rc = pg_camera_restart();

		if (restart_rc == 0) {
			rc = video_dequeue(g_cam, &buf, K_MSEC(CAM_TIMEOUT_MS));
			if (rc == 0) {
				g_last = buf;
				out->data = buf->buffer;
				out->size = buf->bytesused;
				out->width = g_width;
				out->height = g_height;
				return 0;
			}
		}
#if defined(CONFIG_PG_CAMERA_DIAGNOSTICS)
		if (g_diag_buf) {
			size_t nonzero = 0, last = 0;

			for (size_t i = 0; i < CAM_BYTES; i++) {
				if (g_diag_buf->buffer[i] != 0) {
					nonzero++;
					last = i;
				}
			}
			LOG_INF("[PG][CAM] DMA buffer %p: %u/%u nonzero, last %u, first %02x %02x %02x %02x",
				(void *)g_diag_buf->buffer, (unsigned)nonzero, CAM_BYTES,
				(unsigned)last, g_diag_buf->buffer[0], g_diag_buf->buffer[1],
				g_diag_buf->buffer[2], g_diag_buf->buffer[3]);
		}
		for (int b = 0; b < CAM_BUF_COUNT; b++) {
			size_t last = 0, nonzero = 0;

			for (size_t i = 0; i < CAM_BYTES; i++) {
				if (g_diag_all[b]->buffer[i] != 0) {
					nonzero++;
					last = i;
				}
			}
			LOG_INF("[PG][CAM] buf%d: %u nonzero, last %u, first %02x %02x",
				b, (unsigned)nonzero, (unsigned)last,
				g_diag_all[b]->buffer[0], g_diag_all[b]->buffer[1]);
		}
#endif
		return rc;
	}
#if defined(CONFIG_PG_CAMERA_DIAGNOSTICS)
	static bool preview_done;

	if (!preview_done) {
		static const char shades[] = " .:-=+*#%@";

		preview_done = true;
		uint32_t lum_sum = 0, lum_max = 0;
		int samples = 0;

		for (int y = 0; y < 40; y++) {
			char line[61];

			for (int x = 0; x < 60; x++) {
				uint16_t pixel = ((const uint16_t *)buf->buffer)
					[(y * g_height / 40) * g_width + (x * g_width / 60)];
				unsigned r = (pixel >> 11) & 0x1f;
				unsigned g = (pixel >> 5) & 0x3f;
				unsigned b = pixel & 0x1f;
				unsigned lum = (r * 8 * 77 + g * 4 * 150 + b * 8 * 29) >> 8;

				lum_sum += lum;
				lum_max = MAX(lum_max, lum);
				samples++;
				line[x] = shades[lum * 9 / 255];
			}
			line[60] = '\0';
			LOG_INF("[PG][CAM] %s", line);
		}
		LOG_INF("[PG][CAM] frame luma: mean %u max %u (0-255); a mean below "
			"~15 means the scene is too dark to detect",
			(unsigned)(lum_sum / (uint32_t)samples), (unsigned)lum_max);
	}
#endif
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
