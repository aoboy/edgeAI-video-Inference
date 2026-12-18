/**
 * @file ssd_decode_test.cpp
 * @brief Host tests for the shared SSD decoder.
 *
 * Exercises layout A (post-NMS), layout C (raw batched tensors), quantized
 * score dequantization, coordinate scaling, empty output, and capacity limits.
 * This test includes only headers from app/include, so it runs without Zephyr.
 */
#include "pg/ssd_decode.hpp"

#include <cmath>
#include <cstdio>
#include <cstdint>

namespace {

int failures;

void check(bool ok, const char *what)
{
	std::printf("[PG][TEST] %-46s %s\n", what, ok ? "PASS" : "FAIL");
	if (!ok) {
		failures++;
	}
}

bool near(float a, float b)
{
	return std::fabs(a - b) < 0.001f;
}

pg_ssd::TensorRef tensor(const void *data, pg_ssd::DType dtype,
			 const int32_t *dims, int ndim,
			 float scale = 1.0f, int zero_point = 0)
{
	return pg_ssd::TensorRef{ data, dtype, scale, zero_point, dims, ndim };
}

void test_layout_a_unbatched()
{
	const float boxes[] = {
		0.1f, 0.2f, 0.5f, 0.6f,
		0.0f, 0.0f, 1.0f, 1.0f,
	};
	const int32_t classes[] = { 0, 39 };
	const float scores[] = { 0.9f, 0.8f };
	const int32_t num[] = { 2 };
	const int32_t box_dims[] = { 2, 4 };
	const int32_t cls_dims[] = { 2 };
	const int32_t score_dims[] = { 2 };
	const int32_t num_dims[] = { 1 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 2),
		tensor(classes, pg_ssd::DType::Int32, cls_dims, 1),
		tensor(scores, pg_ssd::DType::Float32, score_dims, 1),
		tensor(num, pg_ssd::DType::Int32, num_dims, 1),
	};
	pg_detection out[4] = {};
	auto result = pg_ssd::decode(refs, 4, 200, 100, 200, 100, 0.5f, out, 4);

	check(result.count == 2, "layout A unbatched returns both detections");
	check(result.used_nms, "layout A marks NMS as baked in");
	check(out[0].coco_id == 0 && near(out[0].score, 0.9f),
	      "layout A preserves class and score");
	check(out[0].x1 == 40 && out[0].y1 == 10 &&
	      out[0].x2 == 120 && out[0].y2 == 50,
	      "layout A scales normalized boxes to frame");
}

void test_layout_a_batched()
{
	const float boxes[] = {
		0.1f, 0.1f, 0.3f, 0.3f,
		0.4f, 0.4f, 0.8f, 0.8f,
	};
	const int32_t classes[] = { 0, 2 };
	const float scores[] = { 0.7f, 0.9f };
	const int32_t num[] = { 2 };
	const int32_t box_dims[] = { 1, 2, 4 };
	const int32_t cls_dims[] = { 1, 2 };
	const int32_t score_dims[] = { 1, 2 };
	const int32_t num_dims[] = { 1 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 3),
		tensor(classes, pg_ssd::DType::Int32, cls_dims, 2),
		tensor(scores, pg_ssd::DType::Float32, score_dims, 2),
		tensor(num, pg_ssd::DType::Int32, num_dims, 1),
	};
	pg_detection out[4] = {};
	auto result = pg_ssd::decode(refs, 4, 100, 100, 100, 100, 0.5f, out, 4);

	check(result.count == 2, "layout A batched returns both detections");
	check(out[1].coco_id == 2 && out[1].x1 == 40 && out[1].y1 == 40,
	      "layout A batched indexes the second detection");
}

void test_quantized_scores()
{
	const float boxes[] = { 0.25f, 0.25f, 0.75f, 0.75f };
	const int32_t classes[] = { 0 };
	const int8_t scores[] = { -127 }; /* (q - zp) * scale = 0.5 */
	const int32_t num[] = { 1 };
	const int32_t box_dims[] = { 1, 4 };
	const int32_t cls_dims[] = { 1 };
	const int32_t score_dims[] = { 1 };
	const int32_t num_dims[] = { 1 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 2),
		tensor(classes, pg_ssd::DType::Int32, cls_dims, 1),
		tensor(scores, pg_ssd::DType::Int8, score_dims, 1, 0.5f, -128),
		tensor(num, pg_ssd::DType::Int32, num_dims, 1),
	};
	pg_detection out[2] = {};
	auto result = pg_ssd::decode(refs, 4, 100, 100, 100, 100, 0.4f, out, 2);

	check(result.count == 1, "quantized score passes threshold");
	check(near(out[0].score, 0.5f), "int8 dequantization subtracts zero point");
}

void test_layout_c_batched()
{
	const float boxes[] = {
		0.0f, 0.0f, 0.2f, 0.2f,
		0.5f, 0.5f, 0.9f, 0.9f,
	};
	const float scores[] = {
		0.9f, 0.1f,
		0.1f, 0.8f,
	};
	const int32_t box_dims[] = { 1, 2, 4 };
	const int32_t score_dims[] = { 1, 2, 2 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 3),
		tensor(scores, pg_ssd::DType::Float32, score_dims, 3),
	};
	pg_detection out[4] = {};
	auto result = pg_ssd::decode(refs, 2, 100, 100, 100, 100, 0.5f, out, 4);

	check(result.count == 2, "layout C batched visits every anchor");
	check(!result.used_nms, "layout C reports missing NMS");
	check(out[0].coco_id == 0 && out[1].coco_id == 1,
	      "layout C maps score columns to class ids");
	check(out[1].x1 == 50 && out[1].y1 == 50 &&
	      out[1].x2 == 90 && out[1].y2 == 90,
	      "layout C maps the second anchor box");
}

void test_empty_and_capacity()
{
	const float boxes[] = {
		0.0f, 0.0f, 0.4f, 0.4f,
		0.5f, 0.5f, 1.0f, 1.0f,
	};
	const int32_t classes[] = { 0, 16 };
	const float scores[] = { 0.9f, 0.8f };
	const int32_t zero[] = { 0 };
	const int32_t one[] = { 1 };
	const int32_t two[] = { 2 };
	const int32_t box_dims[] = { 2, 4 };

	pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 2),
		tensor(classes, pg_ssd::DType::Int32, two, 1),
		tensor(scores, pg_ssd::DType::Float32, two, 1),
		tensor(zero, pg_ssd::DType::Int32, one, 1),
	};
	pg_detection out[2] = {};
	auto empty = pg_ssd::decode(refs, 4, 100, 100, 100, 100, 0.5f, out, 2);
	check(empty.count == 0, "layout A num=0 yields no detections");

	refs[3] = tensor(two, pg_ssd::DType::Int32, one, 1);
	auto capped = pg_ssd::decode(refs, 4, 100, 100, 100, 100, 0.5f, out, 1);
	check(capped.count == 1, "decoder respects caller capacity");
}

} // namespace

void test_pruned_voc6_columns()
{
	/* The class-pruned TFLM export emits one column per reported class in
	 * VOC-6 order: person, bicycle, car, cat, dog, bottle. */
	float boxes[6 * 4] = {0};
	float scores[6 * 6] = {
		0.1f, 0.2f, 0.3f, 0.4f, 0.5f, 0.7f,
	};
	const int32_t box_dims[] = { 1, 6, 4 };
	const int32_t score_dims[] = { 1, 6, 6 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 3),
		tensor(scores, pg_ssd::DType::Float32, score_dims, 3),
	};
	struct pg_detection out[8];
	auto result = pg_ssd::decode(refs, 2, 300, 300, 300, 300, 0.05f, out, 8);

	/* Output is score-ordered after NMS, so compare as a set. */
	const int expected[6] = {0, 1, 2, 16, 17, 43};
	bool seen[6] = {false};
	bool bottle_ok = false;

	for (int i = 0; i < result.count && i < 6; i++) {
		for (int k = 0; k < 6; k++) {
			if (out[i].coco_id == expected[k]) {
				seen[k] = true;
			}
		}
		if (out[i].coco_id == PG_CLS_BOTTLE) {
			bottle_ok = true;
		}
	}
	bool ids_ok = result.count == 6;

	for (int k = 0; k < 6; k++) {
		ids_ok = ids_ok && seen[k];
	}
	check(ids_ok, "layout C maps pruned VOC-6 columns to COCO ids");
	check(bottle_ok, "pruned bottle column maps to PG_CLS_BOTTLE");
}

void test_letterbox_mapping()
{
	/* Letterboxed 320x240 frame in a 300x300 model: content rect
	 * {0,37,300,225}. A box covering the middle half of the content must
	 * map back to frame pixels, not to the padded model space. */
	float boxes[] = {0.25f, 0.25f, 0.75f, 0.75f};
	float scores[] = {0.9f};
	const int32_t box_dims[] = { 1, 1, 4 };
	const int32_t score_dims[] = { 1, 1, 6 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 3),
		tensor(scores, pg_ssd::DType::Float32, score_dims, 3),
	};
	struct pg_letterbox_rect lb = { 0, 37, 300, 225 };
	struct pg_detection out[2];
	auto result = pg_ssd::decode(refs, 2, 320, 240, 300, 300, 0.5f,
				     out, 2, &lb);

	check(result.count == 1, "letterbox: one detection decoded");
	check(out[0].x1 == 80 && out[0].y1 == 40 &&
	      out[0].x2 == 240 && out[0].y2 == 200,
	      "letterbox maps normalised boxes back to the frame");
	check(out[0].coco_id == 0, "letterbox keeps the class mapping");
}

void test_layout_c_nms()
{
	/* Two heavily overlapping person boxes + one separate: the lower-score
	 * duplicate must be suppressed, the separate box kept. */
	const float boxes[] = {
		0.20f, 0.20f, 0.60f, 0.60f,
		0.25f, 0.25f, 0.65f, 0.65f,
		0.80f, 0.80f, 0.95f, 0.95f,
	};
	const float scores[] = {0.9f, 0.8f, 0.7f};
	const int32_t box_dims[] = { 1, 3, 4 };
	const int32_t score_dims[] = { 1, 3, 1 };

	const pg_ssd::TensorRef refs[] = {
		tensor(boxes, pg_ssd::DType::Float32, box_dims, 3),
		tensor(scores, pg_ssd::DType::Float32, score_dims, 3),
	};
	struct pg_detection out[8];
	auto result = pg_ssd::decode(refs, 2, 300, 300, 300, 300, 0.5f,
				     out, 8);

	check(result.count == 2, "layout C NMS suppresses the overlapping duplicate");
	check(result.count == 2 && out[0].score == 0.9f && out[1].score == 0.7f,
	      "layout C NMS keeps the highest score per cluster");
}

int main()
{
	std::printf("[PG][SYS] person-guard SSD decoder host test\n");
	test_layout_a_unbatched();
	test_layout_a_batched();
	test_quantized_scores();
	test_layout_c_batched();
	test_pruned_voc6_columns();
	test_letterbox_mapping();
	test_layout_c_nms();
	test_empty_and_capacity();
	std::printf("[PG][SYS] SSD decoder test %s (%d failure%s)\n",
		    failures ? "FAILED" : "PASSED", failures,
		    failures == 1 ? "" : "s");
	return failures ? 1 : 0;
}
