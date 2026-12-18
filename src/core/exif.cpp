#include "exif.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace core {
namespace {

// Tags read from the first directory (IFD0).
constexpr uint16_t kTagDescription = 0x010E;
constexpr uint16_t kTagMake = 0x010F;
constexpr uint16_t kTagModel = 0x0110;
constexpr uint16_t kTagOrientation = 0x0112;
constexpr uint16_t kTagSoftware = 0x0131;
constexpr uint16_t kTagDateTime = 0x0132;
constexpr uint16_t kTagArtist = 0x013B;
constexpr uint16_t kTagCopyright = 0x8298;
constexpr uint16_t kTagExifIfd = 0x8769;
constexpr uint16_t kTagGpsIfd = 0x8825;

// Tags read from the EXIF directory.
constexpr uint16_t kTagExposureTime = 0x829A;
constexpr uint16_t kTagFNumber = 0x829D;
constexpr uint16_t kTagExposureProgram = 0x8822;
constexpr uint16_t kTagIso = 0x8827;
constexpr uint16_t kTagDateOriginal = 0x9003;
constexpr uint16_t kTagShutterSpeedValue = 0x9201;
constexpr uint16_t kTagApertureValue = 0x9202;
constexpr uint16_t kTagExposureBias = 0x9204;
constexpr uint16_t kTagMeteringMode = 0x9207;
constexpr uint16_t kTagFlash = 0x9209;
constexpr uint16_t kTagFocalLength = 0x920A;
constexpr uint16_t kTagColorSpace = 0xA001;
constexpr uint16_t kTagWhiteBalance = 0xA403;
constexpr uint16_t kTagFocalLength35 = 0xA405;
constexpr uint16_t kTagLensMake = 0xA433;
constexpr uint16_t kTagLensModel = 0xA434;

// TIFF field types.
constexpr uint16_t kTypeByte = 1;
constexpr uint16_t kTypeAscii = 2;
constexpr uint16_t kTypeShort = 3;
constexpr uint16_t kTypeLong = 4;
constexpr uint16_t kTypeRational = 5;
constexpr uint16_t kTypeSShort = 8;
constexpr uint16_t kTypeSLong = 9;
constexpr uint16_t kTypeSRational = 10;
constexpr uint16_t kTypeFloat = 11;
constexpr uint16_t kTypeDouble = 12;

// Directories larger than this are treated as corrupt.
constexpr uint16_t kMaxEntries = 1000;

size_t typeSize(uint16_t type) {
    switch (type) {
        case 1: case 2: case 6: case 7: return 1;
        case 3: case 8: return 2;
        case 4: case 9: case 11: case 13: return 4;
        case 5: case 10: case 12: return 8;
        default: return 0;
    }
}

// Bounds-checked reads in the structure's byte order.
struct Tiff {
    const uint8_t* data = nullptr;
    size_t size = 0;
    bool little = true;

    bool has(size_t offset, size_t count) const {
        return offset <= size && count <= size - offset;
    }
    uint16_t u16(size_t at) const {
        if (!has(at, 2)) return 0;
        return little ? static_cast<uint16_t>(data[at] | (data[at + 1] << 8))
                      : static_cast<uint16_t>((data[at] << 8) | data[at + 1]);
    }
    uint32_t u32(size_t at) const {
        if (!has(at, 4)) return 0;
        if (little) {
            return static_cast<uint32_t>(data[at]) | (static_cast<uint32_t>(data[at + 1]) << 8) |
                   (static_cast<uint32_t>(data[at + 2]) << 16) |
                   (static_cast<uint32_t>(data[at + 3]) << 24);
        }
        return (static_cast<uint32_t>(data[at]) << 24) |
               (static_cast<uint32_t>(data[at + 1]) << 16) |
               (static_cast<uint32_t>(data[at + 2]) << 8) | static_cast<uint32_t>(data[at + 3]);
    }
};

// One directory entry, located.
struct Entry {
    uint16_t tag = 0;
    uint16_t type = 0;
    uint32_t count = 0;
    size_t valueAt = 0; // where the value bytes start
    bool valid = false;
};

Entry readEntry(const Tiff& t, size_t at) {
    Entry e;
    e.tag = t.u16(at);
    e.type = t.u16(at + 2);
    e.count = t.u32(at + 4);
    size_t unit = typeSize(e.type);
    if (unit == 0 || e.count == 0 || e.count > 0x10000000u) return e;
    size_t bytes = unit * e.count;
    e.valueAt = bytes <= 4 ? at + 8 : t.u32(at + 8);
    e.valid = t.has(e.valueAt, bytes);
    return e;
}

bool readUnsigned(const Tiff& t, const Entry& e, uint32_t index, uint32_t* value) {
    if (!e.valid || index >= e.count) return false;
    switch (e.type) {
        case kTypeByte: *value = t.data[e.valueAt + index]; return true;
        case kTypeShort: *value = t.u16(e.valueAt + index * 2); return true;
        case kTypeLong: *value = t.u32(e.valueAt + index * 4); return true;
        case kTypeSShort: *value = static_cast<uint32_t>(static_cast<int16_t>(t.u16(e.valueAt + index * 2))); return true;
        case kTypeSLong: *value = t.u32(e.valueAt + index * 4); return true;
        default: return false;
    }
}

bool readRational(const Tiff& t, const Entry& e, uint32_t index, double* value) {
    if (!e.valid || index >= e.count) return false;
    if (e.type == kTypeRational) {
        uint32_t num = t.u32(e.valueAt + index * 8);
        uint32_t den = t.u32(e.valueAt + index * 8 + 4);
        if (den == 0) return false;
        *value = static_cast<double>(num) / den;
        return true;
    }
    if (e.type == kTypeSRational) {
        int32_t num = static_cast<int32_t>(t.u32(e.valueAt + index * 8));
        int32_t den = static_cast<int32_t>(t.u32(e.valueAt + index * 8 + 4));
        if (den == 0) return false;
        *value = static_cast<double>(num) / den;
        return true;
    }
    if (e.type == kTypeFloat) {
        uint32_t bits = t.u32(e.valueAt + index * 4);
        float f = 0;
        std::memcpy(&f, &bits, sizeof(f));
        *value = f;
        return std::isfinite(*value);
    }
    if (e.type == kTypeDouble) {
        uint64_t high = t.u32(e.valueAt + index * 8 + (t.little ? 4 : 0));
        uint64_t low = t.u32(e.valueAt + index * 8 + (t.little ? 0 : 4));
        uint64_t bits = (high << 32) | low;
        std::memcpy(value, &bits, sizeof(*value));
        return std::isfinite(*value);
    }
    uint32_t whole = 0;
    if (readUnsigned(t, e, index, &whole)) {
        *value = whole;
        return true;
    }
    return false;
}

std::string trim(std::string text) {
    while (!text.empty() &&
           (text.back() == '\0' || std::isspace(static_cast<unsigned char>(text.back())))) {
        text.pop_back();
    }
    size_t start = 0;
    while (start < text.size() && std::isspace(static_cast<unsigned char>(text[start]))) ++start;
    return text.substr(start);
}

std::string readText(const Tiff& t, const Entry& e) {
    if (!e.valid || (e.type != kTypeAscii && e.type != 7 && e.type != kTypeByte)) return {};
    const char* start = reinterpret_cast<const char*>(t.data + e.valueAt);
    size_t length = strnlen(start, e.count);
    return trim(std::string(start, length));
}

// Calls `visit` for each entry of the directory at `offset`. False when the
// directory is out of bounds.
template <typename Visit>
bool forEachEntry(const Tiff& t, size_t offset, Visit visit) {
    if (offset == 0 || !t.has(offset, 2)) return false;
    uint16_t count = t.u16(offset);
    if (count > kMaxEntries || !t.has(offset + 2, static_cast<size_t>(count) * 12)) return false;
    for (uint16_t i = 0; i < count; ++i) {
        visit(readEntry(t, offset + 2 + static_cast<size_t>(i) * 12));
    }
    return true;
}

double readDegrees(const Tiff& t, const Entry& e) {
    double d = 0, m = 0, s = 0;
    if (!readRational(t, e, 0, &d)) return 0;
    readRational(t, e, 1, &m);
    readRational(t, e, 2, &s);
    return d + m / 60.0 + s / 3600.0;
}

bool openTiff(const uint8_t* data, size_t size, Tiff* t, uint32_t* firstIfd) {
    if (size < 8) return false;
    if (data[0] == 'I' && data[1] == 'I') t->little = true;
    else if (data[0] == 'M' && data[1] == 'M') t->little = false;
    else return false;
    t->data = data;
    t->size = size;
    uint16_t magic = t->u16(2);
    // 42 is TIFF; 0x55 is Panasonic RW2; "RO" and "RS" are Olympus ORF.
    if (magic != 42 && magic != 0x55 && magic != 0x4F52 && magic != 0x5352) return false;
    *firstIfd = t->u32(4);
    return *firstIfd >= 8 && t->has(*firstIfd, 2);
}

std::string fixed1(double value) {
    char buffer[64];
    std::snprintf(buffer, sizeof(buffer), "%.1f", value);
    std::string text = buffer;
    if (text.size() > 2 && text.compare(text.size() - 2, 2, ".0") == 0) text.resize(text.size() - 2);
    if (text == "-0") text = "0";
    return text;
}

bool startsWithNoCase(const std::string& text, const std::string& prefix) {
    if (prefix.empty() || prefix.size() > text.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(text[i])) !=
            std::tolower(static_cast<unsigned char>(prefix[i]))) {
            return false;
        }
    }
    return true;
}

void put16(std::vector<uint8_t>& out, size_t at, uint16_t value, bool little) {
    if (little) {
        out[at] = static_cast<uint8_t>(value);
        out[at + 1] = static_cast<uint8_t>(value >> 8);
    } else {
        out[at] = static_cast<uint8_t>(value >> 8);
        out[at + 1] = static_cast<uint8_t>(value);
    }
}

void put32(std::vector<uint8_t>& out, size_t at, uint32_t value, bool little) {
    for (int i = 0; i < 4; ++i) {
        int shift = little ? i * 8 : (3 - i) * 8;
        out[at + static_cast<size_t>(i)] = static_cast<uint8_t>(value >> shift);
    }
}

void append16be(std::vector<uint8_t>& out, uint16_t value) {
    out.push_back(static_cast<uint8_t>(value >> 8));
    out.push_back(static_cast<uint8_t>(value));
}

} // namespace

bool ExifInfo::any() const {
    return !make.empty() || !model.empty() || !lens.empty() || !software.empty() ||
           !artist.empty() || !copyright.empty() || !description.empty() ||
           !dateTaken.empty() || orientation != 0 || exposureTime > 0 || fNumber > 0 ||
           focalLength > 0 || iso > 0 || hasExposureBias || flash >= 0 || hasGps;
}

bool parseTiff(const uint8_t* data, size_t size, ExifInfo* out) {
    Tiff t;
    uint32_t ifd0 = 0;
    if (!openTiff(data, size, &t, &ifd0)) return false;

    uint32_t exifIfd = 0;
    uint32_t gpsIfd = 0;
    std::string modifiedDate;
    forEachEntry(t, ifd0, [&](const Entry& e) {
        uint32_t value = 0;
        switch (e.tag) {
            case kTagMake: out->make = readText(t, e); break;
            case kTagModel: out->model = readText(t, e); break;
            case kTagSoftware: out->software = readText(t, e); break;
            case kTagArtist: out->artist = readText(t, e); break;
            case kTagCopyright: out->copyright = readText(t, e); break;
            case kTagDescription: out->description = readText(t, e); break;
            case kTagDateTime: modifiedDate = readText(t, e); break;
            case kTagOrientation:
                if (readUnsigned(t, e, 0, &value) && value >= 1 && value <= 8) {
                    out->orientation = static_cast<int>(value);
                }
                break;
            case kTagExifIfd: readUnsigned(t, e, 0, &exifIfd); break;
            case kTagGpsIfd: readUnsigned(t, e, 0, &gpsIfd); break;
            default: break;
        }
    });

    double shutterApex = 0, apertureApex = 0;
    bool haveShutterApex = false, haveApertureApex = false;
    forEachEntry(t, exifIfd, [&](const Entry& e) {
        uint32_t value = 0;
        double number = 0;
        switch (e.tag) {
            case kTagExposureTime:
                if (readRational(t, e, 0, &number) && number > 0) out->exposureTime = number;
                break;
            case kTagFNumber:
                if (readRational(t, e, 0, &number) && number > 0) out->fNumber = number;
                break;
            case kTagShutterSpeedValue:
                haveShutterApex = readRational(t, e, 0, &shutterApex);
                break;
            case kTagApertureValue:
                haveApertureApex = readRational(t, e, 0, &apertureApex);
                break;
            case kTagFocalLength:
                if (readRational(t, e, 0, &number) && number > 0) out->focalLength = number;
                break;
            case kTagFocalLength35:
                if (readUnsigned(t, e, 0, &value)) out->focalLength35 = static_cast<int>(value);
                break;
            case kTagIso:
                if (readUnsigned(t, e, 0, &value)) out->iso = static_cast<int>(value);
                break;
            case kTagExposureBias:
                if (readRational(t, e, 0, &number)) {
                    out->hasExposureBias = true;
                    out->exposureBias = number;
                }
                break;
            case kTagExposureProgram:
                if (readUnsigned(t, e, 0, &value)) out->exposureProgram = static_cast<int>(value);
                break;
            case kTagMeteringMode:
                if (readUnsigned(t, e, 0, &value)) out->meteringMode = static_cast<int>(value);
                break;
            case kTagFlash:
                if (readUnsigned(t, e, 0, &value)) out->flash = static_cast<int>(value);
                break;
            case kTagWhiteBalance:
                if (readUnsigned(t, e, 0, &value)) out->whiteBalance = static_cast<int>(value);
                break;
            case kTagColorSpace:
                if (readUnsigned(t, e, 0, &value)) out->colorSpace = static_cast<int>(value);
                break;
            case kTagDateOriginal: out->dateTaken = readText(t, e); break;
            case kTagLensMake: out->lensMake = readText(t, e); break;
            case kTagLensModel: out->lens = readText(t, e); break;
            default: break;
        }
    });
    // Fall back to the APEX values some cameras write instead.
    if (out->exposureTime <= 0 && haveShutterApex) out->exposureTime = std::pow(2.0, -shutterApex);
    if (out->fNumber <= 0 && haveApertureApex) out->fNumber = std::pow(2.0, apertureApex / 2.0);
    if (out->dateTaken.empty()) out->dateTaken = modifiedDate;

    std::string latRef, lonRef;
    double lat = 0, lon = 0;
    bool haveLat = false, haveLon = false;
    bool belowSeaLevel = false;
    forEachEntry(t, gpsIfd, [&](const Entry& e) {
        uint32_t value = 0;
        double number = 0;
        switch (e.tag) {
            case 1: latRef = readText(t, e); break;
            case 2: lat = readDegrees(t, e); haveLat = e.valid; break;
            case 3: lonRef = readText(t, e); break;
            case 4: lon = readDegrees(t, e); haveLon = e.valid; break;
            case 5: belowSeaLevel = readUnsigned(t, e, 0, &value) && value == 1; break;
            case 6:
                if (readRational(t, e, 0, &number)) {
                    out->hasAltitude = true;
                    out->altitude = number;
                }
                break;
            default: break;
        }
    });
    if (haveLat && haveLon && !(lat == 0 && lon == 0)) {
        out->hasGps = true;
        out->latitude = (latRef == "S") ? -lat : lat;
        out->longitude = (lonRef == "W") ? -lon : lon;
    }
    if (belowSeaLevel) out->altitude = -out->altitude;
    if (!out->hasGps) out->hasAltitude = false;
    return true;
}

bool parseExifBlock(const uint8_t* data, size_t size, ExifInfo* out) {
    if (size >= 6 && std::memcmp(data, "Exif\0\0", 6) == 0) {
        data += 6;
        size -= 6;
    }
    return parseTiff(data, size, out);
}

bool isJpeg(const uint8_t* data, size_t size) {
    return size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF;
}

bool isTiff(const uint8_t* data, size_t size) {
    return size >= 4 && ((data[0] == 'I' && data[1] == 'I' && data[2] == 42 && data[3] == 0) ||
                         (data[0] == 'M' && data[1] == 'M' && data[2] == 0 && data[3] == 42));
}

namespace {

// Walks a JPEG's marker segments up to the image data. Calls `visit(marker,
// segmentStart, segmentLength)` where segmentStart is the 0xFF byte and the
// length is the stored length (which counts its own two bytes). `visit`
// returns false to stop.
template <typename Visit>
void walkJpeg(const uint8_t* data, size_t size, Visit visit) {
    size_t at = 2;
    while (at + 4 <= size) {
        if (data[at] != 0xFF) return;
        uint8_t marker = data[at + 1];
        if (marker == 0xFF) { // fill byte
            ++at;
            continue;
        }
        if (marker == 0xD9 || marker == 0xDA) return; // end, or start of scan
        if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7)) {
            at += 2;
            continue;
        }
        size_t length = (static_cast<size_t>(data[at + 2]) << 8) | data[at + 3];
        if (length < 2 || at + 2 + length > size) return;
        if (!visit(marker, at, length)) return;
        at += 2 + length;
    }
}

} // namespace

bool findJpegExif(const uint8_t* data, size_t size, size_t* offset, size_t* length) {
    if (!isJpeg(data, size)) return false;
    bool found = false;
    walkJpeg(data, size, [&](uint8_t marker, size_t at, size_t segment) {
        if (marker == 0xE1 && segment >= 8 && std::memcmp(data + at + 4, "Exif\0\0", 6) == 0) {
            *offset = at + 10;
            *length = segment - 8;
            found = true;
            return false;
        }
        return true;
    });
    return found;
}

bool findPngExif(const uint8_t* data, size_t size, size_t* offset, size_t* length) {
    static const uint8_t kSignature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    if (size < 8 || std::memcmp(data, kSignature, 8) != 0) return false;
    size_t at = 8;
    while (at + 12 <= size) {
        size_t chunk = (static_cast<size_t>(data[at]) << 24) | (static_cast<size_t>(data[at + 1]) << 16) |
                       (static_cast<size_t>(data[at + 2]) << 8) | data[at + 3];
        if (chunk > size - at - 12) return false;
        if (std::memcmp(data + at + 4, "eXIf", 4) == 0) {
            *offset = at + 8;
            *length = chunk;
            return true;
        }
        if (std::memcmp(data + at + 4, "IEND", 4) == 0) return false;
        at += 12 + chunk;
    }
    return false;
}

bool setTiffOrientation(std::vector<uint8_t>& tiff, int orientation, bool canGrow) {
    if (orientation < 1 || orientation > 8) return false;
    Tiff t;
    uint32_t ifd0 = 0;
    if (!openTiff(tiff.data(), tiff.size(), &t, &ifd0)) return false;
    uint16_t count = t.u16(ifd0);
    if (count > kMaxEntries || !t.has(ifd0 + 2, static_cast<size_t>(count) * 12 + 4)) return false;

    for (uint16_t i = 0; i < count; ++i) {
        size_t at = ifd0 + 2 + static_cast<size_t>(i) * 12;
        if (t.u16(at) != kTagOrientation) continue;
        uint16_t type = t.u16(at + 2);
        if (type == kTypeShort) {
            put16(tiff, at + 8, static_cast<uint16_t>(orientation), t.little);
            put16(tiff, at + 10, 0, t.little);
        } else if (type == kTypeLong) {
            put32(tiff, at + 8, static_cast<uint32_t>(orientation), t.little);
        } else {
            return false;
        }
        put32(tiff, at + 4, 1, t.little); // count
        return true;
    }
    if (!canGrow) return false;

    // Append a copy of the directory with the tag inserted in tag order.
    // TIFF offsets must be even, so pad first.
    if (tiff.size() % 2) tiff.push_back(0);
    if (tiff.size() > 0xFFFFFFF0u) return false;
    const size_t newIfd = tiff.size();
    const size_t oldIfd = ifd0;
    const bool little = t.little;
    tiff.resize(newIfd + 2 + (static_cast<size_t>(count) + 1) * 12 + 4, 0);
    put16(tiff, newIfd, static_cast<uint16_t>(count + 1), little);
    size_t write = newIfd + 2;
    bool inserted = false;
    auto writeOrientation = [&]() {
        put16(tiff, write, kTagOrientation, little);
        put16(tiff, write + 2, kTypeShort, little);
        put32(tiff, write + 4, 1, little);
        put16(tiff, write + 8, static_cast<uint16_t>(orientation), little);
        put16(tiff, write + 10, 0, little);
        write += 12;
        inserted = true;
    };
    for (uint16_t i = 0; i < count; ++i) {
        size_t from = oldIfd + 2 + static_cast<size_t>(i) * 12;
        // Read with a fresh view: the resize may have moved the buffer.
        Tiff now{tiff.data(), tiff.size(), little};
        if (!inserted && now.u16(from) > kTagOrientation) writeOrientation();
        std::memcpy(tiff.data() + write, tiff.data() + from, 12);
        write += 12;
    }
    if (!inserted) writeOrientation();
    Tiff now{tiff.data(), tiff.size(), little};
    uint32_t next = now.u32(oldIfd + 2 + static_cast<size_t>(count) * 12);
    put32(tiff, write, next, little);
    put32(tiff, 4, static_cast<uint32_t>(newIfd), little);
    return true;
}

bool setJpegOrientation(std::vector<uint8_t>& jpeg, int orientation) {
    if (!isJpeg(jpeg.data(), jpeg.size()) || orientation < 1 || orientation > 8) return false;

    size_t exifSegment = 0, exifLength = 0; // the APP1 segment, if any
    size_t insertAt = 2;                      // after SOI, or after a leading APP0
    bool first = true;
    walkJpeg(jpeg.data(), jpeg.size(), [&](uint8_t marker, size_t at, size_t segment) {
        if (first && marker == 0xE0) insertAt = at + 2 + segment;
        first = false;
        if (marker == 0xE1 && segment >= 8 &&
            std::memcmp(jpeg.data() + at + 4, "Exif\0\0", 6) == 0) {
            exifSegment = at;
            exifLength = segment;
            return false;
        }
        return true;
    });

    std::vector<uint8_t> tiff;
    size_t replaceFrom = insertAt;
    size_t replaceTo = insertAt;
    if (exifLength) {
        tiff.assign(jpeg.begin() + static_cast<std::ptrdiff_t>(exifSegment + 10),
                    jpeg.begin() + static_cast<std::ptrdiff_t>(exifSegment + 2 + exifLength));
        if (!setTiffOrientation(tiff, orientation, true)) return false;
        replaceFrom = exifSegment;
        replaceTo = exifSegment + 2 + exifLength;
    } else {
        // A minimal little-endian TIFF holding only the orientation.
        tiff = {'I', 'I', 42, 0, 8, 0, 0, 0,                 // header, IFD0 at 8
                1,   0,                                       // one entry
                0x12, 0x01, 3, 0, 1, 0, 0, 0,                 // orientation, SHORT, 1
                static_cast<uint8_t>(orientation), 0, 0, 0,   // value
                0,   0, 0, 0};                                // no next IFD
    }

    size_t segmentLength = tiff.size() + 8; // length field + "Exif\0\0" + TIFF
    if (segmentLength > 0xFFFF) return false;

    std::vector<uint8_t> out;
    out.reserve(jpeg.size() + tiff.size() + 16);
    out.insert(out.end(), jpeg.begin(), jpeg.begin() + static_cast<std::ptrdiff_t>(replaceFrom));
    out.push_back(0xFF);
    out.push_back(0xE1);
    append16be(out, static_cast<uint16_t>(segmentLength));
    static const uint8_t kExif[6] = {'E', 'x', 'i', 'f', 0, 0};
    out.insert(out.end(), kExif, kExif + 6);
    out.insert(out.end(), tiff.begin(), tiff.end());
    out.insert(out.end(), jpeg.begin() + static_cast<std::ptrdiff_t>(replaceTo), jpeg.end());
    jpeg.swap(out);
    return true;
}

std::string formatExposureTime(double seconds) {
    if (seconds <= 0) return {};
    if (seconds <= 0.5) {
        double denominator = std::round(1.0 / seconds);
        char buffer[48];
        std::snprintf(buffer, sizeof(buffer), "1/%.0f s", denominator);
        return buffer;
    }
    return fixed1(seconds) + " s";
}

std::string formatFNumber(double f) {
    if (f <= 0) return {};
    return "f/" + fixed1(f);
}

std::string formatFocalLength(double mm, int mm35) {
    if (mm <= 0) return {};
    std::string text = fixed1(mm) + " mm";
    if (mm35 > 0 && std::fabs(mm35 - mm) >= 0.5) {
        text += " (" + std::to_string(mm35) + " mm equiv.)";
    }
    return text;
}

std::string formatExposureBias(double ev) {
    std::string text = fixed1(ev);
    if (text != "0" && text[0] != '-') text = "+" + text;
    return text + " EV";
}

std::string formatDate(const std::string& exifDate) {
    std::string text = exifDate;
    if (text.size() >= 10 && text[4] == ':' && text[7] == ':') {
        text[4] = '-';
        text[7] = '-';
    }
    return text;
}

std::string formatCoordinate(double degrees, bool latitude) {
    char buffer[64];
    const char* hemisphere = latitude ? (degrees < 0 ? "S" : "N") : (degrees < 0 ? "W" : "E");
    std::snprintf(buffer, sizeof(buffer), "%.5f\xC2\xB0 %s", std::fabs(degrees), hemisphere);
    return buffer;
}

std::string formatCamera(const std::string& make, const std::string& model) {
    if (make.empty()) return model;
    if (model.empty()) return make;
    if (startsWithNoCase(model, make)) return model;
    // "NIKON CORPORATION" + "NIKON D850": the make's first word is enough.
    size_t space = make.find(' ');
    if (space != std::string::npos && startsWithNoCase(model, make.substr(0, space))) return model;
    return make + " " + model;
}

std::vector<InfoRow> formatExif(const ExifInfo& x) {
    std::vector<InfoRow> rows;
    auto add = [&rows](const char* section, const char* label, const std::string& value) {
        if (!value.empty()) rows.push_back(InfoRow{section, label, value});
    };

    add("Camera", "Camera", formatCamera(x.make, x.model));
    std::string lens = x.lens;
    if (!lens.empty() && !x.lensMake.empty() && !startsWithNoCase(lens, x.lensMake)) {
        lens = x.lensMake + " " + lens;
    }
    add("Camera", "Lens", lens);

    add("Exposure", "Shutter", formatExposureTime(x.exposureTime));
    add("Exposure", "Aperture", formatFNumber(x.fNumber));
    if (x.iso > 0) add("Exposure", "ISO", std::to_string(x.iso));
    add("Exposure", "Focal length", formatFocalLength(x.focalLength, x.focalLength35));
    if (x.hasExposureBias) add("Exposure", "Exposure bias", formatExposureBias(x.exposureBias));
    static const char* const kPrograms[] = {
        "", "Manual", "Program", "Aperture priority", "Shutter priority",
        "Creative", "Action", "Portrait", "Landscape"};
    if (x.exposureProgram >= 1 && x.exposureProgram <= 8) {
        add("Exposure", "Program", kPrograms[x.exposureProgram]);
    }
    static const char* const kMetering[] = {
        "", "Average", "Center-weighted", "Spot", "Multi-spot", "Pattern", "Partial"};
    if (x.meteringMode >= 1 && x.meteringMode <= 6) {
        add("Exposure", "Metering", kMetering[x.meteringMode]);
    }
    if (x.flash >= 0) {
        if (x.flash & 0x20) add("Exposure", "Flash", "No flash");
        else add("Exposure", "Flash", (x.flash & 1) ? "Fired" : "Did not fire");
    }
    if (x.whiteBalance == 0) add("Exposure", "White balance", "Auto");
    if (x.whiteBalance == 1) add("Exposure", "White balance", "Manual");

    add("Details", "Date taken", formatDate(x.dateTaken));
    add("Details", "Description", x.description);
    add("Details", "Artist", x.artist);
    add("Details", "Copyright", x.copyright);
    add("Details", "Software", x.software);
    if (x.colorSpace == 1) add("Details", "Color space", "sRGB");
    if (x.colorSpace == 0xFFFF) add("Details", "Color space", "Uncalibrated");

    if (x.hasGps) {
        add("Location", "Latitude", formatCoordinate(x.latitude, true));
        add("Location", "Longitude", formatCoordinate(x.longitude, false));
        if (x.hasAltitude) add("Location", "Altitude", fixed1(x.altitude) + " m");
    }
    return rows;
}

} // namespace core
