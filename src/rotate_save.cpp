#include "rotate_save.h"

#include "core/exif.h"
#include "core/folder.h"
#include "core/view_math.h"

#include <vector>
#include <wincodec.h>
#include <windows.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

bool isJpegPath(const std::wstring& ext) {
    return ext == L".jpg" || ext == L".jpeg" || ext == L".jpe" || ext == L".jfif";
}
bool isTiffPath(const std::wstring& ext) { return ext == L".tif" || ext == L".tiff"; }
bool isReencodePath(const std::wstring& ext) {
    return ext == L".png" || ext == L".bmp" || ext == L".dib";
}

std::wstring lastError(const wchar_t* what) {
    wchar_t* buffer = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                       FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, GetLastError(), 0, reinterpret_cast<wchar_t*>(&buffer), 0, nullptr);
    std::wstring text = std::wstring(what) + (buffer ? buffer : L"");
    if (buffer) LocalFree(buffer);
    while (!text.empty() && (text.back() == L'\n' || text.back() == L'\r')) text.pop_back();
    return text;
}

bool readFile(const std::wstring& path, std::vector<uint8_t>* bytes, std::wstring* error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        *error = lastError(L"Couldn't open the file. ");
        return false;
    }
    LARGE_INTEGER size = {};
    bool ok = GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart < (1ll << 31);
    if (ok) {
        bytes->resize(static_cast<size_t>(size.QuadPart));
        DWORD read = 0;
        ok = ReadFile(file, bytes->data(), static_cast<DWORD>(bytes->size()), &read, nullptr) &&
             read == bytes->size();
    }
    CloseHandle(file);
    if (!ok) *error = L"Couldn't read the file.";
    return ok;
}

// Moves `temp` over `path`. ReplaceFile keeps the original's attributes,
// creation time and permissions.
bool swapIn(const std::wstring& temp, const std::wstring& path, std::wstring* error) {
    if (ReplaceFileW(path.c_str(), temp.c_str(), nullptr, REPLACEFILE_IGNORE_MERGE_ERRORS, nullptr,
                     nullptr) ||
        MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        return true;
    }
    *error = lastError(L"Couldn't replace the file. ");
    DeleteFileW(temp.c_str());
    return false;
}

std::wstring tempPathFor(const std::wstring& path) { return path + L".viewr-saving"; }

bool writeBytes(const std::wstring& path, const std::vector<uint8_t>& bytes, std::wstring* error) {
    std::wstring temp = tempPathFor(path);
    HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        *error = lastError(L"Couldn't save the rotation. ");
        return false;
    }
    DWORD written = 0;
    bool ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) &&
              written == bytes.size() && FlushFileBuffers(file);
    CloseHandle(file);
    if (!ok) {
        *error = L"Couldn't write the rotated file.";
        DeleteFileW(temp.c_str());
        return false;
    }
    return swapIn(temp, path, error);
}

int currentOrientation(const uint8_t* tiff, size_t size) {
    core::ExifInfo info;
    core::parseTiff(tiff, size, &info);
    return info.orientation >= 1 ? info.orientation : 1;
}

bool rotateJpeg(const std::wstring& path, int turns, std::wstring* error) {
    std::vector<uint8_t> bytes;
    if (!readFile(path, &bytes, error)) return false;
    size_t offset = 0, length = 0;
    int current = core::findJpegExif(bytes.data(), bytes.size(), &offset, &length)
                      ? currentOrientation(bytes.data() + offset, length)
                      : 1;
    if (!core::setJpegOrientation(bytes, core::rotateOrientation(current, turns))) {
        *error = L"This JPEG's EXIF data couldn't be updated.";
        return false;
    }
    return writeBytes(path, bytes, error);
}

bool rotateTiff(const std::wstring& path, int turns, std::wstring* error) {
    std::vector<uint8_t> bytes;
    if (!readFile(path, &bytes, error)) return false;
    int current = currentOrientation(bytes.data(), bytes.size());
    if (!core::setTiffOrientation(bytes, core::rotateOrientation(current, turns), true)) {
        *error = L"This TIFF's orientation couldn't be updated.";
        return false;
    }
    return writeBytes(path, bytes, error);
}

bool reencodeRotated(const std::wstring& path, int turns, std::wstring* error) {
    // A PNG may carry an EXIF orientation. Re-encoding drops it, so the
    // pixels must take on that turn as well as the user's.
    std::vector<uint8_t> bytes;
    if (!readFile(path, &bytes, error)) return false;
    size_t offset = 0, length = 0;
    if (core::findPngExif(bytes.data(), bytes.size(), &offset, &length)) {
        core::ExifInfo info;
        core::parseExifBlock(bytes.data() + offset, length, &info);
        core::Orientation stored = core::decodeOrientation(info.orientation);
        if (stored.mirror) {
            *error = L"This PNG is stored mirrored, so its rotation can't be saved.";
            return false;
        }
        turns = (turns + stored.quarterTurns) % 4;
        if (turns == 0) turns = 4; // still rewrite, to drop the stale tag
    }
    bytes.clear();

    ComPtr<IWICImagingFactory> factory;
    ComPtr<IWICBitmapDecoder> decoder;
    ComPtr<IWICBitmapFrameDecode> frame;
    ComPtr<IWICBitmapFlipRotator> rotator;
    *error = L"Couldn't re-encode the rotated image.";
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ,
                                                  WICDecodeMetadataCacheOnLoad, &decoder)) ||
        FAILED(decoder->GetFrame(0, &frame)) || FAILED(factory->CreateBitmapFlipRotator(&rotator))) {
        return false;
    }
    static const WICBitmapTransformOptions kTurns[4] = {
        WICBitmapTransformRotate0, WICBitmapTransformRotate90, WICBitmapTransformRotate180,
        WICBitmapTransformRotate270};
    WICBitmapTransformOptions option = kTurns[turns % 4];
    // The rotator reads its source lazily, so it must be fully copied into
    // memory before the original file is replaced.
    ComPtr<IWICBitmap> rotated;
    if (FAILED(rotator->Initialize(frame.Get(), option)) ||
        FAILED(factory->CreateBitmapFromSource(rotator.Get(), WICBitmapCacheOnLoad, &rotated))) {
        return false;
    }
    GUID container = {};
    decoder->GetContainerFormat(&container);
    WICPixelFormatGUID format = {};
    frame->GetPixelFormat(&format);
    frame.Reset();
    decoder.Reset();

    std::wstring temp = tempPathFor(path);
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapEncoder> encoder;
    ComPtr<IWICBitmapFrameEncode> out;
    ComPtr<IPropertyBag2> options;
    UINT width = 0, height = 0;
    rotated->GetSize(&width, &height);
    bool ok = SUCCEEDED(factory->CreateStream(&stream)) &&
              SUCCEEDED(stream->InitializeFromFilename(temp.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(factory->CreateEncoder(container, nullptr, &encoder)) &&
              SUCCEEDED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
              SUCCEEDED(encoder->CreateNewFrame(&out, &options)) &&
              SUCCEEDED(out->Initialize(options.Get())) && SUCCEEDED(out->SetSize(width, height)) &&
              SUCCEEDED(out->SetPixelFormat(&format)) &&
              SUCCEEDED(out->WriteSource(rotated.Get(), nullptr)) && SUCCEEDED(out->Commit()) &&
              SUCCEEDED(encoder->Commit());
    out.Reset();
    encoder.Reset();
    stream.Reset();
    if (!ok) {
        DeleteFileW(temp.c_str());
        return false;
    }
    error->clear();
    return swapIn(temp, path, error);
}

} // namespace

bool canSaveRotation(const std::wstring& path) {
    std::wstring ext = core::extensionOf(path);
    return isJpegPath(ext) || isTiffPath(ext) || isReencodePath(ext);
}

bool saveRotation(const std::wstring& path, int quarterTurnsClockwise, std::wstring* error) {
    int turns = ((quarterTurnsClockwise % 4) + 4) % 4;
    if (turns == 0) return true;
    std::wstring ext = core::extensionOf(path);
    if (isJpegPath(ext)) return rotateJpeg(path, turns, error);
    if (isTiffPath(ext)) return rotateTiff(path, turns, error);
    if (isReencodePath(ext)) return reencodeRotated(path, turns, error);
    *error = L"Rotation can't be saved in this format.";
    return false;
}

} // namespace app
