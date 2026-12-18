#include "win_register.h"

#include "core/folder.h"

#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <vector>
#include <windows.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

const wchar_t* const kProgId = L"Viewr.Image";
const wchar_t* const kAppName = L"Viewr";
const wchar_t* const kClasses = L"Software\\Classes\\";
const wchar_t* const kCapabilities = L"Software\\Viewr\\Capabilities";
const wchar_t* const kAppPaths = L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\Viewr.exe";
const wchar_t* const kContextMenu = L"Software\\Classes\\SystemFileAssociations\\image\\shell\\Viewr.Open";

// Keep in step with $Standard in scripts\register-viewr.ps1.
std::vector<std::wstring> defaultExtensions() {
    std::vector<std::wstring> list = {L".jpg",  L".jpeg", L".jpe", L".jfif", L".png", L".gif",
                                      L".bmp",  L".dib",  L".tif", L".tiff", L".webp", L".heic",
                                      L".heif", L".avif", L".jxr", L".wdp",  L".ico",  L".jxl"};
    for (const std::wstring& raw : core::rawExtensions()) list.push_back(raw);
    return list;
}

std::wstring exePath() {
    wchar_t buffer[MAX_PATH * 2] = {0};
    DWORD length = GetModuleFileNameW(nullptr, buffer, ARRAYSIZE(buffer));
    return std::wstring(buffer, length);
}

bool setString(const std::wstring& key, const wchar_t* name, const std::wstring& value) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                           static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool setEmpty(const std::wstring& key, const wchar_t* name) {
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_NONE, nullptr, 0) == ERROR_SUCCESS;
}

std::wstring readDefault(const std::wstring& key) {
    wchar_t value[256] = {0};
    DWORD size = sizeof(value);
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), nullptr, RRF_RT_REG_SZ, nullptr, value, &size) !=
        ERROR_SUCCESS) {
        return std::wstring();
    }
    return value;
}

// Windows guards the user's choice with a hash, but the key can be deleted;
// Windows then falls back to the association set above.
void clearUserChoice(const std::wstring& extension) {
    std::wstring key = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\" +
                       extension + L"\\UserChoice";
    RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
    RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
}

std::wstring shortcutPath() {
    PWSTR programs = nullptr;
    std::wstring path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Programs, 0, nullptr, &programs))) {
        path = std::wstring(programs) + L"\\Viewr.lnk";
    }
    CoTaskMemFree(programs);
    return path;
}

void createShortcut(const std::wstring& exe) {
    std::wstring path = shortcutPath();
    ComPtr<IShellLinkW> link;
    ComPtr<IPersistFile> file;
    if (path.empty() || FAILED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                                IID_PPV_ARGS(&link)))) {
        return;
    }
    link->SetPath(exe.c_str());
    link->SetWorkingDirectory(core::folderOf(exe).c_str());
    link->SetIconLocation(exe.c_str(), 0);
    link->SetDescription(L"Viewr - fast image viewer");
    if (SUCCEEDED(link.As(&file))) file->Save(path.c_str(), TRUE);
}

} // namespace

bool isRegisteredAsDefault() {
    return readDefault(std::wstring(kClasses) + L".jpg") == kProgId;
}

bool registerAsDefault(std::wstring* error) {
    const std::wstring exe = exePath();
    const std::wstring open = L"\"" + exe + L"\" \"%1\"";
    const std::wstring icon = L"\"" + exe + L"\",0";
    const std::wstring progId = std::wstring(kClasses) + kProgId;

    bool ok = setString(progId, nullptr, L"Viewr Image") &&
              setString(progId + L"\\DefaultIcon", nullptr, icon) &&
              setString(progId + L"\\shell", nullptr, L"open") &&
              setString(progId + L"\\shell\\open", nullptr, L"Open with Viewr") &&
              setString(progId + L"\\shell\\open\\command", nullptr, open);
    // The "Open with" picker, and Settings > Default apps.
    std::wstring application = std::wstring(kClasses) + L"Applications\\Viewr.exe";
    ok = ok && setString(application + L"\\shell\\open\\command", nullptr, open) &&
         setString(application, L"FriendlyAppName", kAppName) &&
         setString(kCapabilities, L"ApplicationName", kAppName) &&
         setString(kCapabilities, L"ApplicationDescription", L"Fast image viewer") &&
         setString(L"Software\\RegisteredApplications", kAppName, kCapabilities);
    if (!ok) {
        *error = L"Windows didn't let Viewr write its registration.";
        return false;
    }

    for (const std::wstring& ext : defaultExtensions()) {
        setString(std::wstring(kCapabilities) + L"\\FileAssociations", ext.c_str(), kProgId);
        setString(std::wstring(kClasses) + ext, nullptr, kProgId);
        setEmpty(std::wstring(kClasses) + ext + L"\\OpenWithProgids", kProgId);
        clearUserChoice(ext);
    }

    // "Open with Viewr" on every image, whatever its default app.
    setString(kContextMenu, nullptr, L"Open with Viewr");
    setString(kContextMenu, L"Icon", icon);
    setString(std::wstring(kContextMenu) + L"\\command", nullptr, open);

    // Start search and Win+R.
    createShortcut(exe);
    setString(kAppPaths, nullptr, exe);
    setString(kAppPaths, L"Path", core::folderOf(exe));

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    return true;
}

void unregisterAsDefault() {
    RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(kClasses) + kProgId).c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, (std::wstring(kClasses) + L"Applications\\Viewr.exe").c_str());
    RegDeleteTreeW(HKEY_CURRENT_USER, kCapabilities);
    RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", kAppName);
    RegDeleteTreeW(HKEY_CURRENT_USER, kContextMenu);
    RegDeleteTreeW(HKEY_CURRENT_USER, kAppPaths);
    std::wstring shortcut = shortcutPath();
    if (!shortcut.empty()) DeleteFileW(shortcut.c_str());

    for (const std::wstring& ext : defaultExtensions()) {
        std::wstring key = std::wstring(kClasses) + ext;
        // Only clear an extension's default if it still points at Viewr.
        if (readDefault(key) == kProgId) {
            RegDeleteKeyValueW(HKEY_CURRENT_USER, key.c_str(), nullptr);
            clearUserChoice(ext);
        }
        RegDeleteKeyValueW(HKEY_CURRENT_USER, (key + L"\\OpenWithProgids").c_str(), kProgId);
    }
    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}

void openDefaultAppsSettings() {
    ShellExecuteW(nullptr, L"open", L"ms-settings:defaultapps?registeredAppUser=Viewr", nullptr,
                  nullptr, SW_SHOWNORMAL);
}

} // namespace app
