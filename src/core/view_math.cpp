#include "view_math.h"

#include <algorithm>
#include <cmath>

namespace core {

namespace {
constexpr double kEpsilon = 1e-9;
} // namespace

ViewMode nextViewMode(ViewMode mode) {
    switch (mode) {
        case ViewMode::Default: return ViewMode::Actual;
        case ViewMode::Actual: return ViewMode::Fit;
        default: return ViewMode::Default;
    }
}

Orientation decodeOrientation(int exif) {
    switch (exif) {
        case 2: return {true, 0};
        case 3: return {false, 2};
        case 4: return {true, 2};
        case 5: return {true, 3};
        case 6: return {false, 1};
        case 7: return {true, 1};
        case 8: return {false, 3};
        default: return {false, 0};
    }
}

int encodeOrientation(const Orientation& o) {
    int turns = ((o.quarterTurns % 4) + 4) % 4;
    if (!o.mirror) {
        static const int kPlain[4] = {1, 6, 3, 8};
        return kPlain[turns];
    }
    static const int kMirrored[4] = {2, 7, 4, 5};
    return kMirrored[turns];
}

int rotateOrientation(int exif, int quarterTurnsClockwise) {
    Orientation o = decodeOrientation(exif);
    o.quarterTurns = (((o.quarterTurns + quarterTurnsClockwise) % 4) + 4) % 4;
    return encodeOrientation(o);
}

SizeD rotatedSize(SizeD image, int quarterTurns) {
    if (((quarterTurns % 2) + 2) % 2 == 1) return SizeD{image.height, image.width};
    return image;
}

double fitRatio(SizeD image, SizeD viewport) {
    if (image.width <= 0 || image.height <= 0 || viewport.width <= 0 || viewport.height <= 0) {
        return 1.0;
    }
    return std::min(viewport.width / image.width, viewport.height / image.height);
}

double fitZoom(SizeD image, SizeD viewport) { return std::min(fitRatio(image, viewport), 1.0); }

double modeZoom(ViewMode mode, SizeD image, SizeD viewport) {
    switch (mode) {
        case ViewMode::Actual: return 1.0;
        case ViewMode::Fit: return std::min(fitRatio(image, viewport), kMaxZoom);
        default: return fitZoom(image, viewport);
    }
}

double minZoom(SizeD image, SizeD viewport) { return fitZoom(image, viewport); }

void clampCenter(ViewState& view, SizeD image, SizeD viewport) {
    if (image.width <= 0 || image.height <= 0 || view.zoom <= 0) return;
    auto clampAxis = [](double center, double imageLength, double viewLength, double zoom) {
        double shown = imageLength * zoom;
        if (shown <= viewLength) return 0.5;
        double half = viewLength / 2.0 / shown; // half the viewport, as a fraction
        return std::clamp(center, half, 1.0 - half);
    };
    view.centerX = clampAxis(view.centerX, image.width, viewport.width, view.zoom);
    view.centerY = clampAxis(view.centerY, image.height, viewport.height, view.zoom);
}

void applyMode(ViewState& view, ViewMode mode, SizeD image, SizeD viewport) {
    view.tracking = true;
    view.zoom = modeZoom(mode, image, viewport);
    view.centerX = 0.5;
    view.centerY = 0.5;
    clampCenter(view, image, viewport);
}

void relayout(ViewState& view, ViewMode mode, SizeD image, SizeD viewport) {
    if (view.tracking) {
        // Keep the centre: in Actual mode the user may have panned.
        double cx = view.centerX, cy = view.centerY;
        view.zoom = modeZoom(mode, image, viewport);
        view.centerX = cx;
        view.centerY = cy;
        clampCenter(view, image, viewport);
        return;
    }
    clampCenter(view, image, viewport);
}

void zoomAt(ViewState& view, ViewMode mode, SizeD image, SizeD viewport, double zoom,
            double pointX, double pointY) {
    if (image.width <= 0 || image.height <= 0) return;
    zoom = std::clamp(zoom, minZoom(image, viewport), kMaxZoom);

    // The image point under the cursor, as fractions of the image.
    double fx = view.centerX + (pointX - viewport.width / 2.0) / (view.zoom * image.width);
    double fy = view.centerY + (pointY - viewport.height / 2.0) / (view.zoom * image.height);

    view.zoom = zoom;
    view.centerX = fx - (pointX - viewport.width / 2.0) / (zoom * image.width);
    view.centerY = fy - (pointY - viewport.height / 2.0) / (zoom * image.height);
    clampCenter(view, image, viewport);
    view.tracking = std::fabs(zoom - modeZoom(mode, image, viewport)) < 1e-6;
}

double stepZoom(double zoom, bool zoomIn, double ratio) {
    double next = zoomIn ? zoom * kZoomStep : zoom / kZoomStep;
    // Land on the two levels people care about when a step passes them.
    double low = std::min(1.0, ratio);
    double high = std::max(1.0, ratio);
    if (zoomIn) {
        for (double stop : {low, high}) {
            if (zoom < stop - kEpsilon && next > stop + kEpsilon) return stop;
        }
    } else {
        for (double stop : {high, low}) {
            if (zoom > stop + kEpsilon && next < stop - kEpsilon) return stop;
        }
    }
    return std::min(next, kMaxZoom);
}

void pan(ViewState& view, SizeD image, SizeD viewport, double dx, double dy) {
    if (image.width <= 0 || image.height <= 0 || view.zoom <= 0) return;
    view.centerX -= dx / (view.zoom * image.width);
    view.centerY -= dy / (view.zoom * image.height);
    clampCenter(view, image, viewport);
}

void rotateView(ViewState& view, ViewMode mode, SizeD imageBefore, SizeD viewport, bool clockwise) {
    double cx = view.centerX;
    double cy = view.centerY;
    if (clockwise) {
        view.centerX = 1.0 - cy;
        view.centerY = cx;
    } else {
        view.centerX = cy;
        view.centerY = 1.0 - cx;
    }
    relayout(view, mode, rotatedSize(imageBefore, 1), viewport);
}

RectD imageRect(const ViewState& view, SizeD image, SizeD viewport) {
    double width = image.width * view.zoom;
    double height = image.height * view.zoom;
    double left = viewport.width / 2.0 - view.centerX * width;
    double top = viewport.height / 2.0 - view.centerY * height;
    return RectD{left, top, left + width, top + height};
}

bool canPan(const ViewState& view, SizeD image, SizeD viewport) {
    return image.width * view.zoom > viewport.width + 0.5 ||
           image.height * view.zoom > viewport.height + 0.5;
}

int sidePanelWidth(int windowWidth, int height, double aspect, int minWidth) {
    if (windowWidth <= 0 || height <= 0 || aspect <= 0) return minWidth;
    int imageWidth = static_cast<int>(std::lround(height * aspect));
    int width = windowWidth - imageWidth;
    width = std::min(width, windowWidth / 2);
    return std::max(width, minWidth);
}

std::vector<uint32_t> orientPixels(const uint32_t* pixels, uint32_t width, uint32_t height,
                                   Orientation o, uint32_t* outWidth, uint32_t* outHeight) {
    const int turns = ((o.quarterTurns % 4) + 4) % 4;
    const uint32_t w = width, h = height;
    const uint32_t ow = (turns % 2) ? h : w;
    const uint32_t oh = (turns % 2) ? w : h;
    std::vector<uint32_t> out(static_cast<size_t>(ow) * oh);
    for (uint32_t y = 0; y < h; ++y) {
        const uint32_t* row = pixels + static_cast<size_t>(y) * w;
        for (uint32_t x = 0; x < w; ++x) {
            uint32_t mx = o.mirror ? w - 1 - x : x;
            uint32_t dx = mx, dy = y;
            switch (turns) {
                case 1: dx = h - 1 - y; dy = mx; break;
                case 2: dx = w - 1 - mx; dy = h - 1 - y; break;
                case 3: dx = y; dy = w - 1 - mx; break;
                default: break;
            }
            out[static_cast<size_t>(dy) * ow + dx] = row[x];
        }
    }
    *outWidth = ow;
    *outHeight = oh;
    return out;
}

} // namespace core
