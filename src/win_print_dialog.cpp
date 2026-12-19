#include "win_print_dialog.h"

#include "core/folder.h"
#include "core/print_layout.h"
#include "win_printer.h"

#include <algorithm>
#include <uxtheme.h>
#include <windowsx.h>

namespace app {
namespace {

const wchar_t* const kDialogClass = L"ViewrPrintDialog";

// Layout in logical pixels, in the manner of the Windows 11 print dialog:
// settings stacked down the left, the preview and the layouts on the right,
// the actions in a footer.
constexpr int kWidth = 1040;
constexpr int kHeight = 720;
constexpr int kPad = 28;
constexpr int kLeftWidth = 340;
constexpr int kRightLeft = kPad + kLeftWidth + 28;
constexpr int kTitleTop = 22;
constexpr int kFieldsTop = 84;
constexpr int kLabelHeight = 22;
constexpr int kFieldHeight = 36;
constexpr int kGroupGap = 16;
constexpr int kRadius = 6;
constexpr int kFooterHeight = 76;
constexpr int kNavTop = 24;
constexpr int kNavHeight = 32;
constexpr int kStripHeight = 128;
constexpr int kCardWidth = 84;
constexpr int kCardGap = 4;
constexpr int kThumb = 60;
constexpr int kButtonWidth = 132;
constexpr int kButtonHeight = 36;

constexpr int kMaxCopies = 99;
// The preview and the layout thumbnails draw from smaller copies.
constexpr uint32_t kPreviewSize = 1600;
constexpr uint32_t kThumbSize = 240;

// The interactive parts. Layout cards are kLayoutCard + index.
enum Part : int {
    kNone = 0,
    kPrinter,
    kPaper,
    kQuality,
    kMedia,
    kCopies,
    kCopiesUp,
    kCopiesDown,
    kFit,
    kMore,
    kPrevPage,
    kNextPage,
    kStrip, // the layout row as a whole, for keyboard focus
    kPrint,
    kCancel,
    kLayoutCard = 100,
};

// Tab order.
const int kFocusOrder[] = {kPrinter, kPaper, kQuality, kMedia, kCopies, kFit, kMore, kStrip, kPrint, kCancel};

// The choices are remembered while Viewr runs, as Print Pictures did.
int g_lastLayout = 0;
bool g_lastFill = true;
std::wstring g_lastPrinter;

COLORREF blend(COLORREF a, COLORREF b, int percentB) {
    int inverse = 100 - percentB;
    return RGB((GetRValue(a) * inverse + GetRValue(b) * percentB) / 100,
               (GetGValue(a) * inverse + GetGValue(b) * percentB) / 100,
               (GetBValue(a) * inverse + GetBValue(b) * percentB) / 100);
}

void fillRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

void frameRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FrameRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

// A filled rounded rectangle with a one-pixel border.
void roundRect(HDC dc, const RECT& r, int radius, COLORREF fill, COLORREF border) {
    SetDCBrushColor(dc, fill);
    SetDCPenColor(dc, border);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

// A chevron pointing down (or up) centred at (cx, cy).
void chevron(HDC dc, int cx, int cy, int size, bool up, COLORREF color, int width) {
    HPEN pen = CreatePen(PS_SOLID, width, color);
    HGDIOBJ old = SelectObject(dc, pen);
    const int dy = up ? -size / 2 : size / 2;
    MoveToEx(dc, cx - size, cy - dy, nullptr);
    LineTo(dc, cx, cy + dy);
    LineTo(dc, cx + size + 1, cy - dy - (up ? -1 : 1));
    SelectObject(dc, old);
    DeleteObject(pen);
}

// A chevron pointing left (or right) centred at (cx, cy).
void sideChevron(HDC dc, int cx, int cy, int size, bool left, COLORREF color, int width) {
    HPEN pen = CreatePen(PS_SOLID, width, color);
    HGDIOBJ old = SelectObject(dc, pen);
    const int dx = left ? size / 2 : -size / 2;
    MoveToEx(dc, cx + dx, cy - size, nullptr);
    LineTo(dc, cx - dx, cy);
    LineTo(dc, cx + dx, cy + size + 1);
    SelectObject(dc, old);
    DeleteObject(pen);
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
        // Windows 11 dialog colours, from Viewr's palette.
        background_ = theme_.barBackground;
        field_ = theme_.dark ? RGB(45, 45, 45) : RGB(255, 255, 255);
        fieldHot_ = theme_.dark ? RGB(50, 50, 50) : RGB(249, 249, 249);
        fieldBorder_ = theme_.dark ? RGB(58, 58, 58) : RGB(229, 229, 229);
        panel_ = theme_.dark ? RGB(28, 28, 28) : RGB(250, 250, 250);
    }

    void run(HWND owner);

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);
    int scale(int value) const { return MulDiv(value, dpi_, 96); }

    // Geometry.
    RECT groupField(int index) const; // the field of the index-th settings group
    RECT partRect(int part) const;
    RECT previewPanel() const;
    RECT strip() const;
    RECT card(int index) const;
    int partAt(POINT p) const;

    // Printer data.
    void loadPrinters();
    void loadPrinterOptions();
    std::wstring paperText() const;
    std::wstring qualityText() const;
    std::wstring mediaText() const;

    // Drawing.
    void paint(HDC dc);
    void drawLabel(HDC dc, int group, const wchar_t* text);
    void drawDropDown(HDC dc, int part, const std::wstring& text, bool enabled);
    void drawCopies(HDC dc);
    void drawToggle(HDC dc);
    void drawPreview(HDC dc);
    void drawStrip(HDC dc);
    void drawButtons(HDC dc);
    void drawFocus(HDC dc, const RECT& r);
    void drawLayoutThumb(HDC dc, int index, const RECT& box) const;

    // Actions.
    void activate(int part);
    void openMenu(int part);
    void setCopies(int copies);
    void chooseLayout(int index);
    int pages() const;
    void setPage(int page);
    void moveFocus(bool forward);
    void scrollStripTo(int index);
    void doPrint();

    Theme theme_;
    int dpi_ = 96;
    HWND hwnd_ = nullptr;
    bool done_ = false;

    std::wstring name_;
    PrintImage full_, preview_, thumb_;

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

    int hot_ = kNone;
    int pressed_ = kNone;
    int focus_ = kPrint;
    bool showFocus_ = false; // focus rings appear once the keyboard is used
    bool tracking_ = false;
    int stripScroll_ = 0;

    COLORREF background_, field_, fieldHot_, fieldBorder_, panel_;
    HFONT font_ = nullptr, smallFont_ = nullptr, titleFont_ = nullptr, linkFont_ = nullptr;
};

// ---------------------------------------------------------------------------
// Geometry

RECT PrintDialog::groupField(int index) const {
    const int top = scale(kFieldsTop) + index * scale(kLabelHeight + kFieldHeight + kGroupGap) + scale(kLabelHeight);
    return RECT{scale(kPad), top, scale(kPad + kLeftWidth), top + scale(kFieldHeight)};
}

RECT PrintDialog::partRect(int part) const {
    RECT client;
    GetClientRect(hwnd_, &client);
    switch (part) {
        case kPrinter: return groupField(0);
        case kPaper: return groupField(1);
        case kQuality: return groupField(2);
        case kMedia: return groupField(3);
        case kCopies: {
            RECT r = groupField(4);
            r.right = r.left + scale(160);
            return r;
        }
        case kCopiesUp:
        case kCopiesDown: {
            RECT box = partRect(kCopies);
            const int w = scale(30);
            RECT r = {box.right - w * (part == kCopiesUp ? 2 : 1) - scale(4), box.top + scale(4), 0, box.bottom - scale(4)};
            r.right = r.left + w;
            return r;
        }
        case kFit: {
            RECT r = groupField(5);
            r.right = r.left + scale(120);
            return r;
        }
        case kMore: {
            RECT r = groupField(6);
            r.top -= scale(kLabelHeight) / 2;
            r.bottom = r.top + scale(28);
            r.right = r.left + scale(120);
            return r;
        }
        case kPrevPage:
        case kNextPage: {
            const RECT panel = previewPanel();
            const int cx = (panel.left + panel.right) / 2;
            const int offset = scale(86);
            const int x = part == kPrevPage ? cx - offset - scale(16) : cx + offset - scale(16);
            return RECT{x, scale(kNavTop), x + scale(32), scale(kNavTop + kNavHeight)};
        }
        case kStrip: return strip();
        case kPrint:
        case kCancel: {
            const int top = client.bottom - scale(kFooterHeight) + (scale(kFooterHeight) - scale(kButtonHeight)) / 2;
            const int right = client.right - scale(kPad) - (part == kPrint ? scale(kButtonWidth + 12) : 0);
            return RECT{right - scale(kButtonWidth), top, right, top + scale(kButtonHeight)};
        }
        default:
            if (part >= kLayoutCard) return card(part - kLayoutCard);
            return RECT{};
    }
}

RECT PrintDialog::previewPanel() const {
    RECT client;
    GetClientRect(hwnd_, &client);
    return RECT{scale(kRightLeft), scale(kNavTop + kNavHeight + 12), client.right - scale(kPad),
                client.bottom - scale(kFooterHeight) - scale(kStripHeight) - scale(16)};
}

RECT PrintDialog::strip() const {
    RECT panel = previewPanel();
    return RECT{panel.left, panel.bottom + scale(12), panel.right, panel.bottom + scale(12) + scale(kStripHeight)};
}

RECT PrintDialog::card(int index) const {
    RECT s = strip();
    const int left = s.left + index * scale(kCardWidth + kCardGap) - stripScroll_;
    return RECT{left, s.top, left + scale(kCardWidth), s.bottom};
}

int PrintDialog::partAt(POINT p) const {
    for (int part : {kCopiesUp, kCopiesDown}) {
        RECT r = partRect(part);
        if (PtInRect(&r, p)) return part;
    }
    for (int part : {kPrinter, kPaper, kQuality, kMedia, kCopies, kFit, kMore, kPrevPage, kNextPage, kPrint, kCancel}) {
        RECT r = partRect(part);
        if (PtInRect(&r, p)) return part;
    }
    RECT s = strip();
    if (PtInRect(&s, p)) {
        for (int i = 0; i < static_cast<int>(core::printLayouts().size()); ++i) {
            RECT c = card(i);
            if (PtInRect(&c, p)) return kLayoutCard + i;
        }
    }
    return kNone;
}

// ---------------------------------------------------------------------------
// Printer data

void PrintDialog::loadPrinters() {
    std::wstring defaultName;
    printers_ = PrinterSettings::printerNames(&defaultName);
    const std::wstring& wanted = g_lastPrinter.empty() ? defaultName : g_lastPrinter;
    size_t select = 0;
    for (size_t i = 0; i < printers_.size(); ++i) {
        if (printers_[i] == wanted) select = i;
    }
    if (!printers_.empty()) settings_.open(printers_[select]);
    loadPrinterOptions();
}

void PrintDialog::loadPrinterOptions() {
    papers_ = settings_.papers();
    qualities_ = settings_.qualities();
    media_ = settings_.mediaTypes();
    metrics_ = settings_.metrics();
    setPage(page_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

std::wstring PrintDialog::paperText() const {
    for (const auto& o : papers_) {
        if (o.id == settings_.paper()) return o.name;
    }
    return L"Printer default";
}

std::wstring PrintDialog::qualityText() const {
    for (const auto& o : qualities_) {
        if (o.x == settings_.qualityX()) return o.name;
    }
    return L"Printer default";
}

std::wstring PrintDialog::mediaText() const {
    for (const auto& o : media_) {
        if (o.id == settings_.mediaType()) return o.name;
    }
    return L"Printer default";
}

// ---------------------------------------------------------------------------
// Drawing

void PrintDialog::drawFocus(HDC dc, const RECT& r) {
    if (!showFocus_) return;
    RECT ring = r;
    InflateRect(&ring, scale(3), scale(3));
    HPEN pen = CreatePen(PS_SOLID, std::max(2, scale(2)), theme_.text);
    HGDIOBJ oldPen = SelectObject(dc, pen);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, ring.left, ring.top, ring.right, ring.bottom, scale(kRadius + 3) * 2, scale(kRadius + 3) * 2);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

void PrintDialog::drawLabel(HDC dc, int group, const wchar_t* text) {
    RECT field = groupField(group);
    RECT r = {field.left, field.top - scale(kLabelHeight), field.right, field.top - scale(4)};
    SelectObject(dc, font_);
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, text, -1, &r, DT_LEFT | DT_BOTTOM | DT_SINGLELINE | DT_NOPREFIX);
}

void PrintDialog::drawDropDown(HDC dc, int part, const std::wstring& text, bool enabled) {
    RECT r = partRect(part);
    const bool hot = enabled && (hot_ == part || pressed_ == part);
    roundRect(dc, r, scale(kRadius), enabled ? (hot ? fieldHot_ : field_) : background_, fieldBorder_);
    RECT label = {r.left + scale(12), r.top, r.right - scale(40), r.bottom};
    SelectObject(dc, font_);
    SetTextColor(dc, enabled ? theme_.text : theme_.muted);
    DrawTextW(dc, text.c_str(), -1, &label, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (enabled) {
        chevron(dc, r.right - scale(20), (r.top + r.bottom) / 2, scale(4), false, theme_.muted, std::max(1, scale(1)));
    }
    if (focus_ == part) drawFocus(dc, r);
}

void PrintDialog::drawCopies(HDC dc) {
    RECT r = partRect(kCopies);
    roundRect(dc, r, scale(kRadius), hot_ == kCopies ? fieldHot_ : field_, fieldBorder_);
    // The bottom accent line Windows 11 draws under a focused text box.
    if (focus_ == kCopies && showFocus_) {
        RECT line = {r.left + scale(2), r.bottom - scale(2), r.right - scale(2), r.bottom};
        fillRect(dc, line, theme_.accent);
    }
    RECT text = {r.left + scale(12), r.top, r.right - scale(72), r.bottom};
    SelectObject(dc, font_);
    SetTextColor(dc, theme_.text);
    const std::wstring value = std::to_wstring(copies_);
    DrawTextW(dc, value.c_str(), -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    for (int part : {kCopiesUp, kCopiesDown}) {
        RECT b = partRect(part);
        const bool enabled = part == kCopiesUp ? copies_ < kMaxCopies : copies_ > 1;
        if (enabled && (hot_ == part || pressed_ == part)) {
            roundRect(dc, b, scale(4), pressed_ == part ? theme_.buttonPressed : theme_.buttonHot,
                      pressed_ == part ? theme_.buttonPressed : theme_.buttonHot);
        }
        chevron(dc, (b.left + b.right) / 2, (b.top + b.bottom) / 2, scale(4), part == kCopiesUp,
                enabled ? theme_.text : fieldBorder_, std::max(1, scale(1)));
    }
}

void PrintDialog::drawToggle(HDC dc) {
    RECT r = partRect(kFit);
    const int w = scale(40), h = scale(20);
    RECT pill = {r.left, (r.top + r.bottom - h) / 2, r.left + w, (r.top + r.bottom + h) / 2};
    const int knob = fill_ ? scale(12) : scale(10);
    if (fill_) {
        roundRect(dc, pill, h / 2, hot_ == kFit ? blend(theme_.accent, RGB(255, 255, 255), 12) : theme_.accent,
                  theme_.accent);
    } else {
        roundRect(dc, pill, h / 2, hot_ == kFit ? fieldHot_ : background_, theme_.muted);
    }
    const int cy = (pill.top + pill.bottom) / 2;
    const int cx = fill_ ? pill.right - h / 2 : pill.left + h / 2;
    RECT dot = {cx - knob / 2, cy - knob / 2, cx - knob / 2 + knob, cy - knob / 2 + knob};
    const COLORREF knobColor = fill_ ? (theme_.dark ? RGB(0, 0, 0) : RGB(255, 255, 255)) : theme_.muted;
    SetDCBrushColor(dc, knobColor);
    SetDCPenColor(dc, knobColor);
    HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
    Ellipse(dc, dot.left, dot.top, dot.right, dot.bottom);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
    RECT text = {pill.right + scale(12), r.top, r.right, r.bottom};
    SelectObject(dc, font_);
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, fill_ ? L"On" : L"Off", -1, &text, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    // What the switch does, under it.
    RECT field = groupField(5);
    RECT note = {field.left, field.bottom + scale(2), field.right, field.bottom + scale(22)};
    SelectObject(dc, smallFont_);
    SetTextColor(dc, theme_.muted);
    DrawTextW(dc, fill_ ? L"Pictures fill each frame; edges may be cropped" : L"Whole pictures, centred in each frame",
              -1, &note, DT_LEFT | DT_TOP | DT_SINGLELINE | DT_END_ELLIPSIS);
    if (focus_ == kFit) drawFocus(dc, pill);
}

void PrintDialog::drawLayoutThumb(HDC dc, int index, const RECT& box) const {
    // A little page of the current shape, filled with the picture.
    const double longest = std::max(metrics_.width, metrics_.height);
    const double ppi = (box.right - box.left) / longest;
    const int w = static_cast<int>(metrics_.width * ppi), h = static_cast<int>(metrics_.height * ppi);
    RECT page = {(box.left + box.right - w) / 2, (box.top + box.bottom - h) / 2, 0, 0};
    page.right = page.left + w;
    page.bottom = page.top + h;
    fillRect(dc, page, RGB(255, 255, 255));
    frameRect(dc, page, fieldBorder_);
    const core::PrintLayout& layout = core::printLayouts()[static_cast<size_t>(index)];
    PageJob job;
    job.image = &thumb_;
    job.layout = &layout;
    job.page = metrics_;
    job.fillFrame = fill_;
    job.copies = layout.perPage();
    drawPage(dc, job, page.left + metrics_.printableLeft * ppi, page.top + metrics_.printableTop * ppi, ppi, ppi,
             nullptr);
}

void PrintDialog::drawPreview(HDC dc) {
    RECT panel = previewPanel();
    roundRect(dc, panel, scale(8), panel_, fieldBorder_);

    // The page, with a soft drop shadow.
    const double aw = panel.right - panel.left - scale(48), ah = panel.bottom - panel.top - scale(48);
    const double ppi = std::max(1.0, std::min(aw / metrics_.width, ah / metrics_.height));
    const int pw = static_cast<int>(metrics_.width * ppi), ph = static_cast<int>(metrics_.height * ppi);
    RECT page = {(panel.left + panel.right - pw) / 2, (panel.top + panel.bottom - ph) / 2, 0, 0};
    page.right = page.left + pw;
    page.bottom = page.top + ph;
    for (int i = 3; i >= 1; --i) {
        RECT shadow = page;
        OffsetRect(&shadow, 0, scale(i));
        InflateRect(&shadow, scale(i), 0);
        fillRect(dc, shadow, blend(panel_, RGB(0, 0, 0), theme_.dark ? 10 * (4 - i) : 4 * (4 - i)));
    }
    fillRect(dc, page, RGB(255, 255, 255));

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

    // Page navigation above the panel: "<  1 of 2  >".
    SelectObject(dc, font_);
    for (int part : {kPrevPage, kNextPage}) {
        RECT b = partRect(part);
        const bool enabled = part == kPrevPage ? page_ > 0 : page_ < pages() - 1;
        if (enabled && (hot_ == part || pressed_ == part)) {
            roundRect(dc, b, scale(4), pressed_ == part ? theme_.buttonPressed : theme_.buttonHot,
                      pressed_ == part ? theme_.buttonPressed : theme_.buttonHot);
        }
        sideChevron(dc, (b.left + b.right) / 2, (b.top + b.bottom) / 2, scale(5), part == kPrevPage,
                    enabled ? theme_.text : fieldBorder_, std::max(1, scale(1)));
    }
    RECT prev = partRect(kPrevPage), next = partRect(kNextPage);
    RECT nav = {prev.right, prev.top, next.left, next.bottom};
    wchar_t text[64];
    swprintf_s(text, L"%d of %d", page_ + 1, pages());
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, text, -1, &nav, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

void PrintDialog::drawStrip(HDC dc) {
    RECT s = strip();
    HRGN clip = CreateRectRgnIndirect(&s);
    SelectClipRgn(dc, clip);
    SelectObject(dc, smallFont_);
    for (int i = 0; i < static_cast<int>(core::printLayouts().size()); ++i) {
        RECT c = card(i);
        if (c.right < s.left || c.left > s.right) continue;
        const bool selected = i == layout_;
        const bool hot = hot_ == kLayoutCard + i;
        if (selected || hot) {
            roundRect(dc, c, scale(kRadius), selected ? field_ : fieldHot_, selected ? theme_.accent : fieldBorder_);
            if (selected) { // a second line for a 2px accent border
                RECT inner = c;
                InflateRect(&inner, -1, -1);
                SetDCPenColor(dc, theme_.accent);
                HGDIOBJ oldPen = SelectObject(dc, GetStockObject(DC_PEN));
                HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
                RoundRect(dc, inner.left, inner.top, inner.right, inner.bottom, scale(kRadius) * 2 - 2,
                          scale(kRadius) * 2 - 2);
                SelectObject(dc, oldBrush);
                SelectObject(dc, oldPen);
            }
        }
        const int box = scale(kThumb);
        RECT thumb = {(c.left + c.right - box) / 2, c.top + scale(10), 0, 0};
        thumb.right = thumb.left + box;
        thumb.bottom = thumb.top + box;
        drawLayoutThumb(dc, i, thumb);
        RECT label = {c.left + scale(4), thumb.bottom + scale(8), c.right - scale(4), c.bottom - scale(4)};
        SetTextColor(dc, selected ? theme_.text : theme_.muted);
        DrawTextW(dc, core::printLayouts()[static_cast<size_t>(i)].name.c_str(), -1, &label,
                  DT_CENTER | DT_TOP | DT_WORDBREAK | DT_NOPREFIX);
    }
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
    if (focus_ == kStrip) drawFocus(dc, card(layout_));
}

void PrintDialog::drawButtons(HDC dc) {
    SelectObject(dc, font_);
    for (int part : {kPrint, kCancel}) {
        RECT r = partRect(part);
        const bool hot = hot_ == part, down = pressed_ == part;
        if (part == kPrint) {
            COLORREF fill = down ? blend(theme_.accent, RGB(0, 0, 0), 15)
                                 : hot ? blend(theme_.accent, RGB(255, 255, 255), 10) : theme_.accent;
            roundRect(dc, r, scale(kRadius), fill, fill);
            SetTextColor(dc, theme_.dark ? RGB(0, 0, 0) : RGB(255, 255, 255));
        } else {
            roundRect(dc, r, scale(kRadius), down ? theme_.buttonPressed : hot ? fieldHot_ : field_, fieldBorder_);
            SetTextColor(dc, theme_.text);
        }
        DrawTextW(dc, part == kPrint ? L"Print" : L"Cancel", -1, &r, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (focus_ == part) drawFocus(dc, r);
    }
}

void PrintDialog::paint(HDC dc) {
    RECT client;
    GetClientRect(hwnd_, &client);
    fillRect(dc, client, background_);
    SetBkMode(dc, TRANSPARENT);

    // Title.
    RECT title = {scale(kPad), scale(kTitleTop), scale(kPad + kLeftWidth), scale(kTitleTop + 36)};
    SelectObject(dc, titleFont_);
    SetTextColor(dc, theme_.text);
    DrawTextW(dc, L"Print", -1, &title, DT_LEFT | DT_VCENTER | DT_SINGLELINE);

    // Settings down the left.
    drawLabel(dc, 0, L"Printer");
    drawDropDown(dc, kPrinter, settings_.name().empty() ? L"No printer" : settings_.name(), !printers_.empty());
    drawLabel(dc, 1, L"Paper size");
    drawDropDown(dc, kPaper, paperText(), !papers_.empty());
    drawLabel(dc, 2, L"Quality");
    drawDropDown(dc, kQuality, qualityText(), !qualities_.empty());
    drawLabel(dc, 3, L"Paper type");
    drawDropDown(dc, kMedia, mediaText(), !media_.empty());
    drawLabel(dc, 4, L"Copies of each");
    drawCopies(dc);
    drawLabel(dc, 5, L"Fit picture to frame");
    drawToggle(dc);

    RECT more = partRect(kMore);
    SelectObject(dc, hot_ == kMore ? linkFont_ : font_);
    SetTextColor(dc, theme_.accent);
    DrawTextW(dc, L"More settings", -1, &more, DT_LEFT | DT_VCENTER | DT_SINGLELINE);
    if (focus_ == kMore) drawFocus(dc, more);

    // Preview and layouts on the right.
    drawPreview(dc);
    drawStrip(dc);

    // Footer.
    RECT footer = {0, client.bottom - scale(kFooterHeight), client.right, client.bottom};
    RECT line = {0, footer.top, client.right, footer.top + std::max(1, scale(1))};
    fillRect(dc, line, theme_.divider);
    RECT name = {scale(kPad), footer.top, partRect(kPrint).left - scale(16), footer.bottom};
    SelectObject(dc, font_);
    SetTextColor(dc, theme_.muted);
    std::wstring summary = name_;
    if (full_.width && full_.height) {
        summary += L"  \x00B7  " + std::to_wstring(full_.width) + L" \x00D7 " + std::to_wstring(full_.height);
    }
    DrawTextW(dc, summary.c_str(), -1, &name, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    drawButtons(dc);
}

// ---------------------------------------------------------------------------
// Actions

int PrintDialog::pages() const {
    return core::pageCount(copies_, core::printLayouts()[static_cast<size_t>(layout_)].perPage());
}

void PrintDialog::setPage(int page) {
    page_ = std::clamp(page, 0, pages() - 1);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void PrintDialog::setCopies(int copies) {
    copies_ = std::clamp(copies, 1, kMaxCopies);
    setPage(page_);
}

void PrintDialog::scrollStripTo(int index) {
    RECT s = strip();
    const int total = static_cast<int>(core::printLayouts().size()) * scale(kCardWidth + kCardGap) - scale(kCardGap);
    const int limit = std::max(0, total - static_cast<int>(s.right - s.left));
    const int left = index * scale(kCardWidth + kCardGap);
    if (left < stripScroll_) stripScroll_ = left;
    if (left + scale(kCardWidth) > stripScroll_ + (s.right - s.left)) {
        stripScroll_ = left + scale(kCardWidth) - (s.right - s.left);
    }
    stripScroll_ = std::clamp(stripScroll_, 0, limit);
}

void PrintDialog::chooseLayout(int index) {
    layout_ = std::clamp(index, 0, static_cast<int>(core::printLayouts().size()) - 1);
    scrollStripTo(layout_);
    setPage(0);
}

void PrintDialog::openMenu(int part) {
    HMENU menu = CreatePopupMenu();
    std::vector<std::wstring> items;
    int current = -1;
    switch (part) {
        case kPrinter:
            items = printers_;
            for (size_t i = 0; i < items.size(); ++i) {
                if (items[i] == settings_.name()) current = static_cast<int>(i);
            }
            break;
        case kPaper:
            for (size_t i = 0; i < papers_.size(); ++i) {
                items.push_back(papers_[i].name);
                if (papers_[i].id == settings_.paper()) current = static_cast<int>(i);
            }
            break;
        case kQuality:
            for (size_t i = 0; i < qualities_.size(); ++i) {
                items.push_back(qualities_[i].name);
                if (qualities_[i].x == settings_.qualityX()) current = static_cast<int>(i);
            }
            break;
        case kMedia:
            for (size_t i = 0; i < media_.size(); ++i) {
                items.push_back(media_[i].name);
                if (media_[i].id == settings_.mediaType()) current = static_cast<int>(i);
            }
            break;
        default:
            break;
    }
    if (items.empty()) {
        DestroyMenu(menu);
        return;
    }
    for (size_t i = 0; i < items.size(); ++i) {
        // Long lists (paper sizes) break into columns rather than scroll.
        UINT flags = MF_STRING | (static_cast<int>(i) == current ? MF_CHECKED : 0);
        if (i > 0 && i % 28 == 0) flags |= MF_MENUBARBREAK;
        AppendMenuW(menu, flags, i + 1, items[i].c_str());
    }
    RECT r = partRect(part);
    POINT corner = {r.left, r.bottom + scale(4)};
    ClientToScreen(hwnd_, &corner);
    pressed_ = part;
    InvalidateRect(hwnd_, nullptr, FALSE);
    const int chosen = static_cast<int>(TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
                                                         corner.x, corner.y, hwnd_, nullptr));
    DestroyMenu(menu);
    pressed_ = kNone;
    if (chosen <= 0) {
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    const size_t i = static_cast<size_t>(chosen - 1);
    switch (part) {
        case kPrinter: settings_.open(printers_[i]); break;
        case kPaper: settings_.setPaper(papers_[i].id); break;
        case kQuality: settings_.setQuality(qualities_[i].x, qualities_[i].y); break;
        case kMedia: settings_.setMediaType(media_[i].id); break;
        default: break;
    }
    loadPrinterOptions();
}

void PrintDialog::activate(int part) {
    switch (part) {
        case kPrinter:
        case kPaper:
        case kQuality:
        case kMedia:
            openMenu(part);
            break;
        case kCopiesUp: setCopies(copies_ + 1); break;
        case kCopiesDown: setCopies(copies_ - 1); break;
        case kFit:
            fill_ = !fill_;
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;
        case kMore:
            if (settings_.showDriverDialog(hwnd_)) loadPrinterOptions();
            break;
        case kPrevPage: setPage(page_ - 1); break;
        case kNextPage: setPage(page_ + 1); break;
        case kPrint: doPrint(); break;
        case kCancel: done_ = true; break;
        default:
            if (part >= kLayoutCard) chooseLayout(part - kLayoutCard);
            break;
    }
}

void PrintDialog::moveFocus(bool forward) {
    const int count = static_cast<int>(std::size(kFocusOrder));
    int index = 0;
    for (int i = 0; i < count; ++i) {
        if (kFocusOrder[i] == focus_) index = i;
    }
    for (int step = 0; step < count; ++step) {
        index = (index + (forward ? 1 : count - 1)) % count;
        const int part = kFocusOrder[index];
        // Skip settings the printer does not offer.
        if ((part == kPaper && papers_.empty()) || (part == kQuality && qualities_.empty()) ||
            (part == kMedia && media_.empty())) {
            continue;
        }
        focus_ = part;
        break;
    }
    showFocus_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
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
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &PrintDialog::windowProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kDialogClass;
    RegisterClassExW(&wc);

    NONCLIENTMETRICSW metrics = {sizeof(metrics)};
    SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, static_cast<UINT>(dpi_));
    LOGFONTW body = metrics.lfMessageFont;
    body.lfHeight = -scale(14);
    font_ = CreateFontIndirectW(&body);
    LOGFONTW small = body;
    small.lfHeight = -scale(12);
    smallFont_ = CreateFontIndirectW(&small);
    LOGFONTW title = body;
    title.lfHeight = -scale(22);
    title.lfWeight = FW_SEMIBOLD;
    titleFont_ = CreateFontIndirectW(&title);
    LOGFONTW link = body;
    link.lfUnderline = TRUE;
    linkFont_ = CreateFontIndirectW(&link);

    // A bare caption, like Windows 11's print dialog: the "Print" heading
    // inside the dialog is the title, so the caption shows no icon or text.
    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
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
    const int x = std::clamp(static_cast<int>(ownerRect.left + ownerRect.right - w) / 2, workLeft,
                             std::max(workLeft, workRight - w));
    const int y = std::clamp(static_cast<int>(ownerRect.top + ownerRect.bottom - h) / 2, workTop,
                             std::max(workTop, workBottom - h));

    hwnd_ = CreateWindowExW(exStyle, kDialogClass, L"Print", style, x, y, w, h, owner, nullptr, wc.hInstance, this);
    if (hwnd_) {
        // The window keeps its "Print" name for screen readers and Alt+Tab;
        // only its drawing in the caption is turned off.
        WTA_OPTIONS options = {WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON | WTNCA_NOSYSMENU,
                               WTNCA_NODRAWCAPTION | WTNCA_NODRAWICON | WTNCA_NOSYSMENU};
        SetWindowThemeAttribute(hwnd_, WTA_NONCLIENT, &options, sizeof(options));
        applyWindowTheme(hwnd_, theme_.dark);
        loadPrinters();
        scrollStripTo(layout_);
        if (printers_.empty()) {
            MessageBoxW(owner, L"No printers are installed.", L"Print", MB_ICONINFORMATION | MB_OK);
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
    }
    if (hwnd_) {
        EnableWindow(owner, FALSE);
        ShowWindow(hwnd_, SW_SHOW);
        SetFocus(hwnd_);
        MSG message;
        while (!done_ && GetMessageW(&message, nullptr, 0, 0) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        EnableWindow(owner, TRUE);
        SetActiveWindow(owner);
        DestroyWindow(hwnd_);
    }
    for (HFONT font : {font_, smallFont_, titleFont_, linkFont_}) {
        if (font) DeleteObject(font);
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
            RECT c;
            GetClientRect(hwnd_, &c);
            HDC dc = CreateCompatibleDC(target);
            HBITMAP bitmap = CreateCompatibleBitmap(target, std::max<LONG>(c.right, 1), std::max<LONG>(c.bottom, 1));
            HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
            HGDIOBJ oldFont = SelectObject(dc, font_);
            paint(dc);
            BitBlt(target, 0, 0, c.right, c.bottom, dc, 0, 0, SRCCOPY);
            SelectObject(dc, oldFont);
            SelectObject(dc, oldBitmap);
            DeleteObject(bitmap);
            DeleteDC(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const int part = partAt(p);
            if (part != hot_) {
                hot_ = part;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            if (!tracking_) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd_, 0};
                tracking_ = TrackMouseEvent(&track) != FALSE;
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            tracking_ = false;
            hot_ = kNone;
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && hot_ == kMore) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;

        case WM_LBUTTONDOWN: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const int part = partAt(p);
            showFocus_ = false;
            if (part == kNone) return 0;
            // Clicking a control also gives it the keyboard focus.
            if (part == kCopiesUp || part == kCopiesDown) focus_ = kCopies;
            else if (part >= kLayoutCard) focus_ = kStrip;
            else if (part != kPrevPage && part != kNextPage) focus_ = part;
            if (part == kPrinter || part == kPaper || part == kQuality || part == kMedia) {
                activate(part); // menus open on press, like Windows' own
                return 0;
            }
            pressed_ = part;
            SetCapture(hwnd_);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            const int pressed = pressed_;
            pressed_ = kNone;
            if (GetCapture() == hwnd_) ReleaseCapture();
            if (pressed != kNone && partAt(p) == pressed) activate(pressed);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEWHEEL: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &p);
            RECT s = strip();
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if (PtInRect(&s, p)) {
                const int total = static_cast<int>(core::printLayouts().size()) * scale(kCardWidth + kCardGap);
                stripScroll_ = std::clamp(stripScroll_ - delta * scale(kCardWidth) / WHEEL_DELTA, 0,
                                          std::max(0, total - static_cast<int>(s.right - s.left)));
                InvalidateRect(hwnd_, nullptr, FALSE);
            } else {
                RECT copies = partRect(kCopies);
                if (PtInRect(&copies, p)) setCopies(copies_ + (delta > 0 ? 1 : -1));
            }
            return 0;
        }

        case WM_KEYDOWN: {
            const bool shift = GetKeyState(VK_SHIFT) < 0;
            switch (wParam) {
                case VK_TAB: moveFocus(!shift); return 0;
                case VK_ESCAPE: done_ = true; return 0;
                case VK_RETURN:
                    if (focus_ == kCancel) done_ = true;
                    else if (focus_ == kPrinter || focus_ == kPaper || focus_ == kQuality || focus_ == kMedia ||
                             focus_ == kMore || focus_ == kFit)
                        activate(focus_);
                    else doPrint();
                    return 0;
                case VK_SPACE:
                    if (focus_ != kCopies && focus_ != kStrip) activate(focus_);
                    return 0;
                case VK_UP:
                case VK_DOWN:
                    if (focus_ == kCopies) setCopies(copies_ + (wParam == VK_UP ? 1 : -1));
                    else if (focus_ == kStrip) chooseLayout(layout_ + (wParam == VK_DOWN ? 1 : -1));
                    return 0;
                case VK_LEFT:
                case VK_RIGHT:
                    if (focus_ == kStrip) chooseLayout(layout_ + (wParam == VK_RIGHT ? 1 : -1));
                    else if (focus_ != kCopies) setPage(page_ + (wParam == VK_RIGHT ? 1 : -1));
                    return 0;
                case VK_PRIOR: setPage(page_ - 1); return 0;
                case VK_NEXT: setPage(page_ + 1); return 0;
                case VK_BACK:
                    if (focus_ == kCopies) setCopies(copies_ / 10);
                    return 0;
                default:
                    break;
            }
            showFocus_ = true;
            break;
        }

        case WM_CHAR:
            // Typing digits into the focused copies box.
            if (focus_ == kCopies && wParam >= L'0' && wParam <= L'9') {
                int next = copies_ * 10 + static_cast<int>(wParam - L'0');
                if (next > kMaxCopies) next = static_cast<int>(wParam - L'0');
                setCopies(std::max(1, next));
            }
            return 0;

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
