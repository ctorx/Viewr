#include "win_print_dialog.h"

#include "core/folder.h"
#include "core/print_layout.h"
#include "win_printer.h"

#include <algorithm>
#include <commctrl.h>
#include <uxtheme.h>
#include <windowsx.h>

namespace app {
namespace {

const wchar_t* const kDialogClass = L"ViewrPrintDialog";
const wchar_t* const kListClass = L"ViewrPrintLayouts";

// Control ids.
constexpr int kIdPrinter = 1001;
constexpr int kIdPaper = 1002;
constexpr int kIdQuality = 1003;
constexpr int kIdMedia = 1004;
constexpr int kIdCopies = 1005;
constexpr int kIdSpin = 1006;
constexpr int kIdFit = 1007;
constexpr int kIdOptions = 1008;
constexpr int kIdPrevPage = 1009;
constexpr int kIdNextPage = 1010;

// Sent by the layout list to the dialog when the selection changes.
constexpr UINT WM_APP_LAYOUT_CHOSEN = WM_APP + 1;

// Layout in logical pixels.
constexpr int kWidth = 960;
constexpr int kHeight = 680;
constexpr int kMargin = 20;
constexpr int kHeaderHeight = 60;
constexpr int kLabelTop = 74;
constexpr int kComboTop = 94;
constexpr int kMiddleTop = 140;
constexpr int kFooterHeight = 64;
constexpr int kListWidth = 220;
constexpr int kNavHeight = 36;
constexpr int kItemHeight = 150;
constexpr int kThumbBox = 96;

constexpr int kMaxCopies = 99;
// The preview and the layout thumbnails draw from smaller copies.
constexpr uint32_t kPreviewSize = 1600;
constexpr uint32_t kThumbSize = 240;

// The choices are remembered while Viewr runs, as Print Pictures did.
int g_lastLayout = 0;
bool g_lastFill = true;
std::wstring g_lastPrinter;

void fillRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void frameRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

class PrintDialog {
public:
    PrintDialog(const DecodedImage& image, size_t frame, core::Orientation orientation,
                const Theme& theme, int dpi)
        : theme_(theme), dpi_(dpi) {
        name_ = core::fileNameOf(image.path);
        full_ = preparePrintImage(image, frame, orientation);
        preview_ = shrinkPrintImage(full_, kPreviewSize);
        thumb_ = shrinkPrintImage(preview_, kThumbSize);
        layout_ = std::clamp(g_lastLayout, 0, static_cast<int>(core::printLayouts().size()) - 1);
        fill_ = g_lastFill;
    }

    void run(HWND owner);

    // Used by the layout list.
    int layoutCount() const { return static_cast<int>(core::printLayouts().size()); }
    int selectedLayout() const { return layout_; }
    void drawLayoutThumb(HDC dc, int index, const RECT& box) const;
    const Theme& theme() const { return theme_; }
    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    HFONT font() const { return font_; }

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    void createControls();
    HWND makeCombo(int id, int x, int width);
    HWND makeButton(int id, const wchar_t* text, int x, int y, int w, int h, bool tabStop = true);
    void fillPrinters();
    void fillPrinterOptions();
    void paint(HDC dc);
    void drawButton(const DRAWITEMSTRUCT& item);
    RECT previewArea() const;
    RECT clientRect() const;
    int pages() const;
    void setPage(int page);
    void invalidatePreview();
    void doPrint();

    Theme theme_;
    int dpi_ = 96;
    HWND hwnd_ = nullptr;
    HWND owner_ = nullptr;
    bool done_ = false;

    std::wstring name_;
    PrintImage full_;
    PrintImage preview_;
    PrintImage thumb_;

    PrinterSettings settings_;
    PageMetrics metrics_;
    std::vector<std::wstring> printers_;
    std::vector<PaperOption> papers_;
    std::vector<QualityOption> qualities_;
    std::vector<MediaOption> media_;
    int layout_ = 0;
    bool fill_ = true;
    int copies_ = 1;
    int page_ = 0;

    HWND printer_ = nullptr, paper_ = nullptr, quality_ = nullptr, mediaCombo_ = nullptr;
    HWND copiesEdit_ = nullptr, spin_ = nullptr, list_ = nullptr;
    HWND fitButton_ = nullptr, prevButton_ = nullptr, nextButton_ = nullptr;
    HFONT font_ = nullptr, headerFont_ = nullptr, linkFont_ = nullptr;
    HBRUSH fieldBrush_ = nullptr;
    COLORREF field_ = RGB(255, 255, 255);
};

// ---------------------------------------------------------------------------
// The layout list down the right side.

struct LayoutList {
    PrintDialog* dialog = nullptr;
    HWND hwnd = nullptr;
    int scroll = 0;

    int contentHeight() const { return dialog->layoutCount() * dialog->scale(kItemHeight); }
    void scrollBy(int delta) {
        RECT client;
        GetClientRect(hwnd, &client);
        int limit = std::max(0, contentHeight() - static_cast<int>(client.bottom));
        scroll = std::clamp(scroll + delta, 0, limit);
        InvalidateRect(hwnd, nullptr, FALSE);
    }
    void ensureVisible(int index) {
        RECT client;
        GetClientRect(hwnd, &client);
        int top = index * dialog->scale(kItemHeight), bottom = top + dialog->scale(kItemHeight);
        if (top < scroll) scrollBy(top - scroll);
        else if (bottom > scroll + client.bottom) scrollBy(bottom - scroll - client.bottom);
    }
    void choose(int index) {
        index = std::clamp(index, 0, dialog->layoutCount() - 1);
        ensureVisible(index);
        SendMessageW(GetParent(hwnd), WM_APP_LAYOUT_CHOSEN, static_cast<WPARAM>(index), 0);
        InvalidateRect(hwnd, nullptr, FALSE);
    }

    void paint(HDC target) {
        RECT client;
        GetClientRect(hwnd, &client);
        HDC dc = CreateCompatibleDC(target);
        HBITMAP bitmap = CreateCompatibleBitmap(target, std::max<LONG>(client.right, 1), std::max<LONG>(client.bottom, 1));
        HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
        const Theme& t = dialog->theme();
        fillRect(dc, client, t.canvas);
        HGDIOBJ oldFont = SelectObject(dc, dialog->font());
        SetBkMode(dc, TRANSPARENT);
        const int itemHeight = dialog->scale(kItemHeight);
        const bool focused = GetFocus() == hwnd;
        for (int i = 0; i < dialog->layoutCount(); ++i) {
            RECT item = {dialog->scale(4), i * itemHeight - scroll + dialog->scale(4),
                         client.right - dialog->scale(4), (i + 1) * itemHeight - scroll - dialog->scale(4)};
            if (item.bottom < 0 || item.top > client.bottom) continue;
            if (i == dialog->selectedLayout()) {
                fillRect(dc, item, t.buttonHot);
                frameRect(dc, item, focused ? t.accent : t.barBorder);
            }
            int boxSize = dialog->scale(kThumbBox);
            RECT box = {(item.left + item.right - boxSize) / 2, item.top + dialog->scale(10), 0, 0};
            box.right = box.left + boxSize;
            box.bottom = box.top + boxSize;
            dialog->drawLayoutThumb(dc, i, box);
            RECT label = {item.left + dialog->scale(4), box.bottom + dialog->scale(6), item.right - dialog->scale(4), item.bottom};
            SetTextColor(dc, t.text);
            DrawTextW(dc, core::printLayouts()[static_cast<size_t>(i)].name.c_str(), -1, &label,
                      DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
        }
        BitBlt(target, 0, 0, client.right, client.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, oldFont);
        SelectObject(dc, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        auto* self = reinterpret_cast<LayoutList*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) {
            self = static_cast<LayoutList*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
            self->hwnd = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        if (!self) return DefWindowProcW(hwnd, message, wParam, lParam);
        switch (message) {
            case WM_ERASEBKGND:
                return 1;
            case WM_PAINT: {
                PAINTSTRUCT ps;
                HDC dc = BeginPaint(hwnd, &ps);
                self->paint(dc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            case WM_LBUTTONDOWN: {
                SetFocus(hwnd);
                int y = GET_Y_LPARAM(lParam) + self->scroll;
                self->choose(y / self->dialog->scale(kItemHeight));
                return 0;
            }
            case WM_MOUSEWHEEL:
                self->scrollBy(-GET_WHEEL_DELTA_WPARAM(wParam) * self->dialog->scale(kItemHeight) / 2 / WHEEL_DELTA);
                return 0;
            case WM_KEYDOWN:
                if (wParam == VK_UP) self->choose(self->dialog->selectedLayout() - 1);
                else if (wParam == VK_DOWN) self->choose(self->dialog->selectedLayout() + 1);
                else if (wParam == VK_HOME) self->choose(0);
                else if (wParam == VK_END) self->choose(self->dialog->layoutCount() - 1);
                else break;
                return 0;
            case WM_SETFOCUS:
            case WM_KILLFOCUS:
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case WM_GETDLGCODE:
                return DLGC_WANTARROWS;
            default:
                break;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }
};

// ---------------------------------------------------------------------------
// The dialog.

void PrintDialog::drawLayoutThumb(HDC dc, int index, const RECT& box) const {
    // A little page of the current shape, filled with the picture.
    const double longest = std::max(metrics_.width, metrics_.height);
    const double ppi = (box.right - box.left) / longest;
    const int w = static_cast<int>(metrics_.width * ppi), h = static_cast<int>(metrics_.height * ppi);
    RECT page = {(box.left + box.right - w) / 2, (box.top + box.bottom - h) / 2, 0, 0};
    page.right = page.left + w;
    page.bottom = page.top + h;
    fillRect(dc, page, RGB(255, 255, 255));
    frameRect(dc, page, theme_.barBorder);
    const core::PrintLayout& layout = core::printLayouts()[static_cast<size_t>(index)];
    PageJob job;
    job.image = &thumb_;
    job.layout = &layout;
    job.page = metrics_;
    job.fillFrame = fill_;
    job.copies = layout.perPage();
    drawPage(dc, job, page.left + metrics_.printableLeft * ppi, page.top + metrics_.printableTop * ppi,
             ppi, ppi, nullptr);
}

RECT PrintDialog::clientRect() const {
    RECT r;
    GetClientRect(hwnd_, &r);
    return r;
}

RECT PrintDialog::previewArea() const {
    RECT c = clientRect();
    return RECT{scale(kMargin), scale(kMiddleTop) + scale(8), c.right - scale(kListWidth) - scale(kMargin) * 2,
                c.bottom - scale(kFooterHeight) - scale(kNavHeight) - scale(8)};
}

int PrintDialog::pages() const {
    return core::pageCount(copies_, core::printLayouts()[static_cast<size_t>(layout_)].perPage());
}

void PrintDialog::setPage(int page) {
    page_ = std::clamp(page, 0, pages() - 1);
    EnableWindow(prevButton_, page_ > 0);
    EnableWindow(nextButton_, page_ < pages() - 1);
    invalidatePreview();
}

void PrintDialog::invalidatePreview() {
    RECT area = previewArea();
    area.bottom += scale(kNavHeight) + scale(8);
    InvalidateRect(hwnd_, &area, FALSE);
}

HWND PrintDialog::makeCombo(int id, int x, int width) {
    HWND combo = CreateWindowExW(0, WC_COMBOBOXW, L"",
                                 WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                                 scale(x), scale(kComboTop), scale(width), scale(320), hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    SendMessageW(combo, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SetWindowTheme(combo, theme_.dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
    return combo;
}

HWND PrintDialog::makeButton(int id, const wchar_t* text, int x, int y, int w, int h, bool tabStop) {
    HWND button = CreateWindowExW(0, WC_BUTTONW, text,
                                  WS_CHILD | WS_VISIBLE | BS_OWNERDRAW | (tabStop ? WS_TABSTOP : 0), x, y, w,
                                  h, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                  GetModuleHandleW(nullptr), nullptr);
    SendMessageW(button, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    return button;
}

void PrintDialog::createControls() {
    NONCLIENTMETRICSW metrics = {sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, static_cast<UINT>(dpi_));
    font_ = CreateFontIndirectW(&metrics.lfMessageFont);
    LOGFONTW header = metrics.lfMessageFont;
    header.lfHeight = MulDiv(header.lfHeight, 3, 2);
    headerFont_ = CreateFontIndirectW(&header);
    LOGFONTW link = metrics.lfMessageFont;
    link.lfUnderline = TRUE;
    linkFont_ = CreateFontIndirectW(&link);

    field_ = theme_.dark ? RGB(45, 45, 45) : RGB(255, 255, 255);
    fieldBrush_ = CreateSolidBrush(field_);

    RECT c = clientRect();
    printer_ = makeCombo(kIdPrinter, kMargin, 280);
    paper_ = makeCombo(kIdPaper, kMargin + 296, 180);
    quality_ = makeCombo(kIdQuality, kMargin + 492, 170);
    mediaCombo_ = makeCombo(kIdMedia, kMargin + 678, 220);

    // The layout list.
    static LayoutList list;
    list = LayoutList{};
    list.dialog = this;
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &LayoutList::proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kListClass;
    RegisterClassExW(&wc);
    const int listLeft = c.right - scale(kListWidth) - scale(kMargin);
    list_ = CreateWindowExW(0, kListClass, L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP, listLeft,
                            scale(kMiddleTop), scale(kListWidth),
                            c.bottom - scale(kFooterHeight) - scale(kMiddleTop), hwnd_, nullptr,
                            GetModuleHandleW(nullptr), &list);
    list.ensureVisible(layout_);

    // Page arrows under the preview.
    RECT area = previewArea();
    const int navY = area.bottom + scale(8);
    const int center = (area.left + area.right) / 2;
    prevButton_ = makeButton(kIdPrevPage, L"", center - scale(90), navY, scale(28), scale(28), false);
    nextButton_ = makeButton(kIdNextPage, L"", center + scale(62), navY, scale(28), scale(28), false);

    // The bottom bar.
    const int footerY = c.bottom - scale(kFooterHeight);
    const int rowY = footerY + (scale(kFooterHeight) - scale(28)) / 2;
    copiesEdit_ = CreateWindowExW(0, WC_EDITW, L"1",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_NUMBER | ES_CENTER, scale(kMargin + 112),
                                  rowY + scale(1), scale(48), scale(26), hwnd_,
                                  reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdCopies)),
                                  GetModuleHandleW(nullptr), nullptr);
    SendMessageW(copiesEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    SendMessageW(copiesEdit_, EM_SETLIMITTEXT, 2, 0);
    SetWindowTheme(copiesEdit_, theme_.dark ? L"DarkMode_CFD" : L"Explorer", nullptr);
    spin_ = CreateWindowExW(0, UPDOWN_CLASSW, L"",
                            WS_CHILD | WS_VISIBLE | UDS_SETBUDDYINT | UDS_ALIGNRIGHT | UDS_ARROWKEYS | UDS_NOTHOUSANDS,
                            0, 0, 0, 0, hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kIdSpin)),
                            GetModuleHandleW(nullptr), nullptr);
    SendMessageW(spin_, UDM_SETBUDDY, reinterpret_cast<WPARAM>(copiesEdit_), 0);
    SendMessageW(spin_, UDM_SETRANGE32, 1, kMaxCopies);
    SendMessageW(spin_, UDM_SETPOS32, 0, 1);
    if (theme_.dark) SetWindowTheme(spin_, L"DarkMode_Explorer", nullptr);

    fitButton_ = makeButton(kIdFit, L"Fit picture to frame", scale(kMargin + 196), rowY, scale(180), scale(28));
    makeButton(kIdOptions, L"Options...", c.right - scale(kMargin) - scale(296), rowY, scale(80), scale(28));
    makeButton(IDOK, L"Print", c.right - scale(kMargin) - scale(196), rowY, scale(94), scale(28));
    makeButton(IDCANCEL, L"Cancel", c.right - scale(kMargin) - scale(94), rowY, scale(94), scale(28));
}

void PrintDialog::fillPrinters() {
    std::wstring defaultName;
    printers_ = PrinterSettings::printerNames(&defaultName);
    SendMessageW(printer_, CB_RESETCONTENT, 0, 0);
    int select = 0;
    for (size_t i = 0; i < printers_.size(); ++i) {
        SendMessageW(printer_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(printers_[i].c_str()));
        const std::wstring& wanted = g_lastPrinter.empty() ? defaultName : g_lastPrinter;
        if (printers_[i] == wanted) select = static_cast<int>(i);
    }
    SendMessageW(printer_, CB_SETCURSEL, static_cast<WPARAM>(select), 0);
    if (!printers_.empty()) settings_.open(printers_[static_cast<size_t>(select)]);
    fillPrinterOptions();
}

void PrintDialog::fillPrinterOptions() {
    papers_ = settings_.papers();
    qualities_ = settings_.qualities();
    media_ = settings_.mediaTypes();
    auto fill = [](HWND combo, const auto& options, auto matches) {
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        int select = -1;
        for (size_t i = 0; i < options.size(); ++i) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(options[i].name.c_str()));
            if (select < 0 && matches(options[i])) select = static_cast<int>(i);
        }
        if (options.empty()) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"Printer default"));
            select = 0;
        }
        SendMessageW(combo, CB_SETCURSEL, static_cast<WPARAM>(std::max(select, 0)), 0);
        EnableWindow(combo, !options.empty());
    };
    const WORD paper = settings_.paper();
    const LONG quality = settings_.qualityX();
    const DWORD media = settings_.mediaType();
    fill(paper_, papers_, [paper](const PaperOption& o) { return o.id == paper; });
    fill(quality_, qualities_, [quality](const QualityOption& o) { return o.x == quality; });
    fill(mediaCombo_, media_, [media](const MediaOption& o) { return o.id == media; });
    metrics_ = settings_.metrics();
    setPage(page_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    if (list_) InvalidateRect(list_, nullptr, FALSE);
}

void PrintDialog::paint(HDC dc) {
    RECT c = clientRect();
    fillRect(dc, c, theme_.canvas);
    SetBkMode(dc, TRANSPARENT);

    // Header band.
    RECT header = {0, 0, c.right, scale(kHeaderHeight)};
    fillRect(dc, header, theme_.barBackground);
    RECT headerText = {scale(kMargin), 0, c.right - scale(kMargin), header.bottom};
    HGDIOBJ oldFont = SelectObject(dc, headerFont_);
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, L"How do you want to print your pictures?", -1, &headerText,
              DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Labels over the drop-downs.
    SelectObject(dc, font_);
    SetTextColor(dc, theme_.muted);
    const struct { int x; const wchar_t* text; } labels[] = {
        {kMargin, L"Printer:"}, {kMargin + 296, L"Paper size:"}, {kMargin + 492, L"Quality:"}, {kMargin + 678, L"Paper type:"}};
    for (const auto& l : labels) {
        RECT r = {scale(l.x), scale(kLabelTop), scale(l.x) + scale(240), scale(kComboTop)};
        DrawTextW(dc, l.text, -1, &r, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    }
    RECT rule = {0, scale(kMiddleTop) - 1, c.right, scale(kMiddleTop)};
    fillRect(dc, rule, theme_.divider);

    // The page preview.
    RECT area = previewArea();
    const double aw = area.right - area.left - scale(24), ah = area.bottom - area.top - scale(24);
    const double ppi = std::max(1.0, std::min(aw / metrics_.width, ah / metrics_.height));
    const int pw = static_cast<int>(metrics_.width * ppi), ph = static_cast<int>(metrics_.height * ppi);
    RECT page = {(area.left + area.right - pw) / 2, (area.top + area.bottom - ph) / 2, 0, 0};
    page.right = page.left + pw;
    page.bottom = page.top + ph;
    RECT shadow = page;
    OffsetRect(&shadow, scale(3), scale(3));
    fillRect(dc, shadow, theme_.dark ? RGB(10, 10, 10) : RGB(200, 200, 200));
    fillRect(dc, page, RGB(255, 255, 255));
    frameRect(dc, page, theme_.barBorder);

    LOGFONTW captionLog = {};
    captionLog.lfHeight = -std::max<LONG>(1, static_cast<LONG>(core::kCaptionHeight * 0.6 * ppi));
    wcsncpy_s(captionLog.lfFaceName, L"Segoe UI", _TRUNCATE);
    HFONT captionFont = CreateFontIndirectW(&captionLog);
    PageJob job;
    job.image = &preview_;
    job.layout = &core::printLayouts()[static_cast<size_t>(layout_)];
    job.page = metrics_;
    job.fillFrame = fill_;
    job.copies = copies_;
    job.pageIndex = page_;
    job.caption = name_;
    HRGN clip = CreateRectRgnIndirect(&page);
    SelectClipRgn(dc, clip);
    drawPage(dc, job, page.left + metrics_.printableLeft * ppi, page.top + metrics_.printableTop * ppi, ppi, ppi,
             captionFont);
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
    DeleteObject(captionFont);

    // "1 of 2 pages" between the arrows.
    SelectObject(dc, font_);
    SetTextColor(dc, theme_.muted);
    const int navY = area.bottom + scale(8);
    RECT nav = {(area.left + area.right) / 2 - scale(60), navY, (area.left + area.right) / 2 + scale(60), navY + scale(28)};
    wchar_t text[64];
    swprintf_s(text, L"%d of %d %s", page_ + 1, pages(), pages() == 1 ? L"page" : L"pages");
    DrawTextW(dc, text, -1, &nav, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    // Footer band.
    RECT footer = {0, c.bottom - scale(kFooterHeight), c.right, c.bottom};
    fillRect(dc, footer, theme_.barBackground);
    RECT copiesLabel = {scale(kMargin), footer.top, scale(kMargin + 108), footer.bottom};
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, L"Copies of each:", -1, &copiesLabel, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

void PrintDialog::drawButton(const DRAWITEMSTRUCT& item) {
    HDC dc = item.hDC;
    RECT r = item.rcItem;
    const bool pressed = (item.itemState & ODS_SELECTED) != 0;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool focus = (item.itemState & ODS_FOCUS) != 0;
    const COLORREF back = item.CtlID == static_cast<UINT>(kIdPrevPage) || item.CtlID == static_cast<UINT>(kIdNextPage)
                              ? theme_.canvas
                              : theme_.barBackground;
    fillRect(dc, r, back);
    SetBkMode(dc, TRANSPARENT);
    wchar_t text[64] = {0};
    GetWindowTextW(item.hwndItem, text, 64);

    switch (item.CtlID) {
        case IDOK: { // the main action
            fillRect(dc, r, pressed ? RGB(GetRValue(theme_.accent) * 4 / 5, GetGValue(theme_.accent) * 4 / 5,
                                          GetBValue(theme_.accent) * 4 / 5)
                                    : theme_.accent);
            SelectObject(dc, font_);
            SetTextColor(dc, RGB(255, 255, 255));
            DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            break;
        }
        case kIdOptions: {
            SelectObject(dc, linkFont_);
            SetTextColor(dc, theme_.accent);
            DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            break;
        }
        case kIdFit: {
            const int box = scale(16);
            RECT check = {r.left, (r.top + r.bottom - box) / 2, r.left + box, (r.top + r.bottom + box) / 2};
            if (fill_) {
                fillRect(dc, check, theme_.accent);
                HPEN pen = CreatePen(PS_SOLID, std::max(2, scale(2)), RGB(255, 255, 255));
                HGDIOBJ old = SelectObject(dc, pen);
                MoveToEx(dc, check.left + box / 5, check.top + box / 2, nullptr);
                LineTo(dc, check.left + box * 2 / 5, check.top + box * 7 / 10);
                LineTo(dc, check.left + box * 4 / 5, check.top + box * 3 / 10);
                SelectObject(dc, old);
                DeleteObject(pen);
            } else {
                fillRect(dc, check, field_);
                frameRect(dc, check, theme_.muted);
            }
            RECT label = r;
            label.left = check.right + scale(8);
            SelectObject(dc, font_);
            SetTextColor(dc, theme_.text);
            DrawTextW(dc, text, -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
            break;
        }
        case kIdPrevPage:
        case kIdNextPage: {
            if (pressed) fillRect(dc, r, theme_.buttonPressed);
            HPEN pen = CreatePen(PS_SOLID, std::max(2, scale(2)), disabled ? theme_.barBorder : theme_.text);
            HGDIOBJ old = SelectObject(dc, pen);
            const int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2, s = scale(5);
            const int dir = item.CtlID == static_cast<UINT>(kIdPrevPage) ? 1 : -1;
            MoveToEx(dc, cx + dir * s / 2, cy - s, nullptr);
            LineTo(dc, cx - dir * s / 2, cy);
            LineTo(dc, cx + dir * s / 2, cy + s + 1);
            SelectObject(dc, old);
            DeleteObject(pen);
            break;
        }
        default: { // Cancel
            fillRect(dc, r, pressed ? theme_.buttonPressed : theme_.canvas);
            frameRect(dc, r, theme_.barBorder);
            SelectObject(dc, font_);
            SetTextColor(dc, theme_.text);
            DrawTextW(dc, text, -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            break;
        }
    }
    if (focus && item.CtlID != static_cast<UINT>(kIdPrevPage) && item.CtlID != static_cast<UINT>(kIdNextPage)) {
        RECT f = r;
        InflateRect(&f, -scale(3), -scale(3));
        if (item.CtlID == static_cast<UINT>(kIdFit) || item.CtlID == static_cast<UINT>(kIdOptions)) f = r;
        SetTextColor(dc, theme_.text);
        DrawFocusRect(dc, &f);
    }
}

void PrintDialog::doPrint() {
    if (printers_.empty()) return;
    PageJob job;
    job.image = &full_;
    job.layout = &core::printLayouts()[static_cast<size_t>(layout_)];
    job.page = metrics_;
    job.fillFrame = fill_;
    job.copies = copies_;
    job.caption = name_;
    HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
    std::wstring error;
    bool ok = printJob(settings_, job, name_, &error);
    SetCursor(previous);
    if (!ok) {
        MessageBoxW(hwnd_, (L"Viewr couldn't print.\n\n" + error).c_str(), L"Print", MB_ICONWARNING | MB_OK);
        return;
    }
    g_lastLayout = layout_;
    g_lastFill = fill_;
    g_lastPrinter = settings_.name();
    done_ = true;
}

void PrintDialog::run(HWND owner) {
    owner_ = owner;
    INITCOMMONCONTROLSEX controls = {sizeof(controls), ICC_UPDOWN_CLASS | ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &PrintDialog::windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(1));
    wc.lpszClassName = kDialogClass;
    RegisterClassExW(&wc);

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN;
    const DWORD exStyle = WS_EX_DLGMODALFRAME;
    RECT size = {0, 0, scale(kWidth), scale(kHeight)};
    AdjustWindowRectExForDpi(&size, style, FALSE, exStyle, static_cast<UINT>(dpi_));
    const int w = size.right - size.left, h = size.bottom - size.top;
    RECT ownerRect = {};
    GetWindowRect(owner, &ownerRect);
    MONITORINFO monitor = {sizeof(monitor)};
    GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor);
    const int workLeft = monitor.rcWork.left, workTop = monitor.rcWork.top;
    const int workRight = monitor.rcWork.right, workBottom = monitor.rcWork.bottom;
    int x = std::clamp(static_cast<int>(ownerRect.left + ownerRect.right - w) / 2, workLeft,
                       std::max(workLeft, workRight - w));
    int y = std::clamp(static_cast<int>(ownerRect.top + ownerRect.bottom - h) / 2, workTop,
                       std::max(workTop, workBottom - h));

    hwnd_ = CreateWindowExW(exStyle, kDialogClass, L"Print", style, x, y, w, h, owner, nullptr,
                            wc.hInstance, this);
    if (!hwnd_) return;
    applyWindowTheme(hwnd_, theme_.dark);
    createControls();
    fillPrinters();
    if (printers_.empty()) {
        MessageBoxW(owner, L"No printers are installed.", L"Print", MB_ICONINFORMATION | MB_OK);
        DestroyWindow(hwnd_);
        return;
    }

    EnableWindow(owner, FALSE);
    ShowWindow(hwnd_, SW_SHOW);
    SetFocus(GetDlgItem(hwnd_, IDOK));
    MSG message;
    while (!done_ && GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(hwnd_, &message)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }
    EnableWindow(owner, TRUE);
    SetActiveWindow(owner);
    DestroyWindow(hwnd_);
    for (HGDIOBJ object : {static_cast<HGDIOBJ>(font_), static_cast<HGDIOBJ>(headerFont_),
                           static_cast<HGDIOBJ>(linkFont_), static_cast<HGDIOBJ>(fieldBrush_)}) {
        if (object) DeleteObject(object);
    }
}

LRESULT CALLBACK PrintDialog::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<PrintDialog*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        self = static_cast<PrintDialog*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handleMessage(message, wParam, lParam) : DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT PrintDialog::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_ERASEBKGND:
            return 1;

        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC target = BeginPaint(hwnd_, &ps);
            RECT c = clientRect();
            HDC dc = CreateCompatibleDC(target);
            HBITMAP bitmap = CreateCompatibleBitmap(target, std::max<LONG>(c.right, 1), std::max<LONG>(c.bottom, 1));
            HGDIOBJ old = SelectObject(dc, bitmap);
            paint(dc);
            BitBlt(target, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, old);
            DeleteObject(bitmap);
            DeleteDC(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_DRAWITEM:
            drawButton(*reinterpret_cast<DRAWITEMSTRUCT*>(lParam));
            return TRUE;

        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORLISTBOX: {
            HDC dc = reinterpret_cast<HDC>(wParam);
            SetTextColor(dc, theme_.text);
            SetBkColor(dc, field_);
            return reinterpret_cast<LRESULT>(fieldBrush_);
        }

        case DM_GETDEFID:
            return MAKELRESULT(IDOK, DC_HASDEFID);

        case WM_APP_LAYOUT_CHOSEN:
            layout_ = static_cast<int>(wParam);
            setPage(0);
            return 0;

        case WM_COMMAND: {
            const int id = LOWORD(wParam);
            const int code = HIWORD(wParam);
            if (code == CBN_SELCHANGE) {
                const int index = static_cast<int>(SendMessageW(reinterpret_cast<HWND>(lParam), CB_GETCURSEL, 0, 0));
                if (index < 0) return 0;
                const size_t i = static_cast<size_t>(index);
                if (id == kIdPrinter && i < printers_.size()) {
                    settings_.open(printers_[i]);
                } else if (id == kIdPaper && i < papers_.size()) {
                    settings_.setPaper(papers_[i].id);
                } else if (id == kIdQuality && i < qualities_.size()) {
                    settings_.setQuality(qualities_[i].x, qualities_[i].y);
                } else if (id == kIdMedia && i < media_.size()) {
                    settings_.setMediaType(media_[i].id);
                }
                fillPrinterOptions();
                return 0;
            }
            switch (id) {
                case kIdCopies:
                    if (code == EN_CHANGE) {
                        BOOL ok = FALSE;
                        int value = static_cast<int>(GetDlgItemInt(hwnd_, kIdCopies, &ok, FALSE));
                        copies_ = std::clamp(ok ? value : 1, 1, kMaxCopies);
                        setPage(page_);
                    }
                    return 0;
                case kIdFit:
                    fill_ = !fill_;
                    InvalidateRect(fitButton_, nullptr, FALSE);
                    invalidatePreview();
                    InvalidateRect(list_, nullptr, FALSE);
                    return 0;
                case kIdOptions:
                    if (settings_.showDriverDialog(hwnd_)) fillPrinterOptions();
                    return 0;
                case kIdPrevPage:
                    setPage(page_ - 1);
                    return 0;
                case kIdNextPage:
                    setPage(page_ + 1);
                    return 0;
                case IDOK:
                    doPrint();
                    return 0;
                case IDCANCEL:
                    done_ = true;
                    return 0;
                default:
                    break;
            }
            break;
        }

        case WM_CLOSE:
            done_ = true;
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

} // namespace

void showPrintDialog(HWND owner, const DecodedImage& image, size_t frame, core::Orientation orientation,
                     const Theme& theme, int dpi) {
    PrintDialog dialog(image, frame, orientation, theme, dpi);
    dialog.run(owner);
}

} // namespace app
