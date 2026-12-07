// A small Dear ImGui file picker for opening cartridges.
#pragma once

#include <string>
#include <vector>

class FileBrowser {
public:
    // Opens the picker on the next draw(), showing startDir.
    void open(const std::string& startDir);

    // Draws the picker while it is open. Returns true once, with path set, when a file is chosen.
    bool draw(std::string& path);

private:
    struct Entry {
        std::string name;
        bool isDir = false;
    };

    void changeDir(const std::string& dir);
    void refresh();

    bool requestOpen_ = false;
    bool showAll_ = false;
    std::string dir_;
    std::string error_;
    std::vector<Entry> entries_;
    int selected_ = -1;
    char nameBuf_[1024] = {};
};
