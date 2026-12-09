/**
 * @file main.c
 * @brief Host-side pipeline test: the pure core (labels, stats, preprocess,
 *        mock detector) runs on the workstation with plain printf and the same
 *        [PG][...] console tags as the firmware. Validates:
 *          1. RGB565 -> interleaved NHWC RGB888 resize geometry
 *          2. int8 quantization clamping and rounding
 *          3. VOC-6 label mapping (person triggers alarm, others do not)
 *          4. mock detector schedule (person on run 1 and 4)
 */
#include "pg/detector.h"
#include "pg/labels.h"
#include "pg/preprocess.h"
#include "pg/stats.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define FRAME_W 320
#define FRAME_H 240

static uint16_t frame[FRAME_W * FRAME_H];

static void fill_frame(void)
{
	for (int y = 0; y < FRAME_H; y++) {
		for (int x = 0; x < FRAME_W; x++) {
			uint8_t r = (uint8_t)(x * 255 / FRAME_W);
			uint8_t g = (uint8_t)(y * 255 / FRAME_H);
			uint8_t b = 64;
			/* person-ish blob */
			if (x > 80 && x < 110 && y > 60 && y < 160) {
				r = 200; g = 60; b = 60;
			}
			frame[y * FRAME_W + x] = (uint16_t)(((r >> 3) << 11) |
							    ((g >> 2) << 5) |
							    (b >> 3));
		}
	}
}

static int failures;

static void check(int ok, const char *what)
{
	printf("[PG][TEST] %-46s %s\n", what, ok ? "PASS" : "FAIL");
	if (!ok) {
		failures++;
	}
}

int main(void)
{
	printf("[PG][SYS] person-guard host test (pure core)\n");
	fill_frame();

	/* 1. resize geometry and NHWC channel order */
	static uint8_t nhwc[300 * 300 * 3];
	int rc = pg_resize_rgb565_to_nhwc_rgb888(frame, FRAME_W, FRAME_H,
						 nhwc, 300, 300);
	check(rc == 0, "resize 320x240 -> 300x300 NHWC");
	/* Top-left source pixel is RGB(0,0,64) before RGB565 truncation. */
	check(nhwc[0] == 0 && nhwc[1] == 0 && nhwc[2] == 64,
	      "RGB channels are interleaved in NHWC order");
	/* bottom-right dst pixel maps to src (319,239): r=254 -> 5-bit 248 */
	check(nhwc[(299 * 300 + 299) * 3] == 248, "corner pixel carried through");

	/* 1b. letterbox geometry: 320x240 into 300x300 keeps aspect */
	static uint8_t lbx[300 * 300 * 3];
	struct pg_letterbox_rect lb;
	rc = pg_letterbox_rgb565_to_nhwc_rgb888(frame, FRAME_W, FRAME_H,
						lbx, 300, 300, &lb);
	check(rc == 0, "letterbox 320x240 -> 300x300");
	check(lb.x == 0 && lb.y == 37 && lb.w == 300 && lb.h == 225,
	      "letterbox content rect keeps 4:3 aspect");
	check(lbx[0] == 114 && lbx[1] == 114 && lbx[2] == 114,
	      "letterbox border is neutral grey");
	{
		int lx = 95 * 300 / FRAME_W;
		int ly = 37 + 100 * 225 / FRAME_H;

		check(lbx[(ly * 300 + lx) * 3] > lbx[(ly * 300 + lx) * 3 + 1],
		      "person blob stays red inside the letterbox");
	}

	/* red blob maps near the same relative position: sample center-ish */
	int cx = 95 * 300 / FRAME_W, cy = 100 * 300 / FRAME_H;
	uint8_t r = nhwc[(cy * 300 + cx) * 3];
	uint8_t g = nhwc[(cy * 300 + cx) * 3 + 1];
	check(r > g, "person blob stays red after resize");

	/* 2. quantization: SSD-style scale 1/128, zp -1 (domain [0,1])
	 *    pixel 255 -> (1.0)/(1/128) = 128 -> +(-1) -> 127 (top)
	 *    pixel 0   -> 0 + (-1) = -1 (zero point)
	 *    pixel 64  -> (64/255)*128 = 32.13 -> 32 + (-1) = 31 */
	static int8_t q[256];
	uint8_t ramp[256];
	for (int i = 0; i < 256; i++) {
		ramp[i] = (uint8_t)i;
	}
	rc = pg_quantize_rgb888_int8(ramp, 256, 1.0f / 128.0f, -1, q);
	check(rc == 0, "quantize ramp scale=1/128 zp=-1");
	check(q[255] == 127, "pixel 255 lands at 127");
	check(q[0] == -1, "pixel 0 lands at zero_point -1");
	check(q[64] == 31, "pixel 64 quantizes to 31");

	/* 3. labels */
	check(strcmp(pg_label_for(0), "person") == 0, "label(0) == person");
	check(strcmp(pg_label_for(16), "cat") == 0, "label(16) == cat");
	check(PG_CLS_BOTTLE == 43, "bottle id matches COCO labelmap (44 - 1)");
	check(strcmp(pg_label_for(PG_CLS_BOTTLE), "bottle") == 0,
	      "label(PG_CLS_BOTTLE) == bottle");
	check(strcmp(pg_label_for(5), "object") == 0, "label(5) == object");
	check(pg_is_person(0) && !pg_is_person(2), "person gate");

	/* 4. mock detector schedule through the real vtable */
	pg_detector_register(pg_backend_mock_api());
	struct pg_detector_cfg cfg = { .score_threshold_pct = 60 };
	check(pg_detector_init(&cfg) == 0, "mock backend init");

	struct pg_detection dets[8];
	int alarms = 0;
	for (int run = 0; run < 6; run++) {
		int count = 0;
		rc = pg_detector_detect(frame, FRAME_W, FRAME_H,
					dets, 8, &count);
		check(rc == 0 && count == 1, "detect pass");
		g_pg_stats.detections_total += (uint32_t)count;

		const struct pg_detection *d = &dets[0];
		printf("[PG][DET] %s %.2f bbox=[%d,%d,%d,%d]\n",
		       pg_label_for(d->coco_id), (double)d->score,
		       d->x1, d->y1, d->x2, d->y2);

		int person = pg_is_person(d->coco_id) &&
			     d->score * 100.0f >= 60.0f;
		if (person) {
			alarms++;
			printf("[PG][BUZ] person detected -> buzzer ON 4000 ms\n");
		}
	}
	check(alarms == 2, "two person alarms across the 6-run schedule");
	check(g_pg_stats.detections_total == 6, "stats counted 6 detections");

	char line[96];
	pg_stats_format_kind(line, sizeof(line), PG_STAT_INFERENCE);
	printf("[PG][STAT] %s\n", line);

	printf("[PG][SYS] host test %s (%d failure%s)\n",
	       failures ? "FAILED" : "PASSED", failures, failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
