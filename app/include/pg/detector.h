/**
 * @file detector.h
 * @brief Detector backend contract. Every backend (mock, tflite, executorch)
 *        implements struct pg_detector_api and registers itself at init time.
 *        main.c only ever talks to the vtable — it never knows which backend
 *        is compiled in.
 *
 * Backends are selected by the Kconfig choice PG_BACKEND_*; each backend lives
 * in its own translation unit:
 *   detector_mock.c    - synthetic detections, no model
 *   detector_tflite.cpp- TensorFlow Lite Micro (COCO SSD int8)
 *   detector_execu.cpp - ExecuTorch (portable kernels; host runtime phase 1)
 */
#ifndef PG_DETECTOR_H
#define PG_DETECTOR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

/** One reported object. Coordinates are in the *input frame* space. */
struct pg_detection {
	int coco_id;             /* see labels.h; PG_CLS_UNKNOWN if unmapped */
	float score;             /* 0.0 .. 1.0 */
	int16_t x1, y1, x2, y2;  /* bbox, inclusive corners */
};

struct pg_detector_cfg {
	const char *model_data;  /* embedded blob (may be NULL for mock)   */
	size_t model_size;
	int score_threshold_pct; /* minimum score to report, in percent    */
};

struct pg_detector_api {
	/** Short backend name for the boot banner, e.g. "tflite-micro". */
	const char *name;

	/**
	 * One-time init. Returns 0 on success, negative errno on failure.
	 * Must not allocate from the Zephyr heap; use static/PSRAM buffers.
	 */
	int (*init)(const struct pg_detector_cfg *cfg);

	/**
	 * Run detection on one RGB565 frame.
	 *
	 * @param rgb565   frame pixels, little-endian RGB565, row-major
	 * @param width/height frame dimensions
	 * @param out      caller-provided array
	 * @param max      capacity of out
	 * @param count    [out] number of detections written
	 * @return 0 on success (including "0 detections"), negative on error
	 */
	int (*detect)(const uint16_t *rgb565, int width, int height,
		      struct pg_detection *out, int max, int *count);
};

/** Register the active backend (called once from main before init). */
void pg_detector_register(const struct pg_detector_api *api);

/* Backend entry points (implemented in detector_mock.c, detector_tflite.cpp,
 * detector_execu.cpp). main.c registers exactly one per build; tests/host
 * uses the mock directly. */
const struct pg_detector_api *pg_backend_mock_api(void);
const struct pg_detector_api *pg_backend_tflite_api(void);
const struct pg_detector_api *pg_backend_execu_api(void);

/** Active backend name ("" if none registered). */
const char *pg_detector_name(void);

/** Init the registered backend; logs and returns its status. */
int pg_detector_init(const struct pg_detector_cfg *cfg);

/** Run detection on the active backend; returns its status. */
int pg_detector_detect(const uint16_t *rgb565, int width, int height,
		       struct pg_detection *out, int max, int *count);

#ifdef __cplusplus
}
#endif
#endif /* PG_DETECTOR_H */
