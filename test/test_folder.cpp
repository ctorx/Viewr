// Folder navigation: extensions, natural sort and wrap-around stepping.
#include "../src/core/folder.h"
#include "test_framework.h"

TEST(Folder, ExtensionIsLowerCasedWithDot) {
    CHECK_EQ(core::extensionOf(L"C:\\Photos\\IMG_0001.CR2"), std::wstring(L".cr2"));
    CHECK_EQ(core::extensionOf(L"C:\\a.b\\noext"), std::wstring());
    CHECK_EQ(core::extensionOf(L"photo.tar.JPG"), std::wstring(L".jpg"));
}

TEST(Folder, SplitsNameAndFolder) {
    CHECK_EQ(core::fileNameOf(L"C:\\Photos\\a.jpg"), std::wstring(L"a.jpg"));
    CHECK_EQ(core::folderOf(L"C:\\Photos\\a.jpg"), std::wstring(L"C:\\Photos"));
    CHECK_EQ(core::fileNameOf(L"a.jpg"), std::wstring(L"a.jpg"));
}

TEST(Folder, NaturalCompareOrdersNumbersByValue) {
    CHECK_TRUE(core::naturalCompare(L"img2.jpg", L"img10.jpg") < 0);
    CHECK_TRUE(core::naturalCompare(L"img10.jpg", L"img2.jpg") > 0);
    CHECK_TRUE(core::naturalCompare(L"IMG_a.jpg", L"img_B.jpg") < 0);
    CHECK_EQ(core::naturalCompare(L"Same.JPG", L"same.jpg"), 0);
    CHECK_TRUE(core::naturalCompare(L"img1", L"img01") < 0);
    CHECK_TRUE(core::naturalCompare(L"img007", L"img8") < 0);
    CHECK_TRUE(core::naturalCompare(L"a", L"ab") < 0);
}

TEST(Folder, SortNatural) {
    std::vector<std::wstring> names = {L"b10.png", L"B2.png", L"a.png", L"b1.png"};
    core::sortNatural(names);
    CHECK_EQ(names[0], std::wstring(L"a.png"));
    CHECK_EQ(names[1], std::wstring(L"b1.png"));
    CHECK_EQ(names[2], std::wstring(L"B2.png"));
    CHECK_EQ(names[3], std::wstring(L"b10.png"));
}

TEST(Folder, StepIndexWraps) {
    CHECK_EQ(core::stepIndex(0, -1, 5), 4);
    CHECK_EQ(core::stepIndex(4, 1, 5), 0);
    CHECK_EQ(core::stepIndex(2, 1, 5), 3);
    CHECK_EQ(core::stepIndex(0, 1, 0), -1);
    CHECK_EQ(core::stepIndex(0, -7, 5), 3);
}

TEST(Folder, FormatSetMatchesAnyCase) {
    core::FormatSet formats;
    formats.add(L"JPG");
    formats.add(L".Cr2");
    CHECK_TRUE(formats.contains(L"C:\\x\\a.jpg"));
    CHECK_TRUE(formats.contains(L"C:\\x\\a.CR2"));
    CHECK_TRUE(!formats.contains(L"C:\\x\\a.txt"));
    CHECK_TRUE(!formats.contains(L"C:\\x\\jpg"));
    CHECK_TRUE(core::isRawExtension(L".dng"));
    CHECK_TRUE(!core::isRawExtension(L".jpg"));
}
