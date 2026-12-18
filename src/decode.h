// Turns an image file into premultiplied BGRA pixels plus the facts the info
// panel shows. WIC handles the standard formats and any codec the user has
// installed, LibRaw handles camera RAW files, libwebp handles WebP.
//
// Every function here is safe to call from a worker thread that has
// initialised COM.
#pragma once

#include "core/exif.h"
#include "core/folder.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <windows.h>

namespace app {

struct Frame {
    std::vector<uint8_t> pixels; // premultiplied BGRA, rows of width * 4 bytes
    uint32_t delayMs = 0;        // how long an animation shows this frame
};

struct DecodedImage {
    std::wstring path;
    std::wstring error; // set when decoding failed; frames is then empty

    uint32_t width = 0; // size of each frame's pixels
    uint32_t height = 0;
    // The size the frames stand for. Larger than width/height when the
    // image was decoded at reduced size. Zoom is measured against this.
    uint32_t fullWidth = 0;
    uint32_t fullHeight = 0;
    // The image's true pixel size for the info panel. For RAW files shown
    // from their embedded preview this is the sensor image size.
    uint32_t pixelWidth = 0;
    uint32_t pixelHeight = 0;

    std::vector<Frame> frames;
    int orientation = 1;    // EXIF orientation still to apply when drawing
    bool scaled = false;    // decoded below full resolution on purpose
    bool rawPreview = false; // a RAW file shown from its embedded JPEG

    std::wstring format; // "JPEG", "CR2 (RAW)"...
    core::ExifInfo exif;
    uint64_t fileSize = 0;
    FILETIME modified = {};

    bool ok() const { return !frames.empty(); }
    bool animated() const { return frames.size() > 1; }
    size_t bytes() const;
};

struct DecodeOptions {
    // Largest width or height to decode at, for a fast first look. 0 decodes
    // at full resolution.
    uint32_t maxDimension = 0;
    // The largest bitmap the GPU accepts; images are always scaled to fit.
    uint32_t maxTexture = 16384;
    // Decode every frame of an animation, or only the first.
    bool allFrames = true;
};

std::shared_ptr<DecodedImage> decodeImage(const std::wstring& path, const DecodeOptions& options);

// Every extension Viewr can open: the RAW and WebP formats it decodes itself
// plus each extension an installed WIC codec reports.
core::FormatSet supportedFormats();

} // namespace app
