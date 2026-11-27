/**
 * @file pir.h
 * @brief HC-SR501 PIR trigger (or the simulated PIR on host builds).
 *
 * HC-SR501 notes that shape this driver:
 *  - OUT is actively driven: HIGH during the detection window, LOW after
 *    (not open-drain). 3.3 V logic out of the onboard regulator.
 *  - The sensor is unreliable for ~60 s after power-on (warm-up); motion in
 *    that window is suppressed and logged once.
 *  - The onboard retrigger jumper controls window length; the driver only
 *    debounces the rising edge (PG_PIR_DEBOUNCE_MS).
 */
#ifndef PG_PIR_H
#define PG_PIR_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdbool.h>

/** Called from interrupt context on a debounced motion event. */
typedef void (*pg_pir_cb_t)(void);

/**
 * Initialize the PIR source.
 * With CONFIG_PG_PIR_SIM the callback is driven by a kernel timer instead of
 * GPIO. With neither a DT node nor the sim, the module logs that it is
 * disabled and never fires (useful for mock builds on boards without the
 * overlay).
 */
int pg_pir_init(pg_pir_cb_t cb);

/** true while the post-power-on warm-up suppression window is active. */
bool pg_pir_warming_up(void);

#ifdef __cplusplus
}
#endif
#endif /* PG_PIR_H */
