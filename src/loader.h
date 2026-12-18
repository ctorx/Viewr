// Background decoding. Two worker threads take jobs from a queue the window
// replaces whenever the user moves to another image, so decoding always
// follows what is on screen. Finished images are posted back to the window.
#pragma once

#include "decode.h"

#include <memory>
#include <string>
#include <vector>
#include <windows.h>

namespace app {

struct DecodeJob {
    std::wstring path;
    DecodeOptions options;
    bool full = false; // a full-resolution decode, as opposed to a screen-sized one
};

// Posted to the window as the LPARAM of the loader's message. The window
// takes ownership and deletes it.
struct DecodeResult {
    DecodeJob job;
    std::shared_ptr<DecodedImage> image;
};

class Loader {
public:
    Loader();
    ~Loader();
    Loader(const Loader&) = delete;
    Loader& operator=(const Loader&) = delete;

    // Starts the workers. Results arrive as `message` posted to `window`.
    void start(HWND window, UINT message);

    // Replaces the waiting jobs with `jobs`, most important first. Jobs that
    // match one already being decoded are dropped, since that result is on
    // its way.
    void setJobs(std::vector<DecodeJob> jobs);

    // Stops taking jobs. Workers still decoding finish in the background and
    // their results are discarded.
    void stop();

    // The queue and its lock, shared with the worker threads so they can
    // outlive the Loader at shutdown.
    struct Shared;

private:
    std::shared_ptr<Shared> shared_;
};

} // namespace app
