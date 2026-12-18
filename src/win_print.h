// Printing through Windows' Print Pictures dialog: the one Windows Photo
// Viewer and File Explorer's "Print" use, with its printer, paper size,
// quality, layout (full page, 4x6, 5x7, wallet, contact sheet...), copies and
// "fit picture to frame" options.
#pragma once

#include "core/view_math.h"
#include "decode.h"

#include <string>
#include <windows.h>

namespace app {

// True when the Print Pictures dialog can read files with this extension
// directly, without Viewr converting them first.
bool printsDirectly(const std::wstring& path);

// Writes one frame of `image`, turned by `orientation`, to a temporary JPEG
// (or PNG when it has transparency) that the dialog can read. Returns the
// file's path, or an empty string and sets `error`.
std::wstring exportForPrinting(const DecodedImage& image, size_t frame,
                               core::Orientation orientation, std::wstring* error);

// Deletes temporary print files left from earlier runs.
void cleanUpPrintFiles();

// Opens the Print Pictures dialog for the image file at `path`.
bool showPrintPictures(const std::wstring& path, std::wstring* error);

} // namespace app
