/**
 * @file pir.c
 * @brief HC-SR501 PIR trigger with warm-up suppression + debounce, or a
 *        simulated PIR for host demos (CONFIG_PG_PIR_SIM).
 */
#include "pg/events.h"
#include "pg/log_tags.h"
#include "pg/pir.h"

#include <errno.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(pg_pir, CONFIG_LOG_DEFAULT_LEVEL);

#define PIR_SOURCE_DT  1
#define PIR_SOURCE_SIM 2
#define PIR_SOURCE_OFF 3

#if DT_NODE_EXISTS(DT_NODELABEL(pg_pir)) && !defined(CONFIG_PG_PIR_SIM)
#define PIR_SOURCE PIR_SOURCE_DT
#elif defined(CONFIG_PG_PIR_SIM)
#define PIR_SOURCE PIR_SOURCE_SIM
#else
#define PIR_SOURCE PIR_SOURCE_OFF
#endif

static pg_pir_cb_t g_cb;
static bool g_warmup_warned;

#if PIR_SOURCE == PIR_SOURCE_DT
static const struct gpio_dt_spec g_pir = GPIO_DT_SPEC_GET(DT_NODELABEL(pg_pir), gpios);
static struct gpio_callback g_gpio_cb;
static uint32_t g_last_trig_ms;
#endif

#if PIR_SOURCE == PIR_SOURCE_SIM
static void sim_tick(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(g_sim_work, sim_tick);
#endif

bool pg_pir_warming_up(void)
{
	return k_uptime_get_32() < (uint32_t)CONFIG_PG_WARMUP_MS;
}

/* Called from ISR (gpio) or workqueue (sim) context: post the event. */
static void fire_motion(void)
{
	if (pg_pir_warming_up()) {
		if (!g_warmup_warned) {
			g_warmup_warned = true;
			LOG_WRN("[PG][IR ] motion during PIR warm-up ignored "
				"(HC-SR501 needs ~%d s to settle)", CONFIG_PG_WARMUP_MS / 1000);
		}
		return;
	}
	if (g_cb) {
		g_cb();
	}
}

#if PIR_SOURCE == PIR_SOURCE_DT
static void gpio_isr(const struct device *dev, struct gpio_callback *cb, uint32_t pins)
{
	ARG_UNUSED(dev);
	ARG_UNUSED(cb);
	ARG_UNUSED(pins);

	uint32_t now = k_uptime_get_32();

	if (now - g_last_trig_ms < (uint32_t)CONFIG_PG_PIR_DEBOUNCE_MS) {
		return;
	}
	g_last_trig_ms = now;
	fire_motion();
}
#endif

#if PIR_SOURCE == PIR_SOURCE_SIM
static void sim_tick(struct k_work *work)
{
	ARG_UNUSED(work);
	fire_motion();
	LOG_INF("[PG][IR ] simulated motion (period %d ms)", CONFIG_PG_PIR_SIM_PERIOD_MS);
	k_work_schedule(&g_sim_work, K_MSEC(CONFIG_PG_PIR_SIM_PERIOD_MS));
}
#endif

int pg_pir_init(pg_pir_cb_t cb)
{
	g_cb = cb;

#if PIR_SOURCE == PIR_SOURCE_DT
	if (!gpio_is_ready_dt(&g_pir)) {
		LOG_ERR("[PG][IR ] PIR gpio not ready");
		return -ENODEV;
	}
	int rc = gpio_pin_configure_dt(&g_pir, GPIO_INPUT);

	if (rc != 0) {
		LOG_ERR("[PG][IR ] PIR configure failed: %d", rc);
		return rc;
	}
	rc = gpio_pin_interrupt_configure_dt(&g_pir, GPIO_INT_EDGE_TO_ACTIVE);
	if (rc != 0) {
		LOG_ERR("[PG][IR ] PIR interrupt config failed: %d", rc);
		return rc;
	}
	gpio_init_callback(&g_gpio_cb, gpio_isr, BIT(g_pir.pin));
	rc = gpio_add_callback(g_pir.port, &g_gpio_cb);
	if (rc != 0) {
		return rc;
	}
	LOG_INF("[PG][IR ] armed, waiting for motion (gpio %d active-high, "
		"warm-up up to %d s)", g_pir.pin, CONFIG_PG_WARMUP_MS / 1000);
	return 0;
#elif PIR_SOURCE == PIR_SOURCE_SIM
	LOG_INF("[PG][IR ] simulated PIR: motion every %d ms", CONFIG_PG_PIR_SIM_PERIOD_MS);
	k_work_schedule(&g_sim_work, K_MSEC(CONFIG_PG_PIR_SIM_PERIOD_MS));
	return 0;
#else
	LOG_WRN("[PG][IR ] no PIR in devicetree and PG_PIR_SIM is off: "
		"trigger source disabled (add app/overlays/pg_hardware.overlay)");
	return 0;
#endif
}
