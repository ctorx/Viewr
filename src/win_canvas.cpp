#include "win_canvas.h"

#include <algorithm>
#include <cmath>
#include <windowsx.h>
#ifdef VIEWR_DEVTOOLS
#include <cstdio>
#include <wincodec.h>
#endif

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

const wchar_t* const kClassName = L"ViewrCanvas";

// Timers.
constexpr UINT_PTR kTimerHideToolbar = 1;
constexpr UINT_PTR kTimerFade = 2;
constexpr UINT_PTR kTimerFrame = 3;
constexpr UINT_PTR kTimerLoading = 4;
constexpr UINT_PTR kTimerToast = 5;

constexpr UINT kToolbarIdleMs = 2000;
constexpr UINT kFadeTickMs = 16;
constexpr float kFadeStep = 0.12f;
constexpr UINT kLoadingDelayMs = 400;
constexpr UINT kToastMs = 2500;

// Toolbar geometry in logical pixels.
constexpr int kButtonWidth = 40;
constexpr int kButtonHeight = 36;
constexpr int kBarPadding = 4;
constexpr int kSeparator = 9;
constexpr int kBarBottom = 16;
constexpr float kBarRadius = 8.0f;

// Codicon glyphs (the VS Code icon font, embedded as resource 2).
constexpr wchar_t kGlyphArrowLeft = 0xEA9B;
constexpr wchar_t kGlyphArrowRight = 0xEA9C;
constexpr wchar_t kGlyphRotate = 0xEB37;      // "refresh", a clockwise arrow
constexpr wchar_t kGlyphScreenFull = 0xEB4C;   // Fit mode: fill the window
constexpr wchar_t kGlyphScreenNormal = 0xEB4D; // Default mode: shrink large images
constexpr wchar_t kGlyphInfo = 0xEA74;
constexpr wchar_t kGlyphClose = 0xEA76; // an X, for delete

D2D1_COLOR_F color(COLORREF c, float alpha = 1.0f) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f, alpha);
}

} // namespace

Canvas::~Canvas() {
    if (dwrite_ && fontLoader_) dwrite_->UnregisterFontFileLoader(fontLoader_.Get());
}

bool Canvas::create(HWND parent, HINSTANCE instance) {
    parent_ = parent;
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = &Canvas::windowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc); // fails harmlessly when already registered

    createDeviceIndependentResources();
    hwnd_ = CreateWindowExW(0, kClassName, L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0,
                            10, 10, parent, nullptr, instance, this);
    return hwnd_ != nullptr;
}

void Canvas::createDeviceIndependentResources() {
    D2D1_FACTORY_OPTIONS options = {};
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options,
                      reinterpret_cast<void**>(d2d_.GetAddressOf()));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory5),
                        reinterpret_cast<IUnknown**>(dwrite_.GetAddressOf()));
    if (!dwrite_) return;

    // The icon font lives in the executable's resources. DirectWrite only
    // sees fonts it is told about, so build a one-font collection from it.
    HMODULE module = GetModuleHandleW(nullptr);
    HRSRC resource = FindResourceW(module, MAKEINTRESOURCEW(2), RT_RCDATA);
    HGLOBAL handle = resource ? LoadResource(module, resource) : nullptr;
    const void* data = handle ? LockResource(handle) : nullptr;
    DWORD size = resource ? SizeofResource(module, resource) : 0;
    if (!data || !size) return;

    ComPtr<IDWriteFontFile> file;
    ComPtr<IDWriteFontSetBuilder1> builder;
    ComPtr<IDWriteFontSet> set;
    if (SUCCEEDED(dwrite_->CreateInMemoryFontFileLoader(&fontLoader_)) &&
        SUCCEEDED(dwrite_->RegisterFontFileLoader(fontLoader_.Get())) &&
        SUCCEEDED(fontLoader_->CreateInMemoryFontFileReference(dwrite_.Get(), data, size, nullptr,
                                                               &file)) &&
        SUCCEEDED(dwrite_->CreateFontSetBuilder(&builder)) &&
        SUCCEEDED(builder->AddFontFile(file.Get())) && SUCCEEDED(builder->CreateFontSet(&set))) {
        dwrite_->CreateFontCollectionFromFontSet(set.Get(), &iconFonts_);
    }
    createTextFormats();
}

void Canvas::createTextFormats() {
    if (!dwrite_) return;
    iconFormat_.Reset();
    labelFormat_.Reset();
    messageFormat_.Reset();
    if (iconFonts_) {
        dwrite_->CreateTextFormat(L"codicon", iconFonts_.Get(), DWRITE_FONT_WEIGHT_NORMAL,
                                  DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                  static_cast<float>(scale(16)), L"en-us", &iconFormat_);
    }
    dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                              static_cast<float>(scale(12)), L"en-us", &labelFormat_);
    dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                              DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                              static_cast<float>(scale(14)), L"en-us", &messageFormat_);
    for (IDWriteTextFormat* format : {iconFormat_.Get(), labelFormat_.Get(), messageFormat_.Get()}) {
        if (!format) continue;
        format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        format->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    if (iconFormat_) iconFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    if (labelFormat_) labelFormat_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
}

void Canvas::setTheme(const Theme& theme) {
    theme_ = theme;
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::setDpi(int dpi) {
    dpi_ = dpi > 0 ? dpi : 96;
    createTextFormats();
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

core::SizeD Canvas::viewportSize() const {
    RECT client = {};
    if (hwnd_) GetClientRect(hwnd_, &client);
    return core::SizeD{static_cast<double>(client.right), static_cast<double>(client.bottom)};
}

int Canvas::displayOrientation() const {
    return core::rotateOrientation(image_ ? image_->orientation : 1, turns_);
}

core::SizeD Canvas::orientedSize() const {
    if (!image_ || !image_->ok()) return core::SizeD{};
    core::SizeD full{static_cast<double>(image_->fullWidth), static_cast<double>(image_->fullHeight)};
    return core::rotatedSize(full, core::decodeOrientation(displayOrientation()).quarterTurns);
}

void Canvas::setImage(std::shared_ptr<const DecodedImage> image, bool sameImage) {
    stopAnimation();
    KillTimer(hwnd_, kTimerLoading);
    pending_ = false;
    loadingVisible_ = false;
    message_.clear();

    image_ = std::move(image);
    bitmap_.Reset();
    if (!sameImage) {
        view_ = core::ViewState();
        turns_ = 0;
        frame_ = 0;
    }
    fullRequested_ = false;
    if (image_ && frame_ >= image_->frames.size()) frame_ = 0;

    if (image_ && !image_->ok()) message_ = image_->error;
    if (sameImage) core::relayout(view_, mode_, orientedSize(), viewportSize());
    else core::applyMode(view_, mode_, orientedSize(), viewportSize());
    startAnimation();
    checkResolution();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::showPending() {
    stopAnimation();
    image_.reset();
    bitmap_.Reset();
    message_.clear();
    pending_ = true;
    loadingVisible_ = false;
    turns_ = 0;
    view_ = core::ViewState();
    SetTimer(hwnd_, kTimerLoading, kLoadingDelayMs, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::showMessage(const std::wstring& message) {
    stopAnimation();
    KillTimer(hwnd_, kTimerLoading);
    image_.reset();
    bitmap_.Reset();
    pending_ = false;
    message_ = message;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::rotate(bool clockwise) {
    if (!image_ || !image_->ok()) return;
    core::rotateView(view_, mode_, orientedSize(), viewportSize(), clockwise);
    turns_ = (((turns_ + (clockwise ? 1 : -1)) % 4) + 4) % 4;
    viewChanged();
}

void Canvas::zoomStep(bool zoomIn) {
    if (!image_ || !image_->ok()) return;
    core::SizeD image = orientedSize();
    core::SizeD viewport = viewportSize();
    double next = core::stepZoom(view_.zoom, zoomIn, core::fitRatio(image, viewport));
    core::zoomAt(view_, mode_, image, viewport, next, viewport.width / 2, viewport.height / 2);
    viewChanged();
}

void Canvas::cycleViewMode() {
    mode_ = core::nextViewMode(mode_);
    resetView();
}

void Canvas::resetView() {
    core::applyMode(view_, mode_, orientedSize(), viewportSize());
    viewChanged();
}

void Canvas::setAnimationsEnabled(bool enabled) {
    animate_ = enabled;
    stopAnimation();
    if (!enabled && frame_ != 0) {
        frame_ = 0;
        bitmap_.Reset();
    }
    startAnimation();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::setInfoActive(bool active) {
    infoActive_ = active;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::setNavigationEnabled(bool enabled) {
    navigationEnabled_ = enabled;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::setDeleteEnabled(bool enabled) {
    deleteEnabled_ = enabled;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::showToast(const std::wstring& text) {
    toast_ = text;
    SetTimer(hwnd_, kTimerToast, kToastMs, nullptr);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::flashToolbar() { showToolbar(); }

void Canvas::viewChanged() {
    checkResolution();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void Canvas::checkResolution() {
    if (!image_ || !image_->ok() || !image_->scaled || fullRequested_) return;
    // Ask for the full decode once the view needs more pixels than we hold.
    if (view_.zoom * image_->fullWidth > image_->width * 1.05) {
        fullRequested_ = true;
        PostMessageW(parent_, WM_APP_NEED_FULL_RESOLUTION, 0, 0);
    }
}

void Canvas::startAnimation() {
    if (!animate_ || !image_ || !image_->animated()) return;
    SetTimer(hwnd_, kTimerFrame, std::max<uint32_t>(image_->frames[frame_].delayMs, 10), nullptr);
}

void Canvas::stopAnimation() { KillTimer(hwnd_, kTimerFrame); }

// ---------------------------------------------------------------------------
// Toolbar

D2D1_RECT_F Canvas::toolbarRect() const {
    core::SizeD viewport = viewportSize();
    float width = static_cast<float>(scale(kBarPadding * 2 + kButtonWidth * kButtonCount + kSeparator * 2));
    float height = static_cast<float>(scale(kBarPadding * 2 + kButtonHeight));
    float left = std::round((static_cast<float>(viewport.width) - width) / 2);
    float bottom = static_cast<float>(viewport.height) - scale(kBarBottom);
    return D2D1::RectF(left, bottom - height, left + width, bottom);
}

D2D1_RECT_F Canvas::buttonRect(int button) const {
    D2D1_RECT_F bar = toolbarRect();
    float left = bar.left + scale(kBarPadding) + static_cast<float>(scale(kButtonWidth)) * button;
    // Separators before the info toggle and before delete, which sits apart
    // at the far end so it is hard to hit by mistake.
    if (button >= kInfo) left += scale(kSeparator);
    if (button >= kDelete) left += scale(kSeparator);
    float top = bar.top + scale(kBarPadding);
    return D2D1::RectF(left, top, left + scale(kButtonWidth), top + scale(kButtonHeight));
}

bool Canvas::overToolbar(POINT p) const {
    if (toolbarAlpha_ <= 0) return false;
    D2D1_RECT_F bar = toolbarRect();
    return p.x >= bar.left && p.x < bar.right && p.y >= bar.top && p.y < bar.bottom;
}

int Canvas::buttonAt(POINT p) const {
    if (!overToolbar(p)) return -1;
    for (int i = 0; i < kButtonCount; ++i) {
        D2D1_RECT_F r = buttonRect(i);
        if (p.x >= r.left && p.x < r.right && p.y >= r.top && p.y < r.bottom) return i;
    }
    return -1;
}

bool Canvas::buttonEnabled(int button) const {
    bool haveImage = image_ && image_->ok();
    switch (button) {
        case kPrev:
        case kNext: return navigationEnabled_;
        case kRotateLeft:
        case kRotateRight: return haveImage;
        case kModeButton: return haveImage;
        case kDelete: return deleteEnabled_;
        default: return true;
    }
}

WORD Canvas::buttonCommand(int button) const {
    switch (button) {
        case kPrev: return kCmdPrevious;
        case kRotateLeft: return kCmdRotateLeft;
        case kModeButton: return kCmdCycleViewMode;
        case kRotateRight: return kCmdRotateRight;
        case kNext: return kCmdNext;
        case kDelete: return kCmdDelete;
        default: return kCmdToggleInfo;
    }
}

const wchar_t* Canvas::buttonLabel(int button) const {
    switch (button) {
        case kPrev: return L"Previous (Left)";
        case kRotateLeft: return L"Rotate counterclockwise (Ctrl+,)";
        case kModeButton:
            switch (mode_) {
                case core::ViewMode::Actual: return L"Actual size. Click to fit the window";
                case core::ViewMode::Fit: return L"Fit to window. Click for the default view";
                default: return L"Default view: large images shrink to fit. Click for actual size";
            }
        case kRotateRight: return L"Rotate clockwise (Ctrl+.)";
        case kNext: return L"Next (Right)";
        case kDelete: return L"Delete (Del)";
        default: return infoActive_ ? L"Hide image info (I)" : L"Show image info (I)";
    }
}

void Canvas::showToolbar() {
    SetTimer(hwnd_, kTimerHideToolbar, kToolbarIdleMs, nullptr);
    if (toolbarAlpha_ < 1.0f || fading_) startFade(true);
}

void Canvas::startFade(bool in) {
    if (fading_ && fadingIn_ == in) return;
    fadingIn_ = in;
    fading_ = true;
    SetTimer(hwnd_, kTimerFade, kFadeTickMs, nullptr);
}

// ---------------------------------------------------------------------------
// Drawing

bool Canvas::ensureTarget() {
    if (target_) return true;
    if (!d2d_) return false;
    RECT client = {};
    GetClientRect(hwnd_, &client);
    // 96 DPI: one DIP is one pixel, and the UI is scaled by hand.
    D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_DEFAULT,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED), 96.0f, 96.0f);
    D2D1_HWND_RENDER_TARGET_PROPERTIES hwndProps = D2D1::HwndRenderTargetProperties(
        hwnd_, D2D1::SizeU(std::max<LONG>(client.right, 1), std::max<LONG>(client.bottom, 1)));
    if (FAILED(d2d_->CreateHwndRenderTarget(props, hwndProps, &target_))) return false;
    rt_ = target_;
    target_.As(&context_);
    target_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &brush_);
    target_->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    return true;
}

void Canvas::discardTarget() {
    bitmap_.Reset();
    brush_.Reset();
    context_.Reset();
    rt_.Reset();
    target_.Reset();
}

void Canvas::ensureBitmap() {
    if (bitmap_ || !image_ || !image_->ok() || !rt_) return;
    const Frame& frame = image_->frames[std::min(frame_, image_->frames.size() - 1)];
    D2D1_BITMAP_PROPERTIES props = D2D1::BitmapProperties(
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED));
    rt_->CreateBitmap(D2D1::SizeU(image_->width, image_->height), frame.pixels.data(),
                          image_->width * 4, props, &bitmap_);
}

void Canvas::paint() {
    if (!ensureTarget()) return;
    if (render() == D2DERR_RECREATE_TARGET) discardTarget();
}

HRESULT Canvas::render() {
    ensureBitmap();

    rt_->BeginDraw();
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    rt_->Clear(color(theme_.canvas));

    core::SizeD viewport = viewportSize();
    if (bitmap_) {
        drawImage();
    } else if (!message_.empty()) {
        float width = std::min(static_cast<float>(viewport.width) - scale(48), static_cast<float>(scale(520)));
        drawCenteredText(message_, static_cast<float>(viewport.height) / 2 - scale(40), width,
                         theme_.muted, messageFormat_.Get(), 1.0f, false);
    } else if (pending_ && loadingVisible_) {
        drawCenteredText(L"Loading\x2026", static_cast<float>(viewport.height) / 2 - scale(20),
                         static_cast<float>(scale(200)), theme_.muted, messageFormat_.Get(), 1.0f, false);
    }

    if (!toast_.empty()) {
        drawCenteredText(toast_, static_cast<float>(scale(12)), static_cast<float>(viewport.width) - scale(48),
                         theme_.text, labelFormat_.Get(), 1.0f, true);
    }
    if (toolbarAlpha_ > 0) drawToolbar();
    return rt_->EndDraw();
}

void Canvas::drawImage() {
    core::SizeD viewport = viewportSize();
    core::SizeD oriented = orientedSize();
    core::RectD rect = core::imageRect(view_, oriented, viewport);
    core::Orientation o = core::decodeOrientation(displayOrientation());

    const float bw = static_cast<float>(image_->width);
    const float bh = static_cast<float>(image_->height);
    // Screen pixels per bitmap pixel.
    const float s = static_cast<float>(view_.zoom * image_->fullWidth / image_->width);
    float cx = static_cast<float>((rect.left + rect.right) / 2);
    float cy = static_cast<float>((rect.top + rect.bottom) / 2);
    // At whole-pixel scales, land on whole pixels so the image stays crisp.
    if (std::fabs(s - std::round(s)) < 1e-4f) {
        float w = static_cast<float>(rect.width());
        float h = static_cast<float>(rect.height());
        cx = std::round(cx - w / 2) + w / 2;
        cy = std::round(cy - h / 2) + h / 2;
    }

    // Bitmap centre to origin, mirror, rotate, scale, then out to the screen.
    D2D1::Matrix3x2F transform = D2D1::Matrix3x2F::Translation(-bw / 2, -bh / 2) *
                                 D2D1::Matrix3x2F::Scale(o.mirror ? -1.0f : 1.0f, 1.0f) *
                                 D2D1::Matrix3x2F::Rotation(90.0f * o.quarterTurns) *
                                 D2D1::Matrix3x2F::Scale(s, s) *
                                 D2D1::Matrix3x2F::Translation(cx, cy);
    rt_->SetTransform(transform);

    D2D1_RECT_F dest = D2D1::RectF(0, 0, bw, bh);
    if (context_) {
        D2D1_INTERPOLATION_MODE mode = s < 1.0f   ? D2D1_INTERPOLATION_MODE_HIGH_QUALITY_CUBIC
                                       : s >= 3.0f ? D2D1_INTERPOLATION_MODE_NEAREST_NEIGHBOR
                                                   : D2D1_INTERPOLATION_MODE_LINEAR;
        context_->DrawBitmap(bitmap_.Get(), &dest, 1.0f, mode, nullptr, nullptr);
    } else {
        rt_->DrawBitmap(bitmap_.Get(), dest, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
    }
    rt_->SetTransform(D2D1::Matrix3x2F::Identity());
}

void Canvas::drawCenteredText(const std::wstring& text, float top, float maxWidth, COLORREF c,
                              IDWriteTextFormat* format, float opacity, bool withBackground) {
    if (!format || !dwrite_ || text.empty() || maxWidth <= 0) return;
    core::SizeD viewport = viewportSize();
    ComPtr<IDWriteTextLayout> layout;
    if (FAILED(dwrite_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()), format,
                                         maxWidth, 1000.0f, &layout))) {
        return;
    }
    layout->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    layout->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    DWRITE_TEXT_METRICS metrics = {};
    layout->GetMetrics(&metrics);
    layout->SetMaxWidth(metrics.width + 1);
    float left = std::round((static_cast<float>(viewport.width) - metrics.width) / 2);

    if (withBackground) {
        float padX = static_cast<float>(scale(12));
        float padY = static_cast<float>(scale(6));
        D2D1_ROUNDED_RECT box = {D2D1::RectF(left - padX, top - padY, left + metrics.width + padX,
                                             top + metrics.height + padY),
                                 kBarRadius, kBarRadius};
        brush_->SetColor(color(theme_.barBackground, 0.96f * opacity));
        rt_->FillRoundedRectangle(box, brush_.Get());
        brush_->SetColor(color(theme_.barBorder, opacity));
        rt_->DrawRoundedRectangle(box, brush_.Get(), 1.0f);
    }
    brush_->SetColor(color(c, opacity));
    rt_->DrawTextLayout(D2D1::Point2F(left, top), layout.Get(), brush_.Get());
}

void Canvas::drawToolbar() {
    const float alpha = toolbarAlpha_;
    D2D1_RECT_F bar = toolbarRect();
    D2D1_ROUNDED_RECT shape = {bar, kBarRadius * dpi_ / 96, kBarRadius * dpi_ / 96};
    brush_->SetColor(color(theme_.barBackground, 0.94f * alpha));
    rt_->FillRoundedRectangle(shape, brush_.Get());
    brush_->SetColor(color(theme_.barBorder, alpha));
    rt_->DrawRoundedRectangle(shape, brush_.Get(), 1.0f);

    // Thin lines between the image tools, the info toggle and delete.
    brush_->SetColor(color(theme_.barBorder, alpha));
    for (int after : {kInfo, kDelete}) {
        D2D1_RECT_F next = buttonRect(after);
        float lineX = std::round(next.left - scale(kSeparator) / 2.0f) + 0.5f;
        rt_->DrawLine(D2D1::Point2F(lineX, next.top + scale(8)),
                      D2D1::Point2F(lineX, next.bottom - scale(8)), brush_.Get(), 1.0f);
    }

    for (int i = 0; i < kButtonCount; ++i) {
        D2D1_RECT_F r = buttonRect(i);
        bool enabled = buttonEnabled(i);
        if (enabled && (hot_ == i || pressed_ == i)) {
            D2D1_ROUNDED_RECT face = {r, 4.0f * dpi_ / 96, 4.0f * dpi_ / 96};
            brush_->SetColor(color(pressed_ == i ? theme_.buttonPressed : theme_.buttonHot, alpha));
            rt_->FillRoundedRectangle(face, brush_.Get());
        }
        wchar_t glyph = kGlyphInfo;
        switch (i) {
            case kPrev: glyph = kGlyphArrowLeft; break;
            case kNext: glyph = kGlyphArrowRight; break;
            case kRotateLeft:
            case kRotateRight: glyph = kGlyphRotate; break;
            case kModeButton:
                glyph = mode_ == core::ViewMode::Fit ? kGlyphScreenFull : kGlyphScreenNormal;
                break;
            case kDelete: glyph = kGlyphClose; break;
            default: break;
        }
        COLORREF ink = theme_.menuText;
        if (i == kInfo && infoActive_) ink = theme_.accent;
        if (i == kDelete) ink = theme_.error; // red
        brush_->SetColor(color(ink, alpha * (enabled ? 1.0f : 0.35f)));
        if (i == kRotateLeft) {
            // There is no counter-clockwise glyph: mirror the clockwise one.
            float mid = (r.left + r.right) / 2;
            rt_->SetTransform(D2D1::Matrix3x2F::Scale(-1.0f, 1.0f, D2D1::Point2F(mid, 0)));
        }
        if (i == kModeButton && mode_ == core::ViewMode::Actual) {
            if (labelFormat_) rt_->DrawText(L"1:1", 3, labelFormat_.Get(), r, brush_.Get());
        } else if (iconFormat_) {
            rt_->DrawText(&glyph, 1, iconFormat_.Get(), r, brush_.Get());
        }
        rt_->SetTransform(D2D1::Matrix3x2F::Identity());
    }

    if (hot_ >= 0 && pressed_ < 0 && alpha >= 1.0f) {
        drawCenteredText(buttonLabel(hot_), bar.top - scale(36), static_cast<float>(scale(400)),
                         theme_.text, labelFormat_.Get(), alpha, true);
    }
}

#ifdef VIEWR_DEVTOOLS
void Canvas::snapshot(const std::wstring& path) {
    RECT client = {};
    GetClientRect(hwnd_, &client);
    ComPtr<IWICImagingFactory> wic;
    ComPtr<IWICBitmap> pixels;
    ComPtr<ID2D1RenderTarget> offscreen;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wic))) ||
        FAILED(wic->CreateBitmap(std::max<LONG>(client.right, 1), std::max<LONG>(client.bottom, 1),
                                 GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, &pixels)) ||
        FAILED(d2d_->CreateWicBitmapRenderTarget(
            pixels.Get(),
            D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_DEFAULT,
                                         D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,
                                                           D2D1_ALPHA_MODE_PREMULTIPLIED),
                                         96.0f, 96.0f),
            &offscreen))) {
        return;
    }
    // Swap the off-screen target in, render, and put the window's back.
    auto savedRt = rt_;
    auto savedContext = context_;
    auto savedBitmap = bitmap_;
    auto savedBrush = brush_;
    rt_ = offscreen;
    context_.Reset();
    rt_.As(&context_);
    bitmap_.Reset();
    brush_.Reset();
    rt_->CreateSolidColorBrush(D2D1::ColorF(0, 0, 0), &brush_);
    render();
    rt_ = savedRt;
    context_ = savedContext;
    bitmap_ = savedBitmap;
    brush_ = savedBrush;

    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> frame;
    if (SUCCEEDED(wic->CreateStream(&stream)) &&
        SUCCEEDED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder)) &&
        SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
        SUCCEEDED(encoder->CreateNewFrame(&frame, nullptr)) && SUCCEEDED(frame->Initialize(nullptr))) {
        frame->WriteSource(pixels.Get(), nullptr);
        frame->Commit();
        encoder->Commit();
    }
    // A sidecar with the state the picture alone cannot show.
    FILE* text = nullptr;
    if (_wfopen_s(&text, (path + L".txt").c_str(), L"w") == 0 && text) {
        if (image_ && image_->ok()) {
            fprintf(text, "bitmap %ux%u full %ux%u scaled %d zoom %.4f tracking %d mode %d turns %d frame %zu\n",
                    image_->width, image_->height, image_->fullWidth, image_->fullHeight,
                    image_->scaled ? 1 : 0, view_.zoom, view_.tracking ? 1 : 0,
                    static_cast<int>(mode_), turns_, frame_);
        } else {
            fprintf(text, "no image\n");
        }
        fclose(text);
    }
}
#endif

// ---------------------------------------------------------------------------
// Messages

LRESULT CALLBACK Canvas::windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    Canvas* self = reinterpret_cast<Canvas*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        auto* create = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Canvas*>(create->lpCreateParams);
        self->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    return self ? self->handleMessage(message, wParam, lParam)
                : DefWindowProcW(hwnd, message, wParam, lParam);
}

LRESULT Canvas::handleMessage(UINT message, WPARAM wParam, LPARAM lParam) {
#ifdef VIEWR_DEVTOOLS
    static const UINT kSnapshotMessage = RegisterWindowMessageW(L"ViewrSnapshot");
    if (message == kSnapshotMessage) {
        wchar_t path[MAX_PATH] = {0};
        if (GetEnvironmentVariableW(L"VIEWR_SNAPSHOT_PATH", path, MAX_PATH)) snapshot(path);
        return 0;
    }
#endif
    switch (message) {
        case WM_ERASEBKGND:
            return 1;

        case WM_DROPFILES:
            // Files dropped on the image or the panel open like any other drop.
            return SendMessageW(GetParent(hwnd_), message, wParam, lParam);

        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd_, &ps);
            paint();
            EndPaint(hwnd_, &ps);
            return 0;
        }

        case WM_SIZE: {
            if (target_) {
                target_->Resize(D2D1::SizeU(std::max<UINT>(LOWORD(lParam), 1),
                                            std::max<UINT>(HIWORD(lParam), 1)));
            }
            core::relayout(view_, mode_, orientedSize(), viewportSize());
            checkResolution();
            InvalidateRect(hwnd_, nullptr, FALSE);
            return 0;
        }

        case WM_MOUSEMOVE: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            if (!trackingLeave_) {
                TRACKMOUSEEVENT track = {sizeof(track), TME_LEAVE, hwnd_, 0};
                trackingLeave_ = TrackMouseEvent(&track) != FALSE;
            }
            if (dragging_) {
                core::pan(view_, orientedSize(), viewportSize(), p.x - dragLast_.x, p.y - dragLast_.y);
                dragLast_ = p;
                InvalidateRect(hwnd_, nullptr, FALSE);
                return 0;
            }
            showToolbar();
            int hot = buttonAt(p);
            if (hot != hot_) {
                hot_ = hot;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            return 0;
        }

        case WM_MOUSELEAVE:
            trackingLeave_ = false;
            if (hot_ != -1) {
                hot_ = -1;
                InvalidateRect(hwnd_, nullptr, FALSE);
            }
            // Leaving the image area hides the toolbar sooner.
            SetTimer(hwnd_, kTimerHideToolbar, 600, nullptr);
            return 0;

        case WM_LBUTTONDOWN: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            SetFocus(hwnd_);
            int button = buttonAt(p);
            if (button >= 0) {
                if (buttonEnabled(button)) {
                    pressed_ = button;
                    SetCapture(hwnd_);
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
                return 0;
            }
            if (overToolbar(p)) return 0;
            if (image_ && core::canPan(view_, orientedSize(), viewportSize())) {
                dragging_ = true;
                dragLast_ = p;
                SetCapture(hwnd_);
                SetCursor(LoadCursorW(nullptr, IDC_SIZEALL));
            }
            return 0;
        }

        case WM_LBUTTONUP: {
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            int pressed = pressed_;
            pressed_ = -1;
            dragging_ = false;
            if (GetCapture() == hwnd_) ReleaseCapture();
            if (pressed >= 0) {
                InvalidateRect(hwnd_, nullptr, FALSE);
                if (buttonAt(p) == pressed) {
                    PostMessageW(parent_, WM_COMMAND, MAKEWPARAM(buttonCommand(pressed), 0),
                                 reinterpret_cast<LPARAM>(hwnd_));
                }
            }
            return 0;
        }

        case WM_CAPTURECHANGED:
            if (reinterpret_cast<HWND>(lParam) != hwnd_) {
                dragging_ = false;
                if (pressed_ >= 0) {
                    pressed_ = -1;
                    InvalidateRect(hwnd_, nullptr, FALSE);
                }
            }
            return 0;

        case WM_SETCURSOR: {
            if (LOWORD(lParam) != HTCLIENT) break;
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(hwnd_, &p);
            LPCWSTR cursor = IDC_ARROW;
            if (dragging_) cursor = IDC_SIZEALL;
            else if (!overToolbar(p) && image_ && core::canPan(view_, orientedSize(), viewportSize()))
                cursor = IDC_HAND;
            SetCursor(LoadCursorW(nullptr, cursor));
            return TRUE;
        }

        case WM_MOUSEWHEEL: {
            if (!image_ || !image_->ok()) return 0;
            POINT p = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
            ScreenToClient(hwnd_, &p);
            wheelRemainder_ += GET_WHEEL_DELTA_WPARAM(wParam);
            core::SizeD image = orientedSize();
            core::SizeD viewport = viewportSize();
            bool changed = false;
            while (std::abs(wheelRemainder_) >= WHEEL_DELTA) {
                bool zoomIn = wheelRemainder_ > 0;
                wheelRemainder_ += zoomIn ? -WHEEL_DELTA : WHEEL_DELTA;
                double next = core::stepZoom(view_.zoom, zoomIn, core::fitRatio(image, viewport));
                core::zoomAt(view_, mode_, image, viewport, next, p.x, p.y);
                changed = true;
            }
            if (changed) viewChanged();
            return 0;
        }

        case WM_XBUTTONUP: {
            WORD command = GET_XBUTTON_WPARAM(wParam) == XBUTTON1 ? kCmdPrevious : kCmdNext;
            PostMessageW(parent_, WM_COMMAND, MAKEWPARAM(command, 0), reinterpret_cast<LPARAM>(hwnd_));
            return TRUE;
        }

        case WM_TIMER:
            switch (wParam) {
                case kTimerHideToolbar: {
                    POINT screen;
                    GetCursorPos(&screen);
                    POINT p = screen;
                    ScreenToClient(hwnd_, &p);
                    // Keep the toolbar while the mouse rests on it.
                    if (WindowFromPoint(screen) == hwnd_ && overToolbar(p)) return 0;
                    KillTimer(hwnd_, kTimerHideToolbar);
                    startFade(false);
                    return 0;
                }
                case kTimerFade:
                    toolbarAlpha_ += fadingIn_ ? kFadeStep * 2 : -kFadeStep;
                    if (toolbarAlpha_ >= 1.0f || toolbarAlpha_ <= 0.0f) {
                        toolbarAlpha_ = std::clamp(toolbarAlpha_, 0.0f, 1.0f);
                        fading_ = false;
                        KillTimer(hwnd_, kTimerFade);
                        if (toolbarAlpha_ <= 0) hot_ = -1;
                    }
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                case kTimerFrame:
                    KillTimer(hwnd_, kTimerFrame);
                    if (!image_ || !image_->animated() || !animate_) return 0;
                    frame_ = (frame_ + 1) % image_->frames.size();
                    if (bitmap_) {
                        bitmap_->CopyFromMemory(nullptr, image_->frames[frame_].pixels.data(),
                                                image_->width * 4);
                    }
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    startAnimation();
                    return 0;
                case kTimerLoading:
                    KillTimer(hwnd_, kTimerLoading);
                    if (pending_) {
                        loadingVisible_ = true;
                        InvalidateRect(hwnd_, nullptr, FALSE);
                    }
                    return 0;
                case kTimerToast:
                    KillTimer(hwnd_, kTimerToast);
                    toast_.clear();
                    InvalidateRect(hwnd_, nullptr, FALSE);
                    return 0;
                default:
                    break;
            }
            break;

        case WM_GETDLGCODE:
            return DLGC_WANTALLKEYS;

        default:
            break;
    }
    return DefWindowProcW(hwnd_, message, wParam, lParam);
}

} // namespace app
