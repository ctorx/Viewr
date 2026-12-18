#include "win_info.h"

#include "core/view_math.h"

#include "win_clipboard.h"

#include <algorithm>
#include <shlwapi.h>
#include <windowsx.h>

namespace app {
namespace {

const wchar_t* const kClassName = L"ViewrInfoPanel";

// Layout in logical pixels.
constexpr int kPadding = 16;
constexpr int kLabelWidth = 92;
constexpr int kColumnGap = 10;
constexpr int kRowGap = 6;
constexpr int kSectionGap = 18;
constexpr int kButtonPadX = 8;
constexpr int kButtonPadY = 3;

constexpr UINT_PTR kTimerCopied = 1;
constexpr UINT kCopiedMs = 1500;

std::wstring widen(const std::string& text) {
    if (text.empty()) return std::wstring();
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &out[0], length);
    return out;
}

std::wstring formatFileTime(const FILETIME& time) {
    FILETIME local = {};
    SYSTEMTIME st = {};
    if ((time.dwLowDateTime == 0 && time.dwHighDateTime == 0) ||
        !FileTimeToLocalFileTime(&time, &local) || !FileTimeToSystemTime(&local, &st)) {
        return std::wstring();
    }
    wchar_t date[64] = {0};
    wchar_t clock[64] = {0};
    GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_SHORTDATE, &st, nullptr, date, 64, nullptr);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &st, nullptr, clock, 64);
    return std::wstring(date) + L"  " + clock;
}

void fillRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

} // namespace

std::vector<InfoLine> describeImage(const DecodedImage& image, int quarterTurns) {
    std::vector<InfoLine> lines;
    auto add = [&lines](const wchar_t* section, const wchar_t* label, const std::wstring& value) {
        if (!value.empty()) lines.push_back(InfoLine{section, label, value});
    };

    add(L"File", L"Name", core::fileNameOf(image.path));
    add(L"File", L"Folder", core::folderOf(image.path));
    if (image.fileSize) {
        wchar_t size[64] = {0};
        StrFormatByteSizeW(static_cast<LONGLONG>(image.fileSize), size, 64);
        add(L"File", L"Size", size);
    }
    if (image.pixelWidth && image.pixelHeight) {
        int turns = core::decodeOrientation(core::rotateOrientation(image.orientation, quarterTurns))
                        .quarterTurns;
        uint32_t w = image.pixelWidth, h = image.pixelHeight;
        if (turns % 2) std::swap(w, h);
        wchar_t text[96];
        swprintf_s(text, L"%u \x00D7 %u  (%.1f MP)", w, h, static_cast<double>(w) * h / 1e6);
        add(L"File", L"Dimensions", text);
    }
    std::wstring format = image.format;
    if (image.rawPreview) format += L", embedded preview";
    if (image.animated()) format += L", " + std::to_wstring(image.frames.size()) + L" frames";
    add(L"File", L"Format", format);
    add(L"File", L"Modified", formatFileTime(image.modified));

    for (const core::InfoRow& row : core::formatExif(image.exif)) {
        lines.push_back(InfoLine{widen(row.section), widen(row.label), widen(row.value)});
    }
    return lines;
}

InfoPanel::~InfoPanel() {
    if (font_) DeleteObject(font_);
    if (sectionFont_) DeleteObject(sectionFont_);
}

bool InfoPanel::create(HWND parent, HINSTANCE instance) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &InfoPanel::windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);
    hwnd_ = CreateWindowExW(0, kClassName, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0, 10, 10, parent,
                            nullptr, instance, this);
    rebuildFonts();
    return hwnd_ != nullptr;
}

void InfoPanel::rebuildFonts() {
    if (font_) DeleteObject(font_);
    if (sectionFont_) DeleteObject(sectionFont_);
    NONCLIENTMETRICSW metrics = {sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0,
                               static_cast<UINT>(dpi_));
    // A notch above the system message font (9pt becomes 10.5pt), which
    // reads small next to a photo.
    LOGFONTW body = metrics.lfMessageFont;
    body.lfHeight = MulDiv(body.lfHeight, 7, 6);
    font_ = CreateFontIndirectW(&body);
    LOGFONTW section = body;
    section.lfWeight = FW_SEMIBOLD;
    sectionFont_ = CreateFontIndirectW(&section);
}

void InfoPanel::setTheme(const Theme& theme) {
    theme_ = theme;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void InfoPanel::setDpi(int dpi) {
    dpi_ = dpi > 0 ? dpi : 96;
    rebuildFonts();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void InfoPanel::setPath(const std::wstring& path) {
    if (path_ != path) copied_ = false;
    path_ = path;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void InfoPanel::setButtonHot(bool hot) {
    if (copyHot_ == hot) return;
    copyHot_ = hot;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void InfoPanel::setLines(std::vector<InfoLine> lines) {
    lines_ = std::move(lines);
    scroll_ = 0;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

int InfoPanel::layout(HDC dc, const RECT& client, bool draw) {
    const int left = scale(kPadding);
    const int right = client.right - scale(kPadding);
    const int valueLeft = left + scale(kLabelWidth) + scale(kColumnGap);
    const UINT flags = DT_LEFT | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX;
    SetBkMode(dc, TRANSPARENT);

    int y = scale(kPadding) - scroll_;
    std::wstring section;
    copyButton_ = RECT{};
    if (lines_.empty()) {
        SelectObject(dc, font_);
        SetTextColor(dc, theme_.muted);
        RECT r = {left, y, right, y + scale(40)};
        if (draw) DrawTextW(dc, L"No image", -1, &r, flags);
        return scale(kPadding) * 2;
    }
    for (const InfoLine& line : lines_) {
        if (line.section != section) {
            if (!section.empty()) y += scale(kSectionGap) - scale(kRowGap);
            section = line.section;
            SelectObject(dc, sectionFont_);
            RECT r = {left, y, right, y};
            DrawTextW(dc, section.c_str(), -1, &r, flags | DT_CALCRECT);
            if (draw) {
                SetTextColor(dc, theme_.text);
                DrawTextW(dc, section.c_str(), -1, &r, flags);
            }
            // The one action in the panel: copying the file's full path,
            // on the right of the first heading.
            if (copyButton_.right == 0 && !path_.empty()) {
                SelectObject(dc, font_);
                const wchar_t* text = copied_ ? L"Copied" : L"Copy path";
                RECT measure = {0, 0, 0, 0};
                DrawTextW(dc, text, -1, &measure, DT_SINGLELINE | DT_CALCRECT | DT_NOPREFIX);
                int width = measure.right + scale(kButtonPadX) * 2;
                int height = measure.bottom + scale(kButtonPadY) * 2;
                int top = (r.top + r.bottom) / 2 - height / 2;
                copyButton_ = RECT{right - width, top, right, top + height};
                if (draw) {
                    if (copyHot_) fillRect(dc, copyButton_, theme_.buttonHot);
                    SetTextColor(dc, theme_.accent);
                    RECT label = copyButton_;
                    DrawTextW(dc, text, -1, &label, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
                }
            }
            y = r.bottom + scale(kRowGap);
        }
        SelectObject(dc, font_);
        RECT label = {left, y, valueLeft - scale(kColumnGap), y};
        DrawTextW(dc, line.label.c_str(), -1, &label, flags | DT_CALCRECT);
        RECT value = {valueLeft, y, std::max(right, valueLeft + 1), y};
        DrawTextW(dc, line.value.c_str(), -1, &value, flags | DT_CALCRECT);
        value.right = std::max(right, valueLeft + 1);
        if (draw) {
            SetTextColor(dc, theme_.muted);
            DrawTextW(dc, line.label.c_str(), -1, &label, flags);
            SetTextColor(dc, theme_.text);
            DrawTextW(dc, line.value.c_str(), -1, &value, flags);
        }
        y = std::max(label.bottom, value.bottom) + scale(kRowGap);
    }
    return y + scroll_ + scale(kPadding);
}

void InfoPanel::scrollBy(int delta) {
    RECT client = {};
    GetClientRect(hwnd_, &client);
    int limit = std::max(0, contentHeight_ - static_cast<int>(client.bottom));
    int next = std::clamp(scroll_ + delta, 0, limit);
    if (next == scroll_) return;
    scroll_ = next;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK InfoPanel::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    InfoPanel* self = reinterpret_cast<InfoPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<InfoPanel*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handleMessage(message, wParam, lParam)
                : DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT InfoPanel::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ERASEBKGND:
            return 1;

        case WM_DROPFILES:
            // Files dropped on the image or the panel open like any other drop.
            return SendMessageW(GetParent(hwnd_), message, wParam, lParam);

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC target = BeginPaint(hwnd_, &ps);
            RECT client = {};
            GetClientRect(hwnd_, &client);
            // Paint off-screen, then copy, so scrolling never flickers.
            HDC dc = CreateCompatibleDC(target);
            HBITMAP bitmap = CreateCompatibleBitmap(target, std::max<LONG>(client.right, 1),
                                                    std::max<LONG>(client.bottom, 1));
            HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
            HGDIOBJ oldFont = SelectObject(dc, font_);
            fillRect(dc, client, theme_.barBackground);
            // Borders on the left and along the top, where the panel meets
            // the caption.
            const int line = std::max(1, scale(1));
            RECT edge = {0, 0, line, client.bottom};
            fillRect(dc, edge, theme_.barBorder);
            RECT top = {0, 0, client.right, line};
            fillRect(dc, top, theme_.barBorder);
            contentHeight_ = layout(dc, client, true);
            BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, oldFont);
            SelectObject(dc, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_SIZE:
            scrollBy(0);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_MOUSEMOVE: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            setButtonHot(PtInRect(&copyButton_, p) != FALSE);
            if (!trackingLeave_) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd_, 0};
                trackingLeave_ = TrackMouseEvent(&track) != FALSE;
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingLeave_ = false;
            setButtonHot(false);
            return 0;

        case WM_SETCURSOR: {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd_, &p);
            if (LOWORD(lParam) == HTCLIENT && PtInRect(&copyButton_, p)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        }

        case WM_LBUTTONUP: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (PtInRect(&copyButton_, p) && copyText(hwnd_, path_)) {
                copied_ = true;
                SetTimer(hwnd_, kTimerCopied, kCopiedMs, nullptr);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_TIMER:
            if (wParam == kTimerCopied) {
                KillTimer(hwnd_, kTimerCopied);
                copied_ = false;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            break;

        case WM_MOUSEWHEEL: {
            int lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            int step = scale(20) * std::max(1, lines);
            scrollBy(-GET_WHEEL_DELTA_WPARAM(wParam) * step / WHEEL_DELTA);
            return 0;
        }

        default:
            break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

} // namespace app
