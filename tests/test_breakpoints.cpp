// Breakpoints: the machine stopping at an address, and the CPU window's list of them.
#include "breakpoints.h"
#include <cstdio>

#include "helpers.h"
#include "symbol_table.h"

namespace {

const char* kLoop =
    "        .org 0\n"
    "        .dw main\n"
    "        .dw vblank\n"
    "main:   LD r0, #0\n"
    "@again: INC r0\n"
    "        ST [counter], r0\n"
    "        BRA @again\n"
    "vblank: INC r1\n"
    "        RETI\n"
    "        .ram\n"
    "counter: .ds 1\n";

struct Program {
    cobble::AsmResult r;
    SymbolTable symbols;
    std::unique_ptr<cobble::Machine> m;

    explicit Program(const std::string& src) {
        r = cobble::assembleSource(src);
        INFO(test::joinErrors(r));
        REQUIRE(r.ok);
        symbols = SymbolTable(r.symbols, r.labels);
        m = test::machineFromRom(r.rom);
    }
    uint16_t at(const char* name) const { return uint16_t(r.symbols.at(name)); }
};

}  // namespace

TEST_CASE("the machine stops before executing an instruction at a breakpoint") {
    Program p(kLoop);
    cobble::Machine& m = *p.m;
    m.setBreakpoints({p.at("main@again")});

    CHECK_FALSE(m.runFrame());
    CHECK(m.cpu.pc == p.at("main@again"));
    CHECK(m.cpu.r[0] == 0);  // the INC has not run
    CHECK(m.framesCompleted() == 0);

    // Resuming from the breakpoint runs its instruction and stops when the loop comes round again.
    m.stepOverBreakpoint();
    CHECK_FALSE(m.runFrame());
    CHECK(m.cpu.pc == p.at("main@again"));
    CHECK(m.cpu.r[0] == 1);
}

TEST_CASE("without stepping over it, a breakpoint stops again at once") {
    Program p(kLoop);
    p.m->setBreakpoints({p.at("main@again")});
    CHECK_FALSE(p.m->runFrame());
    const uint64_t cycles = p.m->totalCycles();
    CHECK_FALSE(p.m->runFrame());
    CHECK(p.m->totalCycles() == cycles);
}

TEST_CASE("a single step moves off a breakpoint, and the next run stops on the next visit") {
    Program p(kLoop);
    p.m->setBreakpoints({p.at("main@again")});
    REQUIRE_FALSE(p.m->runFrame());
    p.m->stepInstruction();  // INC r0
    CHECK(p.m->cpu.r[0] == 1);
    CHECK_FALSE(p.m->runFrame());  // BRA, back to @again
    CHECK(p.m->cpu.pc == p.at("main@again"));
    CHECK(p.m->cpu.r[0] == 1);
}

TEST_CASE("frames complete as usual when no breakpoint is reached") {
    Program p(kLoop);
    p.m->setBreakpoints({uint16_t(p.at("vblank") + 100)});
    CHECK(p.m->runFrame());
    CHECK(p.m->runFrame());
    CHECK(p.m->framesCompleted() == 2);
    p.m->setBreakpoints({});
    CHECK(p.m->runFrame());
}

TEST_CASE("a breakpoint in the vblank handler stops at its first instruction") {
    Program p(R"(
        .org 0
        .dw main
        .dw vblank
main:   EI
@wait:  HALT
        BRA @wait
vblank: INC r1
        RETI
)");
    cobble::Machine& m = *p.m;
    m.setBreakpoints({p.at("vblank")});
    REQUIRE(m.runFrame());  // the first frame ends in HALT, the interrupt is still pending
    CHECK_FALSE(m.runFrame());
    CHECK(m.cpu.pc == p.at("vblank"));
    CHECK(m.cpu.r[1] == 0);
    m.stepOverBreakpoint();
    CHECK(m.runFrame());
    CHECK(m.cpu.r[1] == 1);
}

TEST_CASE("a breakpoint where the CPU is halted does not stop it") {
    Program p(R"(
        .org 0
        .dw main
        .dw 0
main:   HALT
        BRA main
)");
    p.m->setBreakpoints({p.at("main")});
    p.m->stepOverBreakpoint();
    CHECK(p.m->runFrame());  // HALT sits at the breakpoint; the frame still completes
}

TEST_CASE("breakpoints survive a reset, and a reset starts without a step-over pending") {
    Program p(kLoop);
    p.m->setBreakpoints({p.at("main")});
    p.m->stepOverBreakpoint();
    p.m->reset();
    CHECK(p.m->breakpoints().size() == 1);
    CHECK_FALSE(p.m->runFrame());
    CHECK(p.m->cpu.pc == p.at("main"));
}

TEST_CASE("symbols know labels by name") {
    Program p(kLoop);
    CHECK(p.symbols.addressOf("main") == p.at("main"));
    CHECK(p.symbols.addressOf("main@again") == p.at("main@again"));
    CHECK(p.symbols.addressOf("vblank") == p.at("vblank"));
    CHECK_FALSE(p.symbols.addressOf("nothing").has_value());
    CHECK_FALSE(p.symbols.addressOf("again").has_value());
}

TEST_CASE("breakpoints are added by name or by address") {
    Program p(kLoop);
    Breakpoints bps;
    std::string error;

    CHECK(bps.add("  vblank ", &p.symbols, error));
    REQUIRE(bps.all().size() == 1);
    CHECK(bps.all()[0].name == "vblank");
    CHECK(bps.all()[0].addr == p.at("vblank"));

    CHECK(bps.add("main@again", &p.symbols, error));
    CHECK(bps.add("$0123", &p.symbols, error));
    CHECK(bps.add("0xA5", nullptr, error));
    REQUIRE(bps.all().size() == 4);
    CHECK(bps.all()[2].name.empty());
    CHECK(bps.all()[2].addr == 0x123);
    CHECK(bps.all()[3].addr == 0xA5);
    char text[32];
    std::snprintf(text, sizeof text, "vblank ($%04X)", p.at("vblank"));
    CHECK(Breakpoints::describe(bps.all()[0]) == text);
    CHECK(Breakpoints::describe(bps.all()[2]) == "$0123");

    const std::vector<uint16_t> active = bps.activeAddresses();
    CHECK(active == std::vector<uint16_t>{p.at("vblank"), p.at("main@again"), 0x123, 0xA5});
}

TEST_CASE("typing something that is not an address or a label is refused with a reason") {
    Program p(kLoop);
    Breakpoints bps;
    std::string error;
    CHECK_FALSE(bps.add("spawn_apple", &p.symbols, error));
    CHECK(error.find("spawn_apple") != std::string::npos);
    CHECK_FALSE(bps.add("", &p.symbols, error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(bps.add("$12345", &p.symbols, error));
    CHECK(error.find("16-bit") != std::string::npos);
    CHECK_FALSE(bps.add("$", &p.symbols, error));
    CHECK_FALSE(bps.add("0x", &p.symbols, error));
    CHECK_FALSE(bps.add("$12G", &p.symbols, error));
    CHECK_FALSE(bps.add("main", nullptr, error));  // a game without names
    CHECK(error.find(".asm") != std::string::npos);
    CHECK(bps.empty());
}

TEST_CASE("adding a breakpoint twice keeps one, switched on") {
    Program p(kLoop);
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("vblank", &p.symbols, error));
    bps.setEnabled(0, false);
    REQUIRE(bps.add("vblank", &p.symbols, error));
    REQUIRE(bps.add("$0040", nullptr, error));
    REQUIRE(bps.add("0x40", nullptr, error));
    CHECK(bps.all().size() == 2);
    CHECK(bps.all()[0].enabled);
}

TEST_CASE("switched-off breakpoints do not stop the machine; removed ones are gone") {
    Program p(kLoop);
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("main@again", &p.symbols, error));
    REQUIRE(bps.add("vblank", &p.symbols, error));
    bps.setEnabled(0, false);
    CHECK(bps.activeAddresses() == std::vector<uint16_t>{p.at("vblank")});
    CHECK(bps.activeAt(p.at("main@again")) == nullptr);
    CHECK(bps.anyAt(p.at("main@again")) != nullptr);
    bps.remove(0);
    REQUIRE(bps.all().size() == 1);
    CHECK(bps.all()[0].name == "vblank");
    bps.remove(7);  // out of range: ignored
    CHECK(bps.all().size() == 1);
    bps.clear();
    CHECK(bps.empty());
}

TEST_CASE("clicking a listing line adds a breakpoint, clicking it again removes it") {
    Program p(kLoop);
    Breakpoints bps;
    const uint16_t inc = p.at("main@again") + 0;

    bps.toggleAt(inc, &p.symbols);
    REQUIRE(bps.all().size() == 1);
    CHECK(bps.all()[0].name == "main@again");  // there is a label here, so it follows the label

    bps.toggleAt(uint16_t(inc + 1), &p.symbols);
    REQUIRE(bps.all().size() == 2);
    CHECK(bps.all()[1].name.empty());
    CHECK(bps.all()[1].addr == inc + 1);

    bps.setEnabled(1, false);
    bps.toggleAt(uint16_t(inc + 1), &p.symbols);  // a switched-off one is removed as well
    REQUIRE(bps.all().size() == 1);
    bps.toggleAt(inc, &p.symbols);
    CHECK(bps.empty());

    bps.toggleAt(inc, nullptr);  // no names for this game
    CHECK(bps.all()[0].name.empty());
}

TEST_CASE("a breakpoint set by name stays on its label when the code moves") {
    Program before(kLoop);
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("main@again", &before.symbols, error));
    REQUIRE(bps.add("vblank", &before.symbols, error));
    bps.toggleAt(before.at("main@again") + 1, &before.symbols);  // by address
    bps.setEnabled(1, false);
    const uint16_t oldAddr = before.at("main@again");

    // The source gains three instructions at the top of main.
    std::string edited = kLoop;
    edited.replace(edited.find("main:   LD r0, #0\n"), 17, "main:   NOP\n        NOP\n        NOP\n        LD r0, #0\n");
    Program after(edited);
    REQUIRE(after.at("main@again") == oldAddr + 3);

    bps.resolve(&after.symbols);
    CHECK(bps.all()[0].addr == oldAddr + 3);
    CHECK(bps.all()[0].resolved);
    CHECK(bps.all()[1].addr == after.at("vblank"));
    CHECK_FALSE(bps.all()[1].enabled);  // still switched off
    CHECK(bps.all()[2].addr == oldAddr + 1);  // the address one did not move

    // And the machine stops on the new line.
    after.m->setBreakpoints({bps.all()[0].addr});
    CHECK_FALSE(after.m->runFrame());
    CHECK(after.m->cpu.pc == oldAddr + 3);
    CHECK(after.m->cpu.r[0] == 0);
}

TEST_CASE("a name the new build no longer has is kept, off, until it comes back") {
    Program before(kLoop);
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("vblank", &before.symbols, error));
    REQUIRE(bps.add("$0004", nullptr, error));

    std::string renamedSource = kLoop;
    while (renamedSource.find("vblank") != std::string::npos) renamedSource.replace(renamedSource.find("vblank"), 6, "tick");
    Program renamed(renamedSource);
    bps.resolve(&renamed.symbols);
    CHECK_FALSE(bps.all()[0].resolved);
    CHECK(bps.all().size() == 2);
    CHECK(bps.activeAddresses() == std::vector<uint16_t>{0x0004});
    CHECK(bps.activeAt(bps.all()[0].addr) == nullptr);
    CHECK(bps.anyAt(bps.all()[0].addr) == nullptr);

    bps.resolve(&before.symbols);
    CHECK(bps.all()[0].resolved);
    CHECK(bps.activeAddresses() == std::vector<uint16_t>{before.at("vblank"), 0x0004});

    bps.resolve(nullptr);  // a build without names
    CHECK_FALSE(bps.all()[0].resolved);
    CHECK(bps.all()[1].resolved);
}

// ---------------------------------------------------------------------------------------------
// Stopping on writes

namespace {

const char* kSpeed =
    "        .org 0\n"
    "        .dw main\n"
    "        .dw 0\n"
    "main:   LD r0, #1\n"
    "        ST [speed], r0\n"       // 1: sets it, from 0
    "        ST [speed], r0\n"       // 2: the same value again
    "        LD r0, #9\n"
    "stray:  ST [speed], r0\n"       // 3: the bug
    "        ST [other], r0\n"
    "        HALT\n"
    "        .ram\n"
    "other: .ds 1\n"
    "speed: .ds 1\n";

}  // namespace

TEST_CASE("the machine stops after a write that changes a watched address") {
    Program p(kSpeed);
    cobble::Machine& m = *p.m;
    m.setWatchpoints({p.at("speed")});

    REQUIRE_FALSE(m.runFrame());
    REQUIRE(m.watchHit().has_value());
    CHECK(m.watchHit()->addr == p.at("speed"));
    CHECK(m.watchHit()->oldValue == 0);
    CHECK(m.watchHit()->newValue == 1);
    CHECK(m.watchHit()->pc == p.at("main") + 2);  // the first ST
    CHECK(m.cpu.pc == p.at("main") + 2 + 3);      // already past it
    CHECK(m.peek(p.at("speed")) == 1);

    // Writing the same value again is not a change; the next stop is the stray write.
    REQUIRE_FALSE(m.runFrame());
    CHECK(m.watchHit()->pc == p.at("stray"));
    CHECK(m.watchHit()->oldValue == 1);
    CHECK(m.watchHit()->newValue == 9);

    m.setWatchpoints({});
    CHECK(m.runFrame());
    CHECK_FALSE(m.watchHit().has_value());
}

TEST_CASE("only watched addresses stop the machine") {
    Program p(kSpeed);
    p.m->setWatchpoints({p.at("other")});
    REQUIRE_FALSE(p.m->runFrame());
    CHECK(p.m->watchHit()->addr == p.at("other"));
    CHECK(p.m->watchHit()->newValue == 9);
}

TEST_CASE("a single step reports a watched write too, and the next step forgets it") {
    Program p(kSpeed);
    p.m->setWatchpoints({p.at("speed")});
    p.m->stepInstruction();  // LD
    CHECK_FALSE(p.m->watchHit().has_value());
    p.m->stepInstruction();  // ST
    REQUIRE(p.m->watchHit().has_value());
    CHECK(p.m->watchHit()->newValue == 1);
    p.m->stepInstruction();
    CHECK_FALSE(p.m->watchHit().has_value());
}

TEST_CASE("a DMA transfer started by an instruction is a write too") {
    Program p(kLoop);
    // Set up a fill of $A010..$A013 by hand, and watch the third byte.
    cobble::Machine& m = *p.m;
    m.write(0xFF12, 0x10);
    m.write(0xFF13, 0xA0);
    m.write(0xFF10, 0x55);
    m.write(0xFF14, 4);
    m.write(0xFF15, 0);
    m.setWatchpoints({0xA012});
    m.write(0xFF16, 2);  // outside an instruction: the hit is still recorded
    REQUIRE(m.watchHit().has_value());
    CHECK(m.watchHit()->addr == 0xA012);
    CHECK(m.watchHit()->newValue == 0x55);
}

TEST_CASE("writes to ROM never count, and a reset forgets the last hit") {
    Program p(kSpeed);
    p.m->setWatchpoints({0x0004, p.at("speed")});
    p.m->write(0x0004, 0x77);  // ROM: ignored
    CHECK_FALSE(p.m->watchHit().has_value());
    REQUIRE_FALSE(p.m->runFrame());
    REQUIRE(p.m->watchHit().has_value());
    p.m->reset();
    CHECK_FALSE(p.m->watchHit().has_value());
    CHECK(p.m->watchpoints().size() == 2);
}

TEST_CASE("a name in RAM or I/O is a write watch, a name in the cartridge is a stop at the instruction") {
    Program p(std::string(kSpeed) + "VCTRL = $FF05\n");
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("speed", &p.symbols, error));
    REQUIRE(bps.add("stray", &p.symbols, error));
    REQUIRE(bps.add("VCTRL", &p.symbols, error));
    REQUIRE(bps.add("$A100", &p.symbols, error));
    REQUIRE(bps.add("$0010", &p.symbols, error));
    REQUIRE(bps.all().size() == 5);
    CHECK(bps.all()[0].watch);
    CHECK(bps.all()[0].addr == p.at("speed"));
    CHECK_FALSE(bps.all()[1].watch);
    CHECK(bps.all()[2].watch);
    CHECK(bps.all()[2].addr == 0xFF05);
    CHECK(bps.all()[3].watch);
    CHECK_FALSE(bps.all()[4].watch);

    CHECK(bps.activeAddresses() == std::vector<uint16_t>{p.at("stray"), 0x0010});
    CHECK(bps.activeWatchAddresses() == std::vector<uint16_t>{p.at("speed"), 0xFF05, 0xA100});
    CHECK(Breakpoints::describe(bps.all()[3]) == "write $A100");
    CHECK(Breakpoints::place(bps.all()[3]) == "$A100");

    bps.setEnabled(0, false);
    CHECK(bps.activeWatchAddresses() == std::vector<uint16_t>{0xFF05, 0xA100});
    CHECK(bps.activeWatchAt(p.at("speed")) == nullptr);
    CHECK(bps.activeWatchAt(0xA100) != nullptr);

    // Typing the same thing again switches it on and adds nothing.
    REQUIRE(bps.add("speed", &p.symbols, error));
    REQUIRE(bps.add("0xa100", &p.symbols, error));
    CHECK(bps.all().size() == 5);
    CHECK(bps.all()[0].enabled);
}

TEST_CASE("clicking the listing does not touch write watches") {
    Program p(kSpeed);
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("$A000", nullptr, error));
    bps.toggleAt(0xA000, nullptr);
    CHECK(bps.all().size() == 2);
    CHECK(bps.anyAt(0xA000) != nullptr);
    CHECK(bps.anyAt(0xA000)->watch == false);
}

TEST_CASE("a write watch set by name follows the variable when it moves") {
    Program before(kSpeed);
    Breakpoints bps;
    std::string error;
    REQUIRE(bps.add("speed", &before.symbols, error));
    CHECK_FALSE(bps.add("VCTRL", nullptr, error));

    std::string edited = kSpeed;
    edited.replace(edited.find("other: .ds 1"), 12, "other: .ds 4");
    Program after(edited);
    REQUIRE(after.at("speed") == before.at("speed") + 3);
    bps.resolve(&after.symbols);
    CHECK(bps.all()[0].addr == after.at("speed"));
    CHECK(bps.activeWatchAddresses() == std::vector<uint16_t>{after.at("speed")});

    after.m->setWatchpoints(bps.activeWatchAddresses());
    REQUIRE_FALSE(after.m->runFrame());
    CHECK(after.m->watchHit()->addr == after.at("speed"));
}
