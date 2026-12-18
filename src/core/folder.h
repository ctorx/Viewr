// Folder navigation: which files count as images, the order Explorer shows
// them in, and stepping through them. Free of Windows so the tests can drive it.
#pragma once

#include <set>
#include <string>
#include <vector>

namespace core {

// The lower-cased extension of `path`, including the dot (".jpg"), or an
// empty string when the file name has none.
std::wstring extensionOf(const std::wstring& path);

// The file name part of `path`: everything after the last slash or backslash.
std::wstring fileNameOf(const std::wstring& path);

// The folder part of `path`, without a trailing separator.
std::wstring folderOf(const std::wstring& path);

// Compares file names the way Explorer sorts them: case-insensitively, with
// runs of digits compared by value, so "img2" sorts before "img10". Returns
// <0, 0 or >0.
int naturalCompare(const std::wstring& a, const std::wstring& b);

// Sorts file names with naturalCompare.
void sortNatural(std::vector<std::wstring>& names);

// Steps `delta` places from `index` in a list of `count` items, wrapping
// around at both ends. Returns -1 when the list is empty.
int stepIndex(int index, int delta, int count);

// The set of extensions Viewr opens. Built once at startup from the
// extensions Viewr decodes itself plus whatever the installed codecs report.
class FormatSet {
public:
    void add(const std::wstring& extension); // ".jpg" or "jpg", any case
    bool contains(const std::wstring& path) const;
    const std::set<std::wstring>& extensions() const { return extensions_; }

private:
    std::set<std::wstring> extensions_;
};

// Extensions decoded by the bundled LibRaw.
const std::vector<std::wstring>& rawExtensions();

bool isRawExtension(const std::wstring& extension);

} // namespace core
