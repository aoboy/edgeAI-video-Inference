/**
 * @file events.c
 * @brief ISR-safe event queue (k_msgq) linking producers to the main loop.
 */
#include "pg/events.h"

#include <errno.h>
#include <stdalign.h>
#include <zephyr/kernel.h>

K_MSGQ_DEFINE(pg_evt_q, sizeof(struct pg_event), PG_EVENT_QUEUE_LEN, alignof(struct pg_event));

void pg_events_init(void)
{
	k_msgq_purge(&pg_evt_q);
}

void pg_events_post(enum pg_event_type type)
{
	struct pg_event ev = {
		.type = type,
		.t_ms = k_uptime_get_32(),
	};

	/* ISR-safe: never block. If the consumer stalls we drop the oldest
	 * event first so the newest state always gets through. */
	if (k_msgq_put(&pg_evt_q, &ev, K_NO_WAIT) != 0) {
		struct pg_event drop;
		k_msgq_get(&pg_evt_q, &drop, K_NO_WAIT);
		k_msgq_put(&pg_evt_q, &ev, K_NO_WAIT);
	}
}

int pg_events_wait(struct pg_event *out, uint32_t timeout_ms)
{
	return k_msgq_get(&pg_evt_q, out, K_MSEC(timeout_ms)) == 0 ? 0 : -EAGAIN;
}
