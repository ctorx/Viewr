// View geometry: the view modes, zoom around a point, pan clamping, rotation,
// EXIF orientation arithmetic and pixel orientation.
#include "../src/core/view_math.h"
#include "test_framework.h"

#include <cmath>

using core::ViewMode;

namespace {
bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }
} // namespace

TEST(View, ModeZooms) {
    // A large image in an 800x600 viewport.
    CHECK_TRUE(near(core::modeZoom(ViewMode::Default, {4000, 3000}, {800, 600}), 0.2));
    CHECK_TRUE(near(core::modeZoom(ViewMode::Fit, {4000, 3000}, {800, 600}), 0.2));
    CHECK_TRUE(near(core::modeZoom(ViewMode::Actual, {4000, 3000}, {800, 600}), 1.0));
    // A small image: Default keeps actual size, Fit grows it.
    CHECK_TRUE(near(core::modeZoom(ViewMode::Default, {400, 300}, {800, 600}), 1.0));
    CHECK_TRUE(near(core::modeZoom(ViewMode::Fit, {400, 300}, {800, 600}), 2.0));
    CHECK_TRUE(near(core::modeZoom(ViewMode::Fit, {1000, 100}, {500, 500}), 0.5));
    CHECK_TRUE(near(core::fitZoom({0, 0}, {500, 500}), 1.0));
}

TEST(View, ModeCycle) {
    CHECK_TRUE(core::nextViewMode(ViewMode::Default) == ViewMode::Actual);
    CHECK_TRUE(core::nextViewMode(ViewMode::Actual) == ViewMode::Fit);
    CHECK_TRUE(core::nextViewMode(ViewMode::Fit) == ViewMode::Default);
}

TEST(View, ResizeWhileTrackingReappliesMode) {
    core::ViewState view;
    core::applyMode(view, ViewMode::Default, {4000, 3000}, {800, 600});
    core::relayout(view, ViewMode::Default, {4000, 3000}, {400, 600});
    CHECK_TRUE(view.tracking);
    CHECK_TRUE(near(view.zoom, 0.1));

    core::applyMode(view, ViewMode::Fit, {400, 300}, {800, 600});
    core::relayout(view, ViewMode::Fit, {400, 300}, {1200, 900});
    CHECK_TRUE(near(view.zoom, 3.0)); // grows with the window
}

TEST(View, ActualSizeKeepsPanOnResize) {
    core::SizeD image{1000, 1000};
    core::ViewState view;
    core::applyMode(view, ViewMode::Actual, image, {500, 500});
    core::pan(view, image, {500, 500}, 100, 0);
    double panned = view.centerX;
    core::relayout(view, ViewMode::Actual, image, {600, 500});
    CHECK_TRUE(view.tracking);
    CHECK_TRUE(near(view.zoom, 1.0));
    CHECK_TRUE(near(view.centerX, panned));
}

TEST(View, ZoomKeepsPointUnderCursor) {
    core::SizeD image{1000, 1000};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::applyMode(view, ViewMode::Default, image, viewport); // zoom 0.5, fills the viewport
    // The cursor at (100, 100) sits over image point (200, 200).
    core::zoomAt(view, ViewMode::Default, image, viewport, 1.0, 100, 100);
    CHECK_TRUE(!view.tracking);
    core::RectD r = core::imageRect(view, image, viewport);
    CHECK_TRUE(near(r.left + 200 * view.zoom, 100));
    CHECK_TRUE(near(r.top + 200 * view.zoom, 100));
}

TEST(View, ZoomingOutStopsAtWholeImage) {
    core::SizeD image{1000, 1000};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::zoomAt(view, ViewMode::Default, image, viewport, 2.0, 250, 250);
    core::zoomAt(view, ViewMode::Default, image, viewport, 0.1, 0, 0);
    CHECK_TRUE(view.tracking); // back on the Default mode's zoom
    CHECK_TRUE(near(view.zoom, 0.5));
    CHECK_TRUE(near(view.centerX, 0.5));

    // In Actual mode the same zoom-out stops at the whole image but does
    // not count as tracking Actual.
    core::zoomAt(view, ViewMode::Actual, image, viewport, 0.1, 0, 0);
    CHECK_TRUE(near(view.zoom, 0.5));
    CHECK_TRUE(!view.tracking);
}

TEST(View, StepZoomLandsOnActualSizeAndFit) {
    CHECK_TRUE(near(core::stepZoom(0.9, true, 0.5), 1.0));
    CHECK_TRUE(near(core::stepZoom(1.1, false, 0.5), 1.0));
    CHECK_TRUE(near(core::stepZoom(0.6, false, 0.5), 0.5));
    CHECK_TRUE(near(core::stepZoom(1.0, true, 0.5), 1.25));
    // A small image's exact fit lies above 1.
    CHECK_TRUE(near(core::stepZoom(1.9, true, 2.0), 2.0));
    CHECK_TRUE(near(core::stepZoom(1.1, false, 2.0), 1.0));
    CHECK_TRUE(near(core::stepZoom(30.0, true, 0.5), core::kMaxZoom));
}

TEST(View, PanStopsAtImageEdges) {
    core::SizeD image{1000, 1000};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::applyMode(view, ViewMode::Actual, image, viewport);
    core::pan(view, image, viewport, 10000, 0); // drag far to the right
    core::RectD r = core::imageRect(view, image, viewport);
    CHECK_TRUE(near(r.left, 0)); // the left edge stops at the viewport edge
    CHECK_TRUE(near(view.centerY, 0.5));
}

TEST(View, SmallImageStaysCentred) {
    core::SizeD image{100, 100};
    core::SizeD viewport{500, 500};
    core::ViewState view;
    core::applyMode(view, ViewMode::Actual, image, viewport);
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
    view.tracking = false;
    view.zoom = 4;
    view.centerX = 0.25; // left part of the image
    view.centerY = 0.5;
    core::rotateView(view, ViewMode::Default, {1000, 1000}, {100, 100}, true);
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

TEST(View, SidePanelLeavesRoomForA3By2Image) {
    // 1800 wide, 1000 high: a 3:2 image fills 1500, leaving 300.
    CHECK_EQ(core::sidePanelWidth(1800, 1000, 1.5, 200), 300);
    // Never narrower than the minimum.
    CHECK_EQ(core::sidePanelWidth(1600, 1000, 1.5, 200), 200);
    // Never more than half the window, unless the minimum demands it.
    CHECK_EQ(core::sidePanelWidth(4000, 1000, 1.5, 200), 2000);
    CHECK_EQ(core::sidePanelWidth(300, 1000, 1.5, 200), 200);
    CHECK_EQ(core::sidePanelWidth(0, 0, 1.5, 200), 200);
}

TEST(View, OrientPixels) {
    // A 3x2 image:
    //   1 2 3
    //   4 5 6
    const uint32_t px[6] = {1, 2, 3, 4, 5, 6};
    uint32_t w = 0, h = 0;

    auto same = core::orientPixels(px, 3, 2, {false, 0}, &w, &h);
    CHECK_TRUE(w == 3 && h == 2 && same == std::vector<uint32_t>({1, 2, 3, 4, 5, 6}));

    // Clockwise: the left column becomes the top row, read bottom to top.
    auto cw = core::orientPixels(px, 3, 2, {false, 1}, &w, &h);
    CHECK_TRUE(w == 2 && h == 3 && cw == std::vector<uint32_t>({4, 1, 5, 2, 6, 3}));

    auto half = core::orientPixels(px, 3, 2, {false, 2}, &w, &h);
    CHECK_TRUE(half == std::vector<uint32_t>({6, 5, 4, 3, 2, 1}));

    auto ccw = core::orientPixels(px, 3, 2, {false, 3}, &w, &h);
    CHECK_TRUE(w == 2 && h == 3 && ccw == std::vector<uint32_t>({3, 6, 2, 5, 1, 4}));

    auto mirrored = core::orientPixels(px, 3, 2, {true, 0}, &w, &h);
    CHECK_TRUE(mirrored == std::vector<uint32_t>({3, 2, 1, 6, 5, 4}));

    // EXIF 5 (transpose): mirror, then three clockwise turns.
    auto transposed = core::orientPixels(px, 3, 2, core::decodeOrientation(5), &w, &h);
    CHECK_TRUE(w == 2 && h == 3 && transposed == std::vector<uint32_t>({1, 4, 2, 5, 3, 6}));
}
