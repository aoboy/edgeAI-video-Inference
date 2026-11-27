/**
 * @file detector_dispatch.c
 * @brief Global dispatch to the registered backend. main.c registers one
 *        backend at boot (selection is a Kconfig #if, keeping the switch
 *        explicit and greppable); everything else uses this module.
 */
#include "pg/detector.h"

#include <errno.h>
#include <zephyr/logging/log.h>

LOG_MODULE_DECLARE(person_guard, CONFIG_LOG_DEFAULT_LEVEL);

static const struct pg_detector_api *g_api;

void pg_detector_register(const struct pg_detector_api *api)
{
	__ASSERT_NO_MSG(api != NULL);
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
	int rc = g_api->init(cfg);

	if (rc != 0) {
		LOG_ERR("[PG][DET] backend %s init failed: %d", g_api->name, rc);
	}
	return rc;
}

int pg_detector_detect(const uint16_t *rgb565, int width, int height,
		       struct pg_detection *out, int max, int *count)
{
	if (!g_api) {
		return -ENODEV;
	}
	return g_api->detect(rgb565, width, height, out, max, count);
}
