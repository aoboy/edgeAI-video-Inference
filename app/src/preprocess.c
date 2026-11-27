/**
 * @file preprocess.c
 * @brief RGB565 -> model-input preprocessing. Pure C — compiled on target and
 *        host. Sized for 320x240 -> 300x300 but dimension-agnostic.
 */
#include "pg/preprocess.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>

int pg_resize_rgb565_to_planar_rgb888(const uint16_t *src, int src_w, int src_h,
				      uint8_t *dst, int dst_w, int dst_h)
{
	if (!src || !dst || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
		return -EINVAL;
	}

	const size_t plane = (size_t)dst_w * (size_t)dst_h;
	uint8_t *plane_r = dst;
	uint8_t *plane_g = dst + plane;
	uint8_t *plane_b = dst + 2 * plane;

	/* Nearest neighbor: pick the source pixel at each destination center.
	 * Fixed-point scaling avoids float math per pixel. */
	for (int dy = 0; dy < dst_h; dy++) {
		int sy = (int)((int64_t)dy * src_h / dst_h);
		if (sy >= src_h) {
			sy = src_h - 1;
		}
		const uint16_t *src_row = src + (size_t)sy * src_w;
		uint8_t *row_r = plane_r + (size_t)dy * dst_w;
		uint8_t *row_g = plane_g + (size_t)dy * dst_w;
		uint8_t *row_b = plane_b + (size_t)dy * dst_w;

		for (int dx = 0; dx < dst_w; dx++) {
			int sx = (int)((int64_t)dx * src_w / dst_w);
			if (sx >= src_w) {
				sx = src_w - 1;
			}
			uint8_t r, g, b;
			pg_rgb565_to_rgb888(src_row[sx], &r, &g, &b);
			row_r[dx] = r;
			row_g[dx] = g;
			row_b[dx] = b;
		}
	}
	return 0;
}

int pg_quantize_rgb888_int8(const uint8_t *in, size_t in_len,
			    float scale, int zero_point, int8_t *out)
{
	if (!in || !out || in_len == 0 || scale <= 0.0f) {
		return -EINVAL;
	}
	/* The model was trained on pixels normalized to [0,1]; its int8 input
	 * tensor quantizes that domain: q = round(v_norm / scale) + zero_point,
	 * clamped to int8 (v_norm = pixel / 255). Feeding raw 0..255 values
	 * against the model's scale would saturate everything. */
	for (size_t i = 0; i < in_len; i++) {
		float v_norm = (float)in[i] / 255.0f;
		float q = v_norm / scale + (float)zero_point;
		int qi = (int)(q + (q >= 0.0f ? 0.5f : -0.5f));
		if (qi > 127) {
			qi = 127;
		} else if (qi < -128) {
			qi = -128;
		}
		out[i] = (int8_t)qi;
	}
	return 0;
}
