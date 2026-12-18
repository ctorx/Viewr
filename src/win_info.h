// The image info panel: a scrollable list of file, camera and exposure
// details down the right side of the window.
#pragma once

#include "decode.h"
#include "win_theme.h"

#include <string>
#include <vector>
#include <windows.h>

namespace app {

struct InfoLine {
    std::wstring section;
    std::wstring label;
    std::wstring value;
};

// The panel's lines for `image`, shown with `quarterTurns` more clockwise
// turns than its stored orientation (the user's unsaved rotation).
std::vector<InfoLine> describeImage(const DecodedImage& image, int quarterTurns);

class InfoPanel {
public:
    InfoPanel() = default;
    ~InfoPanel();
    InfoPanel(const InfoPanel&) = delete;
    InfoPanel& operator=(const InfoPanel&) = delete;

    bool create(HWND parent, HINSTANCE instance);
    HWND hwnd() const { return hwnd_; }

    void setTheme(const Theme& theme);
    void setDpi(int dpi);
    void setLines(std::vector<InfoLine> lines);
    // The full path the "Copy path" button copies. Empty hides the button.
    void setPath(const std::wstring& path);

    // The panel's width in pixels at the current DPI.
    int width() const { return MulDiv(320, dpi_, 96); }

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    void rebuildFonts();
    // Lays out (and, with a DC to draw on, paints) the lines. Returns the
    // content height.
    int layout(HDC dc, const RECT& client, bool draw);
    void scrollBy(int delta);
    void setButtonHot(bool hot);

    HWND hwnd_ = nullptr;
    Theme theme_;
    int dpi_ = 96;
    HFONT font_ = nullptr;
    HFONT sectionFont_ = nullptr;
    std::vector<InfoLine> lines_;
    std::wstring path_;
    RECT copyButton_ = {}; // where layout() last put the button; empty when hidden
    bool copyHot_ = false;
    bool copied_ = false;  // shows "Copied" briefly after a click
    bool trackingLeave_ = false;
    int scroll_ = 0;
    int contentHeight_ = 0;
};

} // namespace app
