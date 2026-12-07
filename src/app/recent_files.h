// The list of recently opened cartridges, kept in a text file between runs.
#pragma once

#include <string>
#include <vector>

class RecentFiles {
public:
    static constexpr size_t kDefaultLimit = 8;

    explicit RecentFiles(size_t limit = kDefaultLimit) : limit_(limit) {}

    // Uses `file` (one absolute path per line, newest first) for storage and reads it if it exists.
    // An empty name keeps the list in memory only.
    void load(const std::string& file);

    // Moves path (made absolute) to the top of the list, dropping the oldest beyond the limit, and
    // saves the list.
    void add(const std::string& path);
    void remove(const std::string& path);
    void clear();

    const std::vector<std::string>& paths() const { return paths_; }

    // Error from the last save, empty if it worked.
    const std::string& saveError() const { return saveError_; }

private:
    void save();

    size_t limit_;
    std::string file_;
    std::vector<std::string> paths_;
    std::string saveError_;
};
