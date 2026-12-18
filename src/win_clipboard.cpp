#include "win_clipboard.h"

#include <algorithm>
#include <cstring>

namespace app {
namespace {

// Hands `memory` to the clipboard under `format`. The clipboard owns it on
// success; on failure it is freed here.
bool place(HWND owner, UINT format, HGLOBAL memory) {
    if (!memory) return false;
    if (!OpenClipboard(owner)) {
        GlobalFree(memory);
        return false;
    }
    EmptyClipboard();
    bool ok = SetClipboardData(format, memory) != nullptr;
    CloseClipboard();
    if (!ok) GlobalFree(memory);
    return ok;
}

} // namespace

bool copyText(HWND owner, const std::wstring& text) {
    size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    void* target = GlobalLock(memory);
    std::memcpy(target, text.c_str(), bytes);
    GlobalUnlock(memory);
    return place(owner, CF_UNICODETEXT, memory);
}

bool copyImage(HWND owner, const DecodedImage& image, size_t frame, core::Orientation orientation) {
    if (!image.ok() || frame >= image.frames.size()) return false;
    const std::vector<uint8_t>& source = image.frames[frame].pixels;

    uint32_t width = 0, height = 0;
    std::vector<uint32_t> pixels = core::orientPixels(
        reinterpret_cast<const uint32_t*>(source.data()), image.width, image.height, orientation,
        &width, &height);

    const size_t stride = static_cast<size_t>(width) * 4;
    const size_t total = sizeof(BITMAPV5HEADER) + stride * height;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, total);
    if (!memory) return false;
    auto* header = static_cast<BITMAPV5HEADER*>(GlobalLock(memory));
    std::memset(header, 0, sizeof(*header));
    header->bV5Size = sizeof(BITMAPV5HEADER);
    header->bV5Width = static_cast<LONG>(width);
    header->bV5Height = static_cast<LONG>(height); // bottom-up: what most apps expect
    header->bV5Planes = 1;
    header->bV5BitCount = 32;
    header->bV5Compression = BI_BITFIELDS;
    header->bV5SizeImage = static_cast<DWORD>(stride * height);
    header->bV5RedMask = 0x00FF0000;
    header->bV5GreenMask = 0x0000FF00;
    header->bV5BlueMask = 0x000000FF;
    header->bV5AlphaMask = 0xFF000000;
    header->bV5CSType = LCS_sRGB;
    header->bV5Intent = LCS_GM_IMAGES;

    // Rows go in bottom first, with the premultiplied colour undone.
    auto* out = reinterpret_cast<uint8_t*>(header + 1);
    for (uint32_t y = 0; y < height; ++y) {
        const auto* row = reinterpret_cast<const uint8_t*>(&pixels[static_cast<size_t>(height - 1 - y) * width]);
        uint8_t* dst = out + static_cast<size_t>(y) * stride;
        for (uint32_t x = 0; x < width; ++x, row += 4, dst += 4) {
            uint8_t a = row[3];
            if (a == 255 || a == 0) {
                std::memcpy(dst, row, 4);
            } else {
                for (int c = 0; c < 3; ++c) dst[c] = static_cast<uint8_t>(std::min(255, row[c] * 255 / a));
                dst[3] = a;
            }
        }
    }
    GlobalUnlock(memory);
    return place(owner, CF_DIBV5, memory);
}

} // namespace app
