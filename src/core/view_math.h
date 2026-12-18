// The geometry of showing an image in a viewport: the view modes, zooming
// around a point, panning and quarter-turn rotation. Platform-free and tested.
//
// Coordinates: the "oriented" image is the image as it is displayed, after
// its EXIF orientation and the user's rotation are applied, measured in
// full-resolution pixels. The view keeps the point of the oriented image that
// sits at the centre of the viewport, as fractions of its width and height,
// so a resize or a swap to a higher-resolution decode keeps the picture still.
#pragma once

#include <cstdint>
#include <vector>

namespace core {

struct SizeD {
    double width = 0;
    double height = 0;
};

struct RectD {
    double left = 0;
    double top = 0;
    double right = 0;
    double bottom = 0;
    double width() const { return right - left; }
    double height() const { return bottom - top; }
};

// Zoom limits, as screen pixels per image pixel.
constexpr double kMaxZoom = 32.0;
// Each wheel notch or Ctrl+=/- multiplies or divides the zoom by this.
constexpr double kZoomStep = 1.25;

// How a newly shown image is sized.
enum class ViewMode {
    Default, // large images shrink to fit, small ones stay at actual size
    Actual,  // always actual size (one image pixel per screen pixel)
    Fit,     // always fit the window, growing small images as well
};

// The next mode in the toolbar button's cycle: Default, Actual, Fit, Default.
ViewMode nextViewMode(ViewMode mode);

// An EXIF orientation (1-8) split into its parts: an optional horizontal
// mirror applied first, then a clockwise rotation in quarter turns.
struct Orientation {
    bool mirror = false;
    int quarterTurns = 0; // 0-3, clockwise
};

Orientation decodeOrientation(int exifOrientation); // unknown values act as 1
int encodeOrientation(const Orientation& orientation);

// The EXIF orientation that results from turning an image already shown with
// `exifOrientation` by `quarterTurnsClockwise` more (negative turns go
// counter-clockwise).
int rotateOrientation(int exifOrientation, int quarterTurnsClockwise);

// The size of `image` after `quarterTurns` clockwise quarter turns.
SizeD rotatedSize(SizeD image, int quarterTurns);

// The zoom at which `image` exactly fits `viewport`, larger than 1 for small
// images. 1 when either size is empty.
double fitRatio(SizeD image, SizeD viewport);

// The fit zoom capped at 1, so small images stay at actual size.
double fitZoom(SizeD image, SizeD viewport);

// The zoom `mode` gives `image` in `viewport`.
double modeZoom(ViewMode mode, SizeD image, SizeD viewport);

struct ViewState {
    bool tracking = true;  // follows the view mode: resizes re-apply it
    double zoom = 1.0;     // screen pixels per image pixel
    double centerX = 0.5;  // the image point at the viewport centre, 0-1
    double centerY = 0.5;
};

// Sizes the image by `mode`, centred, and makes the view track the mode.
void applyMode(ViewState& view, ViewMode mode, SizeD image, SizeD viewport);

// Recomputes the view after the viewport or image size changed: re-applies
// the mode while tracking, otherwise keeps the zoom and centre and clamps.
void relayout(ViewState& view, ViewMode mode, SizeD image, SizeD viewport);

// The lowest zoom the wheel reaches: the whole image visible, or actual size
// for images smaller than the viewport.
double minZoom(SizeD image, SizeD viewport);

// Zooms to `zoom` keeping the image point under (pointX, pointY) in place.
// Zooming out stops at minZoom. Landing on the mode's own zoom resumes
// tracking the mode.
void zoomAt(ViewState& view, ViewMode mode, SizeD image, SizeD viewport, double zoom,
            double pointX, double pointY);

// The next zoom level in or out from `zoom`, landing exactly on 1 (actual
// size) and on `ratio` (the exact fit) when a step crosses either.
double stepZoom(double zoom, bool zoomIn, double ratio);

// Moves the image by (dx, dy) screen pixels.
void pan(ViewState& view, SizeD image, SizeD viewport, double dx, double dy);

// Keeps the image covering the viewport where it is larger than it, and
// centred on an axis where it is smaller.
void clampCenter(ViewState& view, SizeD image, SizeD viewport);

// Adjusts the centre for a quarter turn of the image (clockwise when
// `clockwise`), so the same part of the picture stays in the middle.
// `imageBefore` is the oriented size before the turn.
void rotateView(ViewState& view, ViewMode mode, SizeD imageBefore, SizeD viewport, bool clockwise);

// Where the oriented image lands on screen.
RectD imageRect(const ViewState& view, SizeD image, SizeD viewport);

// True when the image is larger than the viewport on either axis.
bool canPan(const ViewState& view, SizeD image, SizeD viewport);

// The width of a side panel that leaves an area exactly `aspect` (width over
// height) wide for the image beside it, so an image of that shape fills the
// area in Fit and Default modes. `windowWidth` and `height` are the space the
// image and panel share. Clamped to [minWidth, windowWidth / 2], and never
// below minWidth even when that is more than half.
int sidePanelWidth(int windowWidth, int height, double aspect, int minWidth);

// Mirrors and turns 32-bit pixels (rows of `width` pixels, no padding) by
// `orientation`, producing the image as displayed. Sets the new size.
std::vector<uint32_t> orientPixels(const uint32_t* pixels, uint32_t width, uint32_t height,
                                   Orientation orientation, uint32_t* outWidth,
                                   uint32_t* outHeight);

} // namespace core
