// Print layouts in the manner of Windows' Print Pictures dialog: where each
// copy of a picture goes on the page, how it is cropped or fitted, and how
// many pages the copies take. Platform-free and tested. Lengths are inches.
#pragma once

#include "view_math.h"

#include <string>
#include <vector>

namespace core {

struct PrintLayout {
    std::wstring name;     // "4 x 6 in. (2)"
    int columns = 1;       // on a portrait page
    int rows = 1;
    double cellWidth = 0;  // inches, on a portrait page
    double cellHeight = 0;
    bool fullPage = false; // one picture filling the printable area
    bool captions = false; // contact sheet: the file name under each picture
    int perPage() const { return columns * rows; }
};

// The layouts offered, in the order the dialog lists them.
const std::vector<PrintLayout>& printLayouts();

// The space between pictures on a multi-picture page, in inches.
constexpr double kPrintGap = 0.2;
// The height of a contact sheet caption, in inches.
constexpr double kCaptionHeight = 0.18;

// The cells of `layout` on a printable area `width` by `height` inches, with
// (0, 0) at its top-left corner. On a landscape page the grid turns with it.
// Grids larger than the area shrink to fit; all are centred.
std::vector<RectD> layoutCells(const PrintLayout& layout, double width, double height);

// Where a picture lands in a cell.
struct Placement {
    bool rotate = false; // turn the picture a quarter clockwise to match the cell
    RectD source;        // the part of the (turned) picture to print, in its pixels
    RectD dest;          // where it goes, in the cell's units
};

// Places a picture of `image` pixels in `cell`. The picture turns when its
// shape and the cell's differ (one landscape, the other portrait). With
// `fillFrame` it covers the cell and is cropped evenly on the long side;
// without it, it fits inside the cell whole and is centred.
Placement placePicture(SizeD image, const RectD& cell, bool fillFrame);

// Pages needed for `copies` copies at `perPage` to a page.
int pageCount(int copies, int perPage);

// How many copies go on page `page` (from 0).
int copiesOnPage(int page, int copies, int perPage);

} // namespace core
