// F12 screenshots: file naming next to the cartridge, and PNGs that hold exactly the console screen.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#define STB_IMAGE_IMPLEMENTATION
#include "stb_image.h"

#include "helpers.h"
#include "screenshot.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("cobble_shot_test_" + std::to_string(::getpid()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() { fs::remove_all(path); }
};

std::time_t localTime(int year, int month, int day, int hour, int minute, int second) {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = second;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

}  // namespace

TEST_CASE("screenshots are named after the cartridge and placed next to it") {
    TempDir dir;
    const std::string cart = (dir.path / "my game.cob").string();
    const std::time_t when = localTime(2026, 12, 7, 9, 5, 3);

    const std::string first = nextScreenshotPath(cart, when);
    CHECK(first == (dir.path / "my game-2026-12-07-090503.png").string());

    std::ofstream(first) << "taken";
    const std::string second = nextScreenshotPath(cart, when);
    CHECK(second == (dir.path / "my game-2026-12-07-090503-2.png").string());
    std::ofstream(second) << "taken";
    CHECK(nextScreenshotPath(cart, when) == (dir.path / "my game-2026-12-07-090503-3.png").string());

    CHECK(nextScreenshotPath(cart, when + 1) == (dir.path / "my game-2026-12-07-090504.png").string());
}

TEST_CASE("a cartridge given without a folder gets its screenshots in the current folder") {
    CHECK(nextScreenshotPath("game.cob", localTime(2026, 1, 2, 3, 4, 5)) == "game-2026-01-02-030405.png");
}

TEST_CASE("the PNG is the console screen, pixel for pixel, at 192x128") {
    TempDir dir;
    // A real picture: the test cartridge after a few frames.
    const cobble::AsmResult r = cobble::assembleFile(COBBLE_SOURCE_DIR "/carts/testpic/testpic.asm");
    REQUIRE(r.ok);
    auto m = test::machineFromRom(r.rom);
    for (int i = 0; i < 3; ++i) m->runFrame();

    const std::string path = (dir.path / "shot.png").string();
    std::string error;
    REQUIRE(writePng(path, m->frame().data(), cobble::kScreenWidth, cobble::kScreenHeight, error));

    int w = 0, h = 0, channels = 0;
    unsigned char* pixels = stbi_load(path.c_str(), &w, &h, &channels, 3);
    REQUIRE(pixels != nullptr);
    CHECK(w == 192);
    CHECK(h == 128);
    CHECK(channels == 3);
    int wrong = 0;
    for (int i = 0; i < w * h; ++i) {
        const uint32_t want = m->frame()[size_t(i)];
        const uint32_t got = 0xFF000000u | uint32_t(pixels[3 * i]) << 16 | uint32_t(pixels[3 * i + 1]) << 8 | pixels[3 * i + 2];
        if (got != want) ++wrong;
    }
    stbi_image_free(pixels);
    CHECK(wrong == 0);
}

TEST_CASE("an unwritable place is reported, not ignored") {
    TempDir dir;
    const std::array<uint32_t, 4> px{};
    std::string error;
    CHECK_FALSE(writePng((dir.path / "no such folder" / "shot.png").string(), px.data(), 2, 2, error));
    CHECK_FALSE(error.empty());
}
