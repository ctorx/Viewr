// The info panel's brightness histogram.
#include "../src/core/histogram.h"
#include "test_framework.h"

#include <vector>

namespace {
std::vector<uint8_t> pixels(std::initializer_list<std::array<uint8_t, 4>> list) {
    std::vector<uint8_t> out;
    for (const auto& p : list) out.insert(out.end(), p.begin(), p.end());
    return out;
}
} // namespace

TEST(Histogram, CountsBlackWhiteAndGrey) {
    // BGRA order.
    auto px = pixels({{0, 0, 0, 255}, {255, 255, 255, 255}, {255, 255, 255, 255}, {128, 128, 128, 255}});
    core::Histogram h = core::brightnessHistogram(px.data(), 4);
    CHECK_EQ(static_cast<int>(h[0]), 1);
    CHECK_EQ(static_cast<int>(h[255]), 2);
    CHECK_EQ(static_cast<int>(h[128]), 1);
}

TEST(Histogram, WeightsGreenAboveBlue) {
    auto px = pixels({{0, 255, 0, 255}, {255, 0, 0, 255}}); // pure green, pure blue
    core::Histogram h = core::brightnessHistogram(px.data(), 2);
    CHECK_EQ(static_cast<int>(h[182]), 1); // green: 183*255/256
    CHECK_EQ(static_cast<int>(h[19]), 1);  // blue: 19*255/256
}

TEST(Histogram, SkipsTransparentAndUnpremultiplies) {
    // Half-transparent white is stored premultiplied as 128.
    auto px = pixels({{0, 0, 0, 0}, {128, 128, 128, 128}});
    core::Histogram h = core::brightnessHistogram(px.data(), 2);
    CHECK_EQ(static_cast<int>(h[0]), 0);
    CHECK_EQ(static_cast<int>(h[255]), 1);
}

TEST(Histogram, SamplesLargeImages) {
    std::vector<uint8_t> px(1000 * 4, 255);
    core::Histogram h = core::brightnessHistogram(px.data(), 1000, 100);
    CHECK_EQ(static_cast<int>(h[255]), 100);
}
