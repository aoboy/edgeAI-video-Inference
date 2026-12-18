/**
 * @file main.c
 * @brief person-guard state machine.
 *
 * Loop: wait for PG_EV_MOTION -> capture -> detect -> (person?) 4 s buzzer
 * -> cooldown -> armed again. ALARM_DONE events keep the pipeline synchronous
 * even when the buzzer GPIO is absent (console-only builds).
 *
 * Phase 1 output contract: tagged single-line logs (see log_tags.h).
 */
#include "pg/buzzer.h"
#include "pg/camera.h"
#include "pg/detector.h"
#include "pg/events.h"
#include "pg/labels.h"
#include "pg/log_tags.h"
#include "pg/pir.h"
#include "pg/stats.h"

#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(person_guard, CONFIG_LOG_DEFAULT_LEVEL);

#define PG_VERSION "0.1.0"
#define STATS_HEARTBEAT_MS 30000

#if defined(CONFIG_PG_SNAPSHOT_MODE)
/* Snapshot mode: print the raw RGB565 frame between begin/end markers so
 * tools/fetch_snapshot.py can convert it to a PNG. Detection is skipped. */
static int g_snapshots;

static void snapshot_hex_line(size_t offset, const uint8_t *data, size_t len)
{
	static const char hex[] = "0123456789abcdef";
	char line[2 * 48 + 1];

	for (size_t i = 0; i < len; i++) {
		line[2 * i] = hex[data[i] >> 4];
		line[2 * i + 1] = hex[data[i] & 0x0f];
	}
	line[2 * len] = '\0';
	/* printk, not LOG: the log pipeline drops messages under a 90 KB burst.
	 * The offset lets the host detect and report any gap. */
	printk("[PG][CAM] %04x %s\n", (unsigned)offset, line);
}

static void snapshot_dump(const struct pg_frame *frame)
{
	if (g_snapshots >= CONFIG_PG_SNAPSHOT_MAX) {
		return;
	}

	const uint8_t *data = (const uint8_t *)frame->data;

	LOG_INF("[PG][CAM] snapshot begin %u %ux%u rgb565", (unsigned)frame->size,
		frame->width, frame->height);
	for (size_t off = 0; off < frame->size; off += 48) {
		snapshot_hex_line(off, data + off, MIN(frame->size - off, 48u));
		/* Throttle: the console backend drops lines under a raw burst. */
		k_msleep(1);
	}
	LOG_INF("[PG][CAM] snapshot end");
	g_snapshots++;
}
#endif

/* Backend registration: exactly one per build (Kconfig choice). */
#if defined(CONFIG_PG_BACKEND_TFLITE)
extern const struct pg_detector_api *pg_backend_tflite_api(void);
#elif defined(CONFIG_PG_BACKEND_EXECUTORCH)
extern const struct pg_detector_api *pg_backend_execu_api(void);
#else
extern const struct pg_detector_api *pg_backend_mock_api(void);
#endif

/* Embedded model blob (tools/blobify.py -> app/src/generated/). */
#if defined(CONFIG_PG_EMBED_MODEL)
extern const uint8_t pg_model_blob[];
extern const unsigned int pg_model_blob_len;
#endif

static void on_motion(void)
{
	pg_events_post(PG_EV_MOTION);
}

static void print_heartbeat(void)
{
	char line[96];

	if (pg_stats_format_kind(line, sizeof(line), PG_STAT_CAPTURE) > 0) {
		LOG_INF("[PG][STAT] %s", line);
	}
	if (pg_stats_format_kind(line, sizeof(line), PG_STAT_INFERENCE) > 0) {
		LOG_INF("[PG][STAT] %s", line);
	}
	if (pg_stats_format_kind(line, sizeof(line), PG_STAT_PIPELINE) > 0) {
		LOG_INF("[PG][STAT] %s", line);
	}
	LOG_INF("[PG][STAT] motion=%u alarms=%u frames=%u",
		g_pg_stats.motion_events, g_pg_stats.person_alarms, g_pg_stats.frames_captured);
}

struct detect_attempt {
	bool person;
	int count;
	uint32_t cap_ms;
	uint32_t inf_ms;
};

/* Capture one fresh frame and run the detector on it. Returns 0 on success
 * (result in *a), negative on capture/inference failure. */
static int detect_once(struct pg_detection *dets, struct detect_attempt *a)
{
	struct pg_frame frame;
	uint32_t t0 = k_uptime_get_32();
	int rc = pg_camera_capture(&frame);

	if (rc != 0) {
		LOG_ERR("[PG][CAM] capture failed: %d (re-arming)", rc);
		return rc;
	}
	a->cap_ms = k_uptime_get_32() - t0;
	pg_stats_record(PG_STAT_CAPTURE, a->cap_ms);
	g_pg_stats.frames_captured++;
	LOG_INF("[PG][CAM] frame ok: %u B, %ux%u, %u ms",
		(unsigned)frame.size, frame.width, frame.height, a->cap_ms);

#if defined(CONFIG_PG_SNAPSHOT_MODE)
	snapshot_dump(&frame);
	a->count = 0;
	a->person = false;
	a->inf_ms = 0;
	return 0;
#endif

	t0 = k_uptime_get_32();
	a->count = 0;
	rc = pg_detector_detect((const uint16_t *)frame.data, frame.width,
				frame.height, dets, CONFIG_PG_MAX_DETECTIONS,
				&a->count);
	a->inf_ms = k_uptime_get_32() - t0;
	if (rc != 0) {
		LOG_ERR("[PG][DET] inference failed: %d", rc);
		return rc;
	}
	pg_stats_record(PG_STAT_INFERENCE, a->inf_ms);
	g_pg_stats.detections_total += (uint32_t)a->count;

	a->person = false;
	for (int i = 0; i < a->count; i++) {
		const struct pg_detection *d = &dets[i];

		LOG_INF("[PG][DET] %s %.2f bbox=[%d,%d,%d,%d]",
			pg_label_for(d->coco_id), (double)d->score,
			d->x1, d->y1, d->x2, d->y2);
		if (pg_is_person(d->coco_id) &&
		    d->score * 100.0f >= (float)CONFIG_PG_DET_THRESHOLD_PCT) {
			a->person = true;
		}
	}
	if (a->count == 0) {
		LOG_INF("[PG][DET] no detections (%u ms)", a->inf_ms);
	}
	return 0;
}

int main(void)
{
	LOG_INF("[PG][SYS] person-guard v%s backend=%s board=%s hw=\"%s\"",
		PG_VERSION,
#if defined(CONFIG_PG_BACKEND_TFLITE)
		pg_backend_tflite_api()->name,
#elif defined(CONFIG_PG_BACKEND_EXECUTORCH)
		pg_backend_execu_api()->name,
#else
		pg_backend_mock_api()->name,
#endif
		CONFIG_BOARD, CONFIG_PG_HARDWARE_NAME);

	pg_events_init();
	pg_buzzer_init();

#if defined(CONFIG_PG_BACKEND_TFLITE)
	pg_detector_register(pg_backend_tflite_api());
#elif defined(CONFIG_PG_BACKEND_EXECUTORCH)
	pg_detector_register(pg_backend_execu_api());
#else
	pg_detector_register(pg_backend_mock_api());
#endif

	struct pg_detector_cfg dcfg = {
		.score_threshold_pct = CONFIG_PG_DET_THRESHOLD_PCT,
#if defined(CONFIG_PG_EMBED_MODEL)
		.model_data = (const char *)pg_model_blob,
		.model_size = pg_model_blob_len,
#endif
	};
	if (pg_detector_init(&dcfg) != 0) {
		LOG_ERR("[PG][SYS] detector init failed: halting");
		return -EFAULT;
	}
#if defined(CONFIG_PG_EMBED_MODEL)
	LOG_INF("[PG][SYS] model embedded: %u B, threshold %d%%",
		pg_model_blob_len, CONFIG_PG_DET_THRESHOLD_PCT);
#else
	LOG_INF("[PG][SYS] no model embedded (backend=%s), threshold %d%%",
		pg_detector_name(), CONFIG_PG_DET_THRESHOLD_PCT);
#endif

	if (pg_camera_init() != 0) {
		LOG_ERR("[PG][SYS] camera init failed: halting");
		return -EFAULT;
	}
	if (pg_pir_init(on_motion) != 0) {
		LOG_ERR("[PG][SYS] PIR init failed: halting");
		return -EFAULT;
	}

	LOG_INF("[PG][SYS] armed: motion -> capture -> detect -> alarm");

	struct pg_detection dets[CONFIG_PG_MAX_DETECTIONS];

	for (;;) {
		struct pg_event ev;

		int rc = pg_events_wait(&ev, STATS_HEARTBEAT_MS);

		if (rc == -EAGAIN) {
			print_heartbeat();
			continue;
		}

		if (ev.type != PG_EV_MOTION) {
			continue; /* ALARM_DONE is handled inline below */
		}

		if (pg_buzzer_active()) {
			LOG_WRN("[PG][IR ] motion while alarm active: ignored");
			continue;
		}

		pg_stats_count_motion();

		/* ---- capture + detect (optional retry on misses) ---- */
		struct detect_attempt a;
		int attempt_limit = 1;
#if defined(CONFIG_PG_RETRY_ON_MISS)
		attempt_limit = 2;
#endif
		int attempt_rc = 0;

		memset(&a, 0, sizeof(a));
		for (int attempt = 0; attempt < attempt_limit; attempt++) {
			if (attempt > 0) {
				LOG_INF("[PG][DET] no person on first frame; trying a fresh one");
			}
			attempt_rc = detect_once(dets, &a);
			if (attempt_rc != 0) {
				break;
			}
#if defined(CONFIG_PG_SNAPSHOT_MODE)
			break;
#endif
			if (a.person) {
				break;
			}
		}
		if (attempt_rc != 0) {
			continue;
		}
		pg_stats_record(PG_STAT_PIPELINE, a.cap_ms + a.inf_ms);

		if (a.person) {
			pg_stats_count_person_alarm();
			pg_buzzer_alarm_start((uint32_t)CONFIG_PG_BUZZ_MS);
			/* ALARM_DONE event lands back in the queue and the
			 * cooldown below keeps re-triggers honest. */
		} else {
			LOG_INF("[PG][DET] no person (threshold %d%%): re-armed",
				CONFIG_PG_DET_THRESHOLD_PCT);
		}

		/* ---- cooldown: drain ALARM_DONE if present, then pause ---- */
		if (a.person) {
			/* Wait for the alarm to finish instead of spinning. A PIR
			 * event can arrive while the alarm is active; it is not an
			 * alarm-done event and must not cancel the buzzer early. */
			struct pg_event done;
			uint32_t wait_ms = (uint32_t)CONFIG_PG_BUZZ_MS + 2000;
			uint32_t start_ms = k_uptime_get_32();
			bool done_seen = false;

			while ((uint32_t)(k_uptime_get_32() - start_ms) < wait_ms) {
				uint32_t elapsed = k_uptime_get_32() - start_ms;

				if (pg_events_wait(&done, wait_ms - elapsed) != 0) {
					break;
				}
				if (done.type == PG_EV_ALARM_DONE) {
					done_seen = true;
					break;
				}
				/* Discard unrelated motion and keep waiting. */
			}
			if (!done_seen) {
				LOG_WRN("[PG][BUZ] alarm-done event missed; forcing idle");
				pg_buzzer_alarm_cancel();
			}
		}
		k_sleep(K_MSEC(CONFIG_PG_COOLDOWN_MS));
		LOG_INF("[PG][SYS] re-armed (cooldown %d ms elapsed)", CONFIG_PG_COOLDOWN_MS);
	}
	return 0;
}
