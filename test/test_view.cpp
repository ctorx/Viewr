// View geometry: fit, zoom around a point, pan clamping, rotation and
// EXIF orientation arithmetic.
#include "../src/core/view_math.h"
#include "test_framework.h"

#include <cmath>

namespace {
bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }
} // namespace

TEST(View, FitNeverEnlarges) {
    CHECK_TRUE(near(core::fitZoom({4000, 3000}, {800, 600}), 0.2));
    CHECK_TRUE(near(core::fitZoom({400, 300}, {800, 600}), 1.0));
    CHECK_TRUE(near(core::fitZoom({1000, 100}, {500, 500}), 0.5));
    CHECK_TRUE(near(core::fitZoom({0, 0}, {500, 500}), 1.0));
}

TEST(View, ResizeInFitModeRefits) {
    core::ViewState view;
    core::applyFit(view, {4000, 3000}, {800, 600});
    core::relayout(view, {4000, 3000}, {400, 600});
    CHECK_TRUE(view.fit);
    CHECK_TRUE(near(view.zoom, 0.1));
}

TEST(View, ZoomKeepsPointUnderCursor) {
    core::SizeD image{1000, 1000};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::applyFit(view, image, viewport); // zoom 0.5, image fills the viewport
    // The cursor at (100, 100) sits over image point (200, 200).
    core::zoomAt(view, image, viewport, 1.0, 100, 100);
    CHECK_TRUE(!view.fit);
    core::RectD r = core::imageRect(view, image, viewport);
    // Image point 200 must still be at screen 100.
    CHECK_TRUE(near(r.left + 200 * view.zoom, 100));
    CHECK_TRUE(near(r.top + 200 * view.zoom, 100));
}

TEST(View, ZoomingOutPastFitReturnsToFit) {
    core::SizeD image{1000, 1000};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::zoomAt(view, image, viewport, 2.0, 250, 250);
    core::zoomAt(view, image, viewport, 0.1, 0, 0);
    CHECK_TRUE(view.fit);
    CHECK_TRUE(near(view.zoom, 0.5));
    CHECK_TRUE(near(view.centerX, 0.5));
}

TEST(View, StepZoomLandsOnActualSizeAndFit) {
    CHECK_TRUE(near(core::stepZoom(0.9, true, 0.5), 1.0));
    CHECK_TRUE(near(core::stepZoom(1.1, false, 0.5), 1.0));
    CHECK_TRUE(near(core::stepZoom(0.6, false, 0.5), 0.5));
    CHECK_TRUE(near(core::stepZoom(1.0, true, 0.5), 1.25));
    CHECK_TRUE(near(core::stepZoom(30.0, true, 0.5), core::kMaxZoom));
}

TEST(View, PanStopsAtImageEdges) {
    core::SizeD image{1000, 1000};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::actualSize(view, image, viewport);
    core::pan(view, image, viewport, 10000, 0); // drag far to the right
    core::RectD r = core::imageRect(view, image, viewport);
    CHECK_TRUE(near(r.left, 0)); // the left edge stops at the viewport edge
    CHECK_TRUE(near(view.centerY, 0.5));
}

TEST(View, SmallImageStaysCentred) {
    core::SizeD image{100, 100};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::actualSize(view, image, viewport);
    CHECK_TRUE(view.fit);
    core::pan(view, image, viewport, 50, 50);
    CHECK_TRUE(near(view.centerX, 0.5));
    CHECK_TRUE(!core::canPan(view, image, viewport));
}

TEST(View, RotationSwapsSizeAndKeepsCentre) {
    core::SizeD size = core::rotatedSize({400, 300}, 1);
    CHECK_TRUE(near(size.width, 300) && near(size.height, 400));
    size = core::rotatedSize({400, 300}, 2);
    CHECK_TRUE(near(size.width, 400));

    core::ViewState view;
    view.fit = false;
    view.zoom = 4;
    view.centerX = 0.25; // left part of the image
    view.centerY = 0.5;
    core::rotateView(view, {1000, 1000}, {100, 100}, true);
    // A clockwise turn moves the left edge to the top.
    CHECK_TRUE(near(view.centerX, 0.5));
    CHECK_TRUE(near(view.centerY, 0.25));
}

TEST(View, OrientationArithmetic) {
    CHECK_EQ(core::rotateOrientation(1, 1), 6);
    CHECK_EQ(core::rotateOrientation(6, 1), 3);
    CHECK_EQ(core::rotateOrientation(3, 1), 8);
    CHECK_EQ(core::rotateOrientation(8, 1), 1);
    CHECK_EQ(core::rotateOrientation(1, -1), 8);
    CHECK_EQ(core::rotateOrientation(2, 1), 7);
    CHECK_EQ(core::rotateOrientation(0, 2), 3);
    for (int o = 1; o <= 8; ++o) {
        CHECK_EQ(core::encodeOrientation(core::decodeOrientation(o)), o);
        CHECK_EQ(core::rotateOrientation(core::rotateOrientation(o, 1), -1), o);
    }
}
