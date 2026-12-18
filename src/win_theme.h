// Colour palette (Markr's window chrome set, see PLAN.md) and the OS
// dark/light-mode integration.
#pragma once

#include <windows.h>

namespace app {

struct Theme {
    bool dark = false;

    // The image backdrop. Matches the caption so the frame all but vanishes.
    COLORREF canvas = RGB(252, 252, 252);

    COLORREF captionBackground = RGB(252, 252, 252);
    COLORREF captionInactive = RGB(246, 246, 246);
    COLORREF captionText = RGB(26, 26, 26);
    COLORREF captionTextInactive = RGB(130, 130, 130);
    COLORREF captionButtonHot = RGB(232, 232, 232);
    COLORREF captionButtonPressed = RGB(216, 216, 216);
    COLORREF menuText = RGB(26, 26, 26);
    COLORREF menuHot = RGB(230, 230, 230);

    // Floating toolbar and info panel.
    COLORREF barBackground = RGB(243, 243, 243);
    COLORREF barBorder = RGB(205, 205, 205);
    COLORREF buttonHot = RGB(230, 230, 230);
    COLORREF buttonPressed = RGB(216, 216, 216);
    COLORREF text = RGB(31, 35, 40);
    COLORREF muted = RGB(110, 110, 110);
    COLORREF accent = RGB(0, 106, 177);
    COLORREF error = RGB(196, 43, 28);

    // The faint line under the caption and beside the info panel: the
    // border colour faded most of the way into the canvas.
    COLORREF divider = RGB(234, 234, 234);
};

Theme makeTheme(bool dark);

bool systemUsesDarkMode();

// Opts the process into dark popup menus where the OS supports it.
void enableDarkModeSupport();

void applyWindowTheme(HWND hwnd, bool dark);

} // namespace app
