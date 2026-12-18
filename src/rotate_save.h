// Saving a rotation back to the image file. JPEG and TIFF files get a new
// EXIF orientation tag, which is lossless and leaves the pixels untouched.
// PNG and BMP files are re-encoded rotated, which is also lossless. Other
// formats rotate in the view only.
#pragma once

#include <string>

namespace app {

// True when Viewr can write a rotation into this file's format.
bool canSaveRotation(const std::wstring& path);

// Turns the image in `path` by `quarterTurnsClockwise`. The file is written
// to a temporary file first and swapped in, so a failure never leaves a
// half-written image. Blocking; needs COM on the calling thread for PNG/BMP.
bool saveRotation(const std::wstring& path, int quarterTurnsClockwise, std::wstring* error);

} // namespace app
