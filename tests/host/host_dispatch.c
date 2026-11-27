/**
 * @file host_dispatch.c
 * @brief Host-side stand-in for app/src/detector_dispatch.c (which uses the
 *        Zephyr logging subsystem). Same three functions, printf-free; the
 *        test asserts on return values, not log lines.
 */
#include "pg/detector.h"

#include <errno.h>

static const struct pg_detector_api *g_api;

void pg_detector_register(const struct pg_detector_api *api)
{
	g_api = api;
}

const char *pg_detector_name(void)
{
	return g_api ? g_api->name : "";
}

int pg_detector_init(const struct pg_detector_cfg *cfg)
{
	if (!g_api) {
		return -ENODEV;
	}
	return g_api->init(cfg);
}

int pg_detector_detect(const uint16_t *rgb565, int width, int height,
		       struct pg_detection *out, int max, int *count)
{
	if (!g_api) {
		return -ENODEV;
	}
	return g_api->detect(rgb565, width, height, out, max, count);
}
