#include "view_math.h"

#include <algorithm>
#include <cmath>

namespace core {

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

double fitZoom(SizeD image, SizeD viewport) {
    if (image.width <= 0 || image.height <= 0 || viewport.width <= 0 || viewport.height <= 0) {
        return 1.0;
    }
    double zoom = std::min(viewport.width / image.width, viewport.height / image.height);
    return std::min(zoom, 1.0);
}

double minZoom(SizeD image, SizeD viewport) { return fitZoom(image, viewport); }

void applyFit(ViewState& view, SizeD image, SizeD viewport) {
    view.fit = true;
    view.zoom = fitZoom(image, viewport);
    view.centerX = 0.5;
    view.centerY = 0.5;
}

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

void relayout(ViewState& view, SizeD image, SizeD viewport) {
    if (view.fit) {
        applyFit(view, image, viewport);
        return;
    }
    clampCenter(view, image, viewport);
}

void zoomAt(ViewState& view, SizeD image, SizeD viewport, double zoom, double pointX,
            double pointY) {
    if (image.width <= 0 || image.height <= 0) return;
    double lowest = minZoom(image, viewport);
    if (zoom <= lowest + 1e-9) {
        applyFit(view, image, viewport);
        return;
    }
    zoom = std::min(zoom, kMaxZoom);

    // The image point under the cursor, as fractions of the image.
    double fx = view.centerX + (pointX - viewport.width / 2.0) / (view.zoom * image.width);
    double fy = view.centerY + (pointY - viewport.height / 2.0) / (view.zoom * image.height);

    view.fit = false;
    view.zoom = zoom;
    view.centerX = fx - (pointX - viewport.width / 2.0) / (zoom * image.width);
    view.centerY = fy - (pointY - viewport.height / 2.0) / (zoom * image.height);
    clampCenter(view, image, viewport);
}

double stepZoom(double zoom, bool zoomIn, double fit) {
    double next = zoomIn ? zoom * kZoomStep : zoom / kZoomStep;
    // Land on the two levels people care about when a step passes them.
    for (double stop : {1.0, fit}) {
        if (zoomIn && zoom < stop - 1e-9 && next > stop + 1e-9) return stop;
        if (!zoomIn && zoom > stop + 1e-9 && next < stop - 1e-9) return stop;
    }
    return std::min(next, kMaxZoom);
}

void actualSize(ViewState& view, SizeD image, SizeD viewport) {
    view.fit = fitZoom(image, viewport) >= 1.0;
    view.zoom = 1.0;
    view.centerX = 0.5;
    view.centerY = 0.5;
    clampCenter(view, image, viewport);
}

void pan(ViewState& view, SizeD image, SizeD viewport, double dx, double dy) {
    if (image.width <= 0 || image.height <= 0 || view.zoom <= 0) return;
    view.centerX -= dx / (view.zoom * image.width);
    view.centerY -= dy / (view.zoom * image.height);
    clampCenter(view, image, viewport);
}

void rotateView(ViewState& view, SizeD imageBefore, SizeD viewport, bool clockwise) {
    double cx = view.centerX;
    double cy = view.centerY;
    if (clockwise) {
        view.centerX = 1.0 - cy;
        view.centerY = cx;
    } else {
        view.centerX = cy;
        view.centerY = 1.0 - cx;
    }
    SizeD after = rotatedSize(imageBefore, 1);
    relayout(view, after, viewport);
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

} // namespace core
