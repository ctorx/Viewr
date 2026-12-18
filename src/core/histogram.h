// The brightness histogram the info panel draws. Platform-free and tested.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace core {

using Histogram = std::array<uint32_t, 256>;

// Counts the brightness (Rec. 709 luma of the stored sRGB values) of
// premultiplied BGRA pixels. Fully transparent pixels are skipped. Large
// images are sampled evenly so at most `maxSamples` pixels are read.
Histogram brightnessHistogram(const uint8_t* bgra, size_t pixelCount,
                              size_t maxSamples = size_t(1) << 20);

} // namespace core
