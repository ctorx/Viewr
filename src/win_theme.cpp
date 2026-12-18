#include "win_theme.h"

#include <dwmapi.h>
#include <uxtheme.h>

namespace app {
namespace {

// Undocumented but widely used uxtheme entry points for dark menus.
enum PreferredAppMode { AppModeDefault = 0, AppModeAllowDark = 1, AppModeForceDark = 2 };
using SetPreferredAppModeFn = PreferredAppMode(WINAPI*)(PreferredAppMode);
using FlushMenuThemesFn = void(WINAPI*)();

} // namespace

namespace {

// How far the divider fades from the border colour toward the canvas.
constexpr int kDividerFade = 75;

COLORREF blend(COLORREF a, COLORREF b, int percentB) {
    int inverse = 100 - percentB;
    return RGB((GetRValue(a) * inverse + GetRValue(b) * percentB) / 100,
               (GetGValue(a) * inverse + GetGValue(b) * percentB) / 100,
               (GetBValue(a) * inverse + GetBValue(b) * percentB) / 100);
}

} // namespace

Theme makeTheme(bool dark) {
    Theme t;
    t.dark = dark;
    if (!dark) {
        // The defaults are the light palette.
        t.divider = blend(t.barBorder, t.canvas, kDividerFade);
        return t;
    }

    t.canvas = RGB(26, 26, 26);
    t.captionBackground = RGB(26, 26, 26);
    t.captionInactive = RGB(32, 32, 32);
    t.captionText = RGB(240, 246, 252);
    t.captionTextInactive = RGB(140, 148, 158);
    t.captionButtonHot = RGB(58, 58, 58);
    t.captionButtonPressed = RGB(72, 72, 72);
    t.menuText = RGB(230, 237, 243);
    t.menuHot = RGB(60, 60, 60);
    t.barBackground = RGB(32, 32, 32);
    t.barBorder = RGB(58, 58, 58);
    t.buttonHot = RGB(60, 60, 60);
    t.buttonPressed = RGB(74, 74, 74);
    t.text = RGB(230, 237, 243);
    t.muted = RGB(157, 157, 157);
    t.accent = RGB(55, 148, 255);
    t.error = RGB(255, 123, 114);
    t.divider = blend(t.barBorder, t.canvas, kDividerFade);
    return t;
}

bool systemUsesDarkMode() {
    // Build-time override for checking one palette on a machine set to the
    // other. Never defined in shipping builds.
#if defined(VIEWR_FORCE_LIGHT)
    return false;
#elif defined(VIEWR_FORCE_DARK)
    return true;
#else
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER,
                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return false;
    }
    DWORD value = 1;
    DWORD size = sizeof(value);
    DWORD type = 0;
    bool dark = false;
    if (RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                         reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS &&
        type == REG_DWORD) {
        dark = (value == 0);
    }
    RegCloseKey(key);
    return dark;
#endif
}

void enableDarkModeSupport() {
    HMODULE uxtheme = LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!uxtheme) return;

    auto setPreferredAppMode = reinterpret_cast<SetPreferredAppModeFn>(
        GetProcAddress(uxtheme, MAKEINTRESOURCEA(135)));
    if (setPreferredAppMode) setPreferredAppMode(AppModeAllowDark);

    auto flushMenuThemes =
        reinterpret_cast<FlushMenuThemesFn>(GetProcAddress(uxtheme, MAKEINTRESOURCEA(136)));
    if (flushMenuThemes) flushMenuThemes();
}

void applyWindowTheme(HWND hwnd, bool dark) {
    BOOL value = dark ? TRUE : FALSE;
    // 20 is DWMWA_USE_IMMERSIVE_DARK_MODE on current Windows 10/11 builds; 19 was
    // used by earlier 1809-era builds.
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &value, sizeof(value)))) {
        DwmSetWindowAttribute(hwnd, 19, &value, sizeof(value));
    }
    SetWindowTheme(hwnd, dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
}

} // namespace app
