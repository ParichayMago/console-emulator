// The CPU window's disassembly for a game opened from its .asm: the source's names for addresses,
// and labels on lines of their own.
#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "helpers.h"
#include "listing.h"
#include "live_source.h"
#include "symbol_table.h"

namespace fs = std::filesystem;

namespace {

const char* kProgram =
    "PAD = $FF00\n"
    "VCTRL = $FF05\n"
    "SPRITES = $E400\n"
    "SMALL = 3\n"
    "        .ram\n"
    "misses: .ds 1\n"
    "digits: .ds 3\n"
    "last:   .ds 1\n"
    "        .rom\n"
    "        .org 0\n"
    "        .dw start, start\n"
    "start:  LD r0, [PAD]\n"
    "        ST [VCTRL], r0\n"
    "        ST [SPRITES + 5], r0\n"
    "        ST [misses], r0\n"
    "        ST [digits + 2], r0\n"
    "        LD r1, #SMALL\n"
    "@loop:  CALL helper\n"
    "        BNZ @loop\n"
    "        JMP start\n"
    "helper:\n"
    "@inner: DEC r1\n"
    "        RET\n";

std::vector<ListingLine> listing(const cobble::AsmResult& r, uint16_t from, int lines, bool names = true) {
    SymbolTable table(r.symbols, r.labels);
    const auto read = [&](uint16_t a) -> uint8_t { return a < r.rom.size() ? r.rom[a] : 0xFF; };
    return buildListing(read, from, lines, names ? &table : nullptr);
}

std::vector<std::string> texts(const std::vector<ListingLine>& lines) {
    std::vector<std::string> out;
    for (const ListingLine& l : lines) out.push_back(l.text);
    return out;
}

}  // namespace

TEST_CASE("the assembler tells labels from constants") {
    const cobble::AsmResult r = cobble::assembleSource(kProgram);
    REQUIRE(r.ok);
    for (const char* label : {"misses", "digits", "start", "start@loop", "helper", "helper@inner"}) {
        CHECK(r.labels.count(label) == 1);
    }
    for (const char* constant : {"PAD", "SPRITES", "SMALL"}) {
        CHECK(r.labels.count(constant) == 0);
        CHECK(r.symbols.count(constant) == 1);
    }
}

TEST_CASE("operands get the names the source used") {
    const cobble::AsmResult r = cobble::assembleSource(kProgram);
    REQUIRE(r.ok);
    SymbolTable t(r.symbols, r.labels);
    CHECK(t.operandName(uint16_t(r.symbols.at("start"))) == "start");
    CHECK(t.operandName(uint16_t(r.symbols.at("start@loop"))) == "start@loop");
    CHECK(t.operandName(uint16_t(r.symbols.at("helper"))) == "helper");  // not helper@inner, at the same place
    CHECK(t.operandName(0xA000) == "misses");
    CHECK(t.operandName(0xA001) == "digits");
    CHECK(t.operandName(0xA003) == "digits+2");
    CHECK(t.operandName(0xA004) == "last");
    CHECK(t.operandName(0xA005) == "last+1");
    CHECK(t.operandName(0xA400) == "");      // far past the last variable: not a name
    CHECK(t.operandName(0xFF00) == "PAD");
    CHECK(t.operandName(0xFF05) == "VCTRL");
    CHECK(t.operandName(0xFF01) == "");      // I/O: only exact names
    CHECK(t.operandName(0xE400) == "SPRITES");
    CHECK(t.operandName(0xE405) == "SPRITES+5");
    CHECK(t.operandName(0xE4FF) == "SPRITES+255");
    CHECK(t.operandName(0xE500) == "");      // the palette is another region: no SPRITES+256
    CHECK(t.operandName(0xC123) == "");      // tile RAM has no constant of its own here
    CHECK(t.operandName(3) == "");           // SMALL is a plain number, not an address
    CHECK(t.operandName(0x0001) == "");
    CHECK(t.labelsAt(uint16_t(r.symbols.at("helper"))) == (std::vector<std::string>{"helper", "helper@inner"}));
    CHECK(t.labelsAt(0x0001).empty());
    CHECK(t.longestName() == std::string("helper@inner").size());  // SMALL and the like are not addresses, so not counted
    CHECK(SymbolTable().longestName() == 0);
}

TEST_CASE("the disassembler uses names for jump, call, branch and memory operands only") {
    const cobble::AsmResult r = cobble::assembleSource(kProgram);
    REQUIRE(r.ok);
    const auto lines = listing(r, uint16_t(r.symbols.at("start")), 12);
    std::vector<std::string> instructions;
    for (const ListingLine& l : lines) {
        if (!l.isLabel) instructions.push_back(l.text);
    }
    REQUIRE(instructions.size() >= 9);
    CHECK(instructions[0] == "LD r0, [PAD]");
    CHECK(instructions[1] == "ST [VCTRL], r0");
    CHECK(instructions[2] == "ST [SPRITES+5], r0");
    CHECK(instructions[3] == "ST [misses], r0");
    CHECK(instructions[4] == "ST [digits+2], r0");
    CHECK(instructions[5] == "LD r1, #$03");  // an immediate that happens to equal a constant stays a number
    CHECK(instructions[6] == "CALL helper");
    CHECK(instructions[7] == "BNZ start@loop");
    CHECK(instructions[8] == "JMP start");

    // and without names it is the old hex
    const auto plain = listing(r, uint16_t(r.symbols.at("start")), 4, false);
    CHECK(plain[0].text == "LD r0, [$FF00]");
    CHECK(plain[3].text == "ST [$A000], r0");
}

TEST_CASE("each label is on a line of its own where its routine starts") {
    const cobble::AsmResult r = cobble::assembleSource(kProgram);
    REQUIRE(r.ok);
    const auto texts0 = texts(listing(r, uint16_t(r.symbols.at("start")), 20));
    // a label line comes before the instruction at its address, and counts as one of the lines
    CHECK(texts0.front() == "start:");
    CHECK(texts0[1] == "LD r0, [PAD]");
    CHECK(texts0[7] == "start@loop:");
    CHECK(texts0[8] == "CALL helper");
    int labelLines = 0;
    for (const auto& l : listing(r, uint16_t(r.symbols.at("start")), 20)) labelLines += l.isLabel;
    CHECK(labelLines == 4);  // start, start@loop, helper, helper@inner

    const auto helper = listing(r, uint16_t(r.symbols.at("helper")), 5);
    REQUIRE(helper.size() == 5);
    CHECK(helper[0].text == "helper:");
    CHECK(helper[1].text == "helper@inner:");
    CHECK(helper[2].text == "DEC r1");
    CHECK(helper[2].addr == r.symbols.at("helper"));
    CHECK(helper[2].length == 1);

    // the total is the number of lines asked for
    for (int n = 1; n <= 12; ++n) CHECK(int(listing(r, uint16_t(r.symbols.at("start")), n).size()) <= n);
    CHECK(listing(r, uint16_t(r.symbols.at("start")), 12).size() >= 11);  // 12, unless a label would be left hanging

    // a label whose instruction would be cut off is left out rather than hanging at the end
    const auto tight = listing(r, uint16_t(r.symbols.at("helper")) - 3, 4);
    CHECK_FALSE(tight.back().isLabel);

    // without symbols nothing but instructions
    for (const auto& l : listing(r, uint16_t(r.symbols.at("start")), 12, false)) CHECK_FALSE(l.isLabel);
}

TEST_CASE("orchard's own routines are named in its listing") {
    const cobble::AsmResult orchard = cobble::assembleFile(COBBLE_SOURCE_DIR "/carts/orchard/orchard.asm");
    REQUIRE(orchard.ok);
    const auto update = texts(listing(orchard, uint16_t(orchard.symbols.at("update")), 16));
    const auto has = [](const std::vector<std::string>& v, const std::string& s) {
        return std::find(v.begin(), v.end(), s) != v.end();
    };
    CHECK(update.front() == "update:");
    CHECK(has(update, "LD r0, [state]"));
    CHECK(has(update, "CALL move_basket"));
    CHECK(has(update, "CALL spawn_apple"));
    CHECK(has(update, "CALL move_apples"));
    CHECK(has(update, "BNZ update@waiting"));
    CHECK(has(update, "update@waiting:"));

    const auto miss = texts(listing(orchard, uint16_t(orchard.symbols.at("miss")), 10));
    CHECK(has(miss, "LD r0, [misses]"));
    CHECK(has(miss, "ST [misses], r0"));
    CHECK(has(miss, "CALL draw_lives"));
    CHECK(has(miss, "CALL game_over"));

    const auto basket = texts(listing(orchard, uint16_t(orchard.symbols.at("move_basket")), 40));
    CHECK(has(basket, "LD r0, [PAD]"));
    CHECK(has(basket, "ST [SPRITES+1], r1"));   // the left half of the basket: sprite 0, byte 1
    CHECK(has(basket, "ST [SPRITES+5], r1"));
    CHECK(has(basket, "ST [basket_x], r1"));
}

TEST_CASE("the names belong to the build that is running, not to a build that failed") {
    const fs::path dir = fs::temp_directory_path() / ("cobble_listing_test_" + std::to_string(::getpid()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto write = [&](const std::string& text, int stamp) {
        std::ofstream(dir / "game.asm", std::ios::binary | std::ios::trunc) << text;
        fs::last_write_time(dir / "game.asm", fs::file_time_type(std::chrono::seconds(1'700'000'000 + stamp)));
    };
    write("        .org 0\n        .dw old, old\nold:    HALT\n        BRA old\n", 1);
    LiveSource s;
    REQUIRE(s.open((dir / "game.asm").string()));
    CHECK(s.symbols().operandName(4) == "old");

    double now = 0;
    auto poll = [&] {
        bool built = false;
        for (const double end = now + 1; now < end;) built |= s.poll(now += 0.1);
        return built;
    };
    write("        .org 0\n        .dw new, new\nnew:    FROB\n", 2);
    CHECK(poll());
    CHECK_FALSE(s.lastBuildSucceeded());
    CHECK(s.symbols().operandName(4) == "old");  // still the code that is running

    write("        .org 0\n        .dw fresh, fresh\n        NOP\nfresh:  HALT\n        BRA fresh\n", 3);
    CHECK(poll());
    CHECK(s.lastBuildSucceeded());
    CHECK(s.symbols().operandName(5) == "fresh");
    CHECK(s.symbols().operandName(4) == "");
    s.close();
    CHECK(s.symbols().empty());
    fs::remove_all(dir);
}
