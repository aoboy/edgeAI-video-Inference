/**
 * @file preprocess.h
 * @brief Frame preprocessing helpers shared by all real detector backends.
 *        Pure C (no Zephyr): also compiled by tests/host.
 *
 * Pipeline: RGB565 DVP frame -> bilinear letterbox resize -> RGB888 -> model
 * quantization (params read from the model at runtime by the TFLM backend).
 */
#ifndef PG_PREPROCESS_H
#define PG_PREPROCESS_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include <stddef.h>

/** Unpack one RGB565 pixel into 8-bit R/G/B components. */
static inline void pg_rgb565_to_rgb888(uint16_t px, uint8_t *r, uint8_t *g, uint8_t *b)
{
	*r = (uint8_t)(((px >> 11) & 0x1Fu) << 3);        /* 5 -> 8 bits */
	*g = (uint8_t)(((px >> 5) & 0x3Fu) << 2);         /* 6 -> 8 bits */
	*b = (uint8_t)((px & 0x1Fu) << 3);
}

/** Content rectangle of a letterboxed frame, in model-input pixels. */
struct pg_letterbox_rect {
	int x;
	int y;
	int w;
	int h;
};

/**
 * Bilinear resize of an RGB565 frame into interleaved NHWC RGB888.
 *
 * @param src       RGB565 pixels, little-endian, row-major
 * @param src_w/h   source dimensions
 * @param dst       output buffer, dst_w*dst_h*3 bytes, RGBRGB... pixel order
 * @param dst_w/h   target dimensions
 * @return 0 on success, -EINVAL on null pointers / zero dims
 */
int pg_resize_rgb565_to_nhwc_rgb888(const uint16_t *src, int src_w, int src_h,
				    uint8_t *dst, int dst_w, int dst_h);

/**
 * Aspect-preserving (letterbox) bilinear resize into NHWC RGB888.
 *
 * The frame is scaled to fit inside dst_w x dst_h and centred; the border is
 * filled with neutral grey (114,114,114). Detectors are trained on natural
 * aspect ratios, so squeezing 4:3 into a square input costs accuracy.
 *
 * @param rect      receives the content area (model pixels) so normalised
 *                  model boxes can be mapped back to the frame; may be NULL
 * @return 0 on success, -EINVAL on null pointers / zero dims
 */
int pg_letterbox_rgb565_to_nhwc_rgb888(const uint16_t *src, int src_w, int src_h,
				       uint8_t *dst, int dst_w, int dst_h,
				       struct pg_letterbox_rect *rect);

/**
 * Quantize an NHWC RGB888 buffer into int8 using the model's own input
 * quantization parameters. Pixels are normalized to [0,1] first (the domain
 * detection models are trained on): q = round((v/255) / scale) + zero_point,
 * clamped.
 *
 * @param in        interleaved NHWC RGB888, in_len = dst_w*dst_h*3, values 0..255
 * @param scale     dequant scale of the model input tensor (> 0)
 * @param zero_point int8 zero point of the model input tensor
 * @param out       int8 output, in_len bytes
 * @return 0 on success, -EINVAL otherwise
 */
int pg_quantize_rgb888_int8(const uint8_t *in, size_t in_len,
			    float scale, int zero_point, int8_t *out);

#ifdef __cplusplus
}
#endif
#endif /* PG_PREPROCESS_H */
