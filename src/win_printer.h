// The Windows side of printing: the installed printers and what their drivers
// offer (paper sizes, qualities, paper types), the printer settings
// (DEVMODE) the print dialog edits, and drawing a page of pictures onto a
// printer or a preview.
#pragma once

#include "core/print_layout.h"
#include "core/view_math.h"
#include "decode.h"

#include <string>
#include <vector>
#include <windows.h>

namespace app {

struct PaperOption {
    WORD id = 0;
    std::wstring name;
};

struct QualityOption {
    LONG x = 0;
    LONG y = 0;
    std::wstring name; // "600 x 600 dpi"
};

struct MediaOption {
    DWORD id = 0;
    std::wstring name;
};

// The page in inches: its full size and the part the printer can print on.
struct PageMetrics {
    double width = 8.5;
    double height = 11;
    double printableLeft = 0.25;
    double printableTop = 0.25;
    double printableWidth = 8;
    double printableHeight = 10.5;
};

// One printer and the settings chosen for it.
class PrinterSettings {
public:
    // The installed printers, and which is the default.
    static std::vector<std::wstring> printerNames(std::wstring* defaultName);

    // Loads `name` with its driver's default settings.
    bool open(const std::wstring& name);
    const std::wstring& name() const { return name_; }

    std::vector<PaperOption> papers() const;
    std::vector<QualityOption> qualities() const;
    std::vector<MediaOption> mediaTypes() const;

    WORD paper() const;
    LONG qualityX() const;
    DWORD mediaType() const;
    void setPaper(WORD id);
    void setQuality(LONG x, LONG y);
    void setMediaType(DWORD id);

    // The driver's own settings dialog (the "Options..." link).
    bool showDriverDialog(HWND owner);

    PageMetrics metrics() const;
    // A device context for printing with these settings. The caller deletes it.
    HDC createPrinterDC() const;

private:
    DEVMODEW* devmode() const;
    void merge(); // lets the driver validate and complete the settings

    std::wstring name_;
    std::wstring port_;
    std::vector<uint8_t> devmode_;
};

// A picture ready to print: turned as shown, on white wherever it was
// transparent, as top-down 32-bit pixels.
struct PrintImage {
    uint32_t width = 0;
    uint32_t height = 0;
    std::vector<uint32_t> pixels;
};

PrintImage preparePrintImage(const DecodedImage& image, size_t frame, core::Orientation orientation);
// A smaller copy for the preview, no larger than `maxDimension`.
PrintImage shrinkPrintImage(const PrintImage& image, uint32_t maxDimension);

// What to draw on one page.
struct PageJob {
    const PrintImage* image = nullptr;
    const core::PrintLayout* layout = nullptr;
    PageMetrics page;
    bool fillFrame = true;
    int copies = 1;
    int pageIndex = 0;
    std::wstring caption; // the file name, for contact sheets
};

// Draws one page. Inches map to `dc` units by `unitsPerInchX/Y`, and (0, 0)
// in inches (the printable area's top-left corner) lands at (originX,
// originY) in `dc` units.
void drawPage(HDC dc, const PageJob& job, double originX, double originY, double unitsPerInchX,
              double unitsPerInchY, HFONT captionFont);

// Prints every page of the job on `settings`' printer. Blocking. A non-empty
// `outputFile` sends the printer's output to that file instead.
bool printJob(const PrinterSettings& settings, PageJob job, const std::wstring& documentName,
              std::wstring* error, const std::wstring& outputFile = std::wstring());

} // namespace app
