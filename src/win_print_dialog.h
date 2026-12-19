// Viewr's print dialog, laid out like the Windows 11 print dialog: printer,
// paper size, quality, paper type, copies of each, a "Fit picture to frame"
// switch and "More settings" (the driver's own options) down the left; the
// page preview with page arrows and the layouts (full page, 4 x 6, 5 x 7,
// 8 x 10, 3.5 x 5, wallet, contact sheet) as picture cards on the right; Print
// and Cancel in the footer. It follows Viewr's light or dark theme.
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
