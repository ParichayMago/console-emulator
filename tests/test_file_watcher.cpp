// Automatic cartridge reloading: the file watcher reports each settled change exactly once.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "file_watcher.h"

namespace fs = std::filesystem;

namespace {

struct TempFile {
    fs::path dir = fs::temp_directory_path() / ("cobble_watch_test_" + std::to_string(::getpid()));
    fs::path path = dir / "game.cob";
    TempFile() { fs::create_directories(dir); }
    ~TempFile() { fs::remove_all(dir); }

    // Writes the file and gives it a distinct modification time, so that changes are visible even on
    // file systems with coarse timestamps.
    void write(const std::string& content, int stamp) {
        std::ofstream(path, std::ios::binary | std::ios::trunc) << content;
        fs::last_write_time(path, fs::file_time_type(std::chrono::seconds(1'700'000'000 + stamp)));
    }
};

// Interval 0.1 s, settle 0.3 s; tests pass explicit times instead of waiting.
FileWatcher makeWatcher() { return FileWatcher(0.1, 0.3); }

}  // namespace

TEST_CASE("an unchanged file is never reported") {
    TempFile f;
    f.write("v1", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());
    for (int i = 0; i < 50; ++i) CHECK_FALSE(w.poll(i * 0.1));
}

TEST_CASE("a change is reported once, after it has settled") {
    TempFile f;
    f.write("v1", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());
    CHECK_FALSE(w.poll(0.0));

    f.write("version 2", 2);
    CHECK_FALSE(w.poll(1.0));   // first sighting
    CHECK_FALSE(w.poll(1.2));   // not settled yet
    CHECK(w.poll(1.35));         // unchanged for 0.3 s
    CHECK_FALSE(w.poll(1.4));   // reported only once
    CHECK_FALSE(w.poll(3.0));
}

TEST_CASE("a same-size rewrite is noticed through its modification time") {
    TempFile f;
    f.write("AAAA", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());
    f.write("BBBB", 2);
    CHECK_FALSE(w.poll(0.0));
    CHECK(w.poll(0.5));
}

TEST_CASE("a file still being written is not reported until it stops changing") {
    TempFile f;
    f.write("v1", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());

    f.write("par", 2);
    CHECK_FALSE(w.poll(0.0));
    f.write("partial", 3);
    CHECK_FALSE(w.poll(0.2));   // changed again: the settle time starts over
    f.write("partial write done", 4);
    CHECK_FALSE(w.poll(0.4));
    CHECK_FALSE(w.poll(0.6));
    CHECK(w.poll(0.75));
}

TEST_CASE("polls closer together than the interval do not look at the file") {
    TempFile f;
    f.write("v1", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());
    CHECK_FALSE(w.poll(0.0));
    f.write("v2", 2);
    CHECK_FALSE(w.poll(0.05));  // too soon: the change is not seen yet
    CHECK_FALSE(w.poll(0.1));   // first sighting
    CHECK_FALSE(w.poll(0.3));
    CHECK(w.poll(0.45));
}

TEST_CASE("a missing file is waited for, and reported once it is back") {
    TempFile f;
    f.write("v1", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());
    fs::remove(f.path);
    for (int i = 0; i < 20; ++i) CHECK_FALSE(w.poll(i * 0.1));
    f.write("v2", 2);
    CHECK_FALSE(w.poll(3.0));
    CHECK(w.poll(3.5));
}

TEST_CASE("watching a new path or stopping forgets the old one") {
    TempFile f;
    f.write("v1", 1);
    FileWatcher w = makeWatcher();
    w.watch(f.path.string());
    f.write("v2", 2);
    CHECK_FALSE(w.poll(0.0));
    w.watch(f.path.string());   // e.g. reloaded by hand: the current version counts as seen
    CHECK_FALSE(w.poll(1.0));
    CHECK_FALSE(w.poll(2.0));

    w.stop();
    f.write("v3", 3);
    CHECK_FALSE(w.poll(3.0));
    CHECK_FALSE(w.poll(4.0));
    CHECK(w.path().empty());
}
