// EXIF parsing, formatting and lossless orientation rewriting, against
// TIFF structures built byte by byte.
#include "../src/core/exif.h"
#include "test_framework.h"

#include <cmath>
#include <cstring>

namespace {

// Writes a little- or big-endian TIFF with directories at fixed offsets.
// Each directory gets its own data area for values over four bytes.
class TiffBuilder {
public:
    explicit TiffBuilder(bool little = true) : little_(little), bytes_(2048, 0) {
        bytes_[0] = bytes_[1] = little ? 'I' : 'M';
        put16(2, 42);
        put32(4, 8);
    }

    // Starts the directory at `offset` with `count` entries; values that do
    // not fit inline go to `dataOffset`.
    void begin(size_t offset, uint16_t count, size_t dataOffset) {
        put16(offset, count);
        entry_ = offset + 2;
        data_ = dataOffset;
        put32(offset + 2 + count * 12u, 0);
    }

    void ascii(uint16_t tag, const char* text) {
        size_t length = std::strlen(text) + 1;
        raw(tag, 2, static_cast<uint32_t>(length), reinterpret_cast<const uint8_t*>(text), length);
    }
    void shortValue(uint16_t tag, uint16_t value) {
        uint8_t b[2];
        enc16(b, value);
        raw(tag, 3, 1, b, 2);
    }
    void longValue(uint16_t tag, uint32_t value) {
        uint8_t b[4];
        enc32(b, value);
        raw(tag, 4, 1, b, 4);
    }
    void rationals(uint16_t tag, uint16_t type, std::initializer_list<std::pair<int32_t, int32_t>> values) {
        std::vector<uint8_t> b;
        for (auto& v : values) {
            uint8_t n[4], d[4];
            enc32(n, static_cast<uint32_t>(v.first));
            enc32(d, static_cast<uint32_t>(v.second));
            b.insert(b.end(), n, n + 4);
            b.insert(b.end(), d, d + 4);
        }
        raw(tag, type, static_cast<uint32_t>(values.size()), b.data(), b.size());
    }

    void doubleValue(uint16_t tag, double value) {
        uint64_t bits = 0;
        std::memcpy(&bits, &value, sizeof(bits));
        uint8_t b[8];
        uint8_t lo[4], hi[4];
        enc32(lo, static_cast<uint32_t>(bits));
        enc32(hi, static_cast<uint32_t>(bits >> 32));
        std::memcpy(b, little_ ? lo : hi, 4);
        std::memcpy(b + 4, little_ ? hi : lo, 4);
        raw(tag, 12, 1, b, 8);
    }

    std::vector<uint8_t> bytes() const { return bytes_; }

private:
    void raw(uint16_t tag, uint16_t type, uint32_t count, const uint8_t* value, size_t size) {
        put16(entry_, tag);
        put16(entry_ + 2, type);
        put32(entry_ + 4, count);
        if (size <= 4) {
            std::memcpy(&bytes_[entry_ + 8], value, size);
        } else {
            put32(entry_ + 8, static_cast<uint32_t>(data_));
            std::memcpy(&bytes_[data_], value, size);
            data_ += size + (size % 2);
        }
        entry_ += 12;
    }
    void enc16(uint8_t* b, uint16_t v) const {
        b[little_ ? 0 : 1] = static_cast<uint8_t>(v);
        b[little_ ? 1 : 0] = static_cast<uint8_t>(v >> 8);
    }
    void enc32(uint8_t* b, uint32_t v) const {
        for (int i = 0; i < 4; ++i) b[little_ ? i : 3 - i] = static_cast<uint8_t>(v >> (8 * i));
    }
    void put16(size_t at, uint16_t v) { enc16(&bytes_[at], v); }
    void put32(size_t at, uint32_t v) { enc32(&bytes_[at], v); }

    bool little_;
    std::vector<uint8_t> bytes_;
    size_t entry_ = 0;
    size_t data_ = 0;
};

std::vector<uint8_t> sampleTiff(bool little, bool withOrientation) {
    TiffBuilder b(little);
    b.begin(8, withOrientation ? 5 : 4, 200);
    b.ascii(0x010F, "Canon");
    b.ascii(0x0110, "Canon EOS R5");
    if (withOrientation) b.shortValue(0x0112, 6);
    b.longValue(0x8769, 400);
    b.longValue(0x8825, 800);

    b.begin(400, 7, 600);
    b.rationals(0x829A, 5, {{1, 250}});
    b.rationals(0x829D, 5, {{28, 10}});
    b.shortValue(0x8827, 400);
    b.ascii(0x9003, "2024:05:01 13:22:10");
    b.rationals(0x9204, 10, {{-2, 3}});
    b.rationals(0x920A, 5, {{50, 1}});
    b.shortValue(0xA405, 75);

    b.begin(800, 6, 1000);
    b.ascii(1, "N");
    b.rationals(2, 5, {{47, 1}, {36, 1}, {2238, 100}});
    b.ascii(3, "W");
    b.rationals(4, 5, {{122, 1}, {19, 1}, {5545, 100}});
    b.shortValue(5, 0); // stored as SHORT here; BYTE in the wild, both readable
    b.rationals(6, 5, {{56, 1}});
    return b.bytes();
}

std::string find(const std::vector<core::InfoRow>& rows, const char* label) {
    for (const auto& r : rows) {
        if (r.label == label) return r.value;
    }
    return "<missing>";
}

} // namespace

TEST(Exif, ParsesCameraExposureAndGps) {
    for (bool little : {true, false}) {
        std::vector<uint8_t> tiff = sampleTiff(little, true);
        core::ExifInfo info;
        CHECK_TRUE(core::parseTiff(tiff.data(), tiff.size(), &info));
        CHECK_EQ(info.make, std::string("Canon"));
        CHECK_EQ(info.model, std::string("Canon EOS R5"));
        CHECK_EQ(info.orientation, 6);
        CHECK_EQ(info.iso, 400);
        CHECK_TRUE(std::abs(info.exposureTime - 0.004) < 1e-9);
        CHECK_TRUE(std::abs(info.fNumber - 2.8) < 1e-9);
        CHECK_TRUE(info.hasGps);
        CHECK_TRUE(info.latitude > 47.6 && info.latitude < 47.61);
        CHECK_TRUE(info.longitude < -122.33 && info.longitude > -122.34);
        CHECK_TRUE(info.hasAltitude);
        CHECK_TRUE(std::abs(info.altitude - 56) < 1e-9);
    }
}

TEST(Exif, FormatsRowsForThePanel) {
    std::vector<uint8_t> tiff = sampleTiff(true, true);
    core::ExifInfo info;
    core::parseTiff(tiff.data(), tiff.size(), &info);
    auto rows = core::formatExif(info);
    CHECK_EQ(find(rows, "Camera"), std::string("Canon EOS R5"));
    CHECK_EQ(find(rows, "Shutter"), std::string("1/250 s"));
    CHECK_EQ(find(rows, "Aperture"), std::string("f/2.8"));
    CHECK_EQ(find(rows, "ISO"), std::string("400"));
    CHECK_EQ(find(rows, "Focal length"), std::string("50 mm (75 mm equiv.)"));
    CHECK_EQ(find(rows, "Exposure bias"), std::string("-0.7 EV"));
    CHECK_EQ(find(rows, "Date taken"), std::string("2024-05-01 13:22:10"));
    CHECK_EQ(find(rows, "Latitude"), std::string("47.60622\xC2\xB0 N"));
    CHECK_EQ(find(rows, "Longitude"), std::string("122.33207\xC2\xB0 W"));
    CHECK_EQ(find(rows, "Altitude"), std::string("56 m"));
    CHECK_EQ(find(rows, "Lens"), std::string("<missing>"));
}

TEST(Exif, Formatters) {
    CHECK_EQ(core::formatExposureTime(2.0), std::string("2 s"));
    CHECK_EQ(core::formatExposureTime(0.8), std::string("0.8 s"));
    CHECK_EQ(core::formatExposureTime(1.0 / 3), std::string("1/3 s"));
    CHECK_EQ(core::formatFNumber(8.0), std::string("f/8"));
    CHECK_EQ(core::formatFocalLength(35, 35), std::string("35 mm"));
    CHECK_EQ(core::formatExposureBias(0), std::string("0 EV"));
    CHECK_EQ(core::formatExposureBias(1.0 / 3), std::string("+0.3 EV"));
    CHECK_EQ(core::formatCamera("NIKON CORPORATION", "NIKON D850"), std::string("NIKON D850"));
    CHECK_EQ(core::formatCamera("SONY", "ILCE-7M4"), std::string("SONY ILCE-7M4"));
    CHECK_EQ(core::formatCamera("", "X100V"), std::string("X100V"));
}

TEST(Exif, ReadsDoubleValues) {
    for (bool little : {true, false}) {
        TiffBuilder b(little);
        b.begin(8, 1, 200);
        b.longValue(0x8769, 400);
        b.begin(400, 2, 600);
        b.doubleValue(0x829A, 0.004);
        b.doubleValue(0x829D, 2.8);
        std::vector<uint8_t> tiff = b.bytes();
        core::ExifInfo info;
        CHECK_TRUE(core::parseTiff(tiff.data(), tiff.size(), &info));
        CHECK_EQ(core::formatExposureTime(info.exposureTime), std::string("1/250 s"));
        CHECK_EQ(core::formatFNumber(info.fNumber), std::string("f/2.8"));
    }
}

TEST(Exif, RejectsGarbage) {
    core::ExifInfo info;
    const uint8_t junk[] = {'I', 'I', 42, 0, 0xFF, 0xFF, 0xFF, 0x7F};
    CHECK_TRUE(!core::parseTiff(junk, sizeof(junk), &info));
    CHECK_TRUE(!core::parseTiff(junk, 3, &info));
    // A directory pointing past the end parses as empty, without crashing.
    std::vector<uint8_t> tiff = sampleTiff(true, true);
    tiff.resize(300);
    core::ExifInfo partial;
    core::parseTiff(tiff.data(), tiff.size(), &partial);
    CHECK_EQ(partial.make, std::string("Canon"));
}

TEST(Exif, PatchesOrientationInPlace) {
    std::vector<uint8_t> tiff = sampleTiff(false, true);
    size_t before = tiff.size();
    CHECK_TRUE(core::setTiffOrientation(tiff, 3, false));
    CHECK_EQ(tiff.size(), before);
    core::ExifInfo info;
    core::parseTiff(tiff.data(), tiff.size(), &info);
    CHECK_EQ(info.orientation, 3);
    CHECK_EQ(info.iso, 400);
}

TEST(Exif, AddsOrientationByAppendingDirectory) {
    for (bool little : {true, false}) {
        std::vector<uint8_t> tiff = sampleTiff(little, false);
        CHECK_TRUE(!core::setTiffOrientation(tiff, 8, false));
        CHECK_TRUE(core::setTiffOrientation(tiff, 8, true));
        core::ExifInfo info;
        CHECK_TRUE(core::parseTiff(tiff.data(), tiff.size(), &info));
        CHECK_EQ(info.orientation, 8);
        CHECK_EQ(info.model, std::string("Canon EOS R5"));
        CHECK_EQ(info.iso, 400);
        CHECK_TRUE(info.hasGps);
    }
}

namespace {

std::vector<uint8_t> jpegWith(const std::vector<uint8_t>& tiff, bool jfif) {
    std::vector<uint8_t> j = {0xFF, 0xD8};
    if (jfif) {
        const uint8_t app0[] = {0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
        j.insert(j.end(), app0, app0 + sizeof(app0));
    }
    if (!tiff.empty()) {
        size_t length = tiff.size() + 8;
        j.push_back(0xFF);
        j.push_back(0xE1);
        j.push_back(static_cast<uint8_t>(length >> 8));
        j.push_back(static_cast<uint8_t>(length));
        const char exif[6] = {'E', 'x', 'i', 'f', 0, 0};
        j.insert(j.end(), exif, exif + 6);
        j.insert(j.end(), tiff.begin(), tiff.end());
    }
    // A quantisation table segment, then start of scan and some "image data".
    const uint8_t tail[] = {0xFF, 0xDB, 0, 4, 1, 2, 0xFF, 0xDA, 0, 2, 0x12, 0x34, 0xFF, 0xD9};
    j.insert(j.end(), tail, tail + sizeof(tail));
    return j;
}

int jpegOrientation(const std::vector<uint8_t>& jpeg) {
    size_t offset = 0, length = 0;
    if (!core::findJpegExif(jpeg.data(), jpeg.size(), &offset, &length)) return -1;
    core::ExifInfo info;
    core::parseTiff(jpeg.data() + offset, length, &info);
    return info.orientation;
}

} // namespace

TEST(Exif, JpegOrientationRewriteKeepsImageData) {
    std::vector<uint8_t> jpeg = jpegWith(sampleTiff(true, true), true);
    CHECK_EQ(jpegOrientation(jpeg), 6);
    CHECK_TRUE(core::setJpegOrientation(jpeg, 1));
    CHECK_EQ(jpegOrientation(jpeg), 1);
    const uint8_t tail[] = {0xFF, 0xDA, 0, 2, 0x12, 0x34, 0xFF, 0xD9};
    CHECK_TRUE(std::memcmp(jpeg.data() + jpeg.size() - sizeof(tail), tail, sizeof(tail)) == 0);
}

TEST(Exif, JpegOrientationGrowsExifWithoutTag) {
    std::vector<uint8_t> jpeg = jpegWith(sampleTiff(true, false), false);
    CHECK_EQ(jpegOrientation(jpeg), 0);
    CHECK_TRUE(core::setJpegOrientation(jpeg, 6));
    CHECK_EQ(jpegOrientation(jpeg), 6);
}

TEST(Exif, JpegOrientationInsertsExifAfterJfif) {
    std::vector<uint8_t> jpeg = jpegWith({}, true);
    CHECK_EQ(jpegOrientation(jpeg), -1);
    CHECK_TRUE(core::setJpegOrientation(jpeg, 8));
    CHECK_EQ(jpegOrientation(jpeg), 8);
    // The JFIF segment still comes first.
    CHECK_TRUE(jpeg[2] == 0xFF && jpeg[3] == 0xE0);
    CHECK_TRUE(jpeg[20] == 0xFF && jpeg[21] == 0xE1);
}

TEST(Exif, FindsPngExifChunk) {
    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> tiff = sampleTiff(true, true);
    auto chunk = [&png](const char* type, const std::vector<uint8_t>& data) {
        size_t n = data.size();
        png.push_back(static_cast<uint8_t>(n >> 24));
        png.push_back(static_cast<uint8_t>(n >> 16));
        png.push_back(static_cast<uint8_t>(n >> 8));
        png.push_back(static_cast<uint8_t>(n));
        png.insert(png.end(), type, type + 4);
        png.insert(png.end(), data.begin(), data.end());
        png.insert(png.end(), 4, 0); // CRC, not checked
    };
    chunk("IHDR", std::vector<uint8_t>(13, 0));
    chunk("eXIf", tiff);
    chunk("IEND", {});
    size_t offset = 0, length = 0;
    CHECK_TRUE(core::findPngExif(png.data(), png.size(), &offset, &length));
    CHECK_EQ(length, tiff.size());
    core::ExifInfo info;
    CHECK_TRUE(core::parseExifBlock(png.data() + offset, length, &info));
    CHECK_EQ(info.model, std::string("Canon EOS R5"));
}
