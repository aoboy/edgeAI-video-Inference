/**
 * @file detector_tflite.cpp
 * @brief TensorFlow Lite for Microcontrollers backend (COCO SSD int8).
 *
 * Model: voc6_ssd_int8.tflite (SSD-MobileNetV1 300x300, int8), embedded via
 * tools/blobify.py as pg_model_blob[] (flash, memory-mapped on ESP32-S3).
 *
 * Tensor arena: ~2.4 MB, statically placed in the Espressif `.ext_ram.bss`
 * PSRAM section on ESP32-S3 (SRAM is far too small for this graph). The
 * application's internal system heap deliberately stays small.
 *
 * TFLM does NOT ship the TFLite_Detection_PostProcess custom op; the model
 * pipeline (docs/model-pipeline.md) therefore supplies graphs whose outputs
 * match one of the layouts handled by pg_ssd::decode().
 */
#include "pg/detector.h"
#include "pg/ext_ram.h"
#include "pg/labels.h"
#include "pg/log_tags.h"
#include "pg/preprocess.h"
#include "pg/ssd_decode.hpp"

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <tensorflow/lite/c/common.h>
#include <tensorflow/lite/kernels/internal/reference/exp.h>
#include <tensorflow/lite/kernels/internal/reference/integer_ops/logistic.h>
#include <tensorflow/lite/kernels/internal/reference/logistic.h>
#include <tensorflow/lite/kernels/kernel_util.h>
#include <tensorflow/lite/micro/kernels/kernel_util.h>
#include <tensorflow/lite/micro/kernels/logistic.h>
#include <tensorflow/lite/micro/micro_interpreter.h>
#include <tensorflow/lite/micro/micro_mutable_op_resolver.h>
#include <tensorflow/lite/micro/micro_profiler_interface.h>
#include <tensorflow/lite/schema/schema_generated.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

#if defined(CONFIG_ESP_NN)
#include <esp_nn.h>
#endif

LOG_MODULE_REGISTER(pg_det_tflm, CONFIG_LOG_DEFAULT_LEVEL);

namespace {

constexpr int kModelInputW = 300;
constexpr int kModelInputH = 300;
constexpr int kModelChannels = 3;

#if defined(CONFIG_ESP_NN) && defined(CONFIG_SOC_SERIES_ESP32S3)
/*
 * ESP-NN's pointwise (1x1) conv driver transposes the input into a scratch
 * buffer and then runs SIMD dots out of it; its panel driver likewise stages
 * repacked weights there. TFLM hands the kernels an arena-backed scratch, and
 * this application's arena is in PSRAM. A small internal-SRAM scratch keeps
 * those hot buffers on L1 instead. 48 KiB covers the widest layer in the
 * graph (1024 in / 1024 out needs ~32 KiB batched, ~40 KiB panel).
 */
constexpr size_t kEspNnScratchBytes = 48 * 1024;
static int16_t g_esp_nn_scratch[kEspNnScratchBytes / sizeof(int16_t)];
#endif

/* Ops used by SSD-MobileNetV1 (+head) exports. Unused ops cost little; a
 * missing op fails Invoke() loudly. The int8 raw-output graph uses the
 * quantize/dequantize and transpose/unpack/pack post-processing ops below. */
constexpr int kOpCapacity = 24;

struct TflmBackend {
	tflite::MicroInterpreter *interp;
	float threshold_pct; /* person alarm threshold, percent */
	bool raw_layout_warned;
};

TflmBackend g;

/*
 * int8 EXP shim.
 *
 * The full-integer SSD graph keeps the anchor-decode branch quantized, so EXP
 * runs on int8 tensors. TFLM's built-in EXP is float-only (exp.cc rejects
 * int8), unlike the full TFLite kernel which has an int8 lookup table. The
 * branch only produces two [1917] tensors per frame, so a direct
 * dequantize -> expf -> requantize loop is cheaper than maintaining a table
 * and keeps this quirk in the application instead of patching the module.
 */
struct ExpOpData {
	float input_scale;
	int32_t input_zero_point;
	float output_scale;
	int32_t output_zero_point;
};

void *int8_exp_init(TfLiteContext *context, const char *, size_t)
{
	return context->AllocatePersistentBuffer(context, sizeof(ExpOpData));
}

TfLiteStatus int8_exp_prepare(TfLiteContext *context, TfLiteNode *node)
{
	TF_LITE_ENSURE_EQ(context, tflite::NumInputs(node), 1);
	TF_LITE_ENSURE_EQ(context, tflite::NumOutputs(node), 1);

	tflite::MicroContext *mc = tflite::GetMicroContext(context);
	TfLiteTensor *input = mc->AllocateTempInputTensor(node, 0);
	TfLiteTensor *output = mc->AllocateTempOutputTensor(node, 0);
	TF_LITE_ENSURE(context, input != nullptr);
	TF_LITE_ENSURE(context, output != nullptr);

	TfLiteStatus status = kTfLiteOk;
	if (input->type == kTfLiteInt8) {
		TF_LITE_ENSURE_TYPES_EQ(context, output->type, kTfLiteInt8);
		TF_LITE_ENSURE_EQ(context, output->bytes, input->bytes);
		TF_LITE_ENSURE_EQ(context, output->dims->size, input->dims->size);
		for (int i = 0; i < output->dims->size; ++i) {
			TF_LITE_ENSURE_EQ(context, output->dims->data[i],
					  input->dims->data[i]);
		}
		auto *data = static_cast<ExpOpData *>(node->user_data);
		data->input_scale = input->params.scale;
		data->input_zero_point = input->params.zero_point;
		data->output_scale = output->params.scale;
		data->output_zero_point = output->params.zero_point;
		TF_LITE_ENSURE(context, data->input_scale > 0.0f);
		TF_LITE_ENSURE(context, data->output_scale > 0.0f);
	} else {
		/* Keep float EXP working for future float/float16 exports. */
		TF_LITE_ENSURE_TYPES_EQ(context, input->type, kTfLiteFloat32);
		TF_LITE_ENSURE_TYPES_EQ(context, output->type, input->type);
	}

	mc->DeallocateTempTfLiteTensor(input);
	mc->DeallocateTempTfLiteTensor(output);
	return status;
}

TfLiteStatus int8_exp_eval(TfLiteContext *context, TfLiteNode *node)
{
	const TfLiteEvalTensor *input =
		tflite::micro::GetEvalInput(context, node, 0);
	TfLiteEvalTensor *output =
		tflite::micro::GetEvalOutput(context, node, 0);
	int flat_size = tflite::MatchingFlatSize(
		tflite::micro::GetTensorShape(input),
		tflite::micro::GetTensorShape(output));

	if (input->type == kTfLiteInt8) {
		const auto *data = static_cast<const ExpOpData *>(node->user_data);
		const int8_t *in = tflite::micro::GetTensorData<int8_t>(input);
		int8_t *out = tflite::micro::GetTensorData<int8_t>(output);

		for (int i = 0; i < flat_size; ++i) {
			float x = ((float)in[i] - (float)data->input_zero_point) *
				  data->input_scale;
			float y = expf(x);
			int32_t q = (int32_t)lroundf(y / data->output_scale) +
				    data->output_zero_point;
			out[i] = (int8_t)(q < -128 ? -128 : (q > 127 ? 127 : q));
		}
	} else {
		tflite::reference_ops::Exp(
			tflite::micro::GetTensorData<float>(input),
			(size_t)flat_size,
			tflite::micro::GetTensorData<float>(output));
	}
	return kTfLiteOk;
}

/*
 * int8 LOGISTIC lookup table.
 *
 * TFLM's int8 LOGISTIC runs gemmlowp's fixed-point logistic for every element.
 * This graph feeds it [1,1917,91] = 174k values, which measured 885 ms — about
 * 15% of the whole inference. Both tensors are int8, so the mapping is a pure
 * 256-entry table: build it once in Prepare by running the reference kernel on
 * all 256 byte values (bit-exact, no duplicated rounding math), then Eval is a
 * single indexed load per element.
 */
struct LogisticLut {
	tflite::OpDataLogistic op;
	int8_t table[256];
};

void *int8_logistic_init(TfLiteContext *context, const char *, size_t)
{
	return context->AllocatePersistentBuffer(context, sizeof(LogisticLut));
}

TfLiteStatus int8_logistic_prepare(TfLiteContext *context, TfLiteNode *node)
{
	auto *data = static_cast<LogisticLut *>(node->user_data);

	TF_LITE_ENSURE_STATUS(
		tflite::CalculateArithmeticOpDataLogistic(context, node, &data->op));

	tflite::MicroContext *mc = tflite::GetMicroContext(context);
	TfLiteTensor *input = mc->AllocateTempInputTensor(node, 0);
	TF_LITE_ENSURE(context, input != nullptr);

	if (input->type == kTfLiteInt8) {
		int8_t in[256];

		/* Build the table in raw byte order: table[(uint8_t)v] is the
		 * sigmoid of int8 value v, so Eval needs no offset arithmetic. */
		for (int i = 0; i < 256; ++i) {
			in[i] = (int8_t)i;
		}
		tflite::reference_integer_ops::Logistic(
			data->op.input_zero_point, data->op.input_range_radius,
			data->op.input_multiplier, data->op.input_left_shift,
			256, in, data->table);
	}

	mc->DeallocateTempTfLiteTensor(input);
	return kTfLiteOk;
}

TfLiteStatus int8_logistic_eval(TfLiteContext *context, TfLiteNode *node)
{
	const TfLiteEvalTensor *input =
		tflite::micro::GetEvalInput(context, node, 0);
	TfLiteEvalTensor *output =
		tflite::micro::GetEvalOutput(context, node, 0);
	int flat_size = tflite::MatchingFlatSize(
		tflite::micro::GetTensorShape(input),
		tflite::micro::GetTensorShape(output));

	if (input->type == kTfLiteInt8) {
		const auto *data = static_cast<const LogisticLut *>(node->user_data);
		const int8_t *in = tflite::micro::GetTensorData<int8_t>(input);
		int8_t *out = tflite::micro::GetTensorData<int8_t>(output);

		for (int i = 0; i < flat_size; ++i) {
			out[i] = data->table[(uint8_t)in[i]];
		}
	} else {
		tflite::reference_ops::Logistic(
			tflite::micro::GetTensorShape(input),
			tflite::micro::GetTensorData<float>(input),
			tflite::micro::GetTensorShape(output),
			tflite::micro::GetTensorData<float>(output));
	}
	return kTfLiteOk;
}

/* PSRAM-backed on ESP32-S3: the ~2.4 MB arena cannot come from the 64 KiB
 * internal system heap. Static placement also avoids heap fragmentation. */
static uint8_t g_arena[CONFIG_PG_TFLM_ARENA_BYTES] PG_EXT_RAM_BSS;
static uint8_t g_rgb888[kModelInputW * kModelInputH * kModelChannels]
	PG_EXT_RAM_BSS;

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

#if defined(CONFIG_PG_TFLM_TRACE_SCORES)
/* Bring-up aid: the layout-C score tensor is [1,N,90] with the background
 * class removed, so column 0 is person. Scan it before thresholding to show
 * that the embedded graph really ran (useful while the camera is blocked). */
void trace_best_scores(const pg_ssd::TensorRef *refs, int n)
{
	if (n < 2) {
		return;
	}
	const pg_ssd::TensorRef &scores = refs[1];

	if (scores.ndim != 3 || scores.dims[0] != 1 || scores.dims[2] <= 0) {
		return;
	}
	const int64_t anchors = scores.dims[1];
	const int64_t classes = scores.dims[2];
	float best_person = -1.0f;
	float best_other = -1.0f;
	int best_class = -1;

	for (int64_t i = 0; i < anchors; i++) {
		const size_t base = (size_t)(i * classes);

		for (int64_t c = 0; c < classes; c++) {
			float s = pg_ssd::read_scalar(scores, base + (size_t)c);

			if (s > best_other) {
				best_other = s;
				best_class = (int)c;
			}
		}
		float p = pg_ssd::read_scalar(scores, base);

		if (p > best_person) {
			best_person = p;
		}
	}
	LOG_INF("[PG][DET] tflm raw: person %.3f, best %s %.3f (%lld anchors)",
		(double)best_person, pg_label_for(best_class),
		(double)best_other, (long long)anchors);
}
#endif

#if defined(CONFIG_PG_TFLM_PROFILE_OPS)
/*
 * TFLM's MicroProfiler keeps 4096 events (~80 KiB of static data) and uses
 * GetCurrentTimeTicks(), which the Zephyr tflite-micro module leaves at 0.
 * This profiler logs each slow operator as it completes instead, so a single
 * inference is enough to find the layers that dominate.
 */
class SlowOpProfiler : public tflite::MicroProfilerInterface {
public:
	uint32_t BeginEvent(const char *tag) override
	{
		tag_ = tag;
		start_ms_ = k_uptime_get_32();
		return 0;
	}

	void EndEvent(uint32_t) override
	{
		uint32_t elapsed = k_uptime_get_32() - start_ms_;

		if (elapsed >= 100) {
			LOG_INF("[PG][DET] op %s %u ms", tag_, elapsed);
		}
	}

private:
	const char *tag_ = "";
	uint32_t start_ms_;
};

SlowOpProfiler g_profiler;
#endif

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
	resolver.AddDequantize();
	resolver.AddDepthwiseConv2D();
	resolver.AddExp(tflite::micro::RegisterOp(int8_exp_init, int8_exp_prepare,
						  int8_exp_eval));
	resolver.AddFullyConnected();
	resolver.AddLogistic(tflite::micro::RegisterOp(
		int8_logistic_init, int8_logistic_prepare, int8_logistic_eval));
	resolver.AddMaxPool2D();
	resolver.AddMul();
	resolver.AddPack();
	resolver.AddPad();
	resolver.AddQuantize();
	resolver.AddRelu6();
	resolver.AddReshape();
	resolver.AddResizeNearestNeighbor();
	resolver.AddSlice();
	resolver.AddSoftmax();
	resolver.AddSub();
	resolver.AddTranspose();
	resolver.AddUnpack();

	/* NOTE: recent tflite-micro dropped the error-reporter constructor
	 * argument; if you build against an older pinned revision, append
	 * a tflite::MicroErrorReporter as the last parameter. */
#if defined(CONFIG_PG_TFLM_PROFILE_OPS)
	g.interp = new tflite::MicroInterpreter(model, resolver, g_arena,
						(size_t)CONFIG_PG_TFLM_ARENA_BYTES,
						nullptr, &g_profiler);
#else
	g.interp = new tflite::MicroInterpreter(model, resolver, g_arena,
						(size_t)CONFIG_PG_TFLM_ARENA_BYTES);
#endif
	if (g.interp->AllocateTensors() != kTfLiteOk) {
		LOG_ERR("[PG][DET] AllocateTensors failed: arena too small? "
			"increase CONFIG_PG_TFLM_ARENA_BYTES (now %d)",
			CONFIG_PG_TFLM_ARENA_BYTES);
		return -EINVAL;
	}
	LOG_INF("[PG][DET] TFLM ready: arena used %u B of %d B",
		(unsigned)g.interp->arena_used_bytes(), CONFIG_PG_TFLM_ARENA_BYTES);

#if defined(CONFIG_ESP_NN) && defined(CONFIG_SOC_SERIES_ESP32S3)
	/* The arch-specific names are the only ones esp-nn exports for these
	 * hooks; on other SoCs the arena-backed scratch stays in use. */
	esp_nn_set_conv_preferred_scratch_buf_esp32s3(g_esp_nn_scratch,
						      sizeof(g_esp_nn_scratch));
	esp_nn_set_depthwise_conv_preferred_scratch_buf_esp32s3(
		g_esp_nn_scratch, sizeof(g_esp_nn_scratch));
	LOG_INF("[PG][DET] ESP-NN scratch: %u B internal SRAM",
		(unsigned)sizeof(g_esp_nn_scratch));
#endif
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

	if ((size_t)mw * (size_t)mh * kModelChannels > sizeof(g_rgb888)) {
		LOG_ERR("[PG][DET] model input %dx%d exceeds the %u B RGB888 buffer; "
			"export a smaller input or raise kModelInputW", mw, mh,
			(unsigned)sizeof(g_rgb888));
		return -ENOTSUP;
	}
#if defined(CONFIG_PG_TFLM_TRACE_SCORES)
	uint32_t t_pre = k_uptime_get_32();
#endif
	struct pg_letterbox_rect lb;

	int rc = pg_letterbox_rgb565_to_nhwc_rgb888(rgb565, width, height,
						    g_rgb888, mw, mh, &lb);
	if (rc != 0) {
		return rc;
	}

	if (input->type == kTfLiteInt8) {
		rc = pg_quantize_rgb888_int8(g_rgb888, (size_t)(mw * mh * 3),
					     input->params.scale,
					     input->params.zero_point,
					     input->data.int8);
	} else if (input->type == kTfLiteUInt8) {
		/* v / scale + zp == v for the common [0,1] uint8 quantization. */
		for (int i = 0; i < mw * mh * 3; i++) {
			input->data.uint8[i] = g_rgb888[i];
		}
	} else if (input->type == kTfLiteFloat32) {
		float *f = input->data.f;

		for (int i = 0; i < mw * mh * 3; i++) {
			f[i] = (float)g_rgb888[i] / 255.0f;
		}
	} else {
		LOG_ERR("[PG][DET] unsupported input type %d", (int)input->type);
		return -ENOTSUP;
	}
	if (rc != 0) {
		return rc;
	}

#if defined(CONFIG_PG_TFLM_TRACE_SCORES)
	uint32_t t_inv0 = k_uptime_get_32();
#endif
	if (g.interp->Invoke() != kTfLiteOk) {
		LOG_ERR("[PG][DET] Invoke failed (op missing from resolver? model "
			"uses TFLite_Detection_PostProcess?)");
		return -EIO;
	}
#if defined(CONFIG_PG_TFLM_TRACE_SCORES)
	uint32_t t_inv = k_uptime_get_32();
#endif

	/* Adapt outputs and decode. */
	pg_ssd::TensorRef refs[8];
	int n = g.interp->outputs_size();
	if (n > 8) {
		n = 8;
	}
	for (int i = 0; i < n; i++) {
		refs[i] = to_ref(g.interp->output(i));
	}

#if defined(CONFIG_PG_TFLM_TRACE_SCORES)
	trace_best_scores(refs, n);
#endif

	auto res = pg_ssd::decode(refs, n, width, height, mw, mh,
				  g.threshold_pct / 100.0f,
				  out, max, &lb);
	if (!res.used_nms && !g.raw_layout_warned) {
		g.raw_layout_warned = true;
		LOG_INF("[PG][DET] model has no baked-in NMS: firmware applies "
			"threshold + per-class NMS (docs/model-pipeline.md #nms)");
	}
#if defined(CONFIG_PG_TFLM_TRACE_SCORES)
	uint32_t t_end = k_uptime_get_32();

	LOG_INF("[PG][DET] tflm time: preprocess %u ms, invoke %u ms, decode %u ms",
		t_inv0 - t_pre, t_inv - t_inv0, t_end - t_inv);
#endif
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
