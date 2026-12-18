#include "decode.h"

#include "core/view_math.h"

#include <libraw/libraw.h>
#include <src/webp/decode.h>
#include <src/webp/demux.h>

#include <algorithm>
#include <cmath>
#include <ctime>
#include <propvarutil.h>
#include <wincodec.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;

namespace app {
namespace {

// Animations whose frames would take more memory than this show their
// first frame only.
constexpr size_t kMaxAnimationBytes = 512u * 1024 * 1024;

// The shortest frame delay honoured; browsers treat anything faster as 100ms.
constexpr uint32_t kMinFrameDelayMs = 20;
constexpr uint32_t kDefaultFrameDelayMs = 100;

// A RAW file's embedded preview is used when it is at least this fraction of
// the sensor image's long side.
constexpr double kMinPreviewFraction = 0.5;

struct FileData {
    std::vector<uint8_t> bytes;
    FILETIME modified = {};
};

bool readWholeFile(const std::wstring& path, FileData* out, std::wstring* error) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                              OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        *error = GetLastError() == ERROR_FILE_NOT_FOUND ? L"The file no longer exists."
                                                         : L"Viewr can't open this file.";
        return false;
    }
    LARGE_INTEGER size = {};
    bool ok = GetFileSizeEx(file, &size) != FALSE && size.QuadPart >= 0 &&
              size.QuadPart < (1ll << 32);
    if (ok) {
        GetFileTime(file, nullptr, nullptr, &out->modified);
        out->bytes.resize(static_cast<size_t>(size.QuadPart));
        size_t done = 0;
        while (ok && done < out->bytes.size()) {
            DWORD chunk = static_cast<DWORD>(std::min<size_t>(out->bytes.size() - done, 64u << 20));
            DWORD read = 0;
            ok = ReadFile(file, out->bytes.data() + done, chunk, &read, nullptr) != FALSE && read > 0;
            done += read;
        }
    }
    CloseHandle(file);
    if (!ok) *error = L"Viewr couldn't read this file.";
    return ok;
}

ComPtr<IWICImagingFactory> wicFactory() {
    ComPtr<IWICImagingFactory> factory;
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                     IID_PPV_ARGS(&factory));
    return factory;
}

// The size to decode at so neither side exceeds `limit`.
void limitSize(uint32_t width, uint32_t height, uint32_t limit, uint32_t* outW, uint32_t* outH) {
    *outW = width;
    *outH = height;
    uint32_t longest = std::max(width, height);
    if (limit == 0 || longest <= limit) return;
    double scale = static_cast<double>(limit) / longest;
    *outW = std::max(1u, static_cast<uint32_t>(std::lround(width * scale)));
    *outH = std::max(1u, static_cast<uint32_t>(std::lround(height * scale)));
}

uint32_t effectiveLimit(const DecodeOptions& options) {
    if (options.maxDimension == 0) return options.maxTexture;
    return std::min(options.maxDimension, options.maxTexture);
}

// Converts an embedded ICC profile to sRGB. Returns `source` unchanged when
// there is no profile or the transform cannot be built.
ComPtr<IWICBitmapSource> toSrgb(IWICImagingFactory* factory, IWICBitmapFrameDecode* frame,
                                IWICBitmapSource* source) {
    ComPtr<IWICBitmapSource> result = source;
    if (!frame) return result;
    UINT count = 0;
    if (FAILED(frame->GetColorContexts(0, nullptr, &count)) || count == 0) return result;

    std::vector<ComPtr<IWICColorContext>> contexts(count);
    std::vector<IWICColorContext*> raw(count);
    for (UINT i = 0; i < count; ++i) {
        if (FAILED(factory->CreateColorContext(&contexts[i]))) return result;
        raw[i] = contexts[i].Get();
    }
    UINT actual = 0;
    if (FAILED(frame->GetColorContexts(count, raw.data(), &actual))) return result;

    IWICColorContext* profile = nullptr;
    for (UINT i = 0; i < actual; ++i) {
        WICColorContextType type = WICColorContextUninitialized;
        if (SUCCEEDED(raw[i]->GetType(&type)) && type == WICColorContextProfile) {
            profile = raw[i];
            break;
        }
    }
    if (!profile) return result;

    ComPtr<IWICColorContext> srgb;
    ComPtr<IWICColorTransform> transform;
    if (FAILED(factory->CreateColorContext(&srgb)) ||
        FAILED(srgb->InitializeFromExifColorSpace(1)) ||
        FAILED(factory->CreateColorTransformer(&transform)) ||
        FAILED(transform->Initialize(source, profile, srgb.Get(), GUID_WICPixelFormat32bppBGRA))) {
        return result;
    }
    result = transform;
    return result;
}

// Runs `source` through scaling, colour management and conversion to
// premultiplied BGRA, and copies out the pixels.
bool readPixels(IWICImagingFactory* factory, IWICBitmapSource* source,
                IWICBitmapFrameDecode* colorFrame, uint32_t limit, uint32_t* width,
                uint32_t* height, std::vector<uint8_t>* pixels) {
    UINT w = 0, h = 0;
    if (FAILED(source->GetSize(&w, &h)) || w == 0 || h == 0) return false;

    ComPtr<IWICBitmapSource> current = source;
    uint32_t tw = w, th = h;
    limitSize(w, h, limit, &tw, &th);
    if (tw != w || th != h) {
        ComPtr<IWICBitmapScaler> scaler;
        if (FAILED(factory->CreateBitmapScaler(&scaler))) return false;
        if (FAILED(scaler->Initialize(current.Get(), tw, th,
                                      WICBitmapInterpolationModeHighQualityCubic)) &&
            FAILED(scaler->Initialize(current.Get(), tw, th, WICBitmapInterpolationModeFant))) {
            return false;
        }
        current = scaler;
    }

    current = toSrgb(factory, colorFrame, current.Get());

    ComPtr<IWICFormatConverter> converter;
    if (FAILED(factory->CreateFormatConverter(&converter)) ||
        FAILED(converter->Initialize(current.Get(), GUID_WICPixelFormat32bppPBGRA,
                                     WICBitmapDitherTypeNone, nullptr, 0,
                                     WICBitmapPaletteTypeMedianCut))) {
        return false;
    }

    size_t stride = static_cast<size_t>(tw) * 4;
    size_t total = stride * th;
    if (total > 0xFFFFFFFFull) return false;
    try {
        pixels->resize(total);
    } catch (const std::bad_alloc&) {
        return false;
    }
    if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(stride),
                                     static_cast<UINT>(total), pixels->data()))) {
        return false;
    }
    *width = tw;
    *height = th;
    return true;
}

std::wstring friendlyName(IWICBitmapDecoder* decoder) {
    ComPtr<IWICBitmapDecoderInfo> info;
    if (FAILED(decoder->GetDecoderInfo(&info))) return L"Image";
    UINT length = 0;
    if (FAILED(info->GetFriendlyName(0, nullptr, &length)) || length == 0) return L"Image";
    std::wstring name(length, L'\0');
    info->GetFriendlyName(length, &name[0], &length);
    while (!name.empty() && name.back() == L'\0') name.pop_back();
    for (const wchar_t* suffix : {L" Decoder", L" Codec"}) {
        size_t at = name.rfind(suffix);
        if (at != std::wstring::npos && at + wcslen(suffix) == name.size()) name.erase(at);
    }
    if (name.rfind(L"Microsoft ", 0) == 0) name.erase(0, 10);
    if (name.rfind(L"WIC ", 0) == 0) name.erase(0, 4);
    if (name == L"WMPhoto") name = L"JPEG XR";
    return name;
}

// Reads a PROPVARIANT number of any common integer or float type.
bool variantNumber(const PROPVARIANT& v, double* out) {
    switch (v.vt) {
        case VT_UI1: *out = v.bVal; return true;
        case VT_UI2: *out = v.uiVal; return true;
        case VT_UI4: *out = v.ulVal; return true;
        case VT_I2: *out = v.iVal; return true;
        case VT_I4: *out = v.lVal; return true;
        case VT_R4: *out = v.fltVal; return true;
        case VT_R8: *out = v.dblVal; return true;
        default: return false;
    }
}

std::string toUtf8(const wchar_t* text) {
    if (!text || !*text) return {};
    int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(std::max(length, 1)) - 1, '\0');
    if (length > 1) WideCharToMultiByte(CP_UTF8, 0, text, -1, &out[0], length, nullptr, nullptr);
    return out;
}

std::string exifDate(const SYSTEMTIME& t) {
    char buffer[32];
    snprintf(buffer, sizeof(buffer), "%04u:%02u:%02u %02u:%02u:%02u", t.wYear, t.wMonth, t.wDay,
             t.wHour, t.wMinute, t.wSecond);
    return buffer;
}

// Fills `exif` from WIC's format-independent photo properties. Used for
// containers whose EXIF block Viewr does not parse itself (HEIF and others).
void readPhotoProperties(IWICBitmapFrameDecode* frame, core::ExifInfo* exif) {
    ComPtr<IWICMetadataQueryReader> reader;
    if (!frame || FAILED(frame->GetMetadataQueryReader(&reader))) return;

    auto query = [&](const wchar_t* name, PROPVARIANT* value) {
        PropVariantInit(value);
        return SUCCEEDED(reader->GetMetadataByName(name, value));
    };
    auto text = [&](const wchar_t* name) {
        PROPVARIANT v;
        std::string out;
        if (query(name, &v)) {
            if (v.vt == VT_LPWSTR) out = toUtf8(v.pwszVal);
            else if (v.vt == VT_LPSTR && v.pszVal) out = v.pszVal;
        }
        PropVariantClear(&v);
        return out;
    };
    auto number = [&](const wchar_t* name, double* out) {
        PROPVARIANT v;
        bool ok = query(name, &v) && variantNumber(v, out);
        PropVariantClear(&v);
        return ok;
    };

    exif->make = text(L"System.Photo.CameraManufacturer");
    exif->model = text(L"System.Photo.CameraModel");
    exif->lens = text(L"System.Photo.LensModel");
    exif->software = text(L"System.ApplicationName");
    exif->copyright = text(L"System.Copyright");
    double value = 0;
    if (number(L"System.Photo.ExposureTime", &value)) exif->exposureTime = value;
    if (number(L"System.Photo.FNumber", &value)) exif->fNumber = value;
    if (number(L"System.Photo.ISOSpeed", &value)) exif->iso = static_cast<int>(value);
    if (number(L"System.Photo.FocalLength", &value)) exif->focalLength = value;
    if (number(L"System.Photo.FocalLengthInFilm", &value)) exif->focalLength35 = static_cast<int>(value);
    if (number(L"System.Photo.ExposureBias", &value)) {
        exif->hasExposureBias = true;
        exif->exposureBias = value;
    }
    PROPVARIANT date;
    if (query(L"System.Photo.DateTaken", &date) && date.vt == VT_FILETIME) {
        FILETIME local = {};
        SYSTEMTIME st = {};
        if (FileTimeToLocalFileTime(&date.filetime, &local) && FileTimeToSystemTime(&local, &st)) {
            exif->dateTaken = exifDate(st);
        }
    }
    PropVariantClear(&date);
}

// Reads a GIF frame's placement and timing from its metadata.
struct GifFrameInfo {
    UINT left = 0, top = 0;
    uint32_t delayMs = kDefaultFrameDelayMs;
    UINT disposal = 0;
};

UINT metadataUInt(IWICMetadataQueryReader* reader, const wchar_t* name, UINT fallback) {
    PROPVARIANT v;
    PropVariantInit(&v);
    UINT result = fallback;
    double number = 0;
    if (reader && SUCCEEDED(reader->GetMetadataByName(name, &v)) && variantNumber(v, &number)) {
        result = static_cast<UINT>(number);
    }
    PropVariantClear(&v);
    return result;
}

// Composes the frames of an animated GIF onto its logical screen.
bool decodeGifAnimation(IWICImagingFactory* factory, IWICBitmapDecoder* decoder, UINT count,
                        DecodedImage* out) {
    ComPtr<IWICMetadataQueryReader> global;
    decoder->GetMetadataQueryReader(&global);
    UINT width = metadataUInt(global.Get(), L"/logscrdesc/Width", 0);
    UINT height = metadataUInt(global.Get(), L"/logscrdesc/Height", 0);
    if (width == 0 || height == 0) return false;

    size_t frameBytes = static_cast<size_t>(width) * height * 4;
    if (frameBytes * count > kMaxAnimationBytes) return false;

    std::vector<uint8_t> canvas(frameBytes, 0);
    std::vector<uint8_t> saved;
    for (UINT i = 0; i < count; ++i) {
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(i, &frame))) break;
        ComPtr<IWICMetadataQueryReader> reader;
        frame->GetMetadataQueryReader(&reader);
        GifFrameInfo info;
        info.left = metadataUInt(reader.Get(), L"/imgdesc/Left", 0);
        info.top = metadataUInt(reader.Get(), L"/imgdesc/Top", 0);
        UINT delay = metadataUInt(reader.Get(), L"/grctlext/Delay", 10) * 10;
        info.delayMs = delay < kMinFrameDelayMs ? kDefaultFrameDelayMs : delay;
        info.disposal = metadataUInt(reader.Get(), L"/grctlext/Disposal", 0);

        uint32_t fw = 0, fh = 0;
        std::vector<uint8_t> pixels;
        if (!readPixels(factory, frame.Get(), nullptr, 0, &fw, &fh, &pixels)) break;

        if (info.disposal == 3) saved = canvas;
        // Premultiplied "over": dst = src + dst * (1 - srcAlpha).
        for (uint32_t y = 0; y < fh && info.top + y < height; ++y) {
            const uint8_t* src = &pixels[static_cast<size_t>(y) * fw * 4];
            uint8_t* dst = &canvas[(static_cast<size_t>(info.top + y) * width + info.left) * 4];
            for (uint32_t x = 0; x < fw && info.left + x < width; ++x, src += 4, dst += 4) {
                uint32_t inverse = 255u - src[3];
                if (inverse == 255) continue;
                for (int c = 0; c < 4; ++c) {
                    dst[c] = static_cast<uint8_t>(src[c] + (dst[c] * inverse + 127) / 255);
                }
            }
        }
        out->frames.push_back(Frame{canvas, info.delayMs});

        if (info.disposal == 2) {
            for (uint32_t y = 0; y < fh && info.top + y < height; ++y) {
                uint8_t* row = &canvas[(static_cast<size_t>(info.top + y) * width + info.left) * 4];
                size_t span = std::min<size_t>(fw, width - info.left) * 4;
                std::fill(row, row + span, static_cast<uint8_t>(0));
            }
        } else if (info.disposal == 3 && !saved.empty()) {
            canvas = saved;
        }
    }
    if (out->frames.empty()) return false;
    out->width = out->fullWidth = out->pixelWidth = width;
    out->height = out->fullHeight = out->pixelHeight = height;
    return true;
}

bool isExifOrientedContainer(const std::vector<uint8_t>& bytes) {
    static const uint8_t kPng[4] = {0x89, 'P', 'N', 'G'};
    return core::isJpeg(bytes.data(), bytes.size()) || core::isTiff(bytes.data(), bytes.size()) ||
           (bytes.size() > 4 && std::equal(kPng, kPng + 4, bytes.begin()));
}

// Pulls the EXIF block out of JPEG, TIFF and PNG files.
void parseContainerExif(const std::vector<uint8_t>& bytes, core::ExifInfo* exif) {
    size_t offset = 0, length = 0;
    if (core::findJpegExif(bytes.data(), bytes.size(), &offset, &length) ||
        core::findPngExif(bytes.data(), bytes.size(), &offset, &length)) {
        core::parseExifBlock(bytes.data() + offset, length, exif);
    } else if (core::isTiff(bytes.data(), bytes.size())) {
        core::parseTiff(bytes.data(), bytes.size(), exif);
    }
}

// Decodes with WIC from bytes in memory. `parseExif` adds the container's
// EXIF fields and orientation to `out`.
bool decodeWithWic(const uint8_t* data, size_t size, const DecodeOptions& options, bool parseExif,
                   DecodedImage* out) {
    ComPtr<IWICImagingFactory> factory = wicFactory();
    ComPtr<IWICStream> stream;
    ComPtr<IWICBitmapDecoder> decoder;
    if (!factory || FAILED(factory->CreateStream(&stream)) ||
        FAILED(stream->InitializeFromMemory(const_cast<BYTE*>(data), static_cast<DWORD>(size))) ||
        FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                                WICDecodeMetadataCacheOnDemand, &decoder))) {
        return false;
    }
    if (out->format.empty()) out->format = friendlyName(decoder.Get());

    UINT count = 0;
    decoder->GetFrameCount(&count);
    if (count == 0) return false;

    GUID container = {};
    decoder->GetContainerFormat(&container);
    if (count > 1 && options.allFrames && container == GUID_ContainerFormatGif &&
        decodeGifAnimation(factory.Get(), decoder.Get(), count, out)) {
        return true;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return false;
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);

    std::vector<uint8_t> pixels;
    uint32_t pw = 0, ph = 0;
    if (!readPixels(factory.Get(), frame.Get(), frame.Get(), effectiveLimit(options), &pw, &ph,
                    &pixels)) {
        return false;
    }
    out->frames.push_back(Frame{std::move(pixels), 0});
    out->width = pw;
    out->height = ph;
    out->pixelWidth = w;
    out->pixelHeight = h;
    uint32_t textureW = 0, textureH = 0;
    limitSize(w, h, options.maxTexture, &textureW, &textureH);
    // Zoom is measured against what a full decode would produce, which the
    // GPU limit may itself cap.
    out->fullWidth = textureW;
    out->fullHeight = textureH;
    out->scaled = pw < textureW || ph < textureH;

    if (parseExif && !out->exif.any()) readPhotoProperties(frame.Get(), &out->exif);
    return true;
}

void rgbToPremultipliedBgra(const uint8_t* rgb, uint32_t width, uint32_t height,
                            std::vector<uint8_t>* out) {
    out->resize(static_cast<size_t>(width) * height * 4);
    uint8_t* dst = out->data();
    for (size_t i = 0, n = static_cast<size_t>(width) * height; i < n; ++i, rgb += 3, dst += 4) {
        dst[0] = rgb[2];
        dst[1] = rgb[1];
        dst[2] = rgb[0];
        dst[3] = 255;
    }
}

// Shrinks BGRA pixels to fit `limit` with WIC. Leaves smaller images alone.
bool fitPixels(std::vector<uint8_t>* pixels, uint32_t* width, uint32_t* height, uint32_t limit) {
    uint32_t tw = 0, th = 0;
    limitSize(*width, *height, limit, &tw, &th);
    if (tw == *width && th == *height) return true;
    ComPtr<IWICImagingFactory> factory = wicFactory();
    ComPtr<IWICBitmap> bitmap;
    if (!factory || FAILED(factory->CreateBitmapFromMemory(
                        *width, *height, GUID_WICPixelFormat32bppPBGRA, *width * 4,
                        static_cast<UINT>(pixels->size()), pixels->data(), &bitmap))) {
        return false;
    }
    std::vector<uint8_t> scaled;
    uint32_t sw = 0, sh = 0;
    if (!readPixels(factory.Get(), bitmap.Get(), nullptr, limit, &sw, &sh, &scaled)) return false;
    pixels->swap(scaled);
    *width = sw;
    *height = sh;
    return true;
}

int flipToOrientation(int flip) {
    switch (flip) {
        case 3: return 3;
        case 5: return 8;
        case 6: return 6;
        default: return 1;
    }
}

std::wstring upperExtension(const std::wstring& path) {
    std::wstring ext = core::extensionOf(path);
    if (!ext.empty()) ext.erase(0, 1);
    for (wchar_t& c : ext) c = static_cast<wchar_t>(towupper(c));
    return ext;
}

// Fills the EXIF fields LibRaw knows that the TIFF parse did not find.
void fillFromLibRaw(const LibRaw& raw, core::ExifInfo* exif) {
    const libraw_data_t& d = raw.imgdata;
    if (exif->make.empty()) exif->make = d.idata.make;
    if (exif->model.empty()) exif->model = d.idata.model;
    if (exif->lens.empty()) exif->lens = d.lens.Lens;
    if (exif->lensMake.empty()) exif->lensMake = d.lens.LensMake;
    if (exif->iso <= 0 && d.other.iso_speed > 0) exif->iso = static_cast<int>(std::lround(d.other.iso_speed));
    if (exif->exposureTime <= 0 && d.other.shutter > 0) exif->exposureTime = d.other.shutter;
    if (exif->fNumber <= 0 && d.other.aperture > 0) exif->fNumber = d.other.aperture;
    if (exif->focalLength <= 0 && d.other.focal_len > 0) exif->focalLength = d.other.focal_len;
    if (exif->focalLength35 <= 0 && d.lens.FocalLengthIn35mmFormat > 0) {
        exif->focalLength35 = d.lens.FocalLengthIn35mmFormat;
    }
    if (exif->artist.empty()) exif->artist = d.other.artist;
    if (exif->description.empty()) exif->description = d.other.desc;
    if (exif->dateTaken.empty() && d.other.timestamp > 0) {
        tm local = {};
        time_t stamp = d.other.timestamp;
        if (localtime_s(&local, &stamp) == 0) {
            char buffer[32];
            strftime(buffer, sizeof(buffer), "%Y:%m:%d %H:%M:%S", &local);
            exif->dateTaken = buffer;
        }
    }
    const libraw_gps_info_t& gps = d.other.parsed_gps;
    if (!exif->hasGps && gps.gpsparsed) {
        double lat = gps.latitude[0] + gps.latitude[1] / 60.0 + gps.latitude[2] / 3600.0;
        double lon = gps.longitude[0] + gps.longitude[1] / 60.0 + gps.longitude[2] / 3600.0;
        if (lat != 0 || lon != 0) {
            exif->hasGps = true;
            exif->latitude = gps.latref == 'S' ? -lat : lat;
            exif->longitude = gps.longref == 'W' ? -lon : lon;
            if (gps.altitude != 0) {
                exif->hasAltitude = true;
                exif->altitude = gps.altref == 1 ? -gps.altitude : gps.altitude;
            }
        }
    }
}

bool decodeRaw(const std::vector<uint8_t>& bytes, const DecodeOptions& options, DecodedImage* out) {
    std::unique_ptr<LibRaw> raw(new (std::nothrow) LibRaw(0));
    if (!raw) return false;
    raw->imgdata.params.use_camera_wb = 1;
    raw->imgdata.params.output_bps = 8;
    if (raw->open_buffer(bytes.data(), bytes.size()) != LIBRAW_SUCCESS) return false;

    // Most RAW formats are TIFF inside, and the TIFF parse reads more fields.
    core::parseTiff(bytes.data(), bytes.size(), &out->exif);
    fillFromLibRaw(*raw, &out->exif);
    out->format = upperExtension(out->path) + L" (RAW)";

    const libraw_image_sizes_t& sizes = raw->imgdata.sizes;
    const uint32_t sensorLong = std::max<uint32_t>(sizes.width, sizes.height);
    const int orientation = flipToOrientation(sizes.flip);
    out->pixelWidth = sizes.width;
    out->pixelHeight = sizes.height;

    // The embedded preview first: it is full size on most cameras, and
    // decoding it is many times faster than developing the RAW data.
    if (raw->unpack_thumb() == LIBRAW_SUCCESS) {
        int error = 0;
        libraw_processed_image_t* thumb = raw->dcraw_make_mem_thumb(&error);
        if (thumb) {
            DecodedImage preview;
            bool decoded = false;
            if (thumb->type == LIBRAW_IMAGE_JPEG) {
                decoded = decodeWithWic(thumb->data, thumb->data_size, options, false, &preview);
            } else if (thumb->type == LIBRAW_IMAGE_BITMAP && thumb->colors == 3 && thumb->bits == 8) {
                std::vector<uint8_t> pixels;
                rgbToPremultipliedBgra(thumb->data, thumb->width, thumb->height, &pixels);
                uint32_t w = thumb->width, h = thumb->height;
                preview.fullWidth = w;
                preview.fullHeight = h;
                decoded = fitPixels(&pixels, &w, &h, effectiveLimit(options));
                preview.width = w;
                preview.height = h;
                preview.scaled = w < preview.fullWidth;
                preview.frames.push_back(Frame{std::move(pixels), 0});
            }
            LibRaw::dcraw_clear_mem(thumb);
            uint32_t previewLong = std::max(preview.fullWidth, preview.fullHeight);
            if (decoded && previewLong >= sensorLong * kMinPreviewFraction) {
                out->frames = std::move(preview.frames);
                out->width = preview.width;
                out->height = preview.height;
                out->fullWidth = preview.fullWidth;
                out->fullHeight = preview.fullHeight;
                out->scaled = preview.scaled;
                out->orientation = orientation;
                out->rawPreview = true;
                return true;
            }
        }
    }

    // No usable preview: develop the RAW data. Half size is four times
    // faster and plenty for a screen-sized first look.
    bool half = options.maxDimension != 0 && options.maxDimension * 2 <= sensorLong;
    raw->imgdata.params.half_size = half ? 1 : 0;
    if (raw->unpack() != LIBRAW_SUCCESS || raw->dcraw_process() != LIBRAW_SUCCESS) return false;
    int error = 0;
    libraw_processed_image_t* image = raw->dcraw_make_mem_image(&error);
    if (!image) return false;
    bool ok = image->type == LIBRAW_IMAGE_BITMAP && image->colors == 3 && image->bits == 8;
    if (ok) {
        std::vector<uint8_t> pixels;
        rgbToPremultipliedBgra(image->data, image->width, image->height, &pixels);
        uint32_t w = image->width, h = image->height;
        uint32_t fullW = half ? w * 2 : w;
        uint32_t fullH = half ? h * 2 : h;
        limitSize(fullW, fullH, options.maxTexture, &out->fullWidth, &out->fullHeight);
        ok = fitPixels(&pixels, &w, &h, effectiveLimit(options));
        out->width = w;
        out->height = h;
        out->scaled = w < out->fullWidth;
        out->frames.push_back(Frame{std::move(pixels), 0});
        out->orientation = 1; // the developed image is already upright
    }
    LibRaw::dcraw_clear_mem(image);
    return ok;
}

bool isWebP(const std::vector<uint8_t>& bytes) {
    return bytes.size() >= 12 && std::equal(bytes.begin(), bytes.begin() + 4, "RIFF") &&
           std::equal(bytes.begin() + 8, bytes.begin() + 12, "WEBP");
}

bool decodeWebP(const std::vector<uint8_t>& bytes, const DecodeOptions& options, DecodedImage* out) {
    WebPData data = {bytes.data(), bytes.size()};
    WebPAnimDecoderOptions animOptions;
    if (!WebPAnimDecoderOptionsInit(&animOptions)) return false;
    animOptions.color_mode = MODE_bgrA; // premultiplied BGRA
    animOptions.use_threads = 0;
    WebPAnimDecoder* decoder = WebPAnimDecoderNew(&data, &animOptions);
    if (!decoder) return false;

    WebPAnimInfo info = {};
    bool ok = WebPAnimDecoderGetInfo(decoder, &info) != 0 && info.canvas_width > 0;
    if (ok) {
        const size_t frameBytes = static_cast<size_t>(info.canvas_width) * info.canvas_height * 4;
        const bool all = options.allFrames && frameBytes * info.frame_count <= kMaxAnimationBytes;
        int previous = 0;
        while (WebPAnimDecoderHasMoreFrames(decoder)) {
            uint8_t* buffer = nullptr;
            int timestamp = 0;
            if (!WebPAnimDecoderGetNext(decoder, &buffer, &timestamp)) break;
            uint32_t delay = static_cast<uint32_t>(std::max(0, timestamp - previous));
            previous = timestamp;
            out->frames.push_back(Frame{std::vector<uint8_t>(buffer, buffer + frameBytes),
                                        delay < kMinFrameDelayMs ? kDefaultFrameDelayMs : delay});
            if (!all) break;
        }
        ok = !out->frames.empty();
        out->width = out->fullWidth = out->pixelWidth = info.canvas_width;
        out->height = out->fullHeight = out->pixelHeight = info.canvas_height;
        out->format = info.frame_count > 1 ? L"WebP (animated)" : L"WebP";

        WebPChunkIterator chunk;
        const WebPDemuxer* demux = WebPAnimDecoderGetDemuxer(decoder);
        if (demux && WebPDemuxGetChunk(demux, "EXIF", 1, &chunk)) {
            core::parseExifBlock(chunk.chunk.bytes, chunk.chunk.size, &out->exif);
            WebPDemuxReleaseChunkIterator(&chunk);
            if (out->exif.orientation) out->orientation = out->exif.orientation;
        }
    }
    WebPAnimDecoderDelete(decoder);
    return ok;
}

} // namespace

size_t DecodedImage::bytes() const {
    size_t total = 0;
    for (const Frame& f : frames) total += f.pixels.size();
    return total;
}

std::shared_ptr<DecodedImage> decodeImage(const std::wstring& path, const DecodeOptions& options) {
    auto image = std::make_shared<DecodedImage>();
    image->path = path;

    FileData file;
    if (!readWholeFile(path, &file, &image->error)) return image;
    image->fileSize = file.bytes.size();
    image->modified = file.modified;
    if (file.bytes.empty()) {
        image->error = L"This file is empty.";
        return image;
    }

    const std::wstring ext = core::extensionOf(path);
    bool ok = false;
    if (core::isRawExtension(ext)) {
        ok = decodeRaw(file.bytes, options, image.get());
        if (!ok) {
            // Let an installed RAW codec have a go before giving up.
            DecodedImage viaWic;
            viaWic.path = path;
            if (decodeWithWic(file.bytes.data(), file.bytes.size(), options, true, &viaWic)) {
                viaWic.exif = image->exif;
                viaWic.fileSize = image->fileSize;
                viaWic.modified = image->modified;
                *image = std::move(viaWic);
                ok = true;
            }
        }
    } else if (isWebP(file.bytes)) {
        ok = decodeWebP(file.bytes, options, image.get());
    } else {
        parseContainerExif(file.bytes, &image->exif);
        ok = decodeWithWic(file.bytes.data(), file.bytes.size(), options, true, image.get());
        if (ok && isExifOrientedContainer(file.bytes) && image->exif.orientation >= 1) {
            image->orientation = image->exif.orientation;
        }
    }

    if (!ok) {
        image->frames.clear();
        image->error = L"Viewr can't display this file. It may be damaged, or in a format "
                       L"that needs a codec Windows doesn't have.";
    }
    return image;
}

core::FormatSet supportedFormats() {
    core::FormatSet formats;
    for (const std::wstring& ext : core::rawExtensions()) formats.add(ext);
    formats.add(L".webp");

    ComPtr<IWICImagingFactory> factory = wicFactory();
    ComPtr<IEnumUnknown> components;
    if (!factory || FAILED(factory->CreateComponentEnumerator(WICDecoder, WICComponentEnumerateDefault,
                                                              &components))) {
        return formats;
    }
    ComPtr<IUnknown> unknown;
    ULONG fetched = 0;
    while (components->Next(1, &unknown, &fetched) == S_OK && fetched == 1) {
        ComPtr<IWICBitmapDecoderInfo> info;
        if (SUCCEEDED(unknown.As(&info))) {
            UINT length = 0;
            if (SUCCEEDED(info->GetFileExtensions(0, nullptr, &length)) && length > 1) {
                std::wstring list(length, L'\0');
                info->GetFileExtensions(length, &list[0], &length);
                size_t start = 0;
                while (start < list.size()) {
                    size_t comma = list.find(L',', start);
                    if (comma == std::wstring::npos) comma = list.size();
                    std::wstring ext = list.substr(start, comma - start);
                    while (!ext.empty() && (ext.back() == L'\0' || ext.back() == L' ')) ext.pop_back();
                    while (!ext.empty() && ext.front() == L' ') ext.erase(0, 1);
                    formats.add(ext);
                    start = comma + 1;
                }
            }
        }
        unknown.Reset();
    }
    return formats;
}

} // namespace app
