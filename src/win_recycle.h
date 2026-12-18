// Sending an image to the Recycle Bin through the Windows shell.
#pragma once

#include <string>
#include <windows.h>

namespace app {

// Moves `path` to the Recycle Bin the way File Explorer does. The shell asks
// for confirmation only when the Recycle Bin's "Display delete confirmation
// dialog" setting is on, and it reports its own errors (a file in use, a
// drive without a Recycle Bin). Returns true when the file is gone afterwards,
// and false when the user cancelled or the delete failed.
bool recycleFile(HWND owner, const std::wstring& path);

} // namespace app
