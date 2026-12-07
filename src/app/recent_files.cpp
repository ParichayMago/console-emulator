#include "recent_files.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <system_error>

namespace fs = std::filesystem;

namespace {

std::string absolute(const std::string& path) {
    std::error_code ec;
    const fs::path abs = fs::absolute(path, ec);
    return ec ? path : abs.lexically_normal().string();
}

}  // namespace

void RecentFiles::load(const std::string& file) {
    file_ = file;
    paths_.clear();
    if (file_.empty()) return;
    std::ifstream in(file_);
    std::string line;
    while (std::getline(in, line) && paths_.size() < limit_) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || std::find(paths_.begin(), paths_.end(), line) != paths_.end()) continue;
        paths_.push_back(line);
    }
}

void RecentFiles::add(const std::string& path) {
    const std::string abs = absolute(path);
    paths_.erase(std::remove(paths_.begin(), paths_.end(), abs), paths_.end());
    paths_.insert(paths_.begin(), abs);
    if (paths_.size() > limit_) paths_.resize(limit_);
    save();
}

void RecentFiles::remove(const std::string& path) {
    const std::string abs = absolute(path);
    paths_.erase(std::remove(paths_.begin(), paths_.end(), abs), paths_.end());
    save();
}

void RecentFiles::clear() {
    paths_.clear();
    save();
}

void RecentFiles::save() {
    saveError_.clear();
    if (file_.empty()) return;
    // Write a new file and rename it over the old one, so a crash never leaves half a list.
    const std::string tmp = file_ + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        for (const std::string& p : paths_) out << p << '\n';
        if (!out) {
            saveError_ = "cannot write " + tmp;
            return;
        }
    }
    std::error_code ec;
    fs::rename(tmp, file_, ec);
    if (ec) saveError_ = "cannot replace " + file_ + ": " + ec.message();
}
