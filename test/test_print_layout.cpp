// Print layouts: cell placement, picture placement, page counts.
#include "../src/core/print_layout.h"
#include "test_framework.h"

#include <cmath>

namespace {
bool near(double a, double b) { return std::fabs(a - b) < 1e-6; }

const core::PrintLayout& layoutNamed(const wchar_t* name) {
    for (const auto& l : core::printLayouts()) {
        if (l.name == name) return l;
    }
    return core::printLayouts()[0];
}
} // namespace

TEST(PrintLayout, OffersTheSevenLayouts) {
    CHECK_EQ(core::printLayouts().size(), size_t(7));
    CHECK_EQ(layoutNamed(L"Wallet (9)").perPage(), 9);
    CHECK_EQ(layoutNamed(L"Contact sheet (35)").perPage(), 35);
    CHECK_TRUE(layoutNamed(L"Contact sheet (35)").captions);
}

TEST(PrintLayout, FullPageFillsThePrintableArea) {
    auto cells = core::layoutCells(core::printLayouts()[0], 8.0, 10.5);
    CHECK_EQ(cells.size(), size_t(1));
    CHECK_TRUE(near(cells[0].width(), 8.0) && near(cells[0].height(), 10.5));
}

TEST(PrintLayout, FourBySixStacksTwoCentredCells) {
    // Letter with quarter-inch margins: 8 x 10.5 printable.
    auto cells = core::layoutCells(layoutNamed(L"4 x 6 in. (2)"), 8.0, 10.5);
    CHECK_EQ(cells.size(), size_t(2));
    CHECK_TRUE(near(cells[0].width(), 6.0) && near(cells[0].height(), 4.0));
    CHECK_TRUE(near(cells[0].left, 1.0));                   // centred across
    CHECK_TRUE(near(cells[1].top - cells[0].bottom, 0.2));  // the gap
    CHECK_TRUE(near(cells[0].top, (10.5 - 8.2) / 2));       // centred down
}

TEST(PrintLayout, OversizedGridsShrinkToFit) {
    // Wallet: 3 x 3.5 in + gaps = 10.9 in tall, more than 10.5.
    auto cells = core::layoutCells(layoutNamed(L"Wallet (9)"), 8.0, 10.5);
    CHECK_EQ(cells.size(), size_t(9));
    CHECK_TRUE(cells.back().bottom <= 10.5 + 1e-9);
    CHECK_TRUE(cells[0].top >= -1e-9);
    // Shrinking keeps the cell shape.
    CHECK_TRUE(near(cells[0].width() / cells[0].height(), 2.5 / 3.5));
}

TEST(PrintLayout, LandscapePagesTurnTheGrid) {
    auto cells = core::layoutCells(layoutNamed(L"4 x 6 in. (2)"), 10.5, 8.0);
    CHECK_EQ(cells.size(), size_t(2));
    CHECK_TRUE(near(cells[0].width(), 4.0) && near(cells[0].height(), 6.0));
    CHECK_TRUE(near(cells[0].top, cells[1].top)); // side by side
}

TEST(PrintLayout, FillFrameCropsEvenly) {
    // A 3:2 landscape picture in a 6 x 4 cell: same shape, no crop.
    core::Placement p = core::placePicture({3000, 2000}, {0, 0, 6, 4}, true);
    CHECK_TRUE(!p.rotate);
    CHECK_TRUE(near(p.source.width(), 3000) && near(p.source.height(), 2000));
    // A square picture in the same cell: crop top and bottom evenly.
    p = core::placePicture({2000, 2000}, {0, 0, 6, 4}, true);
    CHECK_TRUE(!p.rotate);
    CHECK_TRUE(near(p.source.width(), 2000));
    CHECK_TRUE(near(p.source.top, (2000 - 2000 * 4.0 / 6.0) / 2));
}

TEST(PrintLayout, PicturesTurnToMatchTheCell) {
    // A portrait picture in a landscape cell turns.
    core::Placement p = core::placePicture({2000, 3000}, {0, 0, 6, 4}, true);
    CHECK_TRUE(p.rotate);
    CHECK_TRUE(near(p.source.width(), 3000) && near(p.source.height(), 2000));
}

TEST(PrintLayout, WithoutFillTheWholePictureFitsCentred) {
    core::Placement p = core::placePicture({2000, 2000}, {0, 0, 6, 4}, false);
    CHECK_TRUE(near(p.source.width(), 2000) && near(p.source.height(), 2000));
    CHECK_TRUE(near(p.dest.width(), 4) && near(p.dest.height(), 4));
    CHECK_TRUE(near(p.dest.left, 1));
}

TEST(PrintLayout, PagesAndCopies) {
    CHECK_EQ(core::pageCount(1, 2), 1);
    CHECK_EQ(core::pageCount(3, 2), 2);
    CHECK_EQ(core::pageCount(0, 2), 1);
    CHECK_EQ(core::copiesOnPage(0, 3, 2), 2);
    CHECK_EQ(core::copiesOnPage(1, 3, 2), 1);
    CHECK_EQ(core::copiesOnPage(2, 3, 2), 0);
    CHECK_EQ(core::copiesOnPage(0, 1, 9), 1);
}
