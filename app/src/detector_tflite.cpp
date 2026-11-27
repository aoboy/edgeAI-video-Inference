/**
 * @file detector_tflite.cpp
 * @brief TensorFlow Lite for Microcontrollers backend (COCO SSD int8).
 *
 * Model: voc6_ssd_int8.tflite (SSD-MobileNetV1 300x300, int8), embedded via
 * tools/blobify.py as pg_model_blob[] (flash, memory-mapped on ESP32-S3).
 *
 * Tensor arena: ~2.4 MB, allocated at runtime from the kernel heap. On the
 * ESP32-S3 with CONFIG_SPIRAM=y that heap includes PSRAM (SRAM is far too
 * small for this graph). A short, clearly-worded error is logged if the
 * allocation fails, pointing at docs/known-issues.md.
 *
 * TFLM does NOT ship the TFLite_Detection_PostProcess custom op; the model
 * pipeline (docs/model-pipeline.md) therefore supplies graphs whose outputs
 * match one of the layouts handled by pg_ssd::decode().
 */
#include "pg/detector.h"
#include "pg/log_tags.h"
#include "pg/preprocess.h"
#include "pg/ssd_decode.hpp"

#include <cerrno>
#include <cstdint>
#include <cstring>
#include <tensorflow/lite/c/common.h>
#include <tensorflow/lite/micro/micro_interpreter.h>
#include <tensorflow/lite/micro/micro_mutable_op_resolver.h>
#include <tensorflow/lite/schema/schema_generated.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(pg_det_tflm, CONFIG_LOG_DEFAULT_LEVEL);

namespace {

constexpr int kModelInputW = 300;
constexpr int kModelInputH = 300;
constexpr int kModelChannels = 3;

/* Ops used by SSD-MobileNetV1 (+head) exports. Unused ops cost little; a
 * missing op fails Invoke() loudly. */
constexpr int kOpCapacity = 16;

struct TflmBackend {
	uint8_t *arena_raw;
	uint8_t *arena;
	uint8_t *rgb888; /* interleaved NHWC scratch, model W*H*3 */
	tflite::MicroInterpreter *interp;
	float threshold_pct; /* person alarm threshold, percent */
	bool raw_layout_warned;
};

TflmBackend g;

int alloc_arena(size_t bytes)
{
	/* k_malloc gives 8-byte alignment on most platforms; TFLM wants 16. */
	g.arena_raw = (uint8_t *)k_malloc(bytes + 16);
	if (!g.arena_raw) {
		LOG_ERR("[PG][DET] arena alloc of %u B failed. On ESP32-S3 this "
			"needs PSRAM: enable CONFIG_SPIRAM=y on the board (see "
			"docs/known-issues.md #M1)", (unsigned)bytes);
		return -ENOMEM;
	}
	g.arena = (uint8_t *)(((uintptr_t)g.arena_raw + 15) & ~(uintptr_t)15);
	return 0;
}

pg_ssd::TensorRef to_ref(const TfLiteTensor *t)
{
	pg_ssd::TensorRef r;
	r.data = t->data.data;
	r.dims = t->dims->data;
	r.ndim = t->dims->size;
	r.scale = t->params.scale > 0.0f ? t->params.scale : 1.0f;
	r.zero_point = t->params.zero_point;
	switch (t->type) {
	case kTfLiteInt8:
		r.dtype = pg_ssd::DType::Int8;
		break;
	case kTfLiteUInt8:
		r.dtype = pg_ssd::DType::UInt8;
		break;
	case kTfLiteInt32:
		r.dtype = pg_ssd::DType::Int32;
		break;
	default:
		r.dtype = pg_ssd::DType::Float32;
		break;
	}
	return r;
}

int setup_interpreter(const struct pg_detector_cfg *cfg)
{
	const tflite::Model *model = tflite::GetModel((const void *)cfg->model_data);
	if (model->version() != TFLITE_SCHEMA_VERSION) {
		LOG_ERR("[PG][DET] model schema v%u != runtime v%u: re-export the "
			"model (docs/model-pipeline.md)",
			(unsigned)model->version(), (unsigned)TFLITE_SCHEMA_VERSION);
		return -EINVAL;
	}

	static tflite::MicroMutableOpResolver<kOpCapacity> resolver;
	resolver.AddAdd();
	resolver.AddConcatenation();
	resolver.AddConv2D();
	resolver.AddDepthwiseConv2D();
	resolver.AddFullyConnected();
	resolver.AddLogistic();
	resolver.AddMaxPool2D();
	resolver.AddMul();
	resolver.AddPad();
	resolver.AddRelu6();
	resolver.AddReshape();
	resolver.AddResizeNearestNeighbor();
	resolver.AddSoftmax();
	resolver.AddSub();

	int rc = alloc_arena((size_t)CONFIG_PG_TFLM_ARENA_BYTES);
	if (rc != 0) {
		return rc;
	}
	g.rgb888 = (uint8_t *)k_malloc(kModelInputW * kModelInputH * kModelChannels);
	if (!g.rgb888) {
		LOG_ERR("[PG][DET] preprocess scratch alloc failed");
		return -ENOMEM;
	}

	/* NOTE: recent tflite-micro dropped the error-reporter constructor
	 * argument; if you build against an older pinned revision, append
	 * a tflite::MicroErrorReporter as the last parameter. */
	g.interp = new tflite::MicroInterpreter(model, resolver, g.arena,
						(size_t)CONFIG_PG_TFLM_ARENA_BYTES);
	if (g.interp->AllocateTensors() != kTfLiteOk) {
		LOG_ERR("[PG][DET] AllocateTensors failed: arena too small? "
			"increase CONFIG_PG_TFLM_ARENA_BYTES (now %d)",
			CONFIG_PG_TFLM_ARENA_BYTES);
		return -EINVAL;
	}
	LOG_INF("[PG][DET] TFLM ready: arena used %u B of %d B",
		(unsigned)g.interp->arena_used_bytes(), CONFIG_PG_TFLM_ARENA_BYTES);
	return 0;
}

} /* namespace */

int tflite_init(const struct pg_detector_cfg *cfg)
{
	memset(&g, 0, sizeof(g));
	if (!cfg || !cfg->model_data || cfg->model_size == 0) {
		LOG_ERR("[PG][DET] no model blob: run make models && make blob");
		return -ENOENT;
	}
	g.threshold_pct = (float)cfg->score_threshold_pct;
	return setup_interpreter(cfg);
}

int tflite_detect(const uint16_t *rgb565, int width, int height,
		  struct pg_detection *out, int max, int *count)
{
	if (!g.interp) {
		return -ENODEV;
	}
	TfLiteTensor *input = g.interp->input(0);
	if (input == nullptr) {
		return -EINVAL;
	}

	/* Resize capture frame into the model's input geometry. */
	int mw = input->dims->size == 4 ? (int)input->dims->data[2] : kModelInputW;
	int mh = input->dims->size == 4 ? (int)input->dims->data[1] : kModelInputH;
	int rc = pg_resize_rgb565_to_nhwc_rgb888(rgb565, width, height,
						 g.rgb888, mw, mh);
	if (rc != 0) {
		return rc;
	}

	if (input->type == kTfLiteInt8) {
		rc = pg_quantize_rgb888_int8(g.rgb888, (size_t)(mw * mh * 3),
					     input->params.scale,
					     input->params.zero_point,
					     input->data.int8);
	} else if (input->type == kTfLiteUInt8) {
		/* v / scale + zp == v for the common [0,1] uint8 quantization. */
		for (int i = 0; i < mw * mh * 3; i++) {
			input->data.uint8[i] = g.rgb888[i];
		}
	} else if (input->type == kTfLiteFloat32) {
		float *f = input->data.f;
		for (int i = 0; i < mw * mh * 3; i++) {
			f[i] = (float)g.rgb888[i] / 255.0f;
		}
	} else {
		LOG_ERR("[PG][DET] unsupported input type %d", (int)input->type);
		return -ENOTSUP;
	}
	if (rc != 0) {
		return rc;
	}

	if (g.interp->Invoke() != kTfLiteOk) {
		LOG_ERR("[PG][DET] Invoke failed (op missing from resolver? model "
			"uses TFLite_Detection_PostProcess?)");
		return -EIO;
	}

	/* Adapt outputs and decode. */
	pg_ssd::TensorRef refs[8];
	int n = g.interp->outputs_size();
	if (n > 8) {
		n = 8;
	}
	for (int i = 0; i < n; i++) {
		refs[i] = to_ref(g.interp->output(i));
	}

	auto res = pg_ssd::decode(refs, n, width, height, mw, mh,
				  g.threshold_pct / 100.0f,
				  out, max);
	if (!res.used_nms && !g.raw_layout_warned) {
		g.raw_layout_warned = true;
		LOG_WRN("[PG][DET] model has no baked-in NMS: phase-1 decode is "
			"threshold+top-k (docs/model-pipeline.md #nms)");
	}
	*count = res.count;
	return 0;
}

const struct pg_detector_api *pg_backend_tflite_api(void)
{
	static const struct pg_detector_api api = {
		.name = "tflite-micro",
		.init = tflite_init,
		.detect = tflite_detect,
	};
	return &api;
}
