#include "win_info.h"

#include "core/view_math.h"
#include "win_clipboard.h"

#include <algorithm>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <windowsx.h>

namespace app {
namespace {

const wchar_t* const kClassName = L"ViewrInfoPanel";

// Layout in logical pixels.
constexpr int kPadding = 20;      // bottom
constexpr int kPaddingLeft = 80;  // room between the divider and the text
constexpr int kPaddingRight = 48;
constexpr int kPaddingTop = 40;   // room below the caption's divider
constexpr int kCopySize = 32;
constexpr int kHistogramHeight = 72;
constexpr int kLabelWidth = 134;
constexpr int kColumnGap = 14;
constexpr int kRowGap = 10;
constexpr int kLineGap = 4;       // between the summary lines under the name
constexpr int kSectionGap = 26;
constexpr int kTitleGap = 10;     // between a section title and its first row

constexpr UINT_PTR kTimerCopied = 1;
constexpr UINT kCopiedMs = 1500;

// Codicon glyphs (resource 2, registered with GDI in create()).
constexpr wchar_t kGlyphCopy = 0xEBCC;
constexpr wchar_t kGlyphCheck = 0xEAB2;

const wchar_t* const kDot = L"  \x00B7  ";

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
    return std::wstring(date) + L" " + clock;
}

std::wstring join(std::initializer_list<std::wstring> parts) {
    std::wstring out;
    for (const std::wstring& part : parts) {
        if (part.empty()) continue;
        if (!out.empty()) out += kDot;
        out += part;
    }
    return out;
}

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

// Registers the embedded Codicon font with GDI for this process, once.
void loadIconFont() {
    static bool loaded = false;
    if (loaded) return;
    loaded = true;
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(2), RT_RCDATA);
    HGLOBAL handle = resource ? LoadResource(module, resource) : nullptr;
    void* data = handle ? LockResource(handle) : nullptr;
    DWORD size = resource ? SizeofResource(module, resource) : 0;
    DWORD installed = 0;
    if (data && size) AddFontMemResourceEx(data, size, nullptr, &installed);
}

} // namespace

InfoContent describePath(const std::wstring& path) {
    InfoContent c;
    c.path = path;
    c.name = core::fileNameOf(path);
    c.folder = core::folderOf(path);
    return c;
}

InfoContent describeImage(const DecodedImage& image, int quarterTurns) {
    InfoContent c = describePath(image.path);

    std::wstring dimensions;
    if (image.pixelWidth && image.pixelHeight) {
        int turns = core::decodeOrientation(core::rotateOrientation(image.orientation, quarterTurns))
                        .quarterTurns;
        uint32_t w = image.pixelWidth, h = image.pixelHeight;
        if (turns % 2) std::swap(w, h);
        wchar_t text[96];
        swprintf_s(text, L"%u \x00D7 %u%s%.1f MP", w, h, kDot, static_cast<double>(w) * h / 1e6);
        dimensions = text;
    }
    std::wstring size;
    if (image.fileSize) {
        wchar_t text[64] = {0};
        StrFormatByteSizeW(static_cast<LONGLONG>(image.fileSize), text, 64);
        size = text;
    }
    c.summary = join({dimensions, size});

    std::wstring format = image.format;
    if (image.rawPreview) format += L", embedded preview";
    if (image.animated()) format += L", " + std::to_wstring(image.frames.size()) + L" frames";
    c.detail = format;
    c.modified = formatFileTime(image.modified);

    if (image.ok()) {
        const Frame& frame = image.frames[0];
        c.histogram = core::brightnessHistogram(frame.pixels.data(),
                                                static_cast<size_t>(image.width) * image.height);
        c.hasHistogram = true;
    }

    for (const core::InfoRow& row : core::formatExif(image.exif)) {
        if (row.section == "Location") {
            if (row.label == "Altitude") c.altitude = widen(row.value);
            continue;
        }
        c.rows.push_back(InfoRow{widen(row.section), widen(row.label), widen(row.value)});
    }
    c.hasGps = image.exif.hasGps;
    c.latitude = image.exif.latitude;
    c.longitude = image.exif.longitude;
    return c;
}

InfoPanel::~InfoPanel() {
    for (HFONT font : {font_, linkFont_, nameFont_, sectionFont_, iconFont_}) {
        if (font) DeleteObject(font);
    }
}

bool InfoPanel::create(HWND parent, HINSTANCE instance) {
    loadIconFont();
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
    for (HFONT* font : {&font_, &linkFont_, &nameFont_, &sectionFont_, &iconFont_}) {
        if (*font) DeleteObject(*font);
        *font = nullptr;
    }
    NONCLIENTMETRICSW metrics = {sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0,
                               static_cast<UINT>(dpi_));
    // Well above the system message font (9pt becomes 12.6pt), which reads
    // small next to a photo.
    LOGFONTW body = metrics.lfMessageFont;
    body.lfHeight = MulDiv(body.lfHeight, 7, 5);
    font_ = CreateFontIndirectW(&body);

    LOGFONTW link = body;
    link.lfUnderline = TRUE;
    linkFont_ = CreateFontIndirectW(&link);

    LOGFONTW name = body;
    name.lfHeight = MulDiv(body.lfHeight, 3, 2);
    name.lfWeight = FW_SEMIBOLD;
    nameFont_ = CreateFontIndirectW(&name);

    LOGFONTW section = metrics.lfMessageFont;
    section.lfHeight = MulDiv(section.lfHeight, 16, 15);
    section.lfWeight = FW_SEMIBOLD;
    sectionFont_ = CreateFontIndirectW(&section);

    LOGFONTW icon = {};
    icon.lfHeight = -scale(19);
    icon.lfCharSet = DEFAULT_CHARSET;
    icon.lfQuality = CLEARTYPE_QUALITY;
    wcsncpy_s(icon.lfFaceName, L"codicon", _TRUNCATE);
    iconFont_ = CreateFontIndirectW(&icon);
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

void InfoPanel::setContent(InfoContent content) {
    if (content.path != content_.path) {
        scroll_ = 0;
        copied_ = false;
    }
    content_ = std::move(content);
    hasContent_ = !content_.path.empty();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void InfoPanel::drawHistogram(HDC dc, const RECT& box) const {
    fillRect(dc, box, theme_.barBackground);
    const int width = box.right - box.left;
    const int height = box.bottom - box.top - scale(8);
    if (width <= 0 || height <= 0) return;

    // Scale to the tallest bin that is not pure black or pure white, so a
    // clipped sky or shadow does not flatten everything else.
    uint32_t peak = 0;
    for (size_t i = 1; i < 255; ++i) peak = std::max(peak, content_.histogram[i]);
    if (peak == 0) {
        for (uint32_t v : content_.histogram) peak = std::max(peak, v);
    }
    if (peak == 0) return;

    std::vector<POINT> shape;
    shape.reserve(static_cast<size_t>(width) + 2);
    shape.push_back(POINT{box.left, box.bottom});
    for (int x = 0; x < width; ++x) {
        size_t bin = static_cast<size_t>(x) * 256 / static_cast<size_t>(width);
        double fraction = std::min(1.0, static_cast<double>(content_.histogram[bin]) / peak);
        shape.push_back(POINT{box.left + x, box.bottom - static_cast<LONG>(fraction * height)});
    }
    shape.push_back(POINT{box.right, box.bottom});

    COLORREF ink = blend(theme_.muted, theme_.barBackground, 35);
    SetDCBrushColor(dc, ink);
    SetDCPenColor(dc, ink);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    Polygon(dc, shape.data(), static_cast<int>(shape.size()));
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

int InfoPanel::layout(HDC dc, const RECT& client, bool draw) {
    const int left = scale(kPaddingLeft);
    const int right = std::max(left + 1, static_cast<int>(client.right) - scale(kPaddingRight));
    const UINT wrap = DT_LEFT | DT_TOP | DT_WORDBREAK | DT_EDITCONTROL | DT_NOPREFIX;
    SetBkMode(dc, TRANSPARENT);
    copyRect_ = folderRect_ = mapsRect_ = RECT{};

    int y = scale(kPaddingTop) - scroll_;
    if (!hasContent_) {
        SelectObject(dc, font_);
        SetTextColor(dc, theme_.muted);
        RECT r = {left, y, right, y + scale(40)};
        if (draw) DrawTextW(dc, L"No image", -1, &r, wrap);
        return scale(kPaddingTop) + scale(kPadding);
    }

    // The file name, with the copy-path button beside it.
    copyRect_ = RECT{right - scale(kCopySize), y, right, y + scale(kCopySize)};
    SelectObject(dc, nameFont_);
    RECT name = {left, y, copyRect_.left - scale(8), y};
    DrawTextW(dc, content_.name.c_str(), -1, &name, wrap | DT_CALCRECT);
    if (draw) {
        SetTextColor(dc, theme_.text);
        DrawTextW(dc, content_.name.c_str(), -1, &name, wrap);
        if (hot_ == Target::CopyPath) fillRect(dc, copyRect_, theme_.buttonHot);
        SelectObject(dc, iconFont_);
        SetTextColor(dc, copied_ ? theme_.accent : theme_.muted);
        wchar_t glyph = copied_ ? kGlyphCheck : kGlyphCopy;
        RECT icon = copyRect_;
        DrawTextW(dc, &glyph, 1, &icon, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    y = std::max(name.bottom, copyRect_.bottom) + scale(4);

    // Summary lines.
    SelectObject(dc, font_);
    for (const std::wstring* line : {&content_.summary, &content_.detail, &content_.modified}) {
        if (line->empty()) continue;
        RECT r = {left, y, right, y};
        DrawTextW(dc, line->c_str(), -1, &r, wrap | DT_CALCRECT);
        if (draw) {
            SetTextColor(dc, theme_.muted);
            DrawTextW(dc, line->c_str(), -1, &r, wrap);
        }
        y = r.bottom + scale(kLineGap);
    }

    // The folder, as a link that shows the file in File Explorer. Long
    // paths lose their middle rather than wrapping.
    if (!content_.folder.empty()) {
        SelectObject(dc, hot_ == Target::Folder ? linkFont_ : font_);
        RECT r = {left, y, right, y};
        DrawTextW(dc, content_.folder.c_str(), -1, &r, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
        r.right = std::min(static_cast<int>(r.right), right);
        if (draw) {
            SetTextColor(dc, theme_.accent);
            DrawTextW(dc, content_.folder.c_str(), -1, &r,
                      DT_SINGLELINE | DT_NOPREFIX | DT_PATH_ELLIPSIS);
        }
        folderRect_ = r;
        y = r.bottom;
    }

    // Brightness histogram.
    if (content_.hasHistogram) {
        y += scale(16);
        RECT box = {left, y, right, y + scale(kHistogramHeight)};
        if (draw) drawHistogram(dc, box);
        y = box.bottom;
    }

    // The sections: small, spaced capitals, then label and value columns.
    const int valueLeft = left + scale(kLabelWidth) + scale(kColumnGap);
    auto title = [&](const std::wstring& text) {
        y += scale(kSectionGap);
        std::wstring upper = text;
        CharUpperBuffW(&upper[0], static_cast<DWORD>(upper.size()));
        SelectObject(dc, sectionFont_);
        SetTextCharacterExtra(dc, scale(1));
        // One unwrapped line: the letter spacing confuses wrapped measuring.
        RECT r = {left, y, right, y};
        DrawTextW(dc, upper.c_str(), -1, &r, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
        r.right = right;
        if (draw) {
            SetTextColor(dc, theme_.muted);
            DrawTextW(dc, upper.c_str(), -1, &r, DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
        SetTextCharacterExtra(dc, 0);
        y = r.bottom + scale(kTitleGap);
    };
    auto row = [&](const std::wstring& label, const std::wstring& value) {
        SelectObject(dc, font_);
        RECT l = {left, y, valueLeft - scale(kColumnGap), y};
        DrawTextW(dc, label.c_str(), -1, &l, wrap | DT_CALCRECT);
        RECT v = {valueLeft, y, std::max(right, valueLeft + 1), y};
        DrawTextW(dc, value.c_str(), -1, &v, wrap | DT_CALCRECT);
        v.right = std::max(right, valueLeft + 1);
        if (draw) {
            SetTextColor(dc, theme_.muted);
            DrawTextW(dc, label.c_str(), -1, &l, wrap);
            SetTextColor(dc, theme_.text);
            DrawTextW(dc, value.c_str(), -1, &v, wrap);
        }
        y = std::max(l.bottom, v.bottom) + scale(kRowGap);
    };

    std::wstring section;
    for (const InfoRow& r : content_.rows) {
        if (r.section != section) {
            section = r.section;
            title(section);
        }
        row(r.label, r.value);
    }

    if (content_.hasGps) {
        title(L"Location");
        if (!content_.altitude.empty()) row(L"Altitude", content_.altitude);
        SelectObject(dc, hot_ == Target::Maps ? linkFont_ : font_);
        RECT r = {left, y, right, y};
        const wchar_t* text = L"Open in Maps";
        DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_NOPREFIX | DT_CALCRECT);
        if (draw) {
            SetTextColor(dc, theme_.accent);
            DrawTextW(dc, text, -1, &r, DT_SINGLELINE | DT_NOPREFIX);
        }
        mapsRect_ = r;
        y = r.bottom;
    }
    return y + scroll_ + scale(kPadding);
}

InfoPanel::Target InfoPanel::targetAt(POINT p) const {
    if (PtInRect(&copyRect_, p)) return Target::CopyPath;
    if (PtInRect(&folderRect_, p)) return Target::Folder;
    if (PtInRect(&mapsRect_, p)) return Target::Maps;
    return Target::None;
}

void InfoPanel::setHot(Target target) {
    if (hot_ == target) return;
    hot_ = target;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void InfoPanel::activate(Target target) {
    switch (target) {
        case Target::CopyPath:
            if (copyText(hwnd_, content_.path)) {
                copied_ = true;
                SetTimer(hwnd_, kTimerCopied, kCopiedMs, nullptr);
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            break;
        case Target::Folder: {
            // Opens the folder in File Explorer with the file selected.
            PIDLIST_ABSOLUTE item = ILCreateFromPathW(content_.path.c_str());
            if (item) {
                SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
                ILFree(item);
            }
            break;
        }
        case Target::Maps: {
            wchar_t url[200];
            swprintf_s(url, L"https://www.google.com/maps/search/?api=1&query=%.6f,%.6f",
                       content_.latitude, content_.longitude);
            ShellExecuteW(hwnd_, L"open", url, nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        default:
            break;
    }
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
            // The panel shares the image area's background. A faint divider
            // on the left, the same colour as the caption's, sets it apart.
            fillRect(dc, client, theme_.canvas);
            RECT edge = {0, 0, std::max(1, scale(1)), client.bottom};
            fillRect(dc, edge, theme_.divider);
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
            setHot(targetAt(p));
            if (!trackingLeave_) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd_, 0};
                trackingLeave_ = TrackMouseEvent(&track) != FALSE;
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingLeave_ = false;
            setHot(Target::None);
            return 0;

        case WM_SETCURSOR: {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd_, &p);
            if (LOWORD(lParam) == HTCLIENT && targetAt(p) != Target::None) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        }

        case WM_LBUTTONUP: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            activate(targetAt(p));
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
