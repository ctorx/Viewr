#include "loader.h"

#include <condition_variable>
#include <deque>
#include <mutex>
#include <objbase.h>
#include <thread>

namespace app {

constexpr int kWorkerCount = 2;

struct Loader::Shared {
    std::mutex mutex;
    std::condition_variable wake;
    std::deque<DecodeJob> queue;
    std::vector<DecodeJob> running;
    bool stopping = false;
    HWND window = nullptr;
    UINT message = 0;
};

namespace {

bool sameJob(const DecodeJob& a, const DecodeJob& b) { return a.full == b.full && a.path == b.path; }

void workerLoop(std::shared_ptr<Loader::Shared> shared) {
    // Decoders are COM objects. The multithreaded apartment suits a worker
    // that never pumps messages.
    HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    for (;;) {
        DecodeJob job;
        {
            std::unique_lock<std::mutex> lock(shared->mutex);
            shared->wake.wait(lock, [&] { return shared->stopping || !shared->queue.empty(); });
            if (shared->stopping) break;
            job = std::move(shared->queue.front());
            shared->queue.pop_front();
            shared->running.push_back(job);
        }

        auto* result = new DecodeResult{job, decodeImage(job.path, job.options)};

        bool deliver = false;
        {
            std::lock_guard<std::mutex> lock(shared->mutex);
            for (auto it = shared->running.begin(); it != shared->running.end(); ++it) {
                if (sameJob(*it, job)) {
                    shared->running.erase(it);
                    break;
                }
            }
            deliver = !shared->stopping;
        }
        if (!deliver || !PostMessageW(shared->window, shared->message, 0,
                                      reinterpret_cast<LPARAM>(result))) {
            delete result;
        }
    }
    if (SUCCEEDED(com)) CoUninitialize();
}

} // namespace

Loader::Loader() : shared_(std::make_shared<Shared>()) {}

Loader::~Loader() { stop(); }

void Loader::start(HWND window, UINT message) {
    shared_->window = window;
    shared_->message = message;
    for (int i = 0; i < kWorkerCount; ++i) {
        std::thread(workerLoop, shared_).detach();
    }
}

void Loader::setJobs(std::vector<DecodeJob> jobs) {
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->queue.clear();
        for (DecodeJob& job : jobs) {
            bool busy = false;
            for (const DecodeJob& running : shared_->running) {
                if (sameJob(running, job)) busy = true;
            }
            if (!busy) shared_->queue.push_back(std::move(job));
        }
    }
    shared_->wake.notify_all();
}

void Loader::stop() {
    {
        std::lock_guard<std::mutex> lock(shared_->mutex);
        shared_->stopping = true;
        shared_->queue.clear();
    }
    shared_->wake.notify_all();
}

} // namespace app
