/**
 * @file executorch_smoke.cpp
 * @brief Standalone real-ExecuTorch runtime check for the model contract.
 *
 * Loads a .pte, executes one uint8 NHWC input, adapts the four output tensors,
 * and runs them through the firmware's shared SSD decoder. The installed wheel
 * provides x86-64 shared libraries, so this intentionally builds outside
 * Zephyr's static native_sim image.
 */
#include "pg/detector.h"
#include "pg/ssd_decode.hpp"

#include <cstdio>
#include <vector>

#include <executorch/extension/module/module.h>
#include <executorch/extension/tensor/tensor.h>
#include <executorch/runtime/core/evalue.h>

namespace {

constexpr int kWidth = 320;
constexpr int kHeight = 320;
constexpr int kChannels = 3;

pg_ssd::TensorRef to_ref(const executorch::runtime::etensor::Tensor &tensor)
{
	pg_ssd::TensorRef ref;
	ref.data = tensor.const_data_ptr();
	ref.dims = tensor.sizes().data();
	ref.ndim = static_cast<int>(tensor.sizes().size());
	ref.scale = 1.0f;
	ref.zero_point = 0;

	switch (tensor.scalar_type()) {
	case executorch::aten::ScalarType::Char:
		ref.dtype = pg_ssd::DType::Int8;
		break;
	case executorch::aten::ScalarType::Byte:
		ref.dtype = pg_ssd::DType::UInt8;
		break;
	case executorch::aten::ScalarType::Int:
		ref.dtype = pg_ssd::DType::Int32;
		break;
	default:
		ref.dtype = pg_ssd::DType::Float32;
		break;
	}
	return ref;
}

} // namespace

int main(int argc, char **argv)
{
	if (argc != 2) {
		std::fprintf(stderr, "usage: %s model.pte\n", argv[0]);
		return 2;
	}

	executorch::extension::Module module(argv[1]);
	auto load = module.load_forward();

	if (load != executorch::runtime::Error::Ok) {
		std::fprintf(stderr, "load_forward failed: %u\n",
			     static_cast<unsigned>(load));
		return 1;
	}

	std::vector<uint8_t> pixels(kWidth * kHeight * kChannels, 128);
	auto input = executorch::extension::from_blob(
		pixels.data(),
		std::vector<executorch::aten::SizesType>{ 1, kHeight, kWidth,
							 kChannels },
		executorch::aten::ScalarType::Byte);
	std::vector<executorch::runtime::EValue> inputs{ input };
	auto outputs = module.execute("forward", inputs);

	if (!outputs.ok()) {
		std::fprintf(stderr, "execute failed: %u\n",
			     static_cast<unsigned>(outputs.error()));
		return 1;
	}

	pg_ssd::TensorRef refs[8];
	int count = 0;

	for (const auto &value : outputs.get()) {
		if (!value.isTensor() || count >= 8) {
			continue;
		}
		refs[count] = to_ref(value.toTensor());
		std::printf("[PG][EXECU] output[%d] dtype=%d ndim=%d\n", count,
			    static_cast<int>(value.toTensor().scalar_type()),
			    refs[count].ndim);
		count++;
	}

	pg_detection detections[8] = {};
	auto decoded = pg_ssd::decode(refs, count, kWidth, kHeight, kWidth,
				      kHeight, 0.60f, detections, 8);

	std::printf("[PG][EXECU] contract outputs=%d detections=%d\n", count,
		    decoded.count);
	for (int i = 0; i < decoded.count; i++) {
		std::printf("[PG][DET] class=%d score=%.2f bbox=[%d,%d,%d,%d]\n",
			    detections[i].coco_id, (double)detections[i].score,
			    detections[i].x1, detections[i].y1,
			    detections[i].x2, detections[i].y2);
	}

	if (count != 4 || decoded.count != 4) {
		std::fprintf(stderr, "contract mismatch: expected 4 outputs/detections\n");
		return 1;
	}
	std::printf("[PG][SYS] ExecuTorch runtime smoke PASSED\n");
	return 0;
}
