/**
 * @file buzzer.c
 * @brief KY-012 beep-pattern alarm: PG_BUZZ_MS total at PG_BUZZ_PERIOD_MS,
 *        50 % duty, from the system work queue. If the buzzer DT node is
 *        absent the timing still runs and ALARM_DONE is still posted, so the
 *        pipeline contract holds on mock/host builds (console-only alarm).
 */
#include "pg/buzzer.h"
#include "pg/events.h"
#include "pg/log_tags.h"

#include <errno.h>
#include <string.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(pg_buzzer, CONFIG_LOG_DEFAULT_LEVEL);

#if DT_NODE_EXISTS(DT_NODELABEL(pg_buzzer))
static const struct gpio_dt_spec g_buzz = GPIO_DT_SPEC_GET(DT_NODELABEL(pg_buzzer), gpios);
#define BUZZ_HAS_GPIO 1
#else
#define BUZZ_HAS_GPIO 0
#endif

enum buzz_phase { BUZZ_IDLE = 0, BUZZ_ON, BUZZ_OFF };

static struct {
	enum buzz_phase phase;
	uint32_t end_ms; /* absolute k_uptime when the alarm must end */
	bool has_gpio;
} g_st;

static void alarm_tick(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(g_alarm_work, alarm_tick);

static void gpio_set(bool on)
{
#if BUZZ_HAS_GPIO
	if (g_st.has_gpio) {
		gpio_pin_set_dt(&g_buzz, on ? 1 : 0);
	}
#else
	ARG_UNUSED(on);
#endif
}

static void alarm_tick(struct k_work *work)
{
	ARG_UNUSED(work);
	uint32_t now = k_uptime_get_32();

	if (g_st.phase == BUZZ_IDLE) {
		return;
	}
	if ((int32_t)(now - g_st.end_ms) >= 0) {
		/* Alarm window complete: silence, release, notify. */
		gpio_set(false);
		g_st.phase = BUZZ_IDLE;
		LOG_INF("[PG][BUZ] off (alarm complete)");
		pg_events_post(PG_EV_ALARM_DONE);
		return;
	}
	/* Toggle the 50 % duty pattern and re-arm for the half period. */
	bool turning_on = (g_st.phase == BUZZ_OFF);

	gpio_set(turning_on);
	g_st.phase = turning_on ? BUZZ_ON : BUZZ_OFF;
	k_work_schedule(&g_alarm_work, K_MSEC(CONFIG_PG_BUZZ_PERIOD_MS / 2));
}

int pg_buzzer_init(void)
{
	memset(&g_st, 0, sizeof(g_st));

#if BUZZ_HAS_GPIO
	if (!gpio_is_ready_dt(&g_buzz)) {
		LOG_ERR("[PG][BUZ] buzzer gpio not ready");
		return -ENODEV;
	}
	int rc = gpio_pin_configure_dt(&g_buzz, GPIO_OUTPUT_INACTIVE);

	if (rc != 0) {
		LOG_ERR("[PG][BUZ] buzzer configure failed: %d", rc);
		return rc;
	}
	g_st.has_gpio = true;
	LOG_INF("[PG][BUZ] ready (gpio %d, alarm %d ms, period %d ms)",
		g_buzz.pin, CONFIG_PG_BUZZ_MS, CONFIG_PG_BUZZ_PERIOD_MS);
	return 0;
#else
	LOG_INF("[PG][BUZ] no buzzer in devicetree: alarm will be console-only "
		"(still lasts %d ms and posts ALARM_DONE)", CONFIG_PG_BUZZ_MS);
	return 0;
#endif
}

int pg_buzzer_alarm_start(uint32_t duration_ms)
{
	uint32_t now = k_uptime_get_32();

	if (g_st.phase != BUZZ_IDLE && (int32_t)(now - g_st.end_ms) < 0) {
		/* Already alarming: extend instead of double-scheduling. */
		g_st.end_ms = now + duration_ms;
		return 0;
	}
	g_st.end_ms = now + duration_ms;
	g_st.phase = BUZZ_ON;
	gpio_set(true);
	LOG_INF("[PG][BUZ] person detected -> buzzer ON %u ms "
		"(pattern %d ms)", duration_ms, CONFIG_PG_BUZZ_PERIOD_MS);
	k_work_schedule(&g_alarm_work, K_MSEC(CONFIG_PG_BUZZ_PERIOD_MS / 2));
	return 0;
}

void pg_buzzer_alarm_cancel(void)
{
	k_work_cancel_delayable(&g_alarm_work);
	gpio_set(false);
	if (g_st.phase != BUZZ_IDLE) {
		g_st.phase = BUZZ_IDLE;
		LOG_INF("[PG][BUZ] alarm cancelled");
	}
}

bool pg_buzzer_active(void)
{
	return g_st.phase != BUZZ_IDLE;
}
