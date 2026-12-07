// Notices when a file on disk changes, waiting until it has stopped changing so that a file still
// being written is not picked up half-way.
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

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

    // By default a file that is missing is waited for rather than reported. With this on, a file
    // that has disappeared (and stayed away for the settle time) counts as a change too.
    void setReportRemoval(bool report) { reportRemoval_ = report; }

    // Call regularly with a monotonic time in seconds. Returns true once for each settled change.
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
    bool reportRemoval_ = false;
};

// Watches several files at once (a program and everything it includes). A file that is deleted
// counts as a change, since the program no longer builds without it.
class FileSetWatcher {
public:
    explicit FileSetWatcher(double pollInterval = 0.25, double settleTime = 0.3)
        : pollInterval_(pollInterval), settleTime_(settleTime) {}

    // Watches exactly these files; the current state of each counts as already seen.
    void watch(const std::vector<std::string>& paths);
    // Watches exactly these files, but a file that was already watched keeps what has been seen of
    // it, so a change that happened while the caller was busy is still reported.
    void update(const std::vector<std::string>& paths);
    void stop() { watchers_.clear(); }
    bool empty() const { return watchers_.empty(); }

    // True once when any watched file has a settled change.
    bool poll(double now);

private:
    double pollInterval_;
    double settleTime_;
    std::map<std::string, FileWatcher> watchers_;
};
