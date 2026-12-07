#include "file_watcher.h"

#include <system_error>

void FileWatcher::watch(const std::string& path) {
    path_ = path;
    seen_ = read();
    hasPending_ = false;
    polledOnce_ = false;
}

void FileWatcher::stop() {
    path_.clear();
    hasPending_ = false;
}

FileWatcher::Signature FileWatcher::read() const {
    Signature s;
    std::error_code ec;
    const auto status = std::filesystem::status(path_, ec);
    if (ec || !std::filesystem::is_regular_file(status)) return s;
    s.mtime = std::filesystem::last_write_time(path_, ec);
    if (ec) return s;
    s.size = std::filesystem::file_size(path_, ec);
    if (ec) return s;
    s.exists = true;
    return s;
}

bool FileWatcher::poll(double now) {
    if (path_.empty()) return false;
    if (polledOnce_ && now - lastPoll_ < pollInterval_) return false;
    polledOnce_ = true;
    lastPoll_ = now;

    const Signature current = read();
    if (current == seen_ || !current.exists) {
        hasPending_ = false;
        return false;
    }
    if (!hasPending_ || current != pending_) {
        pending_ = current;
        pendingSince_ = now;
        hasPending_ = true;
        return false;
    }
    if (now - pendingSince_ < settleTime_) return false;
    seen_ = current;
    hasPending_ = false;
    return true;
}
