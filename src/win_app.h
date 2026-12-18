// The main window: owns the caption, the image canvas and the info panel,
// the list of images in the current folder, the decode cache, and the
// keyboard, menu and update handling.
#pragma once

#include "core/folder.h"
#include "loader.h"
#include "win_canvas.h"
#include "win_chrome.h"
#include "win_info.h"
#include "win_settings.h"
#include "win_theme.h"
#include "win_update.h"

#include <map>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>

namespace app {

class AppWindow {
public:
    AppWindow() = default;
    AppWindow(const AppWindow&) = delete;
    AppWindow& operator=(const AppWindow&) = delete;

    bool create(HINSTANCE instance, int showCommand, const std::wstring& path);
    int runMessageLoop();

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    // Files and navigation.
    void openPath(const std::wstring& path);
    void loadFolder();
    void showIndex(int index);
    void step(int delta);
    std::vector<std::wstring> wantedPaths() const;
    void schedule();
    void onDecoded(DecodeResult* result);
    DecodeOptions screenOptions() const;

    // Rotation.
    void rotate(bool clockwise);
    void saveRotationOf(const std::wstring& path, int turns, bool wait);
    void leaveCurrent(bool wait);

    // Right-click actions on the image, and file association.
    void showContextMenu(POINT screen);
    void copyCurrentImage();
    void openWith();
    void print();
    void makeDefault();
    void deleteCurrent();

    // Window.
    void command(WORD id);
    bool handleKey(WPARAM key);
    void layoutChildren();
    void applyTheme();
    void updateTitle();
    void updateInfo();
    void setInfoVisible(bool visible);
    void setFullscreen(bool fullscreen);
    void toggleAnimations();
    void paintCaption(HDC dc);
    void saveState();

    // Updates (the same flow as Markr's About -> Check for Updates).
    void checkForUpdates();
    void onUpdateChecked(UpdateCheck* result);
    void onUpdateDownloaded(std::wstring* path, std::wstring* error);

    HINSTANCE instance_ = nullptr;
    HWND hwnd_ = nullptr;
    int dpi_ = 96;
    Theme theme_;
    WindowChrome chrome_;
    Canvas canvas_;
    InfoPanel info_;
    HMENU fileMenu_ = nullptr;
    HMENU viewMenu_ = nullptr;
    HMENU aboutMenu_ = nullptr;
    Settings settings_;

    core::FormatSet formats_;
    bool formatsLoaded_ = false;
    std::vector<std::wstring> files_; // full paths, in Explorer's order
    int index_ = -1;
    std::wstring currentPath_;
    std::map<std::wstring, std::shared_ptr<const DecodedImage>> cache_;
    // Last-write times of files whose rotation Viewr saved, so a decode of
    // the old file that finishes late is thrown away.
    std::map<std::wstring, ULONGLONG> savedAt_;
    bool wantFull_ = false;
    bool rotationNoteShown_ = false;
    Loader loader_;

    bool fullscreen_ = false;
    WINDOWPLACEMENT savedPlacement_ = {sizeof(WINDOWPLACEMENT)};
    LONG_PTR savedStyle_ = 0;

    bool updateBusy_ = false;
};

} // namespace app
