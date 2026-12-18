// The image area: a child window drawn with Direct2D. It shows the current
// image with zoom, pan and rotation, plays animations, and draws the floating
// toolbar that fades in when the mouse moves. Toolbar clicks go to the parent
// as WM_COMMAND messages with the command ids below.
#pragma once

#include "core/view_math.h"
#include "decode.h"
#include "win_theme.h"

#include <d2d1_1.h>
#include <dwrite_3.h>
#include <memory>
#include <string>
#include <windows.h>
#include <wrl/client.h>

namespace app {

// Commands shared by the toolbar, the menus and the keyboard.
enum Command : WORD {
    kCmdPrevious = 100,
    kCmdNext,
    kCmdFirst,
    kCmdLast,
    kCmdRotateLeft,
    kCmdRotateRight,
    kCmdCycleViewMode,
    kCmdResetView,
    kCmdZoomIn,
    kCmdZoomOut,
    kCmdToggleInfo,
    kCmdToggleAnimations,
    kCmdFullScreen,
    kCmdCheckUpdates,
    kCmdAbout,
    kCmdCopyImage,
    kCmdOpenWith,
    kCmdRegister,
    kCmdUnregister,
    kCmdDelete,
    kCmdPrint,
    kCmdExit,
};

// Posted to the parent when the zoom needs more pixels than the screen-sized
// decode holds.
constexpr UINT WM_APP_NEED_FULL_RESOLUTION = WM_APP + 20;

class Canvas {
public:
    Canvas() = default;
    ~Canvas();
    Canvas(const Canvas&) = delete;
    Canvas& operator=(const Canvas&) = delete;

    bool create(HWND parent, HINSTANCE instance);
    HWND hwnd() const { return hwnd_; }

    void setTheme(const Theme& theme);
    void setDpi(int dpi);

    // Shows `image`. With `sameImage` the zoom, position and rotation carry
    // over: the image is a sharper decode of the picture already shown.
    void setImage(std::shared_ptr<const DecodedImage> image, bool sameImage);
    // The current file is still decoding. A "Loading" note appears if it takes
    // more than a moment.
    void showPending();
    // Nothing to show at all, with a short explanation.
    void showMessage(const std::wstring& message);
    const DecodedImage* image() const { return image_.get(); }

    void rotate(bool clockwise);
    // The user's net clockwise quarter turns since the image was shown.
    int pendingTurns() const { return turns_; }
    void clearPendingTurns() { turns_ = 0; }

    void zoomStep(bool zoomIn); // around the centre of the view

    // The view mode applies to every image shown until it changes again. It
    // starts as Fit.
    // Cycling moves Default -> Actual -> Fit and re-sizes the current image.
    void cycleViewMode();
    core::ViewMode viewMode() const { return mode_; }
    // Returns the current image to its view mode's size, centred.
    void resetView();

    size_t currentFrame() const { return frame_; }

    void setAnimationsEnabled(bool enabled);
    void setInfoActive(bool active);
    void setNavigationEnabled(bool enabled);
    // Whether there is a current file for the delete button to delete.
    void setDeleteEnabled(bool enabled);

    // A short note at the top of the view that disappears on its own.
    void showToast(const std::wstring& text);

    // Reveals the toolbar briefly, as when a new image opens.
    void flashToolbar();

private:
    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    LRESULT handleMessage(UINT message, WPARAM wParam, LPARAM lParam);

    enum Button { kPrev, kRotateLeft, kModeButton, kRotateRight, kNext, kInfo, kDelete, kButtonCount };

    int scale(int value) const { return MulDiv(value, dpi_, 96); }
    core::SizeD viewportSize() const;
    core::SizeD orientedSize() const;
    int displayOrientation() const;

    void createDeviceIndependentResources();
    void createTextFormats();
    bool ensureTarget();
    void discardTarget();
    void ensureBitmap();
    void paint();
    HRESULT render(); // draws everything through rt_
#ifdef VIEWR_DEVTOOLS
    // Developer builds only: renders the view off-screen into a PNG, for
    // checking the drawing where the screen cannot be captured.
    void snapshot(const std::wstring& path);
#endif
    void drawImage();
    void drawToolbar();
    void drawCenteredText(const std::wstring& text, float top, float maxWidth, COLORREF color,
                          IDWriteTextFormat* format, float opacity, bool withBackground);

    D2D1_RECT_F toolbarRect() const;
    D2D1_RECT_F buttonRect(int button) const;
    int buttonAt(POINT point) const;
    bool overToolbar(POINT point) const;
    bool buttonEnabled(int button) const;
    WORD buttonCommand(int button) const;
    const wchar_t* buttonLabel(int button) const;

    void showToolbar();
    void startFade(bool in);
    void viewChanged();
    void checkResolution();
    void startAnimation();
    void stopAnimation();

    HWND hwnd_ = nullptr;
    HWND parent_ = nullptr;
    Theme theme_;
    int dpi_ = 96;

    Microsoft::WRL::ComPtr<ID2D1Factory1> d2d_;
    Microsoft::WRL::ComPtr<ID2D1HwndRenderTarget> target_;
    // What drawing goes to: the window's target, or an off-screen one.
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> context_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> bitmap_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<IDWriteFactory5> dwrite_;
    Microsoft::WRL::ComPtr<IDWriteInMemoryFontFileLoader> fontLoader_;
    Microsoft::WRL::ComPtr<IDWriteFontCollection1> iconFonts_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> iconFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> labelFormat_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> messageFormat_;

    std::shared_ptr<const DecodedImage> image_;
    size_t frame_ = 0;
    bool animate_ = true;
    core::ViewState view_;
    core::ViewMode mode_ = core::ViewMode::Fit; // Viewr opens in Fit mode
    int turns_ = 0;
    bool fullRequested_ = false;

    bool pending_ = false;
    bool loadingVisible_ = false;
    std::wstring message_;
    std::wstring toast_;

    float toolbarAlpha_ = 0;
    bool fadingIn_ = false;
    bool fading_ = false;
    int hot_ = -1;
    int pressed_ = -1;
    bool infoActive_ = false;
    bool navigationEnabled_ = true;
    bool deleteEnabled_ = false;
    bool trackingLeave_ = false;

    bool dragging_ = false;
    POINT dragLast_ = {};
    int wheelRemainder_ = 0;
};

} // namespace app
