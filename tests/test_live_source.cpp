// Opening a .asm file like a cartridge: building it, rebuilding when it or an include changes, and
// keeping the last good build when a rebuild fails.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "assembler.h"
#include "breakpoints.h"
#include "cart_path.h"
#include "file_watcher.h"
#include "live_source.h"
#include "machine.h"
#include "memory_view.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path dir = fs::temp_directory_path() / ("cobble_live_test_" + std::to_string(::getpid()));
    TempDir() { fs::remove_all(dir); fs::create_directories(dir); }
    ~TempDir() { fs::remove_all(dir); }
    std::string path(const std::string& name) const { return (dir / name).string(); }

    // Writes a file with a distinct modification time so changes show up on coarse-timestamp file systems.
    void write(const std::string& name, const std::string& content, int stamp) {
        fs::create_directories((dir / name).parent_path());
        std::ofstream(dir / name, std::ios::binary | std::ios::trunc) << content;
        fs::last_write_time(dir / name, fs::file_time_type(std::chrono::seconds(1'700'000'000 + stamp)));
    }
};

const char* kMain =
    "        .org 0\n"
    "        .dw main\n"
    "        .dw main\n"
    "main:   .include \"sub/player.inc\"\n"
    "        HALT\n"
    "        BRA main\n";

// Polls as a running emulator would: a few times a second until `until` seconds have passed.
bool pollFor(LiveSource& s, double& now, double seconds) {
    bool built = false;
    const double end = now + seconds;
    while (now < end) {
        now += 0.1;
        built |= s.poll(now);
    }
    return built;
}

}  // namespace

TEST_CASE("only .asm files are built") {
    CHECK(isAssemblySource("game.asm"));
    CHECK(isAssemblySource("/home/me/Game.ASM"));
    CHECK_FALSE(isAssemblySource("game.cob"));
    CHECK_FALSE(isAssemblySource("game.asm.cob"));
    CHECK_FALSE(isAssemblySource(".asm"));
    CHECK_FALSE(isAssemblySource("asm"));
}

TEST_CASE("one cartridge file is recognised however its path is written") {
    TempDir t;
    t.write("orchard.cob", "a", 1);
    t.write("other.cob", "a", 2);
    fs::create_directories(t.dir / "sub");
    const std::string abs = t.path("orchard.cob");
    CHECK(sameCartridgeFile(abs, abs));
    CHECK(sameCartridgeFile(abs, t.path("sub/../orchard.cob")));
    CHECK(sameCartridgeFile(abs, t.path("./orchard.cob")));
    {
        // The same file by a relative path, as typed on a command line.
        const fs::path before = fs::current_path();
        fs::current_path(t.dir);
        CHECK(sameCartridgeFile("orchard.cob", abs));
        CHECK(sameCartridgeFile(abs, "sub/../orchard.cob"));
        CHECK_FALSE(sameCartridgeFile("other.cob", abs));
        fs::current_path(before);
    }
    std::error_code ec;
    fs::create_symlink(t.dir / "orchard.cob", t.dir / "link.cob", ec);
    if (!ec) CHECK(sameCartridgeFile(abs, t.path("link.cob")));
    CHECK_FALSE(sameCartridgeFile(abs, t.path("other.cob")));
    CHECK_FALSE(sameCartridgeFile(abs, ""));
    CHECK_FALSE(sameCartridgeFile("", ""));
    CHECK_FALSE(sameCartridgeFile(abs, t.path("missing.cob")));
    // A file that is gone is still the same game when the path is spelled the same.
    CHECK(sameCartridgeFile(t.path("missing.cob"), t.path("missing.cob")));
}

TEST_CASE("errors in included files are shown relative to the source") {
    CHECK(relativeToFolderOf("/p/g/game.asm", "/p/g/game.asm") == "game.asm");
    CHECK(relativeToFolderOf("/p/g/sub/./player.inc", "/p/g/game.asm") == "sub/player.inc");
    CHECK(relativeToFolderOf("./player.inc", "game.asm") == "player.inc");
    CHECK(relativeToFolderOf("/lib/common.inc", "/p/g/game.asm") == "/lib/common.inc");
    CHECK(relativeToFolderOf("../lib/common.inc", "game.asm") == "../lib/common.inc");
}

TEST_CASE("the assembler reports structured errors and every file it needed") {
    TempDir t;
    t.write("game.asm", kMain, 1);
    t.write("sub/player.inc", "        NOP\n        LD r0, #nowhere\n        .incbin \"missing.bin\"\n", 1);
    const cobble::AsmResult r = cobble::assembleFile(t.path("game.asm"));
    REQUIRE_FALSE(r.ok);
    REQUIRE(r.diagnostics.size() == 2);
    CHECK(r.diagnostics[0].file == t.path("game.asm").substr(0, t.path("game.asm").size() - 8) + "sub/player.inc");
    CHECK(r.diagnostics[0].line == 2);
    CHECK(r.diagnostics[0].message.find("nowhere") != std::string::npos);
    CHECK(r.diagnostics[1].line == 3);
    CHECK(r.errors.size() == 2);
    REQUIRE(r.dependencies.size() == 3);
    CHECK(r.dependencies[0] == t.path("game.asm"));
    CHECK(r.dependencies[1] == t.path("sub/player.inc"));
    CHECK(r.dependencies[2] == t.path("sub/missing.bin"));

    const cobble::AsmResult gone = cobble::assembleFile(t.path("nothing.asm"));
    REQUIRE_FALSE(gone.ok);
    REQUIRE(gone.diagnostics.size() == 1);
    CHECK(gone.diagnostics[0].file == t.path("nothing.asm"));
    CHECK(gone.dependencies == std::vector<std::string>{t.path("nothing.asm")});
}

TEST_CASE("a source file becomes a cartridge") {
    TempDir t;
    t.write("game.asm", "        .title \"Mine\"\n        .org 0\n        .dw 4\n        .dw 4\n        HALT\n", 1);
    const cobble::CartridgeBuild b = cobble::buildCartridgeFromSource(t.path("game.asm"));
    REQUIRE(b.ok);
    CHECK(b.title == "Mine");
    cobble::Cartridge cart;
    std::string error;
    REQUIRE(cobble::parseCartridge(b.file, cart, error));
    CHECK(cart.title == "Mine");

    t.write("empty.asm", "; nothing\n", 1);
    const cobble::CartridgeBuild e = cobble::buildCartridgeFromSource(t.path("empty.asm"));
    CHECK_FALSE(e.ok);
    REQUIRE(e.diagnostics.size() == 1);
    CHECK(e.diagnostics[0].line == 0);
}

TEST_CASE("saving the source or an include rebuilds; a failed build keeps the last good one") {
    TempDir t;
    t.write("game.asm", kMain, 1);
    t.write("sub/player.inc", "        NOP\n", 1);

    LiveSource s;
    REQUIRE(s.open(t.path("game.asm")));
    CHECK(s.hasGoodBuild());
    const std::vector<uint8_t> first = s.cartridge().rom;
    double now = 0;
    CHECK_FALSE(pollFor(s, now, 2));

    SUBCASE("editing the main file") {
        t.write("game.asm", std::string(kMain) + "        NOP\n", 2);
        CHECK(pollFor(s, now, 1));
        CHECK(s.lastBuildSucceeded());
        CHECK(s.cartridge().rom.size() == first.size() + 1);
        CHECK_FALSE(pollFor(s, now, 2));  // reported once
    }

    SUBCASE("editing an included file") {
        t.write("sub/player.inc", "        NOP\n        NOP\n        NOP\n", 2);
        CHECK(pollFor(s, now, 1));
        CHECK(s.lastBuildSucceeded());
        CHECK(s.cartridge().rom.size() == first.size() + 2);
    }

    SUBCASE("an error in an include leaves the last good build and lists the error") {
        t.write("sub/player.inc", "        NOP\n        FROB r1\n", 2);
        CHECK(pollFor(s, now, 1));
        CHECK_FALSE(s.lastBuildSucceeded());
        CHECK(s.hasGoodBuild());
        CHECK(s.cartridge().rom == first);
        REQUIRE(s.diagnostics().size() == 1);
        CHECK(relativeToFolderOf(s.diagnostics()[0].file, s.path()) == "sub/player.inc");
        CHECK(s.diagnostics()[0].line == 2);

        // Fixing it is picked up even though the file that was fixed is not the one that was edited last.
        t.write("sub/player.inc", "        NOP\n        NOP\n", 3);
        CHECK(pollFor(s, now, 1));
        CHECK(s.lastBuildSucceeded());
        CHECK(s.diagnostics().empty());
        CHECK(s.cartridge().rom.size() == first.size() + 1);
    }

    SUBCASE("a new include is watched from then on") {
        t.write("sub/more.inc", "        NOP\n", 2);
        t.write("sub/player.inc", "        .include \"more.inc\"\n", 2);
        CHECK(pollFor(s, now, 1));
        REQUIRE(s.lastBuildSucceeded());
        const size_t size = s.cartridge().rom.size();
        t.write("sub/more.inc", "        NOP\n        NOP\n", 3);
        CHECK(pollFor(s, now, 1));
        CHECK(s.cartridge().rom.size() == size + 1);
    }

    SUBCASE("a deleted include is an error, and its return fixes it") {
        fs::remove(t.dir / "sub/player.inc");
        CHECK(pollFor(s, now, 1));
        CHECK_FALSE(s.lastBuildSucceeded());
        CHECK(s.cartridge().rom == first);
        t.write("sub/player.inc", "        NOP\n", 5);
        CHECK(pollFor(s, now, 1));
        CHECK(s.lastBuildSucceeded());
    }

    SUBCASE("an include that did not exist yet is picked up when it appears") {
        t.write("game.asm", std::string(kMain) + "        .include \"later.inc\"\n", 2);
        CHECK(pollFor(s, now, 1));
        CHECK_FALSE(s.lastBuildSucceeded());
        t.write("later.inc", "        NOP\n", 3);
        CHECK(pollFor(s, now, 1));
        CHECK(s.lastBuildSucceeded());
    }

    SUBCASE("a binary file the program includes is watched too") {
        t.write("game.asm", std::string(kMain) + "        .incbin \"data.bin\"\n", 2);
        t.write("data.bin", "ab", 2);
        CHECK(pollFor(s, now, 1));
        REQUIRE(s.lastBuildSucceeded());
        const size_t size = s.cartridge().rom.size();
        t.write("data.bin", "abcd", 3);
        CHECK(pollFor(s, now, 1));
        CHECK(s.cartridge().rom.size() == size + 2);
    }
}

TEST_CASE("a source that does not build at first runs once it is fixed") {
    TempDir t;
    t.write("game.asm", "        .org 0\n        .dw 4\n        .dw 4\n        FROB\n", 1);
    LiveSource s;
    CHECK_FALSE(s.open(t.path("game.asm")));
    CHECK_FALSE(s.hasGoodBuild());
    REQUIRE(s.diagnostics().size() == 1);
    CHECK(s.diagnostics()[0].line == 4);

    double now = 0;
    t.write("game.asm", "        .org 0\n        .dw 4\n        .dw 4\n        HALT\n", 2);
    CHECK(pollFor(s, now, 1));
    CHECK(s.lastBuildSucceeded());
    CHECK(s.hasGoodBuild());
}

TEST_CASE("a source file that is missing is waited for") {
    TempDir t;
    LiveSource s;
    CHECK_FALSE(s.open(t.path("game.asm")));
    double now = 0;
    CHECK_FALSE(pollFor(s, now, 1));
    t.write("game.asm", "        .org 0\n        .dw 4\n        .dw 4\n        HALT\n", 2);
    CHECK(pollFor(s, now, 1));
    CHECK(s.lastBuildSucceeded());
}

TEST_CASE("closing stops the rebuilds") {
    TempDir t;
    t.write("game.asm", "        .org 0\n        .dw 4\n        .dw 4\n        HALT\n", 1);
    LiveSource s;
    REQUIRE(s.open(t.path("game.asm")));
    s.close();
    CHECK_FALSE(s.active());
    t.write("game.asm", "        .org 0\n        .dw 4\n        .dw 4\n        NOP\n        HALT\n", 2);
    double now = 0;
    CHECK_FALSE(pollFor(s, now, 2));
}

TEST_CASE("a set of files reports a change in any of them, and a removal") {
    TempDir t;
    t.write("a", "1", 1);
    t.write("b", "1", 1);
    FileSetWatcher w(0.1, 0.3);
    w.watch({t.path("a"), t.path("b")});
    double now = 0;
    auto poll = [&](double seconds) {
        bool any = false;
        for (const double end = now + seconds; now < end;) any |= w.poll(now += 0.1);
        return any;
    };
    CHECK_FALSE(poll(1));
    t.write("b", "22", 2);
    CHECK(poll(1));
    CHECK_FALSE(poll(1));
    fs::remove(t.dir / "a");
    CHECK(poll(1));
    CHECK_FALSE(poll(1));
}

// What the debugger holds while a game is stopped at a breakpoint, when the source is saved with a
// variable renamed: the app installs the new build into the machine (a reset), then resolves the
// breakpoint list and the Memory panel's hex target against the new names. Staying paused is the app's
// doing and is not covered here.
TEST_CASE("renaming a variable while stopped at a breakpoint: the rebuild works, the name is gone") {
    TempDir t;
    for (const char* file : {"orchard.asm", "font.inc"}) {
        std::ifstream in(std::string(COBBLE_SOURCE_DIR "/carts/orchard/") + file, std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        REQUIRE_FALSE(text.empty());
        t.write(file, text, 1);
    }

    LiveSource source;
    REQUIRE(source.open(t.path("orchard.asm")));
    cobble::Machine machine;
    machine.insertCartridge(source.cartridge());

    Breakpoints breakpoints;
    std::string error;
    REQUIRE(breakpoints.add("spawn_apple@free", &source.symbols(), error));
    MemoryTarget target;
    REQUIRE(parseMemoryTarget("score_digits+1", &source.symbols(), target, error));
    const uint16_t oldAddress = target.addr;

    // Play until the first apple is about to be made.
    machine.setBreakpoints(breakpoints.activeAddresses());
    machine.setPad(cobble::kPadStart);
    bool stopped = false;
    for (int i = 0; i < 600 && !stopped; ++i) {
        stopped = !machine.runFrame();
        if (i == 3) machine.setPad(0);
    }
    REQUIRE(stopped);
    CHECK(machine.cpu.pc == source.symbols().addressOf("spawn_apple@free").value());
    MemoryMarks marks;
    marks.reset(machine);

    // Save the source with score_digits renamed.
    std::string edited;
    {
        std::ifstream in(t.path("orchard.asm"), std::ios::binary);
        edited.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    for (size_t at = edited.find("score_digits"); at != std::string::npos; at = edited.find("score_digits", at)) {
        edited.replace(at, 12, "score_dgts");
    }
    t.write("orchard.asm", edited, 2);
    double now = 0;
    REQUIRE(pollFor(source, now, 1));
    REQUIRE(source.lastBuildSucceeded());

    // What the app does with the new build.
    machine.insertCartridge(source.cartridge());
    marks.reset(machine);
    breakpoints.resolve(&source.symbols());
    CHECK_FALSE(resolveMemoryTarget(target, &source.symbols()));

    CHECK_FALSE(target.resolved);
    CHECK(target.addr == oldAddress);
    CHECK(describeMemoryTarget(target) == "score_digits+1");
    CHECK_FALSE(source.symbols().addressOf("score_digits").has_value());
    CHECK(source.symbols().addressOf("score_dgts").has_value());

    // The breakpoint is still there, on the same label, and the fresh machine runs back up to it.
    REQUIRE(breakpoints.all().size() == 1);
    CHECK(breakpoints.all()[0].resolved);
    CHECK(breakpoints.all()[0].addr == source.symbols().addressOf("spawn_apple@free").value());
    CHECK(machine.cpu.pc == 0x0004);
    CHECK(marks.count() == 0);

    // The old name is found again once the source has it back.
    std::string restored = edited;
    for (size_t at = restored.find("score_dgts"); at != std::string::npos; at = restored.find("score_dgts", at)) {
        restored.replace(at, 10, "score_digits");
    }
    t.write("orchard.asm", restored, 3);
    REQUIRE(pollFor(source, now, 1));
    REQUIRE(source.lastBuildSucceeded());
    CHECK(resolveMemoryTarget(target, &source.symbols()));
    CHECK(target.resolved);
    CHECK(target.addr == oldAddress);
}
