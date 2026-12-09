/**
 * @file preprocess.c
 * @brief RGB565 -> model-input preprocessing. Pure C — compiled on target and
 *        host. Sized for 320x240 -> 300x300 but dimension-agnostic.
 */
#include "pg/preprocess.h"

#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <string.h>

int pg_resize_rgb565_to_nhwc_rgb888(const uint16_t *src, int src_w, int src_h,
				    uint8_t *dst, int dst_w, int dst_h)
{
	if (!src || !dst || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
		return -EINVAL;
	}

	/* Bilinear, center-aligned, 8-bit fixed point. Nearest-neighbour
	 * aliased badly when 320x240 was scaled to a smaller square input, which
	 * cost detections; corners still map exactly because the sample
	 * coordinate is clamped. */
	for (int dy = 0; dy < dst_h; dy++) {
		int64_t sy_q8 = ((int64_t)(2 * dy + 1) * src_h * 128) / dst_h - 128;
		int wy;

		if (sy_q8 < 0) {
			sy_q8 = 0;
		}
		if (sy_q8 > (int64_t)(src_h - 1) << 8) {
			sy_q8 = (int64_t)(src_h - 1) << 8;
		}
		int sy0 = (int)(sy_q8 >> 8);
		int sy1 = (sy0 + 1 < src_h) ? sy0 + 1 : sy0;

		wy = (int)(sy_q8 & 0xff);
		const uint16_t *row0 = src + (size_t)sy0 * src_w;
		const uint16_t *row1 = src + (size_t)sy1 * src_w;
		uint8_t *dst_row = dst + (size_t)dy * dst_w * 3;

		for (int dx = 0; dx < dst_w; dx++) {
			int64_t sx_q8 =
				((int64_t)(2 * dx + 1) * src_w * 128) / dst_w - 128;
			int wx;

			if (sx_q8 < 0) {
				sx_q8 = 0;
			}
			if (sx_q8 > (int64_t)(src_w - 1) << 8) {
				sx_q8 = (int64_t)(src_w - 1) << 8;
			}
			int sx0 = (int)(sx_q8 >> 8);
			int sx1 = (sx0 + 1 < src_w) ? sx0 + 1 : sx0;

			wx = (int)(sx_q8 & 0xff);

			uint8_t c00[3], c10[3], c01[3], c11[3];

			pg_rgb565_to_rgb888(row0[sx0], &c00[0], &c00[1], &c00[2]);
			pg_rgb565_to_rgb888(row0[sx1], &c10[0], &c10[1], &c10[2]);
			pg_rgb565_to_rgb888(row1[sx0], &c01[0], &c01[1], &c01[2]);
			pg_rgb565_to_rgb888(row1[sx1], &c11[0], &c11[1], &c11[2]);

			int w00 = (256 - wx) * (256 - wy);
			int w10 = wx * (256 - wy);
			int w01 = (256 - wx) * wy;
			int w11 = wx * wy;

			for (int ch = 0; ch < 3; ch++) {
				int v = c00[ch] * w00 + c10[ch] * w10 +
					c01[ch] * w01 + c11[ch] * w11;

				dst_row[dx * 3 + ch] = (uint8_t)((v + 32768) >> 16);
			}
		}
	}
	return 0;
}

int pg_letterbox_rgb565_to_nhwc_rgb888(const uint16_t *src, int src_w, int src_h,
				       uint8_t *dst, int dst_w, int dst_h,
				       struct pg_letterbox_rect *rect)
{
	if (!src || !dst || src_w <= 0 || src_h <= 0 || dst_w <= 0 || dst_h <= 0) {
		return -EINVAL;
	}

	/* Fit the frame inside the target box, preserving aspect ratio. */
	int64_t cw;
	int64_t ch;

	if ((int64_t)src_w * dst_h >= (int64_t)src_h * dst_w) {
		cw = dst_w;
		ch = (int64_t)src_h * dst_w / src_w;
	} else {
		ch = dst_h;
		cw = (int64_t)src_w * dst_h / src_h;
	}
	if (cw < 1) {
		cw = 1;
	}
	if (ch < 1) {
		ch = 1;
	}

	int ox = (int)(((int64_t)dst_w - cw) / 2);
	int oy = (int)(((int64_t)dst_h - ch) / 2);

	/* Neutral grey border: what the detectors see during training when an
	 * image is resized without cropping. */
	memset(dst, 114, (size_t)dst_w * (size_t)dst_h * 3);

	for (int dy = 0; dy < (int)ch; dy++) {
		int64_t sy_q8 = ((int64_t)(2 * dy + 1) * src_h * 128) / ch - 128;
		int wy;

		if (sy_q8 < 0) {
			sy_q8 = 0;
		}
		if (sy_q8 > (int64_t)(src_h - 1) << 8) {
			sy_q8 = (int64_t)(src_h - 1) << 8;
		}
		int sy0 = (int)(sy_q8 >> 8);
		int sy1 = (sy0 + 1 < src_h) ? sy0 + 1 : sy0;

		wy = (int)(sy_q8 & 0xff);
		const uint16_t *row0 = src + (size_t)sy0 * src_w;
		const uint16_t *row1 = src + (size_t)sy1 * src_w;
		uint8_t *dst_row = dst + ((size_t)(oy + dy) * dst_w + ox) * 3;

		for (int dx = 0; dx < (int)cw; dx++) {
			int64_t sx_q8 =
				((int64_t)(2 * dx + 1) * src_w * 128) / cw - 128;
			int wx;

			if (sx_q8 < 0) {
				sx_q8 = 0;
			}
			if (sx_q8 > (int64_t)(src_w - 1) << 8) {
				sx_q8 = (int64_t)(src_w - 1) << 8;
			}
			int sx0 = (int)(sx_q8 >> 8);
			int sx1 = (sx0 + 1 < src_w) ? sx0 + 1 : sx0;

			wx = (int)(sx_q8 & 0xff);

			uint8_t c00[3], c10[3], c01[3], c11[3];

			pg_rgb565_to_rgb888(row0[sx0], &c00[0], &c00[1], &c00[2]);
			pg_rgb565_to_rgb888(row0[sx1], &c10[0], &c10[1], &c10[2]);
			pg_rgb565_to_rgb888(row1[sx0], &c01[0], &c01[1], &c01[2]);
			pg_rgb565_to_rgb888(row1[sx1], &c11[0], &c11[1], &c11[2]);

			int w00 = (256 - wx) * (256 - wy);
			int w10 = wx * (256 - wy);
			int w01 = (256 - wx) * wy;
			int w11 = wx * wy;

			for (int ch_i = 0; ch_i < 3; ch_i++) {
				int v = c00[ch_i] * w00 + c10[ch_i] * w10 +
					c01[ch_i] * w01 + c11[ch_i] * w11;

				dst_row[dx * 3 + ch_i] =
					(uint8_t)((v + 32768) >> 16);
			}
		}
	}

	if (rect) {
		rect->x = ox;
		rect->y = oy;
		rect->w = (int)cw;
		rect->h = (int)ch;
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
