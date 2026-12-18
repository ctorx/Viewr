// Entry point. Keeps startup work small: the window appears first and the
// image decodes on a worker thread.
#include "win_app.h"
#include "win_print.h"
#include "win_update.h"

#include <objbase.h>
#include <shellapi.h>

// Version 6 common controls, so message boxes use the modern theme.
#pragma comment(linker,                                                        \
                "/manifestdependency:\"type='win32' "                          \
                "name='Microsoft.Windows.Common-Controls' version='6.0.0.0' "  \
                "processorArchitecture='*' publicKeyToken='6595b64144ccf1df' " \
                "language='*'\"")

namespace {

void enablePerMonitorDpi() {
    using SetContextFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) return;
    auto setContext = reinterpret_cast<SetContextFn>(
        GetProcAddress(user32, "SetProcessDpiAwarenessContext"));
    if (setContext && setContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return;
    SetProcessDPIAware();
}

std::wstring firstCommandLineArgument() {
    int count = 0;
    LPWSTR* arguments = CommandLineToArgvW(GetCommandLineW(), &count);
    std::wstring result;
    if (arguments) {
        if (count > 1) result = arguments[1];
        LocalFree(arguments);
    }
    return result;
}

} // namespace

int APIENTRY wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int showCommand) {
    enablePerMonitorDpi();
    // WIC (codec list, rotation saves on close) and the shell need COM here.
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    app::cleanUpAfterUpdate();
    app::cleanUpPrintFiles();

    int code = 1;
    {
        app::AppWindow window;
        if (window.create(instance, showCommand, firstCommandLineArgument())) {
            code = window.runMessageLoop();
        }
    }
    CoUninitialize();
    return code;
}
