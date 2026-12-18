// EXIF: reading the camera and exposure fields the info panel shows, finding
// the EXIF block inside JPEG and PNG files, and rewriting the orientation tag
// without touching the pixels. Platform-free and tested.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace core {

struct ExifInfo {
    // Text fields, UTF-8, trimmed.
    std::string make;
    std::string model;
    std::string lensMake;
    std::string lens;
    std::string software;
    std::string artist;
    std::string copyright;
    std::string description;
    std::string dateTaken; // as stored: "YYYY:MM:DD HH:MM:SS"

    int orientation = 0; // 0 when absent, else 1-8

    double exposureTime = 0; // seconds; 0 when absent
    double fNumber = 0;
    double focalLength = 0; // mm
    int focalLength35 = 0;  // mm, 35mm-equivalent
    int iso = 0;
    bool hasExposureBias = false;
    double exposureBias = 0; // EV
    int exposureProgram = -1;
    int meteringMode = -1;
    int flash = -1;
    int whiteBalance = -1;
    int colorSpace = -1;

    bool hasGps = false;
    double latitude = 0;  // degrees, south negative
    double longitude = 0; // degrees, west negative
    bool hasAltitude = false;
    double altitude = 0; // metres, below sea level negative

    // True when at least one field was found.
    bool any() const;
};

// Parses a TIFF structure ("II*\0" or "MM\0*" at `data`) and its EXIF and
// GPS sub-directories. Also accepts the TIFF variants used by Panasonic RW2
// and Olympus ORF headers. Fields it cannot read are left at their defaults.
// False when `data` is not a TIFF structure.
bool parseTiff(const uint8_t* data, size_t size, ExifInfo* out);

// Parses an EXIF block: a TIFF structure, optionally preceded by "Exif\0\0".
bool parseExifBlock(const uint8_t* data, size_t size, ExifInfo* out);

// Finds the TIFF structure inside a JPEG's EXIF APP1 segment. On success sets
// `offset` and `length` to the TIFF bytes (after "Exif\0\0").
bool findJpegExif(const uint8_t* data, size_t size, size_t* offset, size_t* length);

// Finds the TIFF structure in a PNG's eXIf chunk.
bool findPngExif(const uint8_t* data, size_t size, size_t* offset, size_t* length);

bool isJpeg(const uint8_t* data, size_t size);
bool isTiff(const uint8_t* data, size_t size);

// Sets the orientation tag of a TIFF structure's first directory. When the
// tag exists its value is patched in place. When it does not, and `canGrow`,
// a copy of the directory with the tag added is appended to `tiff` and the
// header pointed at it; every other offset stays valid because nothing
// moves. False when `tiff` cannot be parsed, or the tag is missing and
// `canGrow` is false.
bool setTiffOrientation(std::vector<uint8_t>& tiff, int orientation, bool canGrow);

// Sets the EXIF orientation of a whole JPEG file, losslessly. Rewrites the
// EXIF segment, or inserts a minimal one when the file has none. False when
// the file is not a JPEG or the new segment would be too large.
bool setJpegOrientation(std::vector<uint8_t>& jpeg, int orientation);

// One line of the info panel.
struct InfoRow {
    std::string section; // "Camera", "Exposure", ...
    std::string label;
    std::string value;
};

// The info panel rows for `exif`, in display order. Absent fields are left out.
std::vector<InfoRow> formatExif(const ExifInfo& exif);

// Individual formatters, exposed for the tests.
std::string formatExposureTime(double seconds); // "1/250 s", "2 s", "0.8 s"
std::string formatFNumber(double f);             // "f/2.8", "f/8"
std::string formatFocalLength(double mm, int mm35); // "50 mm", "35 mm (52 mm equiv.)"
std::string formatExposureBias(double ev);       // "+0.7 EV", "0 EV", "-1.3 EV"
std::string formatDate(const std::string& exifDate); // "2024-05-01 13:22:10"
std::string formatCoordinate(double degrees, bool latitude); // "47.60621° N"
std::string formatCamera(const std::string& make, const std::string& model);

} // namespace core
