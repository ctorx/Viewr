// Persists window placement and the viewer's toggles between runs
// (HKCU\Software\Viewr).
#pragma once

#include <windows.h>

namespace app {

struct Settings {
    RECT bounds = {0, 0, 0, 0}; // restored (non-maximised) position
    bool maximized = false;
    bool boundsValid = false;   // false when nothing usable was stored
    bool infoPanel = false;
    bool playAnimations = true;
};

// Reads the saved settings. `boundsValid` is false when there are none, or
// when the saved rectangle no longer lands on a connected monitor.
Settings loadSettings();

void saveSettings(const Settings& settings);

} // namespace app
