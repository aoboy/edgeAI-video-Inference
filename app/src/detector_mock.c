/**
 * @file detector_mock.c
 * @brief Mock backend: deterministic synthetic detections, no model, no
 *        Zephyr. Pure C — compiled on target and host. The output format is
 *        identical to the real backends so the phase-1 console pipeline is
 *        exercised end-to-end.
 *
 * Detection schedule (index i = call count):
 *   i % 6 == 0 -> person  0.93  (alarm)
 *   i % 6 == 1 -> cat     0.77
 *   i % 6 == 2 -> bottle  0.66
 *   i % 6 == 3 -> person  0.82  (alarm)
 *   i % 6 == 4 -> car     0.58
 *   i % 6 == 5 -> dog     0.71
 */
#include "pg/detector.h"
#include "pg/labels.h"

#include <errno.h>
#include <stddef.h>
#include <string.h>

static const int mock_cls[6] = {
	PG_CLS_PERSON, PG_CLS_CAT, PG_CLS_BOTTLE,
	PG_CLS_PERSON, PG_CLS_CAR, PG_CLS_DOG,
};
static const float mock_score[6] = { 0.93f, 0.77f, 0.66f, 0.82f, 0.58f, 0.71f };

static uint32_t mock_runs;

static int mock_init(const struct pg_detector_cfg *cfg)
{
	(void)cfg;
	mock_runs = 0;
	return 0;
}

static int mock_detect(const uint16_t *rgb565, int width, int height,
		       struct pg_detection *out, int max, int *count)
{
	if (!out || !count || max <= 0) {
		return -EINVAL;
	}
	(void)rgb565;

	int slot = (int)(mock_runs % 6);
	mock_runs++;

	out[0].coco_id = mock_cls[slot];
	out[0].score = mock_score[slot];
	out[0].x1 = (int16_t)(width / 8);
	out[0].y1 = (int16_t)(height / 6);
	out[0].x2 = (int16_t)(width - width / 4);
	out[0].y2 = (int16_t)(height - height / 5);
	*count = 1;
	return 0;
}

const struct pg_detector_api *pg_backend_mock_api(void)
{
	static const struct pg_detector_api api = {
		.name = "mock",
		.init = mock_init,
		.detect = mock_detect,
	};
	return &api;
}
