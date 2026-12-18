#include "win_print.h"

#include "core/folder.h"

#include <shlobj.h>
#include <shobjidl.h>
#include <vector>
#include <wincodec.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

// The Photo Printing Wizard (photowiz.dll). File Explorer's "Print" verb for
// images drops the selected files on it; Viewr does the same.
const CLSID kPhotoPrintingWizard = {
    0x60fd46de, 0xf830, 0x4894, {0xa6, 0x28, 0x6f, 0xa8, 0x1b, 0xc0, 0x19, 0x0d}};

// Temporary print files older than this are removed on the next start.
constexpr ULONGLONG kStaleAfter100ns = 6ull * 60 * 60 * 10000000; // six hours

std::wstring printFolder() {
    wchar_t temp[MAX_PATH] = {0};
    GetTempPathW(MAX_PATH, temp);
    return std::wstring(temp) + L"Viewr\\print";
}

bool hasTransparency(const Frame& frame) {
    for (size_t i = 3; i < frame.pixels.size(); i += 4) {
        if (frame.pixels[i] != 255) return true;
    }
    return false;
}

} // namespace

bool printsDirectly(const std::wstring& path) {
    static const wchar_t* const kDirect[] = {L".jpg", L".jpeg", L".jpe", L".jfif", L".png",
                                             L".bmp", L".dib",  L".gif", L".tif",  L".tiff"};
    const std::wstring ext = core::extensionOf(path);
    for (const wchar_t* direct : kDirect) {
        if (ext == direct) return true;
    }
    return false;
}

std::wstring exportForPrinting(const DecodedImage& image, size_t frame,
                               core::Orientation orientation, std::wstring* error) {
    *error = L"Viewr couldn't prepare the image for printing.";
    if (!image.ok() || frame >= image.frames.size()) return std::wstring();
    const Frame& source = image.frames[frame];

    uint32_t width = 0, height = 0;
    std::vector<uint32_t> pixels = core::orientPixels(
        reinterpret_cast<const uint32_t*>(source.pixels.data()), image.width, image.height,
        orientation, &width, &height);

    const bool alpha = hasTransparency(source);
    const std::wstring folder = printFolder();
    SHCreateDirectoryExW(nullptr, folder.c_str(), nullptr);
    std::wstring name = core::fileNameOf(image.path);
    size_t dot = name.find_last_of(L'.');
    if (dot != std::wstring::npos) name.erase(dot);
    const std::wstring path = folder + L"\\" + name + (alpha ? L".png" : L".jpg");

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmap> bitmap;
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> out;
    ComPtr<IPropertyBag2> options;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateBitmapFromMemory(width, height, GUID_WICPixelFormat32bppPBGRA,
                                               width * 4, static_cast<UINT>(pixels.size() * 4),
                                               reinterpret_cast<BYTE*>(pixels.data()), &bitmap)) ||
        FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) ||
        FAILED(factory->CreateEncoder(alpha ? GUID_ContainerFormatPng : GUID_ContainerFormatJpeg,
                                      nullptr, &encoder)) ||
        FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) ||
        FAILED(encoder->CreateNewFrame(&out, &options))) {
        return std::wstring();
    }
    if (!alpha && options) {
        // Print quality: high JPEG quality, no chroma subsampling loss to speak of.
        PROPBAG2 option = {};
        option.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_R4;
        value.fltVal = 0.95f;
        options->Write(1, &option, &value);
    }
    WICPixelFormatGUID format = alpha ? GUID_WICPixelFormat32bppBGRA : GUID_WICPixelFormat24bppBGR;
    if (FAILED(out->Initialize(options.Get())) || FAILED(out->SetSize(width, height)) ||
        FAILED(out->SetPixelFormat(&format)) || FAILED(out->WriteSource(bitmap.Get(), nullptr)) ||
        FAILED(out->Commit()) || FAILED(encoder->Commit())) {
        out.Reset();
        encoder.Reset();
        stream.Reset();
        DeleteFileW(path.c_str());
        return std::wstring();
    }
    error->clear();
    return path;
}

void cleanUpPrintFiles() {
    const std::wstring folder = printFolder();
    WIN32_FIND_DATAW data = {};
    HANDLE find = FindFirstFileW((folder + L"\\*").c_str(), &data);
    if (find == INVALID_HANDLE_VALUE) return;
    FILETIME nowTime = {};
    GetSystemTimeAsFileTime(&nowTime);
    const ULONGLONG now = (static_cast<ULONGLONG>(nowTime.dwHighDateTime) << 32) | nowTime.dwLowDateTime;
    do {
        if (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        ULONGLONG written = (static_cast<ULONGLONG>(data.ftLastWriteTime.dwHighDateTime) << 32) |
                            data.ftLastWriteTime.dwLowDateTime;
        // Recent files may still be printing from another Viewr window.
        if (now > written && now - written > kStaleAfter100ns) {
            DeleteFileW((folder + L"\\" + data.cFileName).c_str());
        }
    } while (FindNextFileW(find, &data));
    FindClose(find);
}

bool showPrintPictures(const std::wstring& path, std::wstring* error) {
    ComPtr<IShellItem> item;
    ComPtr<IDataObject> data;
    ComPtr<IDropTarget> wizard;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(&item))) ||
        FAILED(item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) {
        *error = L"Windows couldn't find the file to print.";
        return false;
    }
    if (FAILED(CoCreateInstance(kPhotoPrintingWizard, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&wizard)))) {
        *error = L"Windows' Print Pictures dialog isn't available on this PC.";
        return false;
    }
    // Hand the file over the way File Explorer's "Print" verb does.
    POINTL point = {0, 0};
    DWORD effect = DROPEFFECT_COPY | DROPEFFECT_LINK;
    if (FAILED(wizard->DragEnter(data.Get(), MK_LBUTTON, point, &effect))) {
        *error = L"Windows' Print Pictures dialog didn't accept the image.";
        return false;
    }
    effect = DROPEFFECT_COPY | DROPEFFECT_LINK;
    if (FAILED(wizard->Drop(data.Get(), MK_LBUTTON, point, &effect))) {
        *error = L"Windows' Print Pictures dialog didn't open.";
        return false;
    }
    return true;
}

} // namespace app
