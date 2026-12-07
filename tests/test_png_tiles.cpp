// .incpng: tile graphics drawn in an image editor and saved as a PNG.
#include <doctest/doctest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "stb_image_write.h"

#include "helpers.h"
#include "live_source.h"
#include "screenshot.h"

namespace fs = std::filesystem;

namespace {

struct Rgba {
    uint8_t r = 0, g = 0, b = 0, a = 255;
};

Rgba colour(int paletteIndex) {
    const uint32_t argb = cobble::paletteToArgb(cobble::kDefaultPalette[size_t(paletteIndex)]);
    return {uint8_t(argb >> 16), uint8_t(argb >> 8), uint8_t(argb), 255};
}

struct Picture {
    int w, h;
    std::vector<Rgba> px;
    Picture(int width, int height, Rgba fill = colour(0)) : w(width), h(height), px(size_t(width * height), fill) {}
    Rgba& at(int x, int y) { return px[size_t(y * w + x)]; }
};

struct TempDir {
    fs::path dir = fs::temp_directory_path() / ("cobble_png_test_" + std::to_string(::getpid()));
    TempDir() { fs::remove_all(dir); fs::create_directories(dir); }
    ~TempDir() { fs::remove_all(dir); }
    std::string path(const std::string& name) const { return (dir / name).string(); }

    void writeFile(const std::string& name, const std::string& content, int stamp = 1) {
        std::ofstream(dir / name, std::ios::binary | std::ios::trunc) << content;
        fs::last_write_time(dir / name, fs::file_time_type(std::chrono::seconds(1'700'000'000 + stamp)));
    }
    void writePng(const std::string& name, const Picture& p, int stamp = 1) {
        REQUIRE(stbi_write_png(path(name).c_str(), p.w, p.h, 4, p.px.data(), p.w * 4) != 0);
        fs::last_write_time(dir / name, fs::file_time_type(std::chrono::seconds(1'700'000'000 + stamp)));
    }
};

std::vector<uint8_t> romOf(const cobble::AsmResult& r) { return r.rom; }

}  // namespace

TEST_CASE("a PNG tile is the same bytes as the .pix it was drawn from") {
    TempDir t;
    Picture p(8, 8);
    const char* rows[8] = {"..eeee..", ".eeeeee.", ".eeffff.", ".efffbf.", "..fffff.", "...ff...", "..4444..", ".444444."};
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 8; ++x) {
            const char c = rows[y][x];
            p.at(x, y) = colour(c == '.' ? 0 : c <= '9' ? c - '0' : c - 'a' + 10);
        }
    }
    t.writePng("t.png", p);
    t.writeFile("a.asm", ".incpng \"t.png\"\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    INFO(test::joinErrors(r));
    REQUIRE(r.ok);
    const std::vector<uint8_t> expected = test::assemble(
        ".pix \"..eeee..\", \".eeeeee.\", \".eeffff.\", \".efffbf.\"\n"
        ".pix \"..fffff.\", \"...ff...\", \"..4444..\", \".444444.\"\n");
    CHECK(romOf(r) == expected);
    CHECK(r.rom.size() == 32);
}

TEST_CASE("a picture is cut into tiles left to right, top to bottom") {
    TempDir t;
    Picture p(24, 16);  // 3 x 2 tiles; tile n is filled with colour n + 1, its first pixel with 0
    for (int y = 0; y < 16; ++y) {
        for (int x = 0; x < 24; ++x) p.at(x, y) = colour((y / 8) * 3 + x / 8 + 1);
    }
    t.writePng("t.png", p);
    t.writeFile("a.asm", "        .org 0\n        .dw 0, 0\n        .incpng \"t.png\"\nend:\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    INFO(test::joinErrors(r));
    REQUIRE(r.ok);
    REQUIRE(r.rom.size() == 4 + 6 * 32);
    CHECK(r.symbols.at("end") == 4 + 6 * 32);
    for (int tile = 0; tile < 6; ++tile) {
        for (int i = 0; i < 32; ++i) CHECK(r.rom[size_t(4 + tile * 32 + i)] == (tile + 1) * 0x11);
    }
}

TEST_CASE("all sixteen palette colours map to their index, and the left pixel is the high nibble") {
    TempDir t;
    Picture p(16, 8);
    for (int y = 0; y < 8; ++y) {
        for (int x = 0; x < 16; ++x) p.at(x, y) = colour((x + y) % 16);
    }
    t.writePng("t.png", p);
    t.writeFile("a.asm", ".incpng \"t.png\"\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    REQUIRE(r.ok);
    REQUIRE(r.rom.size() == 64);
    for (int tile = 0; tile < 2; ++tile) {
        for (int y = 0; y < 8; ++y) {
            for (int bx = 0; bx < 4; ++bx) {
                const int left = (tile * 8 + bx * 2 + y) % 16, right = (tile * 8 + bx * 2 + 1 + y) % 16;
                CHECK(r.rom[size_t(tile * 32 + y * 4 + bx)] == left * 16 + right);
            }
        }
    }
}

TEST_CASE("fully transparent pixels are colour 0, so sprites can have a see-through background") {
    TempDir t;
    Picture p(8, 8, Rgba{0, 0, 0, 0});
    p.at(0, 0) = colour(4);
    p.at(1, 0) = Rgba{255, 255, 255, 0};  // transparent, whatever colour the editor left in it
    t.writePng("t.png", p);
    t.writeFile("a.asm", ".incpng \"t.png\"\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    REQUIRE(r.ok);
    CHECK(r.rom[0] == 0x40);
    for (size_t i = 1; i < 32; ++i) CHECK(r.rom[i] == 0);
}

TEST_CASE("a colour that is not in the palette is an error naming the pixel") {
    TempDir t;
    Picture p(16, 8);
    p.at(13, 7) = Rgba{0x12, 0x34, 0x56, 255};
    p.at(14, 7) = Rgba{0xFE, 0x00, 0x00, 255};  // nearly red (colour 4 is #CC3333)
    p.at(2, 3) = Rgba{0xFF, 0xFF, 0xFE, 255};   // nearly white, but not white
    t.writePng("t.png", p);
    t.writeFile("game.asm", "        .org 0\n        .dw 0, 0\nlabel0:\n        .incpng \"t.png\"\nlabel1:\n        NOP\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("game.asm"));
    REQUIRE_FALSE(r.ok);
    REQUIRE(r.diagnostics.size() == 1);
    // reported at the directive, in the assembly file
    CHECK(r.diagnostics[0].file == t.path("game.asm"));
    CHECK(r.diagnostics[0].line == 4);
    const std::string& m = r.diagnostics[0].message;
    INFO(m);
    CHECK(m.find("t.png") != std::string::npos);
    CHECK(m.find("pixel (2, 3) in tile 0 is #FFFFFE") != std::string::npos);  // the first one in reading order
    CHECK(m.find("closest is #FFFFFF (colour 1)") != std::string::npos);
    CHECK(m.find("and 2 more pixels") != std::string::npos);
    // The tiles still take their space, so errors after it are not made up by a shifted layout.
    CHECK(r.symbols.at("label1") - r.symbols.at("label0") == 64);

    SUBCASE("the same error is how the pixel is found in the second tile") {
        Picture q(16, 8);
        q.at(13, 7) = Rgba{0x12, 0x34, 0x56, 255};
        t.writePng("t.png", q);
        const cobble::AsmResult r2 = cobble::assembleFile(t.path("game.asm"));
        REQUIRE(r2.diagnostics.size() == 1);
        CHECK(r2.diagnostics[0].message.find("pixel (13, 7) in tile 1 is #123456") != std::string::npos);
        CHECK(r2.diagnostics[0].message.find("and ") == std::string::npos);
    }
}

TEST_CASE("half-transparent pixels are an error too") {
    TempDir t;
    Picture p(8, 8);
    p.at(5, 6) = Rgba{0xFF, 0xFF, 0xFF, 128};
    t.writePng("t.png", p);
    t.writeFile("a.asm", ".incpng \"t.png\"\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    REQUIRE_FALSE(r.ok);
    REQUIRE(r.diagnostics.size() == 1);
    CHECK(r.diagnostics[0].message.find("pixel (5, 6) in tile 0 is partly transparent") != std::string::npos);
}

TEST_CASE("pictures that cannot be cut into tiles, or read, are errors") {
    TempDir t;
    t.writePng("wide.png", Picture(12, 8));
    t.writePng("tall.png", Picture(8, 20));
    t.writeFile("notpng.png", "this is not a picture");
    t.writeFile("a.asm", ".incpng \"wide.png\"\n.incpng \"tall.png\"\n.incpng \"notpng.png\"\n.incpng \"nothing.png\"\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    REQUIRE_FALSE(r.ok);
    REQUIRE(r.diagnostics.size() == 4);
    CHECK(r.diagnostics[0].message.find("12x8 pixels; both sizes must be multiples of 8") != std::string::npos);
    CHECK(r.diagnostics[1].message.find("8x20 pixels") != std::string::npos);
    CHECK(r.diagnostics[2].message.find("cannot read the picture as a PNG file") != std::string::npos);
    CHECK(r.diagnostics[3].message.find("cannot read picture file") != std::string::npos);
    for (int i = 0; i < 4; ++i) CHECK(r.diagnostics[size_t(i)].line == i + 1);
    // every picture is a dependency, including the missing one
    CHECK(r.dependencies.size() == 5);
    CHECK(r.dependencies.back() == t.path("nothing.png"));
}

TEST_CASE("a picture of orchard's tiles assembles to the bytes of its .pix data") {
    const cobble::AsmResult orchard = cobble::assembleFile(COBBLE_SOURCE_DIR "/carts/orchard/orchard.asm");
    REQUIRE(orchard.ok);
    const size_t from = size_t(orchard.symbols.at("tiles")), to = size_t(orchard.symbols.at("tiles_end"));
    const int count = int((to - from) / 32);
    REQUIRE(count > 8);

    Picture p(8 * count, 8);
    for (int tile = 0; tile < count; ++tile) {
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                const uint8_t b = orchard.rom[from + size_t(tile * 32 + y * 4 + x / 2)];
                p.at(tile * 8 + x, y) = colour(x % 2 == 0 ? b >> 4 : b & 15);
            }
        }
    }
    TempDir t;
    t.writePng("tiles.png", p);
    t.writeFile("a.asm", ".incpng \"tiles.png\"\n");
    const cobble::AsmResult r = cobble::assembleFile(t.path("a.asm"));
    REQUIRE(r.ok);
    CHECK(r.rom == std::vector<uint8_t>(orchard.rom.begin() + long(from), orchard.rom.begin() + long(to)));
}

TEST_CASE("saving the PNG rebuilds the game, and a wrong colour is listed like any other error") {
    TempDir t;
    t.writePng("art.png", Picture(8, 8, colour(9)), 1);
    t.writeFile("game.asm",
                "        .org 0\n        .dw start, start\nstart:  HALT\n        BRA start\n        .incpng \"art.png\"\n", 1);
    LiveSource s;
    REQUIRE(s.open(t.path("game.asm")));
    const std::vector<uint8_t> first = s.cartridge().rom;
    CHECK(first.size() == 7 + 32);
    CHECK(first[7] == 0x99);

    double now = 0;
    auto poll = [&](double seconds) {
        bool built = false;
        for (const double end = now + seconds; now < end;) built |= s.poll(now += 0.1);
        return built;
    };
    CHECK_FALSE(poll(2));

    t.writePng("art.png", Picture(8, 8, colour(4)), 2);  // repainted
    CHECK(poll(1));
    CHECK(s.lastBuildSucceeded());
    CHECK(s.cartridge().rom[7] == 0x44);

    Picture bad(16, 8, colour(4));
    bad.at(9, 2) = Rgba{1, 2, 3, 255};
    t.writePng("art.png", bad, 3);  // a stray colour from the editor's brush
    CHECK(poll(1));
    CHECK_FALSE(s.lastBuildSucceeded());
    CHECK(s.cartridge().rom[7] == 0x44);  // the last good build is kept
    REQUIRE(s.diagnostics().size() == 1);
    CHECK(s.diagnostics()[0].line == 5);
    CHECK(s.diagnostics()[0].message.find("pixel (9, 2) in tile 1 is #010203") != std::string::npos);

    t.writePng("art.png", Picture(16, 8, colour(5)), 4);  // fixed (and a second tile added)
    CHECK(poll(1));
    CHECK(s.lastBuildSucceeded());
    CHECK(s.cartridge().rom.size() == 7 + 64);
    CHECK(s.cartridge().rom[7] == 0x55);
}

TEST_CASE("tile pictures are named after the cartridge and never overwrite earlier ones") {
    TempDir t;
    std::tm tm{};
    tm.tm_year = 2026 - 1900;
    tm.tm_mon = 11;
    tm.tm_mday = 7;
    tm.tm_hour = 13;
    tm.tm_min = 6;
    tm.tm_sec = 27;
    tm.tm_isdst = -1;
    const std::time_t when = std::mktime(&tm);
    const std::string cart = t.path("orchard.asm");
    CHECK(nextTilesPath(cart, when) == t.path("orchard-tiles-2026-12-07-130627.png"));
    t.writeFile("orchard-tiles-2026-12-07-130627.png", "edited by a friend");
    CHECK(nextTilesPath(cart, when) == t.path("orchard-tiles-2026-12-07-130627-2.png"));
    CHECK(nextScreenshotPath(cart, when) == t.path("orchard-2026-12-07-130627.png"));
}

TEST_CASE("the tiles of a running game saved as a picture go straight back in through .incpng") {
    const cobble::AsmResult game = cobble::assembleFile(COBBLE_SOURCE_DIR "/carts/orchard/orchard.asm");
    REQUIRE(game.ok);
    auto m = test::machineFromRom(game.rom);
    for (int i = 0; i < 5; ++i) m->runFrame();
    const auto peek = [&](uint16_t a) { return m->peek(a); };

    const std::vector<uint32_t> sheet = tileSheet(peek);
    REQUIRE(sheet.size() == 128 * 128);
    // tile 1 (sky) is the second tile of the first row; the letter A is tile 65: column 1, row 4
    CHECK(sheet[size_t(0 * 128 + 8)] == test::paletteColour(9));
    bool white = false;
    for (int y = 32; y < 40; ++y) {
        for (int x = 8; x < 16; ++x) white |= sheet[size_t(y * 128 + x)] == test::paletteColour(1);
    }
    CHECK(white);

    TempDir t;
    std::string error;
    REQUIRE(writePng(t.path("tiles.png"), sheet.data(), 128, 128, error));
    t.writeFile("a.asm", ".incpng \"tiles.png\"\n");
    const cobble::AsmResult back = cobble::assembleFile(t.path("a.asm"));
    INFO(test::joinErrors(back));
    REQUIRE(back.ok);
    REQUIRE(back.rom.size() == 8192);
    for (int i = 0; i < 8192; ++i) {
        if (back.rom[size_t(i)] != m->peek(uint16_t(0xC000 + i))) {
            FAIL("byte " << i << " differs: " << int(back.rom[size_t(i)]) << " instead of " << int(m->peek(uint16_t(0xC000 + i))));
        }
    }

    SUBCASE("a palette the game has changed does not matter") {
        for (int i = 0; i < 32; ++i) m->write(uint16_t(0xE500 + i), uint8_t(i * 7));
        CHECK(tileSheet(peek) == sheet);
    }
}
