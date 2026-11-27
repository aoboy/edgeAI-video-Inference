/**
 * @file labels.c
 * @brief VOC-6 label table. Pure C — compiled on target and host.
 */
#include "pg/labels.h"

#include <stddef.h>

struct pg_label_entry {
	int coco_id;
	const char *name;
};

static const struct pg_label_entry pg_labels[] = {
	{ PG_CLS_PERSON,  "person"  },
	{ PG_CLS_BICYCLE, "bicycle" },
	{ PG_CLS_CAR,     "car"     },
	{ PG_CLS_CAT,     "cat"     },
	{ PG_CLS_DOG,     "dog"     },
	{ PG_CLS_BOTTLE,  "bottle"  },
};

const char *pg_label_for(int coco_id)
{
	for (size_t i = 0; i < sizeof(pg_labels) / sizeof(pg_labels[0]); i++) {
		if (pg_labels[i].coco_id == coco_id) {
			return pg_labels[i].name;
		}
	}
	return (coco_id >= 0) ? "object" : "unknown";
}

int pg_is_person(int coco_id)
{
	return coco_id == PG_CLS_PERSON;
}

int pg_is_tracked(int coco_id)
{
	for (size_t i = 0; i < sizeof(pg_labels) / sizeof(pg_labels[0]); i++) {
		if (pg_labels[i].coco_id == coco_id) {
			return 1;
		}
	}
	return 0;
}
