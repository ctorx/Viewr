#include "win_printer.h"

#include <algorithm>
#include <cstring>
#include <wincodec.h>
#include <winspool.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

// Driver capability names come in fixed 64-character slots.
constexpr size_t kNameSlot = 64;

// Holds an open printer handle for the length of a scope.
struct OpenedPrinter {
    HANDLE handle = nullptr;
    explicit OpenedPrinter(const std::wstring& name) {
        OpenPrinterW(const_cast<LPWSTR>(name.c_str()), &handle, nullptr);
    }
    ~OpenedPrinter() {
        if (handle) ClosePrinter(handle);
    }
    OpenedPrinter(const OpenedPrinter&) = delete;
    OpenedPrinter& operator=(const OpenedPrinter&) = delete;
};

std::vector<std::wstring> slotNames(const std::vector<wchar_t>& buffer, size_t count) {
    std::vector<std::wstring> names;
    for (size_t i = 0; i < count; ++i) {
        const wchar_t* start = buffer.data() + i * kNameSlot;
        names.emplace_back(start, wcsnlen(start, kNameSlot));
    }
    return names;
}

// Copies the `source` rectangle out of `image` as its own top-down pixels.
std::vector<uint32_t> crop(const PrintImage& image, int x, int y, int w, int h) {
    std::vector<uint32_t> out(static_cast<size_t>(w) * h);
    for (int row = 0; row < h; ++row) {
        std::memcpy(&out[static_cast<size_t>(row) * w],
                    &image.pixels[static_cast<size_t>(y + row) * image.width + x],
                    static_cast<size_t>(w) * 4);
    }
    return out;
}

} // namespace

std::vector<std::wstring> PrinterSettings::printerNames(std::wstring* defaultName) {
    std::vector<std::wstring> names;
    DWORD needed = 0, returned = 0;
    const DWORD flags = PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS;
    EnumPrintersW(flags, nullptr, 4, nullptr, 0, &needed, &returned);
    if (needed) {
        std::vector<uint8_t> buffer(needed);
        if (EnumPrintersW(flags, nullptr, 4, buffer.data(), needed, &needed, &returned)) {
            auto* info = reinterpret_cast<PRINTER_INFO_4W*>(buffer.data());
            for (DWORD i = 0; i < returned; ++i) names.push_back(info[i].pPrinterName);
        }
    }
    if (defaultName) {
        wchar_t name[512] = {0};
        DWORD size = ARRAYSIZE(name);
        *defaultName = GetDefaultPrinterW(name, &size) ? name : L"";
    }
    return names;
}

bool PrinterSettings::open(const std::wstring& name) {
    OpenedPrinter printer(name);
    if (!printer.handle) return false;
    LONG size = DocumentPropertiesW(nullptr, printer.handle, const_cast<LPWSTR>(name.c_str()),
                                    nullptr, nullptr, 0);
    if (size <= 0) return false;
    std::vector<uint8_t> settings(static_cast<size_t>(size));
    if (DocumentPropertiesW(nullptr, printer.handle, const_cast<LPWSTR>(name.c_str()),
                            reinterpret_cast<DEVMODEW*>(settings.data()), nullptr,
                            DM_OUT_BUFFER) != IDOK) {
        return false;
    }
    std::wstring port;
    DWORD needed = 0;
    GetPrinterW(printer.handle, 2, nullptr, 0, &needed);
    if (needed) {
        std::vector<uint8_t> buffer(needed);
        if (GetPrinterW(printer.handle, 2, buffer.data(), needed, &needed)) {
            auto* info = reinterpret_cast<PRINTER_INFO_2W*>(buffer.data());
            if (info->pPortName) port = info->pPortName;
        }
    }
    name_ = name;
    port_ = port;
    devmode_ = std::move(settings);
    // Viewr lays out the copies itself.
    devmode()->dmCopies = 1;
    devmode()->dmFields |= DM_COPIES;
    merge();
    return true;
}

DEVMODEW* PrinterSettings::devmode() const {
    return devmode_.empty() ? nullptr
                            : reinterpret_cast<DEVMODEW*>(const_cast<uint8_t*>(devmode_.data()));
}

void PrinterSettings::merge() {
    if (devmode_.empty()) return;
    OpenedPrinter printer(name_);
    if (!printer.handle) return;
    std::vector<uint8_t> in = devmode_;
    DocumentPropertiesW(nullptr, printer.handle, const_cast<LPWSTR>(name_.c_str()), devmode(),
                        reinterpret_cast<DEVMODEW*>(in.data()), DM_IN_BUFFER | DM_OUT_BUFFER);
}

std::vector<PaperOption> PrinterSettings::papers() const {
    std::vector<PaperOption> options;
    int count = DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_PAPERS, nullptr, devmode());
    if (count <= 0) return options;
    std::vector<WORD> ids(static_cast<size_t>(count));
    std::vector<wchar_t> names(static_cast<size_t>(count) * kNameSlot + 1, L'\0');
    DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_PAPERS, reinterpret_cast<LPWSTR>(ids.data()), devmode());
    DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_PAPERNAMES, names.data(), devmode());
    std::vector<std::wstring> labels = slotNames(names, static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) options.push_back(PaperOption{ids[static_cast<size_t>(i)], labels[static_cast<size_t>(i)]});
    return options;
}

std::vector<QualityOption> PrinterSettings::qualities() const {
    std::vector<QualityOption> options;
    int count = DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_ENUMRESOLUTIONS, nullptr, devmode());
    if (count <= 0) return options;
    std::vector<LONG> pairs(static_cast<size_t>(count) * 2);
    DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_ENUMRESOLUTIONS,
                        reinterpret_cast<LPWSTR>(pairs.data()), devmode());
    for (int i = 0; i < count; ++i) {
        LONG x = pairs[static_cast<size_t>(i) * 2], y = pairs[static_cast<size_t>(i) * 2 + 1];
        bool seen = false;
        for (const auto& o : options) seen = seen || (o.x == x && o.y == y);
        if (seen || x <= 0 || y <= 0) continue;
        options.push_back(QualityOption{x, y, std::to_wstring(x) + L" x " + std::to_wstring(y) + L" dpi"});
    }
    return options;
}

std::vector<MediaOption> PrinterSettings::mediaTypes() const {
    std::vector<MediaOption> options;
    int count = DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_MEDIATYPES, nullptr, devmode());
    if (count <= 0) return options;
    std::vector<DWORD> ids(static_cast<size_t>(count));
    std::vector<wchar_t> names(static_cast<size_t>(count) * kNameSlot + 1, L'\0');
    DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_MEDIATYPES, reinterpret_cast<LPWSTR>(ids.data()), devmode());
    if (DeviceCapabilitiesW(name_.c_str(), port_.c_str(), DC_MEDIATYPENAMES, names.data(), devmode()) <= 0) {
        return options;
    }
    std::vector<std::wstring> labels = slotNames(names, static_cast<size_t>(count));
    for (int i = 0; i < count; ++i) options.push_back(MediaOption{ids[static_cast<size_t>(i)], labels[static_cast<size_t>(i)]});
    return options;
}

WORD PrinterSettings::paper() const { return devmode() ? static_cast<WORD>(devmode()->dmPaperSize) : 0; }

LONG PrinterSettings::qualityX() const {
    return devmode() && devmode()->dmPrintQuality > 0 ? devmode()->dmPrintQuality : 0;
}

DWORD PrinterSettings::mediaType() const { return devmode() ? devmode()->dmMediaType : 0; }

void PrinterSettings::setPaper(WORD id) {
    if (!devmode()) return;
    devmode()->dmPaperSize = static_cast<short>(id);
    devmode()->dmFields |= DM_PAPERSIZE;
    devmode()->dmFields &= ~static_cast<DWORD>(DM_PAPERLENGTH | DM_PAPERWIDTH | DM_FORMNAME);
    merge();
}

void PrinterSettings::setQuality(LONG x, LONG y) {
    if (!devmode()) return;
    devmode()->dmPrintQuality = static_cast<short>(x);
    devmode()->dmYResolution = static_cast<short>(y);
    devmode()->dmFields |= DM_PRINTQUALITY | DM_YRESOLUTION;
    merge();
}

void PrinterSettings::setMediaType(DWORD id) {
    if (!devmode()) return;
    devmode()->dmMediaType = id;
    devmode()->dmFields |= DM_MEDIATYPE;
    merge();
}

bool PrinterSettings::showDriverDialog(HWND owner) {
    OpenedPrinter printer(name_);
    if (!printer.handle || devmode_.empty()) return false;
    std::vector<uint8_t> in = devmode_;
    LONG result = DocumentPropertiesW(owner, printer.handle, const_cast<LPWSTR>(name_.c_str()), devmode(),
                                      reinterpret_cast<DEVMODEW*>(in.data()),
                                      DM_IN_BUFFER | DM_OUT_BUFFER | DM_IN_PROMPT);
    if (result != IDOK) {
        devmode_ = in;
        return false;
    }
    devmode()->dmCopies = 1;
    return true;
}

PageMetrics PrinterSettings::metrics() const {
    PageMetrics m;
    HDC ic = CreateICW(L"WINSPOOL", name_.c_str(), nullptr, devmode());
    if (!ic) return m;
    const double dpiX = GetDeviceCaps(ic, LOGPIXELSX), dpiY = GetDeviceCaps(ic, LOGPIXELSY);
    if (dpiX > 0 && dpiY > 0) {
        m.width = GetDeviceCaps(ic, PHYSICALWIDTH) / dpiX;
        m.height = GetDeviceCaps(ic, PHYSICALHEIGHT) / dpiY;
        m.printableLeft = GetDeviceCaps(ic, PHYSICALOFFSETX) / dpiX;
        m.printableTop = GetDeviceCaps(ic, PHYSICALOFFSETY) / dpiY;
        m.printableWidth = GetDeviceCaps(ic, HORZRES) / dpiX;
        m.printableHeight = GetDeviceCaps(ic, VERTRES) / dpiY;
    }
    DeleteDC(ic);
    return m;
}

HDC PrinterSettings::createPrinterDC() const {
    return CreateDCW(L"WINSPOOL", name_.c_str(), nullptr, devmode());
}

PrintImage preparePrintImage(const DecodedImage& image, size_t frame, core::Orientation orientation) {
    PrintImage out;
    if (!image.ok() || frame >= image.frames.size()) return out;
    out.pixels = core::orientPixels(reinterpret_cast<const uint32_t*>(image.frames[frame].pixels.data()),
                                    image.width, image.height, orientation, &out.width, &out.height);
    // Premultiplied colour over white paper: c + (255 - alpha).
    for (uint32_t& p : out.pixels) {
        uint32_t a = p >> 24;
        if (a == 255) continue;
        uint32_t add = 255 - a;
        uint32_t b = std::min<uint32_t>(255, (p & 0xFF) + add);
        uint32_t g = std::min<uint32_t>(255, ((p >> 8) & 0xFF) + add);
        uint32_t r = std::min<uint32_t>(255, ((p >> 16) & 0xFF) + add);
        p = 0xFF000000u | (r << 16) | (g << 8) | b;
    }
    return out;
}

PrintImage shrinkPrintImage(const PrintImage& image, uint32_t maxDimension) {
    uint32_t longest = std::max(image.width, image.height);
    if (longest <= maxDimension || longest == 0) return image;
    double scale = static_cast<double>(maxDimension) / longest;
    uint32_t w = std::max(1u, static_cast<uint32_t>(image.width * scale));
    uint32_t h = std::max(1u, static_cast<uint32_t>(image.height * scale));

    PrintImage out;
    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateBitmapFromMemory(image.width, image.height, GUID_WICPixelFormat32bppBGR,
                                               image.width * 4, static_cast<UINT>(image.pixels.size() * 4),
                                               reinterpret_cast<BYTE*>(const_cast<uint32_t*>(image.pixels.data())),
                                               &bitmap)) ||
        FAILED(factory->CreateBitmapScaler(&scaler)) ||
        FAILED(scaler->Initialize(bitmap.Get(), w, h, WICBitmapInterpolationModeFant))) {
        return image;
    }
    out.width = w;
    out.height = h;
    out.pixels.resize(static_cast<size_t>(w) * h);
    if (FAILED(scaler->CopyPixels(nullptr, w * 4, static_cast<UINT>(out.pixels.size() * 4),
                                  reinterpret_cast<BYTE*>(out.pixels.data())))) {
        return image;
    }
    return out;
}

void drawPage(HDC dc, const PageJob& job, double originX, double originY, double unitsPerInchX,
              double unitsPerInchY, HFONT captionFont) {
    if (!job.image || !job.layout || job.image->pixels.empty()) return;
    const core::PrintLayout& layout = *job.layout;
    std::vector<core::RectD> cells =
        core::layoutCells(layout, job.page.printableWidth, job.page.printableHeight);
    const int count = std::min<int>(core::copiesOnPage(job.pageIndex, job.copies, layout.perPage()),
                                    static_cast<int>(cells.size()));
    if (count <= 0) return;

    // Every cell has the same shape, so one placement and one crop serve all.
    auto pictureArea = [&](const core::RectD& cell) {
        core::RectD area = cell;
        if (layout.captions) area.bottom = std::max(area.top, area.bottom - core::kCaptionHeight);
        return area;
    };
    const core::SizeD size{static_cast<double>(job.image->width), static_cast<double>(job.image->height)};
    core::Placement first = core::placePicture(size, pictureArea(cells[0]), job.fillFrame);
    PrintImage turned;
    const PrintImage* source = job.image;
    if (first.rotate) {
        turned.pixels = core::orientPixels(job.image->pixels.data(), job.image->width, job.image->height,
                                           core::Orientation{false, 1}, &turned.width, &turned.height);
        source = &turned;
    }
    int sx = std::clamp(static_cast<int>(first.source.left + 0.5), 0, static_cast<int>(source->width) - 1);
    int sy = std::clamp(static_cast<int>(first.source.top + 0.5), 0, static_cast<int>(source->height) - 1);
    int sw = std::clamp(static_cast<int>(first.source.width() + 0.5), 1, static_cast<int>(source->width) - sx);
    int sh = std::clamp(static_cast<int>(first.source.height() + 0.5), 1, static_cast<int>(source->height) - sy);
    std::vector<uint32_t> cropped = crop(*source, sx, sy, sw, sh);

    BITMAPINFO info = {};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = sw;
    info.bmiHeader.biHeight = -sh; // top-down
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    SetStretchBltMode(dc, HALFTONE);
    SetBrushOrgEx(dc, 0, 0, nullptr);
    for (int i = 0; i < count; ++i) {
        const core::RectD& cell = cells[static_cast<size_t>(i)];
        core::Placement p = core::placePicture(size, pictureArea(cell), job.fillFrame);
        int dx = static_cast<int>(originX + p.dest.left * unitsPerInchX + 0.5);
        int dy = static_cast<int>(originY + p.dest.top * unitsPerInchY + 0.5);
        int dw = std::max(1, static_cast<int>(p.dest.width() * unitsPerInchX + 0.5));
        int dh = std::max(1, static_cast<int>(p.dest.height() * unitsPerInchY + 0.5));
        StretchDIBits(dc, dx, dy, dw, dh, 0, 0, sw, sh, cropped.data(), &info, DIB_RGB_COLORS, SRCCOPY);

        if (layout.captions && !job.caption.empty() && captionFont) {
            RECT text = {static_cast<LONG>(originX + cell.left * unitsPerInchX),
                         static_cast<LONG>(originY + (cell.bottom - core::kCaptionHeight) * unitsPerInchY),
                         static_cast<LONG>(originX + cell.right * unitsPerInchX),
                         static_cast<LONG>(originY + cell.bottom * unitsPerInchY)};
            HGDIOBJ old = SelectObject(dc, captionFont);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(0, 0, 0));
            DrawTextW(dc, job.caption.c_str(), -1, &text,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(dc, old);
        }
    }
}

bool printJob(const PrinterSettings& settings, PageJob job, const std::wstring& documentName,
              std::wstring* error, const std::wstring& outputFile) {
    HDC dc = settings.createPrinterDC();
    if (!dc) {
        *error = L"Windows couldn't connect to the printer.";
        return false;
    }
    const double dpiX = GetDeviceCaps(dc, LOGPIXELSX), dpiY = GetDeviceCaps(dc, LOGPIXELSY);
    job.page.printableWidth = GetDeviceCaps(dc, HORZRES) / dpiX;
    job.page.printableHeight = GetDeviceCaps(dc, VERTRES) / dpiY;

    LOGFONTW font = {};
    font.lfHeight = -static_cast<LONG>(core::kCaptionHeight * 0.6 * dpiY);
    wcsncpy_s(font.lfFaceName, L"Segoe UI", _TRUNCATE);
    HFONT captionFont = CreateFontIndirectW(&font);

    DOCINFOW doc = {sizeof(doc)};
    doc.lpszDocName = documentName.c_str();
    if (!outputFile.empty()) doc.lpszOutput = outputFile.c_str();
    bool ok = StartDocW(dc, &doc) > 0;
    const int pages = core::pageCount(job.copies, job.layout->perPage());
    for (int page = 0; ok && page < pages; ++page) {
        job.pageIndex = page;
        ok = StartPage(dc) > 0;
        if (ok) {
            // The printer's (0, 0) is the printable area's top-left corner.
            drawPage(dc, job, 0, 0, dpiX, dpiY, captionFont);
            ok = EndPage(dc) > 0;
        }
    }
    if (ok) ok = EndDoc(dc) > 0;
    else AbortDoc(dc);
    DeleteObject(captionFont);
    DeleteDC(dc);
    if (!ok) *error = L"The printer stopped the job.";
    return ok;
}

} // namespace app
