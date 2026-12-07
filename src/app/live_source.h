// An assembly source file that is built when it is opened and again whenever it, or any file it
// includes, changes on disk. A build that fails leaves the last good one in place.
#pragma once

#include <string>
#include <vector>

#include "assembler.h"
#include "cartridge.h"
#include "file_watcher.h"
#include "symbol_table.h"

class LiveSource {
public:
    // Starts watching `path` and builds it. Returns true if that build succeeded.
    bool open(const std::string& path);
    void close();
    bool active() const { return !path_.empty(); }
    const std::string& path() const { return path_; }

    // Call regularly with a monotonic time in seconds. When a watched file has changed, builds again
    // and returns true; whether it worked is lastBuildSucceeded().
    bool poll(double now);

    // Builds again right now, whether or not anything changed.
    bool rebuild();

    bool lastBuildSucceeded() const { return lastOk_; }
    // True once any build since open() has succeeded; cartridge() then holds the latest good one.
    bool hasGoodBuild() const { return hasGood_; }
    const cobble::Cartridge& cartridge() const { return cartridge_; }
    // The names of the labels and constants of the build `cartridge()` came from: the code that is
    // running, even while a later build is failing.
    const SymbolTable& symbols() const { return symbols_; }
    // The errors of the last build; empty when it succeeded.
    const std::vector<cobble::Diagnostic>& diagnostics() const { return diagnostics_; }
    // Every file the last build depended on.
    const std::vector<std::string>& dependencies() const { return dependencies_; }

private:
    bool build(bool freshWatch);

    std::string path_;
    FileSetWatcher watcher_;
    cobble::Cartridge cartridge_;
    SymbolTable symbols_;
    std::vector<cobble::Diagnostic> diagnostics_;
    std::vector<std::string> dependencies_;
    bool lastOk_ = false;
    bool hasGood_ = false;
};
