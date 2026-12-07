// The Memory panel's data: variables with their sizes, where the hex view points, and the bytes
// that changed between stops.
#include "helpers.h"
#include "memory_view.h"
#include "symbol_table.h"

namespace {

const char* kGame =
    "VCTRL = $FF05\n"
    "SPRITES = $E400\n"
    "        .org 0\n"
    "        .dw main\n"
    "        .dw 0\n"
    "main:   LD r0, #1\n"
    "        ST [speed], r0\n"
    "        LD r0, #7\n"
    "        ST [hist + 2], r0\n"
    "        ST [hist], r0\n"
    "        INC r0\n"
    "        ST [speed], r0\n"
    "        HALT\n"
    "        .ram\n"
    "speed:  .ds 1\n"
    "hist:   .ds 10\n"
    "hist_end:\n"
    "pair:   .ds 2\n"
    "ram_end:\n";

struct Game {
    cobble::AsmResult r;
    SymbolTable symbols;
    std::unique_ptr<cobble::Machine> m;
    Game() {
        r = cobble::assembleSource(kGame);
        INFO(test::joinErrors(r));
        REQUIRE(r.ok);
        symbols = SymbolTable(r.symbols, r.labels, r.ramBlocks);
        m = test::machineFromRom(r.rom);
    }
    uint16_t at(const char* name) const { return uint16_t(r.symbols.at(name)); }
};

}  // namespace

TEST_CASE("the assembler reports the space each .ds reserves in RAM") {
    Game g;
    CHECK(g.r.ramBlocks.at(g.at("speed")) == 1);
    CHECK(g.r.ramBlocks.at(g.at("hist")) == 10);
    CHECK(g.r.ramBlocks.at(g.at("pair")) == 2);
    CHECK(g.r.ramBlocks.size() == 3);
}

TEST_CASE("variables are the labels of .ds blocks, with their sizes, in address order") {
    Game g;
    const std::vector<Variable>& v = g.symbols.variables();
    // ram_end, after the last .ds, reserves nothing and is not a variable. hist_end is at the same
    // address as pair, so it counts as another name for it.
    REQUIRE(v.size() == 4);
    CHECK(v[0].name == "speed");
    CHECK(v[0].addr == 0xA000);
    CHECK(v[0].size == 1);
    CHECK(v[1].name == "hist");
    CHECK(v[1].addr == 0xA001);
    CHECK(v[1].size == 10);
    CHECK(v[2].name == "hist_end");
    CHECK(v[2].addr == 0xA00B);
    CHECK(v[3].name == "pair");
    CHECK(v[3].addr == 0xA00B);
    CHECK(v[3].size == 2);
}

TEST_CASE("without block sizes every RAM label is a one-byte variable") {
    Game g;
    const SymbolTable plain(g.r.symbols, g.r.labels);
    CHECK(plain.variables().size() == 5);
    for (const Variable& v : plain.variables()) CHECK(v.size == 1);
    CHECK(SymbolTable().variables().empty());
}

TEST_CASE("the hex view target is an address, a name, or a name with an offset") {
    Game g;
    MemoryTarget t;
    std::string error;

    REQUIRE(parseMemoryTarget(" $e400 ", &g.symbols, t, error));
    CHECK(t.addr == 0xE400);
    CHECK(t.name.empty());
    CHECK(describeMemoryTarget(t) == "$E400");

    REQUIRE(parseMemoryTarget("0x10", nullptr, t, error));  // addresses need no names
    CHECK(t.addr == 0x10);

    REQUIRE(parseMemoryTarget("hist", &g.symbols, t, error));
    CHECK(t.addr == 0xA001);
    CHECK(t.name == "hist");
    CHECK(describeMemoryTarget(t) == "hist");

    REQUIRE(parseMemoryTarget("hist+4", &g.symbols, t, error));
    CHECK(t.addr == 0xA005);
    CHECK(t.offset == 4);
    CHECK(describeMemoryTarget(t) == "hist+4");

    REQUIRE(parseMemoryTarget("hist + $0A", &g.symbols, t, error));
    CHECK(t.addr == 0xA00B);

    REQUIRE(parseMemoryTarget("SPRITES-2", &g.symbols, t, error));  // a constant of the source
    CHECK(t.addr == 0xE3FE);
    CHECK(describeMemoryTarget(t) == "SPRITES-2");

    REQUIRE(parseMemoryTarget("main", &g.symbols, t, error));  // code is memory too
    CHECK(t.addr == g.at("main"));
}

TEST_CASE("a hex view target that is not valid is refused with a reason") {
    Game g;
    MemoryTarget t;
    std::string error;
    CHECK_FALSE(parseMemoryTarget("", &g.symbols, t, error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(parseMemoryTarget("nothing", &g.symbols, t, error));
    CHECK(error.find("nothing") != std::string::npos);
    CHECK_FALSE(parseMemoryTarget("$10000", &g.symbols, t, error));
    CHECK(error.find("16-bit") != std::string::npos);
    CHECK_FALSE(parseMemoryTarget("$12G", &g.symbols, t, error));
    CHECK_FALSE(parseMemoryTarget("$", &g.symbols, t, error));
    CHECK_FALSE(parseMemoryTarget("hist+", &g.symbols, t, error));
    CHECK_FALSE(parseMemoryTarget("hist+x", &g.symbols, t, error));
    CHECK_FALSE(parseMemoryTarget("hist", nullptr, t, error));
    CHECK(error.find(".asm") != std::string::npos);
}

TEST_CASE("a named hex view target follows the name to a new build") {
    Game g;
    MemoryTarget t;
    std::string error;
    REQUIRE(parseMemoryTarget("hist+3", &g.symbols, t, error));
    REQUIRE(parseMemoryTarget("$A123", &g.symbols, t, error));
    MemoryTarget fixed = t;
    CHECK(resolveMemoryTarget(fixed, &g.symbols));
    CHECK(fixed.addr == 0xA123);

    REQUIRE(parseMemoryTarget("hist+3", &g.symbols, t, error));
    std::string edited = kGame;
    edited.replace(edited.find("speed:  .ds 1"), 13, "speed:  .ds 5");
    const cobble::AsmResult r = cobble::assembleSource(edited);
    REQUIRE(r.ok);
    const SymbolTable moved(r.symbols, r.labels, r.ramBlocks);
    CHECK(resolveMemoryTarget(t, &moved));
    CHECK(t.addr == 0xA005 + 3);

    const SymbolTable none;
    CHECK(t.resolved);
    CHECK_FALSE(resolveMemoryTarget(t, &none));
    CHECK(t.addr == 0xA005 + 3);  // stays where it was
    CHECK_FALSE(t.resolved);      // and says so

    // Renaming the variable loses the name; the old address is not passed off as the new variable.
    MemoryTarget renamedTarget;
    REQUIRE(parseMemoryTarget("hist+4", &g.symbols, renamedTarget, error));
    std::string renamedSource = kGame;
    for (size_t at = renamedSource.find("hist"); at != std::string::npos; at = renamedSource.find("hist", at)) {
        renamedSource.replace(at, 4, "bins");
    }
    const cobble::AsmResult r2 = cobble::assembleSource(renamedSource);
    INFO(test::joinErrors(r2));
    REQUIRE(r2.ok);
    const SymbolTable afterRename(r2.symbols, r2.labels, r2.ramBlocks);
    CHECK_FALSE(resolveMemoryTarget(renamedTarget, &afterRename));
    CHECK_FALSE(renamedTarget.resolved);
    CHECK(renamedTarget.addr == 0xA005);

    // When a build has the name again it is found again.
    CHECK(resolveMemoryTarget(renamedTarget, &g.symbols));
    CHECK(renamedTarget.resolved);
    CHECK(renamedTarget.addr == 0xA005);

    // A plain address is never lost.
    MemoryTarget fixedAddr;
    REQUIRE(parseMemoryTarget("$A123", nullptr, fixedAddr, error));
    CHECK(resolveMemoryTarget(fixedAddr, &none));
    CHECK(fixedAddr.resolved);
}

TEST_CASE("bytes are marked as changed between one stop and the next") {
    Game g;
    MemoryMarks marks;
    marks.reset(*g.m);
    CHECK(marks.count() == 0);

    g.m->stepInstruction();  // LD
    g.m->stepInstruction();  // ST speed = 1
    marks.stopped(*g.m);
    CHECK(marks.changed(g.at("speed")));
    CHECK(marks.count() == 1);
    CHECK_FALSE(marks.changed(g.at("hist")));

    // The next stop shows only what happened since the previous one.
    for (int i = 0; i < 2; ++i) g.m->stepInstruction();  // LD, ST hist+2
    marks.stopped(*g.m);
    CHECK(marks.changed(g.at("hist") + 2));
    CHECK_FALSE(marks.changed(g.at("speed")));
    CHECK(marks.count() == 1);

    // Running clears them; a write that leaves the value alone, or only a stop, marks nothing.
    marks.resumed();
    CHECK(marks.count() == 0);
    CHECK_FALSE(marks.changed(g.at("hist") + 2));
    marks.stopped(*g.m);
    CHECK(marks.count() == 0);
}

TEST_CASE("a byte written and written back between stops is not marked") {
    Game g;
    MemoryMarks marks;
    marks.reset(*g.m);
    g.m->write(0xA010, 5);
    g.m->write(0xA010, 0);
    marks.stopped(*g.m);
    CHECK_FALSE(marks.changed(0xA010));
}

TEST_CASE("only RAM and video memory are marked") {
    Game g;
    MemoryMarks marks;
    marks.reset(*g.m);
    g.m->write(0xE400, 0x70);  // a sprite
    g.m->write(0x0004, 0x70);  // ROM: ignored
    marks.stopped(*g.m);
    CHECK(marks.changed(0xE400));
    CHECK_FALSE(marks.changed(0x0004));
    CHECK_FALSE(marks.changed(0xFF00));
    CHECK(marks.count() == 1);
}
