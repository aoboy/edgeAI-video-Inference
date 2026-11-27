/**
 * @file events.h
 * @brief Minimal event queue connecting ISR/callback producers (PIR, buzzer
 *        work, sim timer) to the main state-machine loop.
 */
#ifndef PG_EVENTS_H
#define PG_EVENTS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

enum pg_event_type {
	PG_EV_MOTION = 0,   /* PIR tripped (real or simulated)            */
	PG_EV_ALARM_DONE,   /* buzzer finished its PG_BUZZ_MS window      */
};

struct pg_event {
	enum pg_event_type type;
	uint32_t t_ms;      /* ms since boot when the event was produced  */
};

/** Queue depth: motion + alarm-done never pile up in practice. */
#define PG_EVENT_QUEUE_LEN 8

/** Call once from main before anything else. */
void pg_events_init(void);

/** Producer side: post an event, dropping the oldest if full (never blocks). */
void pg_events_post(enum pg_event_type type);

/**
 * Consumer side: wait up to timeout_ms for one event.
 * @return 0 and fills *out on success; -EAGAIN on timeout.
 */
int pg_events_wait(struct pg_event *out, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif
#endif /* PG_EVENTS_H */
