#include "histogram.h"

namespace core {

Histogram brightnessHistogram(const uint8_t* bgra, size_t pixelCount, size_t maxSamples) {
    Histogram bins = {};
    if (!bgra || pixelCount == 0 || maxSamples == 0) return bins;
    const size_t step = pixelCount > maxSamples ? (pixelCount + maxSamples - 1) / maxSamples : 1;
    for (size_t i = 0; i < pixelCount; i += step) {
        const uint8_t* p = bgra + i * 4;
        uint32_t a = p[3];
        if (a == 0) continue;
        uint32_t b = p[0], g = p[1], r = p[2];
        if (a < 255) { // undo the premultiplication
            b = b * 255 / a;
            g = g * 255 / a;
            r = r * 255 / a;
        }
        // 0.2126 R + 0.7152 G + 0.0722 B, in 1/256ths.
        uint32_t luma = (54 * r + 183 * g + 19 * b + 128) >> 8;
        ++bins[luma > 255 ? 255 : luma];
    }
    return bins;
}

} // namespace core
