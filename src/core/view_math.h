// The geometry of showing an image in a viewport: fitting, zooming around a
// point, panning and quarter-turn rotation. Platform-free and tested.
//
// Coordinates: the "oriented" image is the image as it is displayed, after
// its EXIF orientation and the user's rotation are applied, measured in
// full-resolution pixels. The view keeps the point of the oriented image that
// sits at the centre of the viewport, as fractions of its width and height,
// so a resize or a swap to a higher-resolution decode keeps the picture still.
#pragma once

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

// The zoom that fits `image` inside `viewport`, never above 1 so small images
// stay at actual size. 1 when either size is empty.
double fitZoom(SizeD image, SizeD viewport);

struct ViewState {
    bool fit = true;     // track the viewport: refit on every resize
    double zoom = 1.0;   // screen pixels per image pixel
    double centerX = 0.5; // the image point at the viewport centre, 0-1
    double centerY = 0.5;
};

// Puts the view in fit mode and centres the image.
void applyFit(ViewState& view, SizeD image, SizeD viewport);

// Recomputes the view after the viewport or image size changed: refits in
// fit mode, otherwise keeps the zoom and centre and clamps the centre.
void relayout(ViewState& view, SizeD image, SizeD viewport);

// The lowest zoom allowed: the fit zoom, or 1 for images smaller than the
// viewport.
double minZoom(SizeD image, SizeD viewport);

// Zooms to `zoom` keeping the image point under (pointX, pointY) in place.
// Zooming out to or past the fit zoom returns to fit mode.
void zoomAt(ViewState& view, SizeD image, SizeD viewport, double zoom, double pointX,
            double pointY);

// The next zoom level in or out from `zoom`, landing exactly on 1 (actual
// size) and on `fit` when a step crosses either.
double stepZoom(double zoom, bool zoomIn, double fit);

// Shows the image at actual size (zoom 1), centred.
void actualSize(ViewState& view, SizeD image, SizeD viewport);

// Moves the image by (dx, dy) screen pixels.
void pan(ViewState& view, SizeD image, SizeD viewport, double dx, double dy);

// Keeps the image covering the viewport where it is larger than it, and
// centred on an axis where it is smaller.
void clampCenter(ViewState& view, SizeD image, SizeD viewport);

// Adjusts the centre for a quarter turn of the image (clockwise when
// `clockwise`), so the same part of the picture stays in the middle. `image`
// is the oriented size before the turn.
void rotateView(ViewState& view, SizeD imageBefore, SizeD viewport, bool clockwise);

// Where the oriented image lands on screen.
RectD imageRect(const ViewState& view, SizeD image, SizeD viewport);

// True when the image is larger than the viewport on either axis.
bool canPan(const ViewState& view, SizeD image, SizeD viewport);

} // namespace core
