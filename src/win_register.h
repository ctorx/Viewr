// Making Viewr the default image viewer from inside the app: the same
// per-user (HKCU) registration as scripts\register-viewr.ps1, pointed at the
// running Viewr.exe. No admin rights are needed.
#pragma once

#include <string>

namespace app {

// True when this user's file types point at Viewr.
bool isRegisteredAsDefault();

// Registers Viewr for the common photo formats and every RAW format, adds
// "Open with Viewr" to the right-click menu of images, and adds a Start Menu
// shortcut. Safe to repeat, for instance after moving Viewr.exe.
bool registerAsDefault(std::wstring* error);

// Removes everything registerAsDefault added.
void unregisterAsDefault();

// Opens Windows Settings at Viewr's default-apps page, where the user can
// confirm the defaults Windows did not let an app change by itself.
void openDefaultAppsSettings();

} // namespace app
