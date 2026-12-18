#include "folder.h"

#include <algorithm>
#include <cwctype>

namespace core {

std::wstring extensionOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    size_t dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) {
        return std::wstring();
    }
    std::wstring ext = path.substr(dot);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
    return ext;
}

std::wstring fileNameOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? path : path.substr(slash + 1);
}

std::wstring folderOf(const std::wstring& path) {
    size_t slash = path.find_last_of(L"\\/");
    return slash == std::wstring::npos ? std::wstring() : path.substr(0, slash);
}

int naturalCompare(const std::wstring& a, const std::wstring& b) {
    size_t i = 0;
    size_t j = 0;
    while (i < a.size() && j < b.size()) {
        bool digitA = std::iswdigit(a[i]) != 0;
        bool digitB = std::iswdigit(b[j]) != 0;
        if (digitA && digitB) {
            // Compare the digit runs by value: skip leading zeros, then the
            // longer run is larger, then compare digit by digit.
            size_t startA = i;
            size_t startB = j;
            while (i < a.size() && std::iswdigit(a[i])) ++i;
            while (j < b.size() && std::iswdigit(b[j])) ++j;
            size_t zA = startA;
            size_t zB = startB;
            while (zA + 1 < i && a[zA] == L'0') ++zA;
            while (zB + 1 < j && b[zB] == L'0') ++zB;
            size_t lenA = i - zA;
            size_t lenB = j - zB;
            if (lenA != lenB) return lenA < lenB ? -1 : 1;
            for (size_t k = 0; k < lenA; ++k) {
                if (a[zA + k] != b[zB + k]) return a[zA + k] < b[zB + k] ? -1 : 1;
            }
            // Equal values: fewer leading zeros sorts first ("1" before "01").
            size_t runA = i - startA;
            size_t runB = j - startB;
            if (runA != runB) return runA < runB ? -1 : 1;
            continue;
        }
        wchar_t ca = static_cast<wchar_t>(std::towlower(a[i]));
        wchar_t cb = static_cast<wchar_t>(std::towlower(b[j]));
        if (ca != cb) return ca < cb ? -1 : 1;
        ++i;
        ++j;
    }
    if (i < a.size()) return 1;
    if (j < b.size()) return -1;
    return 0;
}

void sortNatural(std::vector<std::wstring>& names) {
    std::stable_sort(names.begin(), names.end(), [](const std::wstring& x, const std::wstring& y) {
        return naturalCompare(x, y) < 0;
    });
}

int stepIndex(int index, int delta, int count) {
    if (count <= 0) return -1;
    long long next = (static_cast<long long>(index) + delta) % count;
    if (next < 0) next += count;
    return static_cast<int>(next);
}

void FormatSet::add(const std::wstring& extension) {
    if (extension.empty()) return;
    std::wstring ext = extension[0] == L'.' ? extension : L"." + extension;
    for (wchar_t& c : ext) c = static_cast<wchar_t>(std::towlower(c));
    extensions_.insert(ext);
}

bool FormatSet::contains(const std::wstring& path) const {
    std::wstring ext = extensionOf(path);
    return !ext.empty() && extensions_.count(ext) != 0;
}

const std::vector<std::wstring>& rawExtensions() {
    static const std::vector<std::wstring> kRaw = {
        L".3fr", L".ari", L".arw", L".bay", L".cap", L".cr2", L".cr3", L".crw", L".dcr",
        L".dcs",  L".dng", L".drf", L".eip", L".erf", L".fff", L".iiq", L".k25", L".kdc",
        L".mdc",  L".mef", L".mos", L".mrw", L".nef", L".nrw", L".orf", L".pef", L".ptx",
        L".pxn",  L".r3d", L".raf", L".raw", L".rw2", L".rwl", L".rwz", L".sr2", L".srf",
        L".srw",  L".x3f",
    };
    return kRaw;
}

bool isRawExtension(const std::wstring& extension) {
    const auto& raw = rawExtensions();
    return std::find(raw.begin(), raw.end(), extension) != raw.end();
}

} // namespace core
