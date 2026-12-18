#include "win_settings.h"

namespace app {
namespace {

const wchar_t* const kKeyPath = L"Software\\Viewr";

bool readDword(HKEY key, const wchar_t* name, DWORD* value) {
    DWORD size = sizeof(DWORD);
    DWORD type = 0;
    return RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(value),
                            &size) == ERROR_SUCCESS &&
           type == REG_DWORD;
}

void writeDword(HKEY key, const wchar_t* name, DWORD value) {
    RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value),
                   sizeof(value));
}

// Guards against restoring onto a monitor that is no longer attached.
bool isOnScreen(const RECT& bounds) {
    if (bounds.right - bounds.left < 200 || bounds.bottom - bounds.top < 150) return false;
    return MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL) != nullptr;
}

} // namespace

Settings loadSettings() {
    Settings settings;
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kKeyPath, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) {
        return settings;
    }

    DWORD value = 0;
    if (readDword(key, L"InfoPanel", &value)) settings.infoPanel = value != 0;
    if (readDword(key, L"PlayAnimations", &value)) settings.playAnimations = value != 0;

    DWORD left = 0, top = 0, width = 0, height = 0, maximized = 0;
    bool haveAll = readDword(key, L"WindowLeft", &left) && readDword(key, L"WindowTop", &top) &&
                   readDword(key, L"WindowWidth", &width) &&
                   readDword(key, L"WindowHeight", &height);
    readDword(key, L"WindowMaximized", &maximized);
    RegCloseKey(key);

    if (!haveAll) return settings;
    settings.bounds.left = static_cast<LONG>(static_cast<int>(left));
    settings.bounds.top = static_cast<LONG>(static_cast<int>(top));
    settings.bounds.right = settings.bounds.left + static_cast<LONG>(width);
    settings.bounds.bottom = settings.bounds.top + static_cast<LONG>(height);
    settings.maximized = maximized != 0;
    settings.boundsValid = isOnScreen(settings.bounds);
    return settings;
}

void saveSettings(const Settings& settings) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kKeyPath, 0, nullptr, REG_OPTION_NON_VOLATILE,
                        KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return;
    }
    if (settings.boundsValid) {
        writeDword(key, L"WindowLeft", static_cast<DWORD>(settings.bounds.left));
        writeDword(key, L"WindowTop", static_cast<DWORD>(settings.bounds.top));
        writeDword(key, L"WindowWidth",
                   static_cast<DWORD>(settings.bounds.right - settings.bounds.left));
        writeDword(key, L"WindowHeight",
                   static_cast<DWORD>(settings.bounds.bottom - settings.bounds.top));
        writeDword(key, L"WindowMaximized", settings.maximized ? 1 : 0);
    }
    writeDword(key, L"InfoPanel", settings.infoPanel ? 1 : 0);
    writeDword(key, L"PlayAnimations", settings.playAnimations ? 1 : 0);
    RegCloseKey(key);
}

} // namespace app
