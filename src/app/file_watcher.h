// Notices when a file on disk changes, waiting until it has stopped changing so that a file still
// being written is not picked up half-way.
#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

class FileWatcher {
public:
    // pollInterval: minimum seconds between looks at the file.
    // settleTime: how long a new version must stay unchanged before poll() reports it.
    explicit FileWatcher(double pollInterval = 0.25, double settleTime = 0.3)
        : pollInterval_(pollInterval), settleTime_(settleTime) {}

    // Starts watching path; its current state counts as already seen.
    void watch(const std::string& path);
    void stop();
    const std::string& path() const { return path_; }

    // Call regularly with a monotonic time in seconds. Returns true once for each settled change.
    // A file that is missing is waited for rather than reported.
    bool poll(double now);

private:
    struct Signature {
        bool exists = false;
        std::filesystem::file_time_type mtime{};
        std::uintmax_t size = 0;
        bool operator==(const Signature& o) const {
            return exists == o.exists && mtime == o.mtime && size == o.size;
        }
        bool operator!=(const Signature& o) const { return !(*this == o); }
    };
    Signature read() const;

    double pollInterval_;
    double settleTime_;
    std::string path_;
    Signature seen_;
    Signature pending_;
    bool hasPending_ = false;
    double pendingSince_ = 0;
    double lastPoll_ = 0;
    bool polledOnce_ = false;
};
