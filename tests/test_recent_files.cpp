// The recent cartridges list: order, limit, and surviving a restart.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "recent_files.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("cobble_recent_test_" + std::to_string(::getpid()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() { fs::remove_all(path); }
    std::string file(const std::string& name) const { return (path / name).string(); }
};

}  // namespace

TEST_CASE("newest first, no duplicates, oldest dropped past the limit") {
    RecentFiles r(3);
    r.add("/games/a.cob");
    r.add("/games/b.cob");
    r.add("/games/c.cob");
    r.add("/games/a.cob");  // opened again: back to the top
    CHECK(r.paths() == std::vector<std::string>{"/games/a.cob", "/games/c.cob", "/games/b.cob"});
    r.add("/games/d.cob");
    CHECK(r.paths() == std::vector<std::string>{"/games/d.cob", "/games/a.cob", "/games/c.cob"});
}

TEST_CASE("relative paths are stored as absolute ones, so they work from any folder") {
    RecentFiles r;
    r.add("carts/../game.cob");
    REQUIRE(r.paths().size() == 1);
    CHECK(fs::path(r.paths()[0]).is_absolute());
    CHECK(r.paths()[0] == (fs::current_path() / "game.cob").string());
    r.add((fs::current_path() / "game.cob").string());
    CHECK(r.paths().size() == 1);
}

TEST_CASE("the list is remembered between runs") {
    TempDir dir;
    const std::string store = dir.file("recent.txt");
    {
        RecentFiles r;
        r.load(store);  // no file yet: empty list
        CHECK(r.paths().empty());
        r.add("/games/first.cob");
        r.add("/games/with space.cob");
        CHECK(r.saveError().empty());
    }
    RecentFiles again;
    again.load(store);
    CHECK(again.paths() == std::vector<std::string>{"/games/with space.cob", "/games/first.cob"});
    again.remove("/games/with space.cob");

    RecentFiles third;
    third.load(store);
    CHECK(third.paths() == std::vector<std::string>{"/games/first.cob"});
    third.clear();
    RecentFiles fourth;
    fourth.load(store);
    CHECK(fourth.paths().empty());
    CHECK_FALSE(fs::exists(store + ".tmp"));
}

TEST_CASE("a hand-edited or damaged list is read sensibly") {
    TempDir dir;
    const std::string store = dir.file("recent.txt");
    std::ofstream(store) << "/a.cob\r\n\n/b.cob\n/a.cob\n/c.cob\n/d.cob\n";
    RecentFiles r(3);
    r.load(store);
    CHECK(r.paths() == std::vector<std::string>{"/a.cob", "/b.cob", "/c.cob"});
}

TEST_CASE("a list that cannot be saved reports why") {
    TempDir dir;
    RecentFiles r;
    r.load(dir.file("missing folder/recent.txt"));
    r.add("/games/a.cob");
    CHECK_FALSE(r.saveError().empty());
    CHECK(r.paths().size() == 1);  // still usable for this run
}
