/**
 * @file ssd_decode.hpp
 * @brief Shared SSD/person-style output decoding for both real backends.
 *
 * Why a shared decoder: TFLite-Micro and ExecuTorch both run graphs exported
 * from the same SSD-MobileNetV1(+VOC-6 head); duplicating decode logic would
 * guarantee drift. Both backends adapt their native tensors into the
 * backend-agnostic TensorRef below.
 *
 * Supported output layouts (auto-detected, see docs/model-pipeline.md):
 *   A. 4 tensors: boxes[N,4], classes[N], scores[N], num[1]
 *      (post-NMS baked into the graph, e.g. Edge-Impulse/converted SSD)
 *   B. 1 tensor:  person-style class probabilities [1,C]
 *      (micro person-detection style; person = index 0)
 *   C. 2 tensors: raw boxes[1,N,4], scores[1,N,C] (pre-NMS; phase-1 decode
 *      is threshold + per-class greedy NMS in firmware)
 */
#ifndef PG_SSD_DECODE_HPP
#define PG_SSD_DECODE_HPP

#include <cstdint>
#include <pg/detector.h>
#include <pg/labels.h>
#include <pg/preprocess.h>

namespace pg_ssd {

enum class DType { Int8, UInt8, Int32, Float32 };

struct TensorRef {
	const void *data;   /* element 0 of the tensor                */
	DType dtype;
	float scale;        /* dequant scale (1.0f for float tensors) */
	int zero_point;     /* int8 zero point (0 for float tensors)  */
	const int32_t *dims; /* TFLM and portable ExecuTorch dimension type */
	int ndim;
};

inline float read_scalar(const TensorRef &t, size_t idx)
{
	switch (t.dtype) {
	case DType::Int8: {
		float v = (float)((const int8_t *)t.data)[idx];
		return (v - (float)t.zero_point) * t.scale;
	}
	case DType::UInt8: {
		float v = (float)((const uint8_t *)t.data)[idx];
		return (v - (float)t.zero_point) * t.scale;
	}
	case DType::Int32:
		return (float)((const int32_t *)t.data)[idx];
	case DType::Float32:
	default:
		return ((const float *)t.data)[idx];
	}
}

inline size_t numel(const TensorRef &t)
{
	size_t n = 1;
	for (int i = 0; i < t.ndim; i++) {
		n *= (size_t)(t.dims[i] > 0 ? t.dims[i] : 0);
	}
	return n;
}

/** Number of detections in an [N,...] or batched [1,N,...] tensor. */
inline int64_t detection_count(const TensorRef &t)
{
	if (t.ndim >= 2 && t.dims[0] == 1) {
		return t.dims[1] > 0 ? t.dims[1] : 0;
	}
	return t.ndim >= 1 && t.dims[0] > 0 ? t.dims[0] : 0;
}

/** Boxes use [N,4] or [1,N,4], so rank two is not a batched vector. */
inline int64_t box_count(const TensorRef &t)
{
	if (t.ndim >= 3 && t.dims[0] == 1) {
		return t.dims[1] > 0 ? t.dims[1] : 0;
	}
	return t.ndim >= 1 && t.dims[0] > 0 ? t.dims[0] : 0;
}

struct DecodeResult {
	int count;      /* detections written to out[]                 */
	bool used_nms;  /* true when the graph did its own post-proc   */
};

/**
 * COCO id for a score column. The class-pruned TFLM export emits one column
 * per reported class in VOC-6 order; a full 90-column export keeps identity.
 */
inline int class_for_column(int64_t columns, int64_t column)
{
	static const uint8_t voc6[PG_VOC6_CLASSES] = {
		PG_CLS_PERSON, PG_CLS_BICYCLE, PG_CLS_CAR,
		PG_CLS_CAT, PG_CLS_DOG, PG_CLS_BOTTLE,
	};

	if (columns == (int64_t)PG_VOC6_CLASSES &&
	    column >= 0 && column < (int64_t)PG_VOC6_CLASSES) {
		return (int)voc6[column];
	}
	return (int)column;
}

/**
 * Decode model outputs into pg_detection with coordinates mapped to the
 * capture frame (frame_w x frame_h). Model output space is model_w x model_h.
 */
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }

/** Per-class NMS IoU threshold used by layout C. */
constexpr float kNmsIou = 0.45f;

inline int16_t clamp_pixel(float v, int limit)
{
	if (v < 0.0f) {
		return 0;
	}
	if (v > (float)limit) {
		return (int16_t)limit;
	}
	return (int16_t)v;
}

inline DecodeResult decode(const TensorRef *ts, int n_tensors,
			   int frame_w, int frame_h, int model_w, int model_h,
			   float score_threshold, struct pg_detection *out, int max,
			   const struct pg_letterbox_rect *lb = nullptr)
{
	DecodeResult res = { 0, false };
	if (!ts || n_tensors <= 0 || !out || max <= 0) {
		return res;
	}

	const float sx = (float)frame_w / (float)model_w;
	const float sy = (float)frame_h / (float)model_h;

	auto map_box = [&](float y0, float x0, float y1, float x1,
			   bool normalized, int16_t &ox1, int16_t &oy1,
			   int16_t &ox2, int16_t &oy2) {
		if (normalized && y1 <= 1.5f && x1 <= 1.5f) {
			if (lb && lb->w > 0 && lb->h > 0) {
				/* Letterboxed input: undo the centring and scale so
				 * boxes map to the capture frame, not the padded
				 * model input. */
				float mx0 = x0 * (float)model_w;
				float mx1 = x1 * (float)model_w;
				float my0 = y0 * (float)model_h;
				float my1 = y1 * (float)model_h;

				ox1 = clamp_pixel((mx0 - lb->x) * (float)frame_w /
						  (float)lb->w, frame_w - 1);
				oy1 = clamp_pixel((my0 - lb->y) * (float)frame_h /
						  (float)lb->h, frame_h - 1);
				ox2 = clamp_pixel((mx1 - lb->x) * (float)frame_w /
						  (float)lb->w, frame_w - 1);
				oy2 = clamp_pixel((my1 - lb->y) * (float)frame_h /
						  (float)lb->h, frame_h - 1);
			} else {
				ox1 = (int16_t)(x0 * (float)model_w * sx);
				oy1 = (int16_t)(y0 * (float)model_h * sy);
				ox2 = (int16_t)(x1 * (float)model_w * sx);
				oy2 = (int16_t)(y1 * (float)model_h * sy);
			}
		} else {
			/* Raw anchor-encoded boxes can't be decoded without
			 * the anchor table (phase-2 item): report a centered
			 * box so the console output stays truthful about
			 * score while flagging geometry via the "object?"... */
			ox1 = (int16_t)(frame_w / 4);
			oy1 = (int16_t)(frame_h / 4);
			ox2 = (int16_t)(frame_w - frame_w / 4);
			oy2 = (int16_t)(frame_h - frame_h / 4);
		}
	};

	auto push = [&](int coco_id, float score, float y0, float x0,
			float y1, float x1, bool normalized) {
		if (res.count >= max || score < score_threshold) {
			return;
		}
		struct pg_detection *d = &out[res.count++];

		map_box(y0, x0, y1, x1, normalized, d->x1, d->y1, d->x2, d->y2);
		d->coco_id = coco_id;
		d->score = score;
	};

	/* Layout A: boxes, classes, scores, num (NMS baked in). */
	if (n_tensors >= 4) {
		const TensorRef &boxes = ts[0];
		const TensorRef &classes = ts[1];
		const TensorRef &scores = ts[2];
		const TensorRef &num = ts[3];

		int n = (int)read_scalar(num, 0);
		int64_t available = box_count(boxes);
		if (detection_count(classes) < available) {
			available = detection_count(classes);
		}
		if (detection_count(scores) < available) {
			available = detection_count(scores);
		}
		if (n > (int)available) {
			n = (int)available;
		}
		if (n < 0) {
			n = 0;
		}
		res.used_nms = true;
		for (int i = 0; i < n; i++) {
			float score = read_scalar(scores, (size_t)i);
			int cls = (int)read_scalar(classes, (size_t)i);
			size_t b = (size_t)i * 4;
			push(cls, score,
			     read_scalar(boxes, b + 0), read_scalar(boxes, b + 1),
			     read_scalar(boxes, b + 2), read_scalar(boxes, b + 3),
			     true);
		}
		return res;
	}

	/* Layout B: single person-style probability tensor. */
	if (n_tensors == 1) {
		const TensorRef &probs = ts[0];
		size_t c = numel(probs);
		float p_person = c > 0 ? read_scalar(probs, 0) : 0.0f;
		push(0 /* person */, p_person, 0.25f, 0.25f, 0.75f, 0.75f, true);
		return res;
	}

	/* Layout C: raw boxes[1,N,4] + scores[1,N,C]. The graph has no NMS, so
	 * firmware thresholds, sorts and applies greedy per-class NMS: one
	 * person should produce one box, not dozens of overlapping anchors. */
	if (n_tensors == 2) {
		const TensorRef &boxes = ts[0];
		const TensorRef &scores = ts[1];
		int64_t N = detection_count(scores);
		int64_t C = scores.ndim >= 3 ? scores.dims[2] : 1;
		res.used_nms = false;

		struct Cand {
			int cls;
			float score;
			int16_t x1, y1, x2, y2;
		};
		constexpr int kMaxCands = 48;
		Cand cands[kMaxCands];
		int nc = 0;

		for (int64_t i = 0; i < N && nc < kMaxCands; i++) {
			for (int64_t c = 0; c < C && nc < kMaxCands; c++) {
				float score =
					read_scalar(scores, (size_t)(i * C + c));

				if (score < score_threshold) {
					continue;
				}
				size_t b = (size_t)i * 4;
				Cand &cd = cands[nc++];

				cd.cls = class_for_column(C, c);
				cd.score = score;
				map_box(read_scalar(boxes, b + 0),
					read_scalar(boxes, b + 1),
					read_scalar(boxes, b + 2),
					read_scalar(boxes, b + 3),
					true, cd.x1, cd.y1, cd.x2, cd.y2);
			}
		}

		/* Sort by descending score, then greedy same-class suppression. */
		for (int i = 1; i < nc; i++) {
			Cand key = cands[i];
			int j = i - 1;

			while (j >= 0 && cands[j].score < key.score) {
				cands[j + 1] = cands[j];
				j--;
			}
			cands[j + 1] = key;
		}

		bool keep[kMaxCands];

		for (int i = 0; i < nc; i++) {
			keep[i] = true;
		}
		for (int i = 0; i < nc; i++) {
			if (!keep[i]) {
				continue;
			}
			for (int j = i + 1; j < nc; j++) {
				if (!keep[j] || cands[j].cls != cands[i].cls) {
					continue;
				}
				int iw = imin(cands[i].x2, cands[j].x2) -
					 imax(cands[i].x1, cands[j].x1);
				int ih = imin(cands[i].y2, cands[j].y2) -
					 imax(cands[i].y1, cands[j].y1);

				if (iw <= 0 || ih <= 0) {
					continue;
				}
				int inter = iw * ih;
				int ai = (cands[i].x2 - cands[i].x1) *
					 (cands[i].y2 - cands[i].y1);
				int aj = (cands[j].x2 - cands[j].x1) *
					 (cands[j].y2 - cands[j].y1);
				int uni = ai + aj - inter;

				if (uni > 0 &&
				    (float)inter / (float)uni > kNmsIou) {
					keep[j] = false;
				}
			}
		}

		for (int i = 0; i < nc && res.count < max; i++) {
			if (!keep[i]) {
				continue;
			}
			struct pg_detection *d = &out[res.count++];

			d->coco_id = cands[i].cls;
			d->score = cands[i].score;
			d->x1 = cands[i].x1;
			d->y1 = cands[i].y1;
			d->x2 = cands[i].x2;
			d->y2 = cands[i].y2;
		}
		return res;
	}
	return res;
}

} /* namespace pg_ssd */

#endif /* PG_SSD_DECODE_HPP */
