/**
 * @file stats.c
 * @brief Rolling latency/counter stats. Pure C — compiled on target and host.
 */
#include "pg/stats.h"

#include <stdio.h>

struct pg_stats g_pg_stats;

void pg_stats_reset(void)
{
	g_pg_stats = (struct pg_stats){ 0 };
}

static struct pg_stat_accum *accum_for(enum pg_stat_kind kind)
{
	if (kind < 0 || kind >= PG_STAT_KIND_COUNT) {
		return NULL;
	}
	return &g_pg_stats.kind[kind];
}

void pg_stats_record(enum pg_stat_kind kind, uint32_t ms)
{
	struct pg_stat_accum *a = accum_for(kind);

	if (!a) {
		return;
	}
	if (a->count == 0 || ms < a->min_ms) {
		a->min_ms = ms;
	}
	if (a->count == 0 || ms > a->max_ms) {
		a->max_ms = ms;
	}
	a->sum_ms += ms;
	a->count++;
}

void pg_stats_count_person_alarm(void)
{
	g_pg_stats.person_alarms++;
}

void pg_stats_count_motion(void)
{
	g_pg_stats.motion_events++;
}

int pg_stats_format_kind(char *buf, size_t buflen, enum pg_stat_kind kind)
{
	static const char *const names[PG_STAT_KIND_COUNT] = {
		[PG_STAT_CAPTURE] = "capture",
		[PG_STAT_INFERENCE] = "inference",
		[PG_STAT_PIPELINE] = "pipeline",
	};
	struct pg_stat_accum *a = accum_for(kind);

	if (!a || a->count == 0) {
		return snprintf(buf, buflen, "%s n=0", names[kind]);
	}
	return snprintf(buf, buflen,
			"%s n=%u min=%u avg=%u max=%u ms",
			names[kind], a->count, a->min_ms,
			(unsigned)(a->sum_ms / a->count), a->max_ms);
}
