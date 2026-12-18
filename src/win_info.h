// The image info panel down the right side of the window. From the top: the
// file name with a copy-path button, a summary line or two, the folder as a
// link that shows the file in File Explorer, a brightness histogram, and the
// camera, exposure and details sections. Photos with GPS data end with an
// "Open in Maps" link.
#pragma once

#include "core/histogram.h"
#include "decode.h"
#include "win_theme.h"

#include <string>
#include <vector>
#include <windows.h>

namespace app {

struct InfoRow {
    std::wstring section;
    std::wstring label;
    std::wstring value;
};

// Everything the panel shows for one file.
struct InfoContent {
    std::wstring path;
    std::wstring name;
    std::wstring folder;
    std::wstring summary; // "5202 × 3464 · 18.0 MP · 22.6 MB"
    std::wstring detail;   // "CR2 (RAW), embedded preview"
    std::wstring modified; // "12/17/2026 11:27 PM"
    bool hasHistogram = false;
    core::Histogram histogram = {};
    std::vector<InfoRow> rows; // camera, exposure and details
    bool hasGps = false;
    double latitude = 0;
    double longitude = 0;
    std::wstring altitude;
};

// The panel's content for `image`, shown with `quarterTurns` more clockwise
// turns than its stored orientation (the user's unsaved rotation).
InfoContent describeImage(const DecodedImage& image, int quarterTurns);

// The little that is known about a file that has not decoded yet.
InfoContent describePath(const std::wstring& path);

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
    void setContent(InfoContent content);

    // The narrowest the panel gets, in pixels at the current DPI.
    int minWidth() const { return MulDiv(380, dpi_, 96); }

private:
    enum class Target { None, CopyPath, Folder, Maps };

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    void rebuildFonts();
    // Lays out (and, with `draw`, paints) the content. Records where the
    // clickable targets landed. Returns the content height.
    int layout(HDC dc, const RECT& client, bool draw);
    void drawHistogram(HDC dc, const RECT& box) const;
    Target targetAt(POINT point) const;
    void setHot(Target target);
    void activate(Target target);
    void scrollBy(int delta);

    HWND hwnd_ = nullptr;
    Theme theme_;
    int dpi_ = 96;
    HFONT font_ = nullptr;
    HFONT linkFont_ = nullptr;    // the body font, underlined, for hovered links
    HFONT nameFont_ = nullptr;    // the file name
    HFONT sectionFont_ = nullptr; // small capitals for section titles
    HFONT iconFont_ = nullptr;    // Codicon glyphs
    InfoContent content_;
    bool hasContent_ = false;
    RECT copyRect_ = {};
    RECT folderRect_ = {};
    RECT mapsRect_ = {};
    Target hot_ = Target::None;
    bool copied_ = false; // shows a check mark briefly after copying
    bool trackingLeave_ = false;
    int scroll_ = 0;
    int contentHeight_ = 0;
};

} // namespace app
