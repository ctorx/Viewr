// Putting text and images on the Windows clipboard.
#pragma once

#include "core/view_math.h"
#include "decode.h"

#include <string>
#include <windows.h>

namespace app {

bool copyText(HWND owner, const std::wstring& text);

// Copies one frame of `image`, turned and mirrored by `orientation` so the
// copy matches what is on screen. Placed as CF_DIBV5 with straight alpha;
// Windows offers it as CF_DIB and CF_BITMAP to apps that want those.
bool copyImage(HWND owner, const DecodedImage& image, size_t frame, core::Orientation orientation);

} // namespace app
