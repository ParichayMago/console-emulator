// Cartridge file format (docs/cobble.md section 6).
#include "helpers.h"

using cobble::buildCartridge;
using cobble::Cartridge;
using cobble::parseCartridge;

namespace {

std::vector<uint8_t> sampleRom() { return {0x04, 0x00, 0x00, 0x00, 0x01, 0x10, 0xFE}; }

}  // namespace

TEST_CASE("built cartridges have the documented header") {
    const std::vector<uint8_t> file = buildCartridge("Hello", sampleRom());
    REQUIRE(file.size() == 64 + 7);
    CHECK(std::string(file.begin(), file.begin() + 4) == "COBL");
    CHECK(file[4] == 1);
    CHECK(file[5] == 0);
    CHECK((file[6] | file[7] << 8) == 7);
    CHECK((file[8] | file[9] << 8) == 0x04 + 0x01 + 0x10 + 0xFE);
    CHECK(std::string(reinterpret_cast<const char*>(&file[16])) == "Hello");
    for (size_t i = 48; i < 64; ++i) CHECK(file[i] == 0);

    Cartridge cart;
    std::string error;
    REQUIRE(parseCartridge(file, cart, error));
    CHECK(cart.title == "Hello");
    CHECK(cart.rom == sampleRom());
    CHECK(cart.warnings.empty());
}

TEST_CASE("a 32-character title has no terminator and still loads") {
    const std::string title(32, 'T');
    Cartridge cart;
    std::string error;
    REQUIRE(parseCartridge(buildCartridge(title + "overflow", sampleRom()), cart, error));
    CHECK(cart.title == title);
}

TEST_CASE("tiny ROMs are padded to hold the vectors") {
    const auto file = buildCartridge("", {0x01});
    CHECK((file[6] | file[7] << 8) == 4);
}

TEST_CASE("invalid cartridges are rejected") {
    Cartridge cart;
    std::string error;
    const std::vector<uint8_t> good = buildCartridge("x", sampleRom());

    CHECK_FALSE(parseCartridge(std::vector<uint8_t>(good.begin(), good.begin() + 63), cart, error));

    auto badMagic = good;
    badMagic[0] = 'X';
    CHECK_FALSE(parseCartridge(badMagic, cart, error));
    CHECK(error.find("COBL") != std::string::npos);

    auto badVersion = good;
    badVersion[4] = 2;
    CHECK_FALSE(parseCartridge(badVersion, cart, error));

    auto tooSmall = good;
    tooSmall[6] = 3;
    tooSmall[7] = 0;
    CHECK_FALSE(parseCartridge(tooSmall, cart, error));

    auto tooBig = good;
    tooBig[6] = 0x01;
    tooBig[7] = 0xA0;  // 40961
    CHECK_FALSE(parseCartridge(tooBig, cart, error));

    auto truncated = good;
    truncated.pop_back();
    CHECK_FALSE(parseCartridge(truncated, cart, error));
    CHECK(error.find("truncated") != std::string::npos);
}

TEST_CASE("suspicious cartridges load with warnings") {
    Cartridge cart;
    std::string error;
    auto file = buildCartridge("x", sampleRom());
    file[8] ^= 1;     // checksum
    file[5] = 1;      // flags
    file[50] = 1;     // reserved
    file.push_back(0);  // trailing byte
    REQUIRE(parseCartridge(file, cart, error));
    CHECK(cart.warnings.size() == 4);
    CHECK(cart.rom == sampleRom());
}

TEST_CASE("the largest ROM fills $0000-$9FFF") {
    std::vector<uint8_t> rom(cobble::kMaxRomSize, 0x00);
    rom[0x9FFF] = 0x42;
    Cartridge cart;
    std::string error;
    REQUIRE(parseCartridge(buildCartridge("big", rom), cart, error));
    cobble::Machine m;
    m.insertCartridge(cart);
    CHECK(m.read(0x9FFF) == 0x42);
}
