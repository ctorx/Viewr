// Viewr's print dialog, modelled on Windows' Print Pictures dialog (the one
// Windows Photo Viewer used): printer, paper size, quality and paper type at
// the top; a page preview with page arrows; the layouts (full page, 4 x 6,
// 5 x 7, 8 x 10, 3.5 x 5, wallet, contact sheet) down the right; copies of
// each, "Fit picture to frame", the driver's Options, and Print and Cancel at
// the bottom. It follows Viewr's light or dark theme.
#pragma once

#include "core/view_math.h"
#include "decode.h"
#include "win_theme.h"

#include <windows.h>

namespace app {

// Shows the dialog over `owner` and returns once it closes, after printing
// or not. `orientation` turns the picture the way it is shown on screen.
void showPrintDialog(HWND owner, const DecodedImage& image, size_t frame,
                     core::Orientation orientation, const Theme& theme, int dpi);

} // namespace app
