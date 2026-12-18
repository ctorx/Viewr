#include "win_chrome.h"

#include <algorithm>

namespace app {
namespace {

// Logical sizes at 96 dpi: the standard 32px caption plus four pixels of
// breathing room above and below, as in Markr.
constexpr int kCaptionPadding = 4;
constexpr int kCaptionContent = 32;
constexpr int kButtonWidth = 46;
constexpr int kButtonHeight = 32;
constexpr int kIconLeft = 14;
constexpr int kIconGap = 8;
constexpr int kMenuItemPadding = 10;
constexpr int kNameGap = 6; // between the app name and the first menu
constexpr int kTitleGap = 14;
constexpr int kButtonsRight = 4;

const wchar_t* const kAppName = L"Viewr";

void fillRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

COLORREF blend(COLORREF a, COLORREF b, int percentB) {
    int inverse = 100 - percentB;
    return RGB((GetRValue(a) * inverse + GetRValue(b) * percentB) / 100,
               (GetGValue(a) * inverse + GetGValue(b) * percentB) / 100,
               (GetBValue(a) * inverse + GetBValue(b) * percentB) / 100);
}

} // namespace

WindowChrome::~WindowChrome() {
    if (captionFont_) DeleteObject(captionFont_);
    if (menuFont_) DeleteObject(menuFont_);
    if (nameFont_) DeleteObject(nameFont_);
    if (appIcon_) DestroyIcon(appIcon_);
}

void WindowChrome::initialize(HWND frame, HMENU fileMenu, HMENU viewMenu, HMENU aboutMenu) {
    frame_ = frame;
    items_.clear();
    items_.push_back(MenuItem{L"&File", L'f', fileMenu, {}});
    items_.push_back(MenuItem{L"&View", L'v', viewMenu, {}});
    items_.push_back(MenuItem{L"&About", L'a', aboutMenu, {}});
    rebuildFonts();
    layoutMenuItems();
}

void WindowChrome::setTheme(const Theme& theme) {
    theme_ = theme;
    if (frame_) InvalidateRect(frame_, nullptr, FALSE);
}

void WindowChrome::setDpi(int dpi) {
    dpi_ = dpi > 0 ? dpi : 96;
    rebuildFonts();
    layoutMenuItems();
}

void WindowChrome::setTitle(const std::wstring& name, const std::wstring& position) {
    name_ = name;
    position_ = position;
    if (frame_) {
        RECT caption = {0, 0, 0, captionHeight()};
        GetClientRect(frame_, &caption);
        caption.bottom = captionHeight();
        InvalidateRect(frame_, &caption, FALSE);
    }
}

void WindowChrome::setHidden(bool hidden) { hidden_ = hidden; }

void WindowChrome::rebuildFonts() {
    if (captionFont_) DeleteObject(captionFont_);
    if (menuFont_) DeleteObject(menuFont_);
    NONCLIENTMETRICSW metrics = {sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0,
                               static_cast<UINT>(dpi_));
    captionFont_ = CreateFontIndirectW(&metrics.lfCaptionFont);
    menuFont_ = CreateFontIndirectW(&metrics.lfMenuFont);
    if (nameFont_) DeleteObject(nameFont_);
    LOGFONTW name = metrics.lfCaptionFont;
    name.lfWeight = FW_BOLD;
    nameFont_ = CreateFontIndirectW(&name);

    if (appIcon_) DestroyIcon(appIcon_);
    int iconSize = scale(16);
    appIcon_ = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1),
                                             IMAGE_ICON, iconSize, iconSize, 0));
}

int WindowChrome::captionHeight() const {
    return hidden_ ? 0 : scale(kCaptionContent + kCaptionPadding * 2);
}

int WindowChrome::resizeBorder() const {
    return GetSystemMetricsForDpi(SM_CYFRAME, static_cast<UINT>(dpi_)) +
           GetSystemMetricsForDpi(SM_CXPADDEDBORDER, static_cast<UINT>(dpi_));
}

bool WindowChrome::maximized() const {
    if (!frame_) return false;
    WINDOWPLACEMENT placement = {sizeof(placement)};
    return GetWindowPlacement(frame_, &placement) && placement.showCmd == SW_SHOWMAXIMIZED;
}

void WindowChrome::layoutMenuItems() {
    if (!frame_ || items_.empty()) return;
    HDC dc = GetDC(frame_);
    int x = scale(kIconLeft) + scale(16) + scale(kIconGap);
    int top = scale(kCaptionPadding);
    int bottom = top + scale(kCaptionContent);

    // The app name comes first, then the menus.
    HGDIOBJ previous = SelectObject(dc, nameFont_);
    SIZE nameSize = {};
    GetTextExtentPoint32W(dc, kAppName, static_cast<int>(wcslen(kAppName)), &nameSize);
    nameBounds_ = RECT{x, top, x + static_cast<int>(nameSize.cx), bottom};
    x = nameBounds_.right + scale(kNameGap);
    SelectObject(dc, menuFont_);
    for (MenuItem& item : items_) {
        std::wstring plain;
        for (wchar_t c : item.label) {
            if (c != L'&') plain.push_back(c);
        }
        SIZE size = {};
        GetTextExtentPoint32W(dc, plain.c_str(), static_cast<int>(plain.size()), &size);
        int width = static_cast<int>(size.cx) + scale(kMenuItemPadding) * 2;
        item.bounds = RECT{x, top, x + width, bottom};
        x += width;
    }
    SelectObject(dc, previous);
    ReleaseDC(frame_, dc);
}

RECT WindowChrome::buttonRect(int indexFromRight, const RECT& client) const {
    int width = scale(kButtonWidth);
    int height = scale(kButtonHeight);
    int top = (captionHeight() - height) / 2;
    int right = client.right - scale(kButtonsRight) - indexFromRight * width;
    return RECT{right - width, top, right, top + height};
}

LRESULT WindowChrome::hitTest(POINT point) const {
    if (hidden_) return HTNOWHERE;
    RECT client = {};
    GetClientRect(frame_, &client);

    const bool isMaximized = maximized();
    const int border = resizeBorder();
    if (!isMaximized && point.y < border) {
        if (point.x < border * 2) return HTTOPLEFT;
        if (point.x > client.right - border * 2) return HTTOPRIGHT;
        return HTTOP;
    }

    RECT close = buttonRect(0, client);
    RECT maximize = buttonRect(1, client);
    RECT minimize = buttonRect(2, client);
    if (PtInRect(&close, point)) return HTCLOSE;
    if (PtInRect(&maximize, point)) return HTMAXBUTTON;
    if (PtInRect(&minimize, point)) return HTMINBUTTON;

    if (point.y < captionHeight()) {
        for (const MenuItem& item : items_) {
            if (PtInRect(&item.bounds, point)) return HTCLIENT;
        }
        return HTCAPTION;
    }
    return HTNOWHERE;
}

void WindowChrome::setHot(LRESULT hit) {
    if (hot_ == hit) return;
    hot_ = hit;
    if (frame_) InvalidateRect(frame_, nullptr, FALSE);
}

void WindowChrome::setPressed(LRESULT hit) {
    if (pressed_ == hit) return;
    pressed_ = hit;
    if (frame_) InvalidateRect(frame_, nullptr, FALSE);
}

void WindowChrome::clearHot() {
    if (hot_ == HTNOWHERE && pressed_ == HTNOWHERE) return;
    hot_ = HTNOWHERE;
    pressed_ = HTNOWHERE;
    if (frame_) InvalidateRect(frame_, nullptr, FALSE);
}

void WindowChrome::drawGlyph(HDC dc, const RECT& button, LRESULT which, COLORREF color) const {
    int centreX = (button.left + button.right) / 2;
    int centreY = (button.top + button.bottom) / 2;
    int half = std::max(4, scale(5));
    int thickness = std::max(1, scale(1));

    HPEN pen = CreatePen(PS_SOLID, thickness, color);
    HGDIOBJ previousPen = SelectObject(dc, pen);
    HGDIOBJ previousBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));

    if (which == HTMINBUTTON) {
        MoveToEx(dc, centreX - half, centreY, nullptr);
        LineTo(dc, centreX + half + 1, centreY);
    } else if (which == HTMAXBUTTON) {
        if (maximized()) {
            int offset = std::max(2, scale(2));
            Rectangle(dc, centreX - half, centreY - half + offset, centreX + half - offset,
                      centreY + half);
            MoveToEx(dc, centreX - half + offset, centreY - half + offset, nullptr);
            LineTo(dc, centreX - half + offset, centreY - half);
            LineTo(dc, centreX + half, centreY - half);
            LineTo(dc, centreX + half, centreY + half - offset);
            LineTo(dc, centreX + half - offset, centreY + half - offset);
        } else {
            Rectangle(dc, centreX - half, centreY - half, centreX + half, centreY + half);
        }
    } else if (which == HTCLOSE) {
        MoveToEx(dc, centreX - half, centreY - half, nullptr);
        LineTo(dc, centreX + half + 1, centreY + half + 1);
        MoveToEx(dc, centreX + half, centreY - half, nullptr);
        LineTo(dc, centreX - half - 1, centreY + half + 1);
    }

    SelectObject(dc, previousBrush);
    SelectObject(dc, previousPen);
    DeleteObject(pen);
}

void WindowChrome::paint(HDC dc, const RECT& client) const {
    if (hidden_) return;
    const bool active = GetActiveWindow() == frame_;
    const COLORREF text = active ? theme_.captionText : theme_.captionTextInactive;

    RECT caption = {0, 0, client.right, captionHeight()};
    fillRect(dc, caption, active ? theme_.captionBackground : theme_.captionInactive);
    SetBkMode(dc, TRANSPARENT);

    if (appIcon_) {
        int iconSize = scale(16);
        DrawIconEx(dc, scale(kIconLeft), (captionHeight() - iconSize) / 2, appIcon_, iconSize,
                   iconSize, 0, nullptr, DI_NORMAL);
    }

    // The app name, always shown.
    HGDIOBJ previousFont = SelectObject(dc, nameFont_);
    SetTextColor(dc, text);
    RECT name = nameBounds_;
    DrawTextW(dc, kAppName, -1, &name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Menus.
    LRESULT uiState = SendMessageW(frame_, WM_QUERYUISTATE, 0, 0);
    UINT menuFlags = DT_CENTER | DT_VCENTER | DT_SINGLELINE;
    if (uiState & UISF_HIDEACCEL) menuFlags |= DT_HIDEPREFIX;
    SelectObject(dc, menuFont_);
    for (size_t i = 0; i < items_.size(); ++i) {
        RECT bounds = items_[i].bounds;
        if (static_cast<int>(i) == openItem_ || static_cast<int>(i) == hotItem_) {
            fillRect(dc, bounds, theme_.menuHot);
        }
        SetTextColor(dc, active ? theme_.menuText : theme_.captionTextInactive);
        DrawTextW(dc, items_[i].label.c_str(), -1, &bounds, menuFlags);
    }

    // Title: the file name, then its place in the folder, muted. Centred on
    // the whole window, not on the space between the menus and the buttons,
    // and nudged sideways only when it would run into either.
    int left = items_.empty() ? scale(kIconLeft) : items_.back().bounds.right + scale(kTitleGap);
    int right = buttonRect(2, client).left - scale(8);
    SelectObject(dc, captionFont_);
    if (right > left && !name_.empty()) {
        std::wstring position = position_.empty() ? L"" : L"   " + position_;
        SIZE nameSize = {}, positionSize = {};
        GetTextExtentPoint32W(dc, name_.c_str(), static_cast<int>(name_.size()), &nameSize);
        if (!position.empty()) {
            GetTextExtentPoint32W(dc, position.c_str(), static_cast<int>(position.size()), &positionSize);
        }
        const int total = static_cast<int>(nameSize.cx + positionSize.cx);
        int start = left;
        int nameRight = right - static_cast<int>(positionSize.cx); // when it does not fit
        if (total <= right - left) {
            start = std::clamp((static_cast<int>(client.right) - total) / 2, left, right - total);
            nameRight = start + static_cast<int>(nameSize.cx);
        }
        RECT nameRect = {start, 0, std::max(start, nameRight), captionHeight()};
        SetTextColor(dc, text);
        DrawTextW(dc, name_.c_str(), -1, &nameRect,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        if (!position.empty()) {
            RECT positionRect = {nameRect.right, 0, right, captionHeight()};
            SetTextColor(dc, blend(text, active ? theme_.captionBackground : theme_.captionInactive, 45));
            DrawTextW(dc, position.c_str(), -1, &positionRect,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }
    SelectObject(dc, previousFont);

    // A faint divider along the bottom, matching the info panel's.
    RECT divider = {0, captionHeight() - std::max(1, scale(1)), client.right, captionHeight()};
    fillRect(dc, divider, theme_.divider);

    // Window buttons.
    const LRESULT kButtons[3] = {HTCLOSE, HTMAXBUTTON, HTMINBUTTON};
    for (int i = 0; i < 3; ++i) {
        LRESULT which = kButtons[i];
        RECT bounds = buttonRect(i, client);
        COLORREF glyph = text;
        if (hot_ == which || pressed_ == which) {
            if (which == HTCLOSE) {
                COLORREF red = RGB(196, 43, 28);
                fillRect(dc, bounds, pressed_ == which ? blend(red, RGB(0, 0, 0), 20) : red);
                glyph = RGB(255, 255, 255);
            } else {
                fillRect(dc, bounds,
                         pressed_ == which ? theme_.captionButtonPressed : theme_.captionButtonHot);
                glyph = theme_.captionText;
            }
        }
        drawGlyph(dc, bounds, which, glyph);
    }
}

void WindowChrome::openMenu(size_t index) {
    if (index >= items_.size() || !items_[index].popup) return;
    openItem_ = static_cast<int>(index);
    InvalidateRect(frame_, nullptr, FALSE);
    UpdateWindow(frame_);

    RECT bounds = items_[index].bounds;
    POINT corner = {bounds.left, bounds.bottom};
    ClientToScreen(frame_, &corner);
    TPMPARAMS params = {sizeof(params)};
    params.rcExclude = bounds;
    MapWindowPoints(frame_, nullptr, reinterpret_cast<POINT*>(&params.rcExclude), 2);
    TrackPopupMenuEx(items_[index].popup, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_LEFTBUTTON,
                     corner.x, corner.y, frame_, &params);

    openItem_ = -1;
    InvalidateRect(frame_, nullptr, FALSE);
}

bool WindowChrome::updateMenuHover(POINT clientPoint) {
    int found = -1;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (!hidden_ && PtInRect(&items_[i].bounds, clientPoint)) found = static_cast<int>(i);
    }
    if (found == hotItem_) return false;
    hotItem_ = found;
    return true;
}

bool WindowChrome::openMenuAt(POINT clientPoint) {
    if (hidden_) return false;
    for (size_t i = 0; i < items_.size(); ++i) {
        if (PtInRect(&items_[i].bounds, clientPoint)) {
            openMenu(i);
            return true;
        }
    }
    return false;
}

bool WindowChrome::openMenuForMnemonic(wchar_t character) {
    if (hidden_) return false;
    wchar_t lower = static_cast<wchar_t>(towlower(character));
    for (size_t i = 0; i < items_.size(); ++i) {
        if (items_[i].mnemonic == lower) {
            openMenu(i);
            return true;
        }
    }
    return false;
}

bool WindowChrome::openFirstMenu() {
    if (hidden_ || items_.empty()) return false;
    openMenu(0);
    return true;
}

} // namespace app
