/**
 * @file labels.h
 * @brief VOC-6 class mapping (person + 5 common objects) over COCO ids.
 *
 * Pure C, no Zephyr dependencies: also compiled by tests/host.
 */
#ifndef PG_LABELS_H
#define PG_LABELS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

/* COCO class ids we care about (0-based labelmap index: labelmap id - 1). */
#define PG_CLS_PERSON  0
#define PG_CLS_BICYCLE 1
#define PG_CLS_CAR     2
#define PG_CLS_CAT     16
#define PG_CLS_DOG     17
#define PG_CLS_BOTTLE  43

/** Number of reported VOC-6 classes; the pruned model emits this many columns. */
#define PG_VOC6_CLASSES 6

/* Anything else is reported with the generic label. */
#define PG_CLS_UNKNOWN (-1)

/**
 * Human-readable label for a COCO class id.
 * VOC-6 ids get their name; other ids map to "object"; negative to "unknown".
 */
const char *pg_label_for(int coco_id);

/** true iff the class is the alarm class (person). */
int pg_is_person(int coco_id);

/** true iff the class is one of the six reported VOC-6 classes. */
int pg_is_tracked(int coco_id);

#ifdef __cplusplus
}
#endif
#endif /* PG_LABELS_H */
