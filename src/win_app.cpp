#include "win_app.h"

#include "rotate_save.h"
#include "win_clipboard.h"
#include "win_print.h"
#include "win_recycle.h"
#include "win_register.h"

#include <algorithm>
#include <shellapi.h>
#include <shlobj.h>
#include <thread>
#include <windowsx.h>

namespace app {
namespace {

const wchar_t* const kClassName = L"ViewrWindow";
const wchar_t* const kAppTitle = L"Viewr";
const wchar_t* const kProjectUrl = L"https://github.com/ctorx/Viewr";

constexpr UINT WM_APP_DECODED = WM_APP + 1;
constexpr UINT WM_APP_UPDATE_CHECKED = WM_APP + 2;
constexpr UINT WM_APP_UPDATE_DOWNLOADED = WM_APP + 3;
constexpr UINT WM_APP_ROTATION_SAVED = WM_APP + 4;

// The image shape the info panel leaves room for: 3:2 landscape.
constexpr double kPanelAspect = 3.0 / 2.0;

// How far ahead and behind the current image to keep decoded.
constexpr int kPrefetchAhead = 2;
constexpr int kPrefetchBehind = 1;

struct DownloadResult {
    std::wstring path;
    std::wstring error;
};

struct RotationResult {
    std::wstring path;
    bool ok = false;
    std::wstring error;
    ULONGLONG writeTime = 0;
};

std::wstring widen(const std::string& text) {
    if (text.empty()) return std::wstring();
    int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &out[0], length);
    return out;
}

bool samePath(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

int windowDpi(HWND hwnd) {
    UINT dpi = GetDpiForWindow(hwnd);
    return dpi ? static_cast<int>(dpi) : 96;
}

ULONGLONG lastWriteTime(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA data = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &data)) return 0;
    return (static_cast<ULONGLONG>(data.ftLastWriteTime.dwHighDateTime) << 32) |
           data.ftLastWriteTime.dwLowDateTime;
}

ULONGLONG toULong(const FILETIME& time) {
    return (static_cast<ULONGLONG>(time.dwHighDateTime) << 32) | time.dwLowDateTime;
}

void fillRect(HDC dc, const RECT& rect, COLORREF color) {
    SetDCBrushColor(dc, color);
    FillRect(dc, &rect, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
}

} // namespace

bool AppWindow::create(HINSTANCE instance, int showCommand, const std::wstring& path) {
    instance_ = instance;
    settings_ = loadSettings();
    enableDarkModeSupport();

    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &AppWindow::windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON),
                                               GetSystemMetrics(SM_CYSMICON), 0));
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc)) return false;

    fileMenu_ = CreatePopupMenu();
    AppendMenuW(fileMenu_, MF_STRING, kCmdPrint, L"&Print...\tCtrl+P");
    AppendMenuW(fileMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(fileMenu_, MF_STRING, kCmdExit, L"E&xit");
    viewMenu_ = CreatePopupMenu();
    AppendMenuW(viewMenu_, MF_STRING, kCmdToggleInfo, L"Show &Image Info\tI");
    AppendMenuW(viewMenu_, MF_STRING, kCmdToggleAnimations, L"&Play Animations");
    AppendMenuW(viewMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(viewMenu_, MF_STRING, kCmdFullScreen, L"&Full Screen\tF11");
    aboutMenu_ = CreatePopupMenu();
    AppendMenuW(aboutMenu_, MF_STRING, kCmdCheckUpdates, L"Check for &Updates...");
    AppendMenuW(aboutMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(aboutMenu_, MF_STRING, kCmdRegister, L"Make Viewr the &Default Image Viewer...");
    AppendMenuW(aboutMenu_, MF_STRING, kCmdUnregister, L"&Stop Using Viewr as the Default");
    AppendMenuW(aboutMenu_, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(aboutMenu_, MF_STRING, kCmdAbout, L"&About Viewr");

    int x = CW_USEDEFAULT, y = CW_USEDEFAULT, width = 1200, height = 800;
    if (settings_.boundsValid) {
        x = settings_.bounds.left;
        y = settings_.bounds.top;
        width = settings_.bounds.right - settings_.bounds.left;
        height = settings_.bounds.bottom - settings_.bounds.top;
    }
    hwnd_ = CreateWindowExW(0, kClassName, kAppTitle, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y,
                            width, height, nullptr, nullptr, instance, this);
    if (!hwnd_) return false;

    if (!settings_.boundsValid) {
        // First run: a comfortable size at this monitor's DPI.
        RECT r = {};
        GetWindowRect(hwnd_, &r);
        SetWindowPos(hwnd_, nullptr, 0, 0, MulDiv(1200, dpi_, 96), MulDiv(800, dpi_, 96),
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    ShowWindow(hwnd_, settings_.maximized && showCommand != SW_SHOWMINIMIZED ? SW_SHOWMAXIMIZED
                                                                            : showCommand);
    UpdateWindow(hwnd_);

    if (!path.empty()) {
        openPath(path);
    } else {
        canvas_.showMessage(L"Open an image from File Explorer, or drop one here.");
    }
    return true;
}

int AppWindow::runMessageLoop() {
    MSG message = {};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if ((message.message == WM_KEYDOWN || message.message == WM_SYSKEYDOWN) &&
            handleKey(message.wParam)) {
            continue;
        }
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    return static_cast<int>(message.wParam);
}

// ---------------------------------------------------------------------------
// Files and navigation

void AppWindow::openPath(const std::wstring& path) {
    leaveCurrent(false);
    wchar_t full[MAX_PATH * 4] = {0};
    DWORD length = GetFullPathNameW(path.c_str(), ARRAYSIZE(full), full, nullptr);
    std::wstring resolved = (length > 0 && length < ARRAYSIZE(full)) ? std::wstring(full) : path;

    // Show the chosen file first; the folder listing follows.
    cache_.clear();
    files_ = {resolved};
    index_ = -1;
    showIndex(0);
    canvas_.flashToolbar();

    if (!formatsLoaded_) {
        formats_ = supportedFormats();
        formatsLoaded_ = true;
    }
    loadFolder();
}

void AppWindow::loadFolder() {
    const std::wstring folder = core::folderOf(currentPath_);
    if (folder.empty()) return;

    std::vector<std::wstring> names;
    WIN32_FIND_DATAW data = {};
    HANDLE find = FindFirstFileExW((folder + L"\\*").c_str(), FindExInfoBasic, &data,
                                   FindExSearchNameMatch, nullptr, FIND_FIRST_EX_LARGE_FETCH);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (data.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_HIDDEN |
                                         FILE_ATTRIBUTE_SYSTEM)) {
                continue;
            }
            if (formats_.contains(data.cFileName)) names.push_back(data.cFileName);
        } while (FindNextFileW(find, &data));
        FindClose(find);
    }

    // The opened file stays in the list even if its extension is unusual.
    const std::wstring current = core::fileNameOf(currentPath_);
    bool found = false;
    for (const std::wstring& name : names) {
        if (samePath(name, current)) found = true;
    }
    if (!found) names.push_back(current);
    core::sortNatural(names);

    files_.clear();
    for (const std::wstring& name : names) {
        files_.push_back(folder + L"\\" + name);
        if (samePath(name, current)) index_ = static_cast<int>(files_.size()) - 1;
    }
    currentPath_ = files_[static_cast<size_t>(index_)];
    canvas_.setNavigationEnabled(files_.size() > 1);
    updateTitle();
    schedule();
}

void AppWindow::showIndex(int index) {
    if (files_.empty() || index < 0 || index >= static_cast<int>(files_.size())) return;
    index_ = index;
    currentPath_ = files_[static_cast<size_t>(index)];
    wantFull_ = false;
    rotationNoteShown_ = false;

    auto cached = cache_.find(currentPath_);
    if (cached != cache_.end()) canvas_.setImage(cached->second, false);
    else canvas_.showPending();

    canvas_.setNavigationEnabled(files_.size() > 1);
    canvas_.setDeleteEnabled(true);
    updateTitle();
    updateInfo();
    schedule();
}

void AppWindow::step(int delta) {
    if (files_.size() < 2) return;
    leaveCurrent(false);
    showIndex(core::stepIndex(index_, delta, static_cast<int>(files_.size())));
}

std::vector<std::wstring> AppWindow::wantedPaths() const {
    std::vector<std::wstring> paths;
    if (files_.empty() || index_ < 0) return paths;
    const int count = static_cast<int>(files_.size());
    auto add = [&](int offset) {
        const std::wstring& path = files_[static_cast<size_t>(core::stepIndex(index_, offset, count))];
        if (std::find(paths.begin(), paths.end(), path) == paths.end()) paths.push_back(path);
    };
    add(0);
    add(1);
    for (int i = 1; i <= kPrefetchBehind; ++i) add(-i);
    for (int i = 2; i <= kPrefetchAhead; ++i) add(i);
    return paths;
}

DecodeOptions AppWindow::screenOptions() const {
    DecodeOptions options;
    MONITORINFO info = {sizeof(info)};
    if (GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &info)) {
        options.maxDimension = static_cast<uint32_t>(
            std::max(info.rcMonitor.right - info.rcMonitor.left, info.rcMonitor.bottom - info.rcMonitor.top));
    }
    options.allFrames = settings_.playAnimations;
    return options;
}

void AppWindow::schedule() {
    std::vector<std::wstring> wanted = wantedPaths();

    // Drop everything that is no longer near the current image.
    for (auto it = cache_.begin(); it != cache_.end();) {
        bool keep = false;
        for (const std::wstring& path : wanted) keep = keep || path == it->first;
        it = keep ? std::next(it) : cache_.erase(it);
    }

    std::vector<DecodeJob> jobs;
    const DecodeOptions screen = screenOptions();
    for (size_t i = 0; i < wanted.size(); ++i) {
        auto cached = cache_.find(wanted[i]);
        bool have = cached != cache_.end();
        if (!have) jobs.push_back(DecodeJob{wanted[i], screen, false});
        if (i == 0 && wantFull_ && have && cached->second->ok() && cached->second->scaled) {
            DecodeOptions full = screen;
            full.maxDimension = 0;
            jobs.insert(jobs.begin(), DecodeJob{wanted[i], full, true});
        }
    }
    loader_.setJobs(std::move(jobs));
}

void AppWindow::onDecoded(DecodeResult* raw) {
    std::unique_ptr<DecodeResult> result(raw);
    const std::wstring& path = result->job.path;
    std::vector<std::wstring> wanted = wantedPaths();
    if (std::find(wanted.begin(), wanted.end(), path) == wanted.end()) return;

    // A decode of the file from before its rotation was saved.
    auto saved = savedAt_.find(path);
    if (saved != savedAt_.end() && result->image->ok() && toULong(result->image->modified) < saved->second) {
        schedule();
        return;
    }

    auto existing = cache_.find(path);
    if (existing != cache_.end() && existing->second->ok() && !existing->second->scaled &&
        result->image->scaled) {
        return; // already have the full-resolution image
    }
    cache_[path] = result->image;

    if (path == currentPath_) {
        const DecodedImage* shown = canvas_.image();
        bool same = shown && shown->ok() && shown->path == path;
        canvas_.setImage(result->image, same);
        updateInfo();
    }
    schedule();
}

// ---------------------------------------------------------------------------
// Rotation

void AppWindow::rotate(bool clockwise) {
    const DecodedImage* image = canvas_.image();
    if (!image || !image->ok()) return;
    canvas_.rotate(clockwise);
    if (!canSaveRotation(currentPath_) && !rotationNoteShown_) {
        std::wstring ext = core::extensionOf(currentPath_);
        for (wchar_t& c : ext) c = static_cast<wchar_t>(towupper(c));
        if (!ext.empty()) ext.erase(0, 1);
        canvas_.showToast(L"Rotation is shown but not saved for " + ext + L" files");
        rotationNoteShown_ = true;
    }
    updateInfo();
}

void AppWindow::leaveCurrent(bool wait) {
    const DecodedImage* image = canvas_.image();
    int turns = canvas_.pendingTurns();
    canvas_.clearPendingTurns();
    if (!image || !image->ok() || turns == 0 || !canSaveRotation(image->path)) return;
    std::wstring path = image->path;
    cache_.erase(path); // its pixels carry the old orientation
    saveRotationOf(path, turns, wait);
}

void AppWindow::saveRotationOf(const std::wstring& path, int turns, bool wait) {
    if (wait) {
        std::wstring error;
        saveRotation(path, turns, &error);
        return;
    }
    HWND target = hwnd_;
    std::thread([target, path, turns]() {
        HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        auto* result = new RotationResult();
        result->path = path;
        result->ok = saveRotation(path, turns, &result->error);
        result->writeTime = lastWriteTime(path);
        if (SUCCEEDED(com)) CoUninitialize();
        if (!PostMessageW(target, WM_APP_ROTATION_SAVED, 0, reinterpret_cast<LPARAM>(result))) {
            delete result;
        }
    }).detach();
}

// ---------------------------------------------------------------------------
// Window

void AppWindow::command(WORD id) {
    switch (id) {
        case kCmdPrevious: step(-1); break;
        case kCmdNext: step(1); break;
        case kCmdFirst:
            if (index_ > 0) {
                leaveCurrent(false);
                showIndex(0);
            }
            break;
        case kCmdLast:
            if (index_ >= 0 && index_ + 1 < static_cast<int>(files_.size())) {
                leaveCurrent(false);
                showIndex(static_cast<int>(files_.size()) - 1);
            }
            break;
        case kCmdRotateLeft: rotate(false); break;
        case kCmdRotateRight: rotate(true); break;
        case kCmdCycleViewMode: canvas_.cycleViewMode(); break;
        case kCmdResetView: canvas_.resetView(); break;
        case kCmdCopyImage: copyCurrentImage(); break;
        case kCmdOpenWith: openWith(); break;
        case kCmdPrint: print(); break;
        case kCmdExit: PostMessageW(hwnd_, WM_CLOSE, 0, 0); break;
        case kCmdDelete: deleteCurrent(); break;
        case kCmdRegister: makeDefault(); break;
        case kCmdUnregister:
            unregisterAsDefault();
            MessageBoxW(hwnd_, L"Viewr is no longer the default image viewer. Windows will use "
                               L"its previous apps, or ask, the next time you open an image.",
                        kAppTitle, MB_ICONINFORMATION | MB_OK);
            break;
        case kCmdZoomIn: canvas_.zoomStep(true); break;
        case kCmdZoomOut: canvas_.zoomStep(false); break;
        case kCmdToggleInfo: setInfoVisible(!settings_.infoPanel); break;
        case kCmdToggleAnimations: toggleAnimations(); break;
        case kCmdFullScreen: setFullscreen(!fullscreen_); break;
        case kCmdCheckUpdates: checkForUpdates(); break;
        case kCmdAbout:
            ShellExecuteW(hwnd_, L"open", kProjectUrl, nullptr, nullptr, SW_SHOWNORMAL);
            break;
        default: break;
    }
}

bool AppWindow::handleKey(WPARAM key) {
    const bool ctrl = GetKeyState(VK_CONTROL) < 0;
    const bool alt = GetKeyState(VK_MENU) < 0;
    const bool shift = GetKeyState(VK_SHIFT) < 0;
    const bool plain = !ctrl && !alt;
    switch (key) {
        case VK_RIGHT:
        case VK_NEXT:
            if (!plain) return false;
            command(kCmdNext);
            return true;
        case VK_LEFT:
        case VK_PRIOR:
            if (!plain) return false;
            command(kCmdPrevious);
            return true;
        case VK_HOME:
            if (!plain) return false;
            command(kCmdFirst);
            return true;
        case VK_END:
            if (!plain) return false;
            command(kCmdLast);
            return true;
        case VK_F11:
            command(kCmdFullScreen);
            return true;
        case VK_ESCAPE:
            if (!fullscreen_) return false;
            setFullscreen(false);
            return true;
        case 'I':
            if (!plain || shift) return false;
            command(kCmdToggleInfo);
            return true;
        case VK_OEM_PERIOD:
            if (!ctrl || alt) return false;
            command(kCmdRotateRight);
            return true;
        case VK_OEM_COMMA:
            if (!ctrl || alt) return false;
            command(kCmdRotateLeft);
            return true;
        case VK_OEM_PLUS:
        case VK_ADD:
            if (!ctrl) return false;
            command(kCmdZoomIn);
            return true;
        case VK_OEM_MINUS:
        case VK_SUBTRACT:
            if (!ctrl) return false;
            command(kCmdZoomOut);
            return true;
        case '0':
        case VK_NUMPAD0:
            if (!ctrl) return false;
            command(kCmdResetView);
            return true;
        case 'C':
            if (!ctrl || alt || shift) return false;
            command(kCmdCopyImage);
            return true;
        case 'P':
            if (!ctrl || alt || shift) return false;
            command(kCmdPrint);
            return true;
        case VK_DELETE:
            if (!plain || shift) return false;
            command(kCmdDelete);
            return true;
        case VK_F10:
            if (shift || ctrl) return false;
            chrome_.openFirstMenu();
            return true;
        default:
            return false;
    }
}

void AppWindow::layoutChildren() {
    if (!hwnd_ || !canvas_.hwnd()) return;
    RECT client = {};
    GetClientRect(hwnd_, &client);
    const int top = chrome_.captionHeight();
    const int height = std::max(0, static_cast<int>(client.bottom) - top);
    const bool showInfo = settings_.infoPanel && info_.hwnd();
    // The panel takes whatever a 3:2 landscape photo, the shape of most
    // camera images, leaves over when fitted beside it. The image's right
    // edge then meets the panel's divider. The width follows the window, not
    // the image shown.
    const int infoWidth = showInfo ? core::sidePanelWidth(static_cast<int>(client.right), height,
                                                          kPanelAspect, info_.minWidth())
                                   : 0;

    HDWP batch = BeginDeferWindowPos(2);
    batch = DeferWindowPos(batch, canvas_.hwnd(), nullptr, 0, top, client.right - infoWidth,
                           height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (info_.hwnd()) {
        batch = DeferWindowPos(batch, info_.hwnd(), nullptr, client.right - infoWidth, top,
                               infoWidth, height,
                               SWP_NOZORDER | SWP_NOACTIVATE |
                                   (showInfo ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }
    EndDeferWindowPos(batch);
}

void AppWindow::applyTheme() {
    theme_ = makeTheme(systemUsesDarkMode());
    applyWindowTheme(hwnd_, theme_.dark);
    chrome_.setTheme(theme_);
    canvas_.setTheme(theme_);
    info_.setTheme(theme_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::updateTitle() {
    if (currentPath_.empty()) {
        chrome_.setTitle(L"", L""); // the caption already shows the app name
        SetWindowTextW(hwnd_, kAppTitle);
        return;
    }
    std::wstring name = core::fileNameOf(currentPath_);
    std::wstring position;
    if (files_.size() > 1) {
        position = std::to_wstring(index_ + 1) + L" / " + std::to_wstring(files_.size());
    }
    chrome_.setTitle(name, position);
    SetWindowTextW(hwnd_, (name + L" - " + kAppTitle).c_str());
}

void AppWindow::updateInfo() {
    if (!settings_.infoPanel) return;
    const DecodedImage* image = canvas_.image();
    if (image && image->path == currentPath_) {
        info_.setContent(describeImage(*image, canvas_.pendingTurns()));
    } else if (!currentPath_.empty()) {
        info_.setContent(describePath(currentPath_));
    } else {
        info_.setContent(InfoContent());
    }
}

void AppWindow::setInfoVisible(bool visible) {
    settings_.infoPanel = visible;
    canvas_.setInfoActive(visible);
    updateInfo();
    layoutChildren();
}

void AppWindow::toggleAnimations() {
    settings_.playAnimations = !settings_.playAnimations;
    canvas_.setAnimationsEnabled(settings_.playAnimations);
    if (settings_.playAnimations) {
        // Cached animations hold only their first frame: decode them again.
        cache_.clear();
        schedule();
    }
}

void AppWindow::setFullscreen(bool fullscreen) {
    if (fullscreen == fullscreen_) return;
    if (fullscreen) {
        savedPlacement_.length = sizeof(savedPlacement_);
        GetWindowPlacement(hwnd_, &savedPlacement_);
        savedStyle_ = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        MONITORINFO monitor = {sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &monitor);
        fullscreen_ = true;
        chrome_.setHidden(true);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, (savedStyle_ & ~WS_OVERLAPPEDWINDOW) | WS_POPUP);
        const RECT& r = monitor.rcMonitor;
        SetWindowPos(hwnd_, HWND_TOP, r.left, r.top, r.right - r.left, r.bottom - r.top,
                     SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        fullscreen_ = false;
        chrome_.setHidden(false);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, savedStyle_);
        SetWindowPlacement(hwnd_, &savedPlacement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER);
    }
    layoutChildren();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void AppWindow::paintCaption(HDC target) {
    RECT client = {};
    GetClientRect(hwnd_, &client);
    int height = chrome_.captionHeight();
    if (height <= 0 || client.right <= 0) return;
    RECT strip = {0, 0, client.right, height};
    // Draw off-screen so hover changes never flicker.
    HDC dc = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, height);
    HGDIOBJ old = SelectObject(dc, bitmap);
    fillRect(dc, strip, theme_.captionBackground);
    chrome_.paint(dc, client);
    BitBlt(target, 0, 0, client.right, height, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

void AppWindow::saveState() {
    WINDOWPLACEMENT placement = {sizeof(placement)};
    if (fullscreen_) placement = savedPlacement_;
    else GetWindowPlacement(hwnd_, &placement);
    settings_.bounds = placement.rcNormalPosition;
    settings_.maximized = placement.showCmd == SW_SHOWMAXIMIZED;
    settings_.boundsValid = true;
    saveSettings(settings_);
}

void AppWindow::showContextMenu(POINT screen) {
    const DecodedImage* image = canvas_.image();
    if (!image || !image->ok()) return;
    if (screen.x == -1 && screen.y == -1) {
        // From the keyboard: centre of the image area.
        RECT r = {};
        GetWindowRect(canvas_.hwnd(), &r);
        screen = POINT{(r.left + r.right) / 2, (r.top + r.bottom) / 2};
    }
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kCmdCopyImage, L"&Copy Image\tCtrl+C");
    AppendMenuW(menu, MF_STRING, kCmdOpenWith, L"Open &With...");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kCmdDelete, L"&Delete\tDel");
    TrackPopupMenuEx(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON, screen.x, screen.y,
                     hwnd_, nullptr);
    DestroyMenu(menu);
}

void AppWindow::copyCurrentImage() {
    const DecodedImage* shown = canvas_.image();
    if (!shown || !shown->ok()) return;
    core::Orientation orientation =
        core::decodeOrientation(core::rotateOrientation(shown->orientation, canvas_.pendingTurns()));

    // The copy is full resolution, even when the screen shows a smaller decode.
    std::shared_ptr<const DecodedImage> full;
    size_t frame = canvas_.currentFrame();
    if (shown->scaled) {
        HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        DecodeOptions options;
        options.allFrames = false;
        full = decodeImage(shown->path, options);
        SetCursor(previous);
        frame = 0;
        if (!full->ok()) {
            canvas_.showToast(L"Couldn't copy the image. " + full->error);
            return;
        }
    }
    const DecodedImage& source = full ? *full : *shown;
    if (copyImage(hwnd_, source, frame, orientation)) {
        canvas_.showToast(L"Image copied");
    } else {
        canvas_.showToast(L"Couldn't copy the image to the clipboard");
    }
}

void AppWindow::openWith() {
    const DecodedImage* image = canvas_.image();
    if (!image || currentPath_.empty()) return;
    // The other app should see the rotation, so save it first.
    if (canvas_.pendingTurns() != 0) {
        leaveCurrent(true);
        schedule();
    }
    OPENASINFO info = {};
    info.pcszFile = currentPath_.c_str();
    info.oaifInFlags = OAIF_EXEC;
    SHOpenWithDialog(hwnd_, &info);
}

void AppWindow::deleteCurrent() {
    if (currentPath_.empty() || index_ < 0) return;
    const std::wstring path = currentPath_;
    // Stop prefetching so no decode holds the file open during the delete.
    loader_.setJobs({});
    if (!recycleFile(hwnd_, path)) {
        schedule(); // cancelled or failed: the image stays, rotation and all
        return;
    }

    // The file is gone, so an unsaved rotation has nothing to go to.
    canvas_.clearPendingTurns();
    cache_.erase(path);
    savedAt_.erase(path);
    files_.erase(files_.begin() + index_);
    if (files_.empty()) {
        index_ = -1;
        currentPath_.clear();
        canvas_.setNavigationEnabled(false);
        canvas_.setDeleteEnabled(false);
        canvas_.showMessage(L"No images left in this folder.");
        updateTitle();
        updateInfo();
        return;
    }
    // The next image takes its place, or the previous one at the end.
    showIndex(std::min(index_, static_cast<int>(files_.size()) - 1));
}

void AppWindow::print() {
    const DecodedImage* shown = canvas_.image();
    if (!shown || !shown->ok() || currentPath_.empty()) return;

    // The dialog reads the file itself, so a pending rotation must be saved
    // first, as for Open With. Formats it can't read, and rotations that
    // can't be saved, go through a temporary copy of what is on screen.
    bool direct = printsDirectly(currentPath_);
    if (direct && canvas_.pendingTurns() != 0) {
        if (canSaveRotation(currentPath_)) {
            leaveCurrent(true);
            schedule();
        } else {
            direct = false;
        }
    }

    std::wstring target = currentPath_;
    std::wstring error;
    if (!direct) {
        core::Orientation orientation = core::decodeOrientation(
            core::rotateOrientation(shown->orientation, canvas_.pendingTurns()));
        std::shared_ptr<const DecodedImage> full;
        size_t frame = canvas_.currentFrame();
        HCURSOR previous = SetCursor(LoadCursorW(nullptr, IDC_WAIT));
        if (shown->scaled) {
            DecodeOptions options;
            options.allFrames = false;
            full = decodeImage(shown->path, options);
            frame = 0;
        }
        const DecodedImage& source = full ? *full : *shown;
        target = source.ok() ? exportForPrinting(source, frame, orientation, &error) : std::wstring();
        SetCursor(previous);
        if (target.empty()) {
            MessageBoxW(hwnd_, (L"Viewr couldn't print this image.\n\n" + error).c_str(), kAppTitle,
                        MB_ICONWARNING | MB_OK);
            return;
        }
    }
    if (!showPrintPictures(target, &error)) {
        MessageBoxW(hwnd_, (L"Viewr couldn't open the Print Pictures dialog.\n\n" + error).c_str(),
                    kAppTitle, MB_ICONWARNING | MB_OK);
    }
}

void AppWindow::makeDefault() {
    if (MessageBoxW(hwnd_,
                    L"Make Viewr the default app for photos and camera RAW files?\n\n"
                    L"Viewr also adds \"Open with Viewr\" to the right-click menu of images and "
                    L"a Start menu shortcut. Everything is for your account only, and About "
                    L"\x2192 Stop Using Viewr as the Default undoes it.",
                    kAppTitle, MB_ICONQUESTION | MB_YESNO) != IDYES) {
        return;
    }
    std::wstring error;
    if (!registerAsDefault(&error)) {
        MessageBoxW(hwnd_, (L"Viewr couldn't register itself.\n\n" + error).c_str(), kAppTitle,
                    MB_ICONWARNING | MB_OK);
        return;
    }
    if (MessageBoxW(hwnd_,
                    L"Viewr is registered for your image types.\n\nWindows sometimes keeps an "
                    L"earlier choice or asks once which app to use. Open Settings to check that "
                    L"Viewr is the default?",
                    kAppTitle, MB_ICONINFORMATION | MB_YESNO) == IDYES) {
        openDefaultAppsSettings();
    }
}

// ---------------------------------------------------------------------------
// Updates

void AppWindow::checkForUpdates() {
    if (updateBusy_) return;
    updateBusy_ = true;
    HWND target = hwnd_;
    std::thread([target]() {
        UpdateCheck* result = new UpdateCheck(app::checkForUpdate());
        if (!PostMessageW(target, WM_APP_UPDATE_CHECKED, 0, reinterpret_cast<LPARAM>(result))) {
            delete result; // the window closed while we were asking
        }
    }).detach();
}

void AppWindow::onUpdateChecked(UpdateCheck* raw) {
    std::unique_ptr<UpdateCheck> result(raw);
    updateBusy_ = false;
    const std::wstring current = widen(currentVersion());
    // Show "1.1.0", not the tag's "v1.1.0", to match the current version.
    std::wstring latest = widen(result->release.tag);
    if (!latest.empty() && (latest[0] == L'v' || latest[0] == L'V')) latest.erase(0, 1);

    switch (result->outcome) {
        case UpdateCheck::Outcome::Failed: {
            std::wstring message = L"Viewr couldn't check for updates.\n\n" + result->error;
            MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONWARNING | MB_OK);
            return;
        }
        case UpdateCheck::Outcome::NoReleases:
            MessageBoxW(hwnd_, L"No Viewr releases have been published yet.", kAppTitle,
                        MB_ICONINFORMATION | MB_OK);
            return;
        case UpdateCheck::Outcome::UpToDate: {
            std::wstring message = L"You have the latest version of Viewr (" + current + L").";
            MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONINFORMATION | MB_OK);
            return;
        }
        case UpdateCheck::Outcome::Available:
            break;
    }

    // Another Viewr window may already have installed this release. This
    // window still runs the old program, and must not replace the new one.
    const std::string installed = installedVersion();
    if (!installed.empty() && update::compareVersions(installed, result->release.tag) >= 0) {
        std::wstring message = L"Viewr " + widen(installed) +
                               L" is already installed. Another Viewr window updated it, and "
                               L"this window is still running " + current +
                               L".\n\nRestart this window now?";
        if (MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONINFORMATION | MB_YESNO) == IDYES) {
            std::wstring document = currentPath_;
            SendMessageW(hwnd_, WM_CLOSE, 0, 0);
            relaunch(document);
        }
        return;
    }

    if (result->release.assetUrl.empty()) {
        // A release without the program attached: offer the page instead.
        std::wstring message = L"Viewr " + latest + L" is available, but the release has no "
                               L"Viewr.exe to install.\n\nOpen the release page?";
        if (MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONINFORMATION | MB_YESNO) == IDYES &&
            !result->release.pageUrl.empty()) {
            ShellExecuteW(hwnd_, L"open", widen(result->release.pageUrl).c_str(), nullptr, nullptr,
                          SW_SHOWNORMAL);
        }
        return;
    }

    std::wstring message = L"Viewr " + latest + L" is available. You have " + current +
                           L".\n\nDownload and install it now? Viewr will restart.";
    if (MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONQUESTION | MB_YESNO) != IDYES) {
        return;
    }

    updateBusy_ = true;
    HWND target = hwnd_;
    std::string url = result->release.assetUrl;
    std::thread([target, url]() {
        DownloadResult* download = new DownloadResult();
        download->path = app::downloadUpdate(url, &download->error);
        if (!PostMessageW(target, WM_APP_UPDATE_DOWNLOADED, 0, reinterpret_cast<LPARAM>(download))) {
            if (!download->path.empty()) DeleteFileW(download->path.c_str());
            delete download;
        }
    }).detach();
}

void AppWindow::onUpdateDownloaded(std::wstring* path, std::wstring* error) {
    updateBusy_ = false;
    if (path->empty()) {
        std::wstring message = L"Viewr couldn't download the update.\n\n" + *error;
        MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONWARNING | MB_OK);
        return;
    }
    std::wstring installError;
    if (!installUpdate(*path, &installError)) {
        DeleteFileW(path->c_str());
        std::wstring message = L"Viewr couldn't install the update.\n\n" + installError;
        MessageBoxW(hwnd_, message.c_str(), kAppTitle, MB_ICONWARNING | MB_OK);
        return;
    }
    // Close first, so the rotation and window state are saved before the new
    // version starts and reads them.
    std::wstring document = currentPath_;
    SendMessageW(hwnd_, WM_CLOSE, 0, 0);
    relaunch(document);
}

// ---------------------------------------------------------------------------
// Messages

LRESULT CALLBACK AppWindow::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    AppWindow* self = reinterpret_cast<AppWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<AppWindow*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handleMessage(message, wParam, lParam)
                : DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT AppWindow::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
        case WM_NCCALCSIZE: {
            if (!wParam) break;
            if (fullscreen_) return 0; // the client area is the whole window
            NCCALCSIZE_PARAMS* params = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
            RECT& rect = params->rgrc[0];
            int borderX = GetSystemMetricsForDpi(SM_CXFRAME, static_cast<UINT>(dpi_)) +
                          GetSystemMetricsForDpi(SM_CXPADDEDBORDER, static_cast<UINT>(dpi_));
            int borderY = GetSystemMetricsForDpi(SM_CYFRAME, static_cast<UINT>(dpi_)) +
                          GetSystemMetricsForDpi(SM_CXPADDEDBORDER, static_cast<UINT>(dpi_));
            rect.left += borderX;
            rect.right -= borderX;
            rect.bottom -= borderY;
            // The top border is kept as client area so the caption can be drawn
            // there. When maximised the frame hangs off-screen, so inset it.
            WINDOWPLACEMENT placement = {sizeof(placement)};
            if (GetWindowPlacement(hwnd_, &placement) && placement.showCmd == SW_SHOWMAXIMIZED) {
                rect.top += borderY;
            }
            return 0;
        }

        case WM_NCHITTEST: {
            if (fullscreen_) return HTCLIENT;
            LRESULT hit = DefWindowProcW(hwnd_, message, wParam, lParam);
            if (hit != HTCLIENT) return hit;
            POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &point);
            LRESULT chromeHit = chrome_.hitTest(point);
            return chromeHit == HTNOWHERE ? HTCLIENT : chromeHit;
        }

        case WM_NCMOUSEMOVE: {
            chrome_.setHot(static_cast<LRESULT>(wParam));
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE | TME_NONCLIENT, hwnd_, 0};
            TrackMouseEvent(&track);
            break;
        }

        case WM_NCMOUSELEAVE:
            chrome_.clearHot();
            break;

        case WM_NCLBUTTONDOWN:
            if (wParam == HTMINBUTTON || wParam == HTMAXBUTTON || wParam == HTCLOSE) {
                chrome_.setPressed(static_cast<LRESULT>(wParam));
                return 0;
            }
            break;

        case WM_NCLBUTTONUP: {
            LRESULT pressed = chrome_.pressed();
            chrome_.setPressed(HTNOWHERE);
            if (pressed != HTNOWHERE && pressed == static_cast<LRESULT>(wParam)) {
                if (pressed == HTMINBUTTON) {
                    PostMessageW(hwnd_, WM_SYSCOMMAND, SC_MINIMIZE, 0);
                } else if (pressed == HTMAXBUTTON) {
                    WINDOWPLACEMENT placement = {sizeof(placement)};
                    bool maximized = GetWindowPlacement(hwnd_, &placement) &&
                                     placement.showCmd == SW_SHOWMAXIMIZED;
                    PostMessageW(hwnd_, WM_SYSCOMMAND, maximized ? SC_RESTORE : SC_MAXIMIZE, 0);
                } else {
                    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                }
                return 0;
            }
            break;
        }

        case WM_NCACTIVATE:
            InvalidateRect(hwnd_, nullptr, FALSE);
            break;

        case WM_CREATE: {
            dpi_ = windowDpi(hwnd_);
            chrome_.setDpi(dpi_);
            chrome_.initialize(hwnd_, fileMenu_, viewMenu_, aboutMenu_);
            // Menu mnemonics stay hidden until the user reaches for the keyboard.
            SendMessageW(hwnd_, WM_CHANGEUISTATE,
                         MAKEWPARAM(UIS_INITIALIZE, UISF_HIDEACCEL | UISF_HIDEFOCUS), 0);
            canvas_.setDpi(dpi_);
            canvas_.create(hwnd_, instance_);
            canvas_.setAnimationsEnabled(settings_.playAnimations);
            canvas_.setInfoActive(settings_.infoPanel);
            info_.setDpi(dpi_);
            info_.create(hwnd_, instance_);
            applyTheme();
            layoutChildren();
            loader_.start(hwnd_, WM_APP_DECODED);
            DragAcceptFiles(hwnd_, TRUE);
            DragAcceptFiles(canvas_.hwnd(), TRUE);
            DragAcceptFiles(info_.hwnd(), TRUE);
            // Snap layouts and the rounded frame want to know the frame changed.
            SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0,
                         SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER);
            return 0;
        }

        case WM_SIZE:
            layoutChildren();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;

        case WM_GETMINMAXINFO: {
            MINMAXINFO* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = MulDiv(480, dpi_, 96);
            info->ptMinTrackSize.y = MulDiv(320, dpi_, 96);
            return 0;
        }

        case WM_PAINT: {
            PAINTSTRUCT ps = {};
            HDC dc = BeginPaint(hwnd_, &ps);
            paintCaption(dc);
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;

        case WM_MOUSEMOVE: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (chrome_.updateMenuHover(p)) InvalidateRect(hwnd_, nullptr, FALSE);
            TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
            return 0;
        }

        case WM_MOUSELEAVE: {
            POINT outside = {-1, -1};
            if (chrome_.updateMenuHover(outside)) InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_LBUTTONDOWN: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (chrome_.openMenuAt(p)) return 0;
            break;
        }

        case WM_SYSCHAR:
            if (chrome_.openMenuForMnemonic(static_cast<wchar_t>(wParam))) return 0;
            break;

        case WM_COMMAND:
            command(LOWORD(wParam));
            return 0;

        case WM_CONTEXTMENU:
            // Right-clicks on the image arrive here from the canvas.
            if (reinterpret_cast<HWND>(wParam) == canvas_.hwnd()) {
                showContextMenu(POINT{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
                return 0;
            }
            break;

        case WM_INITMENUPOPUP: {
            HMENU menu = reinterpret_cast<HMENU>(wParam);
            if (menu == fileMenu_) {
                const DecodedImage* image = canvas_.image();
                EnableMenuItem(menu, kCmdPrint, image && image->ok() ? MF_ENABLED : MF_GRAYED);
            } else if (menu == viewMenu_) {
                CheckMenuItem(menu, kCmdToggleInfo, settings_.infoPanel ? MF_CHECKED : MF_UNCHECKED);
                CheckMenuItem(menu, kCmdToggleAnimations,
                              settings_.playAnimations ? MF_CHECKED : MF_UNCHECKED);
                CheckMenuItem(menu, kCmdFullScreen, fullscreen_ ? MF_CHECKED : MF_UNCHECKED);
            } else if (menu == aboutMenu_) {
                EnableMenuItem(menu, kCmdCheckUpdates, updateBusy_ ? MF_GRAYED : MF_ENABLED);
                EnableMenuItem(menu, kCmdUnregister,
                               isRegisteredAsDefault() ? MF_ENABLED : MF_GRAYED);
            }
            return 0;
        }

        case WM_DROPFILES: {
            HDROP drop = reinterpret_cast<HDROP>(wParam);
            wchar_t path[MAX_PATH * 4] = {0};
            bool have = DragQueryFileW(drop, 0, path, ARRAYSIZE(path)) > 0;
            DragFinish(drop);
            if (have && !(GetFileAttributesW(path) & FILE_ATTRIBUTE_DIRECTORY)) {
                SetForegroundWindow(hwnd_);
                openPath(path);
            }
            return 0;
        }

        case WM_SETTINGCHANGE:
            if (lParam && CompareStringOrdinal(reinterpret_cast<const wchar_t*>(lParam), -1,
                                               L"ImmersiveColorSet", -1, TRUE) == CSTR_EQUAL) {
                applyTheme();
            }
            return 0;

        case WM_DPICHANGED: {
            dpi_ = HIWORD(wParam);
            chrome_.setDpi(dpi_);
            canvas_.setDpi(dpi_);
            info_.setDpi(dpi_);
            RECT* suggested = reinterpret_cast<RECT*>(lParam);
            SetWindowPos(hwnd_, nullptr, suggested->left, suggested->top,
                         suggested->right - suggested->left, suggested->bottom - suggested->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            layoutChildren();
            return 0;
        }

        case WM_SETFOCUS:
            if (canvas_.hwnd()) SetFocus(canvas_.hwnd());
            return 0;

        case WM_APP_DECODED:
            onDecoded(reinterpret_cast<DecodeResult*>(lParam));
            return 0;

        case WM_APP_NEED_FULL_RESOLUTION:
            wantFull_ = true;
            schedule();
            return 0;

        case WM_APP_ROTATION_SAVED: {
            std::unique_ptr<RotationResult> result(reinterpret_cast<RotationResult*>(lParam));
            if (!result->ok) {
                canvas_.showToast(L"Couldn't save the rotation of " +
                                  core::fileNameOf(result->path) + L". " + result->error);
            }
            savedAt_[result->path] = result->writeTime;
            cache_.erase(result->path);
            // If the user came back to the image while it was saving, show
            // the saved file. Turns made since then stay pending on top.
            if (result->path == currentPath_) schedule();
            return 0;
        }

        case WM_APP_UPDATE_CHECKED:
            onUpdateChecked(reinterpret_cast<UpdateCheck*>(lParam));
            return 0;

        case WM_APP_UPDATE_DOWNLOADED: {
            std::unique_ptr<DownloadResult> download(reinterpret_cast<DownloadResult*>(lParam));
            onUpdateDownloaded(&download->path, &download->error);
            return 0;
        }

        case WM_CLOSE:
            leaveCurrent(true);
            saveState();
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            loader_.stop();
            if (fileMenu_) DestroyMenu(fileMenu_);
            if (viewMenu_) DestroyMenu(viewMenu_);
            if (aboutMenu_) DestroyMenu(aboutMenu_);
            fileMenu_ = viewMenu_ = aboutMenu_ = nullptr;
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

} // namespace app
