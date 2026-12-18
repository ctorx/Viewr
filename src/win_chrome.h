// The custom caption: app icon, "Viewr" in bold, the File, View and About menus,
// the file name with its place in the folder, and the window buttons, all on
// one row.
//
// Windows owns the metrics of a standard title bar, so the only way to match
// it to the canvas colour and fit the menus into it is to draw it ourselves:
// WM_NCCALCSIZE hands the caption strip to the client area, and this class
// paints and hit-tests it (the same approach as Markr).
#pragma once

#include "win_theme.h"

#include <string>
#include <vector>
#include <windows.h>

namespace app {

class WindowChrome {
public:
    WindowChrome() = default;
    ~WindowChrome();
    WindowChrome(const WindowChrome&) = delete;
    WindowChrome& operator=(const WindowChrome&) = delete;

    void initialize(HWND frame, HMENU fileMenu, HMENU viewMenu, HMENU aboutMenu);
    void setTheme(const Theme& theme);
    void setDpi(int dpi);
    // `name` is the file name; `position` is e.g. "12 / 48" and drawn muted.
    void setTitle(const std::wstring& name, const std::wstring& position);
    // Hides the caption entirely, for full screen.
    void setHidden(bool hidden);

    int captionHeight() const;
    int resizeBorder() const;

    // Window-relative hit testing. Returns HTNOWHERE when the point is not
    // ours, and HTCLIENT over the menus so clicks reach the window.
    LRESULT hitTest(POINT point) const;
    void paint(HDC dc, const RECT& client) const;

    void setHot(LRESULT hit);
    void setPressed(LRESULT hit);
    void clearHot();
    LRESULT pressed() const { return pressed_; }

    // Menus. Each returns true when it handled the input.
    bool updateMenuHover(POINT clientPoint);
    bool openMenuAt(POINT clientPoint);
    bool openMenuForMnemonic(wchar_t character);
    bool openFirstMenu();

private:
    struct MenuItem {
        std::wstring label; // with & mnemonic marker
        wchar_t mnemonic;
        HMENU popup;
        RECT bounds;
    };

    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    void rebuildFonts();
    void layoutMenuItems();
    RECT buttonRect(int indexFromRight, const RECT& client) const;
    bool maximized() const;
    void drawGlyph(HDC dc, const RECT& button, LRESULT which, COLORREF color) const;
    void openMenu(size_t index);

    HWND frame_ = nullptr;
    Theme theme_;
    int dpi_ = 96;
    bool hidden_ = false;
    HFONT captionFont_ = nullptr;
    HFONT menuFont_ = nullptr;
    HFONT nameFont_ = nullptr; // bold, for the app name
    RECT nameBounds_ = {};
    HICON appIcon_ = nullptr;
    std::wstring name_;
    std::wstring position_;
    std::vector<MenuItem> items_;
    int hotItem_ = -1;
    int openItem_ = -1;
    LRESULT hot_ = HTNOWHERE;
    LRESULT pressed_ = HTNOWHERE;
};

} // namespace app
