/**
 * @file detector_execu.cpp
 * @brief ExecuTorch backend — phase 1 "portable + mock".
 *
 * Phase-1 scope (user decision, memory/decisions.md D-07):
 *  - HOST (native_sim, CONFIG_ARCH_POSIX): when the ExecuTorch headers are
 *    available at build time, the real portable runtime runs the exported
 *    voc6_ssd.pte (tools/export_executorch.py) through executorch::extension
 *    ::Module + BufferDataLoader. This is exercised by `make export-pte` +
 *    a native_sim build with the executorch.conf fragment.
 *  - TARGET (ESP32-S3): ExecuTorch has no mainline Xtensa/ESP backend yet.
 *    The build links the portable stub below: same vtable contract, honest
 *    "[PG][EXECU]" notices, and a mock schedule so the full pipeline
 *    (IR -> CAM -> DET -> BUZ) still runs end-to-end on hardware.
 *
 * The real path is deliberately compiled only when the headers exist
 * (__has_include) so the repo builds with or without an ExecuTorch checkout.
 * API drift in ExecuTorch is real; the two calls that historically churn
 * (BufferDataLoader ctor, from_blob) are flagged with comments.
 */
#include "pg/detector.h"
#include "pg/log_tags.h"
#include "pg/preprocess.h"
#include "pg/ssd_decode.hpp"

#include <cerrno>
#include <cstring>
#include <memory>
#include <vector>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(pg_det_execu, CONFIG_LOG_DEFAULT_LEVEL);

#if defined(CONFIG_ARCH_POSIX)
#if defined(__has_include)
#if __has_include(<executorch/extension/module/module.h>)
#define PG_EXECU_REAL 1
#endif
#endif
#endif

#if defined(PG_EXECU_REAL)
#include <executorch/extension/module/module.h>
#include <executorch/extension/data_loader/buffer_data_loader.h>
#include <executorch/runtime/core/evalue.h>
#include <executorch/runtime/core/result.h>
#endif

namespace {

constexpr int kModelInputW = 300;
constexpr int kModelInputH = 300;
constexpr int kModelChannels = 3;

struct ExecuState {
	float threshold_pct;
	uint8_t *rgb888; /* planar scratch buffer            */
	bool real;       /* real runtime linked (host)       */
	bool ready;      /* program loaded successfully      */
	bool stub_warned;
#if defined(PG_EXECU_REAL)
	std::unique_ptr<executorch::extension::Module> module;
#endif
};

ExecuState g;

/* ---------------- mock schedule (identical to detector_mock.c) --------------- */
static const int mock_cls[6] = { 0, 16, 39, 0, 2, 17 };
static const float mock_score[6] = { 0.93f, 0.77f, 0.66f, 0.82f, 0.58f, 0.71f };
static uint32_t mock_runs;

static int mock_schedule(const uint16_t *rgb565, int width, int height,
			 struct pg_detection *out, int max, int *count)
{
	if (!out || !count || max <= 0) {
		return -EINVAL;
	}
	(void)rgb565;
	int slot = (int)(mock_runs % 6);
	mock_runs++;

	out[0].coco_id = mock_cls[slot];
	out[0].score = mock_score[slot];
	out[0].x1 = (int16_t)(width / 8);
	out[0].y1 = (int16_t)(height / 6);
	out[0].x2 = (int16_t)(width - width / 4);
	out[0].y2 = (int16_t)(height - height / 5);
	*count = 1;
	return 0;
}

#if defined(PG_EXECU_REAL)

pg_ssd::TensorRef to_ref(const executorch::runtime::etensor::Tensor &t)
{
	pg_ssd::TensorRef r;
	r.data = t.const_data_ptr();
	r.dims = t.sizes().data();
	r.ndim = (int)t.sizes().size();
	switch (t.scalar_type()) {
	case executorch::runtime::etensor::ScalarType::Char:
		r.dtype = pg_ssd::DType::Int8;
		r.scale = 1.0f; /* exported model: quant params baked in graph */
		r.zero_point = 0;
		break;
	case executorch::runtime::etensor::ScalarType::Byte:
		r.dtype = pg_ssd::DType::UInt8;
		r.scale = 1.0f;
		r.zero_point = 0;
		break;
	case executorch::runtime::etensor::ScalarType::Int:
		r.dtype = pg_ssd::DType::Int32;
		r.scale = 1.0f;
		r.zero_point = 0;
		break;
	default:
		r.dtype = pg_ssd::DType::Float32;
		r.scale = 1.0f;
		r.zero_point = 0;
		break;
	}
	return r;
}

int execu_real_detect(const uint16_t *rgb565, int width, int height,
		      struct pg_detection *out, int max, int *count)
{
	using namespace executorch::runtime;
	using executorch::extension::from_blob;

	int rc = pg_resize_rgb565_to_planar_rgb888(rgb565, width, height,
						   g.rgb888, kModelInputW, kModelInputH);
	if (rc != 0) {
		return rc;
	}
	int8_t *qbuf = (int8_t *)k_malloc(kModelInputW * kModelInputH * kModelChannels);
	if (!qbuf) {
		return -ENOMEM;
	}
	/* Export pipeline quantizes offline (see tools/export_executorch.py):
	 * the portable-kernel graph takes int8 NHWC RGB in [0,255] centered
	 * by its first Quantize operator, so we feed raw RGB888-as-int8. */
	for (int i = 0; i < kModelInputW * kModelInputH * kModelChannels; i++) {
		qbuf[i] = (int8_t)((int)g.rgb888[i] - 128);
	}

	/* NOTE(API): from_blob signature has churned across ExecuTorch
	 * releases; if your pinned version differs, adapt here — everything
	 * else in this file is version-stable. */
	auto input = from_blob(qbuf,
			       std::vector<int64_t>{ 1, kModelInputH, kModelInputW, kModelChannels },
			       executorch::runtime::etensor::ScalarType::Char);

	auto result = g.module->execute("forward", { input });
	k_free(qbuf);
	if (!result.ok()) {
		LOG_ERR("[PG][EXECU] execute failed: 0x%x", (unsigned)result.error());
		return -EIO;
	}

	pg_ssd::TensorRef refs[8];
	int n = 0;
	for (const auto &ev : result.get()) {
		if (n >= 8) {
			break;
		}
		if (ev.isTensor()) {
			refs[n++] = to_ref(ev.toTensor());
		}
	}

	auto res = pg_ssd::decode(refs, n, width, height,
				  kModelInputW, kModelInputH,
				  g.threshold_pct / 100.0f, out, max);
	*count = res.count;
	return 0;
}
#endif /* PG_EXECU_REAL */

} /* namespace */

int execu_init(const struct pg_detector_cfg *cfg)
{
	memset(&g, 0, sizeof(g));
	g.threshold_pct = cfg ? (float)cfg->score_threshold_pct : 60.0f;

	g.rgb888 = (uint8_t *)k_malloc(kModelInputW * kModelInputH * kModelChannels);
	if (!g.rgb888) {
		LOG_ERR("[PG][EXECU] scratch alloc failed");
		return -ENOMEM;
	}

#if defined(PG_EXECU_REAL)
	g.real = true;
#if defined(CONFIG_PG_EMBED_MODEL)
	if (!cfg || !cfg->model_data || cfg->model_size == 0) {
		LOG_ERR("[PG][EXECU] no .pte blob: run make export-pte && make blob");
		return -ENOENT;
	}
	/* NOTE(API): BufferDataLoader(void* data, size_t size). */
	auto loader = std::make_unique<executorch::extension::BufferDataLoader>(
		(const void *)cfg->model_data, (size_t)cfg->model_size);
	g.module = std::make_unique<executorch::extension::Module>(std::move(loader));
	auto st = g.module->load("forward");
	if (st.ok()) {
		g.ready = true;
		LOG_INF("[PG][EXECU] portable runtime loaded program (%u B), method 'forward'",
			(unsigned)cfg->model_size);
	} else {
		LOG_ERR("[PG][EXECU] program load failed: 0x%x — falling back to "
			"mock schedule", (unsigned)st.error());
	}
#else
	LOG_WRN("[PG][EXECU] runtime linked but no .pte embedded");
#endif
#endif /* PG_EXECU_REAL */

	if (!g.real) {
		LOG_WRN("[PG][EXECU] ExecuTorch has no mainline Xtensa/ESP32-S3 "
			"backend yet: target build runs the portable stub with "
			"mock detections (docs/executorch.md, roadmap phase 3)");
	}
	return 0;
}

int execu_detect(const uint16_t *rgb565, int width, int height,
		 struct pg_detection *out, int max, int *count)
{
#if defined(PG_EXECU_REAL)
	if (g.real && g.ready) {
		return execu_real_detect(rgb565, width, height, out, max, count);
	}
#else
	if (!g.stub_warned) {
		g.stub_warned = true;
		LOG_INF("[PG][EXECU] stub detect: mock schedule (person on run 1 and 4)");
	}
#endif
	return mock_schedule(rgb565, width, height, out, max, count);
}

const struct pg_detector_api *pg_backend_execu_api(void)
{
	static const struct pg_detector_api api = {
		.name = "executorch",
		.init = execu_init,
		.detect = execu_detect,
	};
	return &api;
}
