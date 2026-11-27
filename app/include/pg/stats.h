/**
 * @file stats.h
 * @brief Rolling latency/counter statistics. Pure C (no Zephyr), also used by
 *        tests/host. The caller decides when/what to print.
 */
#ifndef PG_STATS_H
#define PG_STATS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

enum pg_stat_kind {
	PG_STAT_CAPTURE = 0, /* camera capture duration, ms */
	PG_STAT_INFERENCE,   /* detector run duration, ms   */
	PG_STAT_PIPELINE,    /* motion -> alarm decision, ms */
	PG_STAT_KIND_COUNT
};

struct pg_stat_accum {
	uint32_t count;
	uint32_t min_ms;
	uint32_t max_ms;
	uint64_t sum_ms;
};

struct pg_stats {
	struct pg_stat_accum kind[PG_STAT_KIND_COUNT];
	uint32_t motion_events;
	uint32_t person_alarms;
	uint32_t frames_captured;
	uint32_t detections_total;
};

extern struct pg_stats g_pg_stats;

void pg_stats_reset(void);
void pg_stats_record(enum pg_stat_kind kind, uint32_t ms);
void pg_stats_count_person_alarm(void);
void pg_stats_count_motion(void);

/**
 * Format a one-line summary for kind, e.g.:
 *   capture n=12 min=98 avg=114 max=131 ms
 * Returns the number of characters written (excluding NUL), like snprintf.
 */
int pg_stats_format_kind(char *buf, size_t buflen, enum pg_stat_kind kind);

#ifdef __cplusplus
}
#endif
#endif /* PG_STATS_H */
