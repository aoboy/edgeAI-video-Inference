/**
 * @file buzzer.h
 * @brief 4-second alarm pattern on a KY-012 active buzzer module
 *        (GPIO HIGH = beep).
 *
 * The alarm is a beep pattern (PG_BUZZ_PERIOD_MS on/off duty) lasting
 * PG_BUZZ_MS total (default 4000 ms) — the product requirement is "buzzer
 * beeps for 4 seconds", the pattern makes it clearly audible without being
 * obnoxious. Runs from the system work queue; never blocks the main loop.
 */
#ifndef PG_BUZZER_H
#define PG_BUZZER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Initialize. Logs and no-ops if the DT node is absent (mock/host builds). */
int pg_buzzer_init(void);

/** Start the alarm pattern for duration_ms. Re-starting is idempotent. */
int pg_buzzer_alarm_start(uint32_t duration_ms);

/** Abort a running alarm early. */
void pg_buzzer_alarm_cancel(void);

/** true while the alarm pattern is running. */
bool pg_buzzer_active(void);

#ifdef __cplusplus
}
#endif
#endif /* PG_BUZZER_H */
