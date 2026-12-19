#include "print_layout.h"

#include <algorithm>

namespace core {

const std::vector<PrintLayout>& printLayouts() {
    static const std::vector<PrintLayout> kLayouts = [] {
        std::vector<PrintLayout> list;
        PrintLayout full;
        full.name = L"Full page photo";
        full.fullPage = true;
        list.push_back(full);
        list.push_back(PrintLayout{L"4 x 6 in. (2)", 1, 2, 6.0, 4.0, false, false});
        list.push_back(PrintLayout{L"5 x 7 in. (2)", 1, 2, 7.0, 5.0, false, false});
        list.push_back(PrintLayout{L"8 x 10 in. (1)", 1, 1, 8.0, 10.0, false, false});
        list.push_back(PrintLayout{L"3.5 x 5 in. (4)", 2, 2, 3.5, 5.0, false, false});
        list.push_back(PrintLayout{L"Wallet (9)", 3, 3, 2.5, 3.5, false, false});
        list.push_back(PrintLayout{L"Contact sheet (35)", 5, 7, 1.4, 1.3, false, true});
        return list;
    }();
    return kLayouts;
}

std::vector<RectD> layoutCells(const PrintLayout& layout, double width, double height) {
    std::vector<RectD> cells;
    if (width <= 0 || height <= 0) return cells;
    if (layout.fullPage) {
        cells.push_back(RectD{0, 0, width, height});
        return cells;
    }
    int columns = layout.columns, rows = layout.rows;
    double cellW = layout.cellWidth, cellH = layout.cellHeight;
    if (width > height) { // landscape page: turn the grid
        std::swap(columns, rows);
        std::swap(cellW, cellH);
    }
    const double totalW = columns * cellW + (columns - 1) * kPrintGap;
    const double totalH = rows * cellH + (rows - 1) * kPrintGap;
    const double scale = std::min({1.0, width / totalW, height / totalH});
    const double w = cellW * scale, h = cellH * scale, gap = kPrintGap * scale;
    const double left = (width - totalW * scale) / 2;
    const double top = (height - totalH * scale) / 2;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < columns; ++c) {
            double x = left + c * (w + gap);
            double y = top + r * (h + gap);
            cells.push_back(RectD{x, y, x + w, y + h});
        }
    }
    return cells;
}

Placement placePicture(SizeD image, const RectD& cell, bool fillFrame) {
    Placement p;
    const double cw = cell.width(), ch = cell.height();
    if (image.width <= 0 || image.height <= 0 || cw <= 0 || ch <= 0) return p;
    const bool imageLandscape = image.width > image.height;
    const bool cellLandscape = cw > ch;
    p.rotate = image.width != image.height && cw != ch && imageLandscape != cellLandscape;
    const SizeD shown = p.rotate ? SizeD{image.height, image.width} : image;

    if (fillFrame) {
        // Cover the cell; crop the overflow evenly.
        const double scale = std::max(cw / shown.width, ch / shown.height);
        const double sw = cw / scale, sh = ch / scale;
        const double sx = (shown.width - sw) / 2, sy = (shown.height - sh) / 2;
        p.source = RectD{sx, sy, sx + sw, sy + sh};
        p.dest = cell;
    } else {
        // Fit inside the cell, whole.
        const double scale = std::min(cw / shown.width, ch / shown.height);
        const double dw = shown.width * scale, dh = shown.height * scale;
        const double dx = cell.left + (cw - dw) / 2, dy = cell.top + (ch - dh) / 2;
        p.source = RectD{0, 0, shown.width, shown.height};
        p.dest = RectD{dx, dy, dx + dw, dy + dh};
    }
    return p;
}

int pageCount(int copies, int perPage) {
    if (copies < 1 || perPage < 1) return 1;
    return (copies + perPage - 1) / perPage;
}

int copiesOnPage(int page, int copies, int perPage) {
    if (page < 0 || perPage < 1) return 0;
    return std::clamp(copies - page * perPage, 0, perPage);
}

} // namespace core
