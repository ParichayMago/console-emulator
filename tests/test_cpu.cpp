// CPU behaviour against docs/cobble.md section 1. Most tests use raw opcode bytes from the spec's
// opcode table so that they check the CPU independently of the assembler.
#include <functional>

#include "helpers.h"
#include "isa.h"

using cobble::Cpu;
using test::machineFromRom;

namespace {

// ROM with the reset vector pointing at $0010, code placed there, then HALT.
std::vector<uint8_t> romWithCode(const std::vector<uint8_t>& code) {
    std::vector<uint8_t> rom(0x10, 0x00);
    rom[0] = 0x10;
    rom[1] = 0x00;
    rom.insert(rom.end(), code.begin(), code.end());
    rom.push_back(0x01);  // HALT
    return rom;
}

std::unique_ptr<cobble::Machine> run(const std::vector<uint8_t>& code) {
    auto m = machineFromRom(romWithCode(code));
    test::runUntilHalt(*m);
    REQUIRE_FALSE(m->cpu.faulted);
    return m;
}

// Cycles taken by the first instruction of `code`.
int cyclesOf(const std::vector<uint8_t>& code) {
    auto m = machineFromRom(romWithCode(code));
    return m->cpu.step(*m);
}

}  // namespace

TEST_CASE("reset loads PC from the reset vector and sets SP and F") {
    auto m = machineFromRom({0x34, 0x12, 0, 0});
    CHECK(m->cpu.pc == 0x1234);
    CHECK(m->cpu.sp == 0xC000);
    CHECK(m->cpu.f == 0);
    for (int i = 0; i < 8; ++i) CHECK(m->cpu.r[size_t(i)] == 0);
}

TEST_CASE("loads, stores and moves") {
    // LD r3,#$5A; MOV r6,r3; ST [$A010],r6; LD r1,[$A010]; LDW w2,#$BEEF
    auto m = run({0x43, 0x5A, 0x30, 0x63, 0x66, 0x10, 0xA0, 0x59, 0x10, 0xA0, 0x4A, 0xEF, 0xBE});
    CHECK(m->cpu.r[3] == 0x5A);
    CHECK(m->cpu.r[6] == 0x5A);
    CHECK(m->peek(0xA010) == 0x5A);
    CHECK(m->cpu.r[1] == 0x5A);
    CHECK(m->cpu.r[4] == 0xEF);  // w2 = r5:r4
    CHECK(m->cpu.r[5] == 0xBE);
    CHECK(m->cpu.pairValue(2) == 0xBEEF);
    CHECK(m->cpu.f == 0);  // data movement never touches flags
}

TEST_CASE("ADD and ADC flags") {
    SUBCASE("signed overflow") {
        auto m = run({0x40, 0x7F, 0x41, 0x01, 0x20, 0x01});  // r0=$7F + r1=1
        CHECK(m->cpu.r[0] == 0x80);
        CHECK(m->cpu.flag(Cpu::V));
        CHECK(m->cpu.flag(Cpu::N));
        CHECK_FALSE(m->cpu.flag(Cpu::C));
        CHECK_FALSE(m->cpu.flag(Cpu::Z));
    }
    SUBCASE("carry and zero") {
        auto m = run({0x40, 0xFF, 0x28, 0x00, 0x01});  // ADD r0,#1
        CHECK(m->cpu.r[0] == 0x00);
        CHECK(m->cpu.flag(Cpu::C));
        CHECK(m->cpu.flag(Cpu::Z));
        CHECK_FALSE(m->cpu.flag(Cpu::V));
    }
    SUBCASE("16-bit addition with ADC") {
        // $12FF + $0101: r0/r1 = low/high of a, r2/r3 of b
        auto m = run({0x40, 0xFF, 0x41, 0x12, 0x42, 0x01, 0x43, 0x01, 0x20, 0x02, 0x21, 0x13});
        CHECK(m->cpu.r[0] == 0x00);
        CHECK(m->cpu.r[1] == 0x14);
        CHECK_FALSE(m->cpu.flag(Cpu::C));
    }
}

TEST_CASE("SUB, SBC, CMP and NEG flags") {
    SUBCASE("borrow") {
        auto m = run({0x40, 0x01, 0x2A, 0x00, 0x02});  // SUB r0,#2
        CHECK(m->cpu.r[0] == 0xFF);
        CHECK(m->cpu.flag(Cpu::C));
        CHECK(m->cpu.flag(Cpu::N));
        CHECK_FALSE(m->cpu.flag(Cpu::V));
    }
    SUBCASE("signed overflow") {
        auto m = run({0x40, 0x80, 0x2A, 0x00, 0x01});  // -128 - 1
        CHECK(m->cpu.r[0] == 0x7F);
        CHECK(m->cpu.flag(Cpu::V));
        CHECK_FALSE(m->cpu.flag(Cpu::C));
    }
    SUBCASE("SBC uses the borrow") {
        // $1000 - $0001 as two bytes
        auto m = run({0x40, 0x00, 0x41, 0x10, 0x2A, 0x00, 0x01, 0x2B, 0x10, 0x00});
        CHECK(m->cpu.r[0] == 0xFF);
        CHECK(m->cpu.r[1] == 0x0F);
        CHECK_FALSE(m->cpu.flag(Cpu::C));
    }
    SUBCASE("CMP leaves the register alone") {
        auto m = run({0x40, 0x05, 0x2F, 0x00, 0x05});
        CHECK(m->cpu.r[0] == 0x05);
        CHECK(m->cpu.flag(Cpu::Z));
        CHECK_FALSE(m->cpu.flag(Cpu::C));
    }
    SUBCASE("NEG") {
        auto m = run({0x42, 0x01, 0xBA});  // NEG r2
        CHECK(m->cpu.r[2] == 0xFF);
        CHECK(m->cpu.flag(Cpu::C));
        CHECK(m->cpu.flag(Cpu::N));
    }
}

TEST_CASE("logic operations keep C and V") {
    // SEC; set V via $7F+1 in r7; then AND/OR/XOR on r0
    auto m = run({0x47, 0x7F, 0x6F, 0x06, 0x40, 0xF0, 0x2C, 0x00, 0x3C, 0x2D, 0x00, 0x01, 0x2E, 0x00, 0x31});
    CHECK(m->cpu.r[0] == 0x00);  // ($F0 & $3C) | 1 ^ $31 = $30 | 1 = $31, ^ $31 = 0
    CHECK(m->cpu.flag(Cpu::Z));
    CHECK(m->cpu.flag(Cpu::C));
    CHECK(m->cpu.flag(Cpu::V));
}

TEST_CASE("TST sets the flags of AND and leaves the register alone") {
    const std::vector<std::vector<uint8_t>> preludes = {
        {0x06},                    // SEC
        {0x07},                    // CLC
        {0x47, 0x7F, 0x6F},        // LD r7,#$7F; INC r7: V = 1
        {0x06, 0x47, 0x7F, 0x6F},  // both
    };
    const uint8_t values[] = {0x00, 0x01, 0x04, 0x7F, 0x80, 0xAA, 0xF0, 0xFF};
    for (const auto& prelude : preludes) {
        for (uint8_t a : values) {
            for (uint8_t b : values) {
                INFO("a=" << int(a) << " b=" << int(b));
                auto withOps = [&](std::vector<uint8_t> ops) {
                    std::vector<uint8_t> code = prelude;
                    code.insert(code.end(), {0x40, a, 0x41, b});
                    code.insert(code.end(), ops.begin(), ops.end());
                    return run(code);
                };
                const auto viaAnd = withOps({0x24, 0x01});     // AND r0, r1
                const auto viaAndImm = withOps({0x2C, 0x00, b});  // AND r0, #b
                const auto reg = withOps({0xC8, 0x01});        // TST r0, r1
                const auto imm = withOps({0xC9, 0x00, b});     // TST r0, #b
                CHECK(reg->cpu.f == viaAnd->cpu.f);
                CHECK(imm->cpu.f == viaAndImm->cpu.f);
                CHECK(reg->cpu.r[0] == a);
                CHECK(reg->cpu.r[1] == b);
                CHECK(imm->cpu.r[0] == a);
                CHECK(viaAnd->cpu.r[0] == (a & b));
            }
        }
    }
}

TEST_CASE("TST then a branch tests a bit without destroying the register") {
    // LD r0,#5; TST r0,#4; BZ +2; LD r1,#1; TST r0,#2; BZ +2; LD r2,#1
    auto m = run({0x40, 0x05, 0xC9, 0x00, 0x04, 0x11, 0x02, 0x41, 0x01,
                  0xC9, 0x00, 0x02, 0x11, 0x02, 0x42, 0x01});
    CHECK(m->cpu.r[0] == 0x05);
    CHECK(m->cpu.r[1] == 1);  // bit 2 is set: BZ not taken
    CHECK(m->cpu.r[2] == 0);  // bit 1 is clear: BZ taken, skipping the load
}

TEST_CASE("INC and DEC set V at the signed boundary and keep C") {
    auto m = run({0x06, 0x40, 0x7F, 0x68});  // SEC; LD r0,#$7F; INC r0
    CHECK(m->cpu.r[0] == 0x80);
    CHECK(m->cpu.flag(Cpu::V));
    CHECK(m->cpu.flag(Cpu::C));
    auto m2 = run({0x41, 0x80, 0x71});  // DEC r1
    CHECK(m2->cpu.r[1] == 0x7F);
    CHECK(m2->cpu.flag(Cpu::V));
    auto m3 = run({0x41, 0x01, 0x71});
    CHECK(m3->cpu.flag(Cpu::Z));
    CHECK_FALSE(m3->cpu.flag(Cpu::V));
}

TEST_CASE("shifts, rotates, NOT and SWAP") {
    SUBCASE("SHL") {
        auto m = run({0x40, 0x81, 0x88});
        CHECK(m->cpu.r[0] == 0x02);
        CHECK(m->cpu.flag(Cpu::C));
    }
    SUBCASE("SHR") {
        auto m = run({0x40, 0x81, 0x90});
        CHECK(m->cpu.r[0] == 0x40);
        CHECK(m->cpu.flag(Cpu::C));
    }
    SUBCASE("ASR keeps the sign") {
        auto m = run({0x40, 0x82, 0x98});
        CHECK(m->cpu.r[0] == 0xC1);
        CHECK_FALSE(m->cpu.flag(Cpu::C));
        CHECK(m->cpu.flag(Cpu::N));
    }
    SUBCASE("ROL through carry") {
        auto m = run({0x06, 0x40, 0x80, 0xA0});  // SEC; ROL $80
        CHECK(m->cpu.r[0] == 0x01);
        CHECK(m->cpu.flag(Cpu::C));
    }
    SUBCASE("ROR through carry") {
        auto m = run({0x06, 0x40, 0x02, 0xA8});  // SEC; ROR 2
        CHECK(m->cpu.r[0] == 0x81);
        CHECK_FALSE(m->cpu.flag(Cpu::C));
    }
    SUBCASE("NOT and SWAP") {
        auto m = run({0x43, 0x0F, 0xB3, 0x44, 0x12, 0xC4});
        CHECK(m->cpu.r[3] == 0xF0);
        CHECK(m->cpu.r[4] == 0x21);
    }
}

TEST_CASE("every branch condition agrees with the comparison it stands for") {
    struct Cond {
        uint8_t opcode;
        const char* name;
        std::function<bool(uint8_t, uint8_t)> after;  // meaning after CMP a, b (nullptr: flag tests)
    };
    const std::vector<Cond> conds = {
        {0x11, "BZ", [](uint8_t a, uint8_t b) { return a == b; }},
        {0x12, "BNZ", [](uint8_t a, uint8_t b) { return a != b; }},
        {0x13, "BC", [](uint8_t a, uint8_t b) { return a < b; }},
        {0x14, "BNC", [](uint8_t a, uint8_t b) { return a >= b; }},
        {0x15, "BN", [](uint8_t a, uint8_t b) { return (uint8_t(a - b) & 0x80) != 0; }},
        {0x16, "BNN", [](uint8_t a, uint8_t b) { return (uint8_t(a - b) & 0x80) == 0; }},
        {0x17, "BV", [](uint8_t a, uint8_t b) { int d = int8_t(a) - int8_t(b); return d < -128 || d > 127; }},
        {0x18, "BNV", [](uint8_t a, uint8_t b) { int d = int8_t(a) - int8_t(b); return d >= -128 && d <= 127; }},
        {0x19, "BLT", [](uint8_t a, uint8_t b) { return int8_t(a) < int8_t(b); }},
        {0x1A, "BGE", [](uint8_t a, uint8_t b) { return int8_t(a) >= int8_t(b); }},
        {0x1B, "BGT", [](uint8_t a, uint8_t b) { return int8_t(a) > int8_t(b); }},
        {0x1C, "BLE", [](uint8_t a, uint8_t b) { return int8_t(a) <= int8_t(b); }},
        {0x1D, "BHI", [](uint8_t a, uint8_t b) { return a > b; }},
        {0x1E, "BLS", [](uint8_t a, uint8_t b) { return a <= b; }},
        {0x10, "BRA", [](uint8_t, uint8_t) { return true; }},
    };
    const uint8_t values[] = {0x00, 0x01, 0x02, 0x7E, 0x7F, 0x80, 0x81, 0xC0, 0xFE, 0xFF};
    for (const Cond& c : conds) {
        for (uint8_t a : values) {
            for (uint8_t b : values) {
                // LD r0,#a; LD r1,#b; CMP r0,r1; Bcc +2; LD r2,#0 (skipped when taken)... then HALT
                // Taken: r2 stays 1 from the initial load.
                auto m = run({0x42, 0x01, 0x40, a, 0x41, b, 0x27, 0x01, c.opcode, 0x02, 0x42, 0x00});
                INFO(c.name << " a=" << int(a) << " b=" << int(b));
                CHECK((m->cpu.r[2] == 1) == c.after(a, b));
            }
        }
    }
}

TEST_CASE("branch offsets are relative to the next instruction") {
    // $10: BRA -2 jumps to itself; check PC after one step
    auto m = machineFromRom(romWithCode({0x10, 0xFE}));
    m->cpu.step(*m);
    CHECK(m->cpu.pc == 0x0010);
}

TEST_CASE("pair instructions") {
    SUBCASE("INCW and DECW wrap and set Z") {
        auto m = run({0x49, 0xFF, 0xFF, 0x4D});  // LDW w1,#$FFFF; INCW w1
        CHECK(m->cpu.pairValue(1) == 0);
        CHECK(m->cpu.flag(Cpu::Z));
        auto m2 = run({0x52});  // DECW w2 from 0
        CHECK(m2->cpu.pairValue(2) == 0xFFFF);
        CHECK_FALSE(m2->cpu.flag(Cpu::Z));
    }
    SUBCASE("ADDW with a register and an immediate") {
        // LDW w0,#$10F0; LD r7,#$20; ADDW w0,r7; ADDW w3,#$FFFF (w3 = r7:r6 = $2000 -> carry)
        auto m = run({0x48, 0xF0, 0x10, 0x47, 0x20, 0x33, 0x70, 0x34, 0x03, 0xFF, 0xFF});
        CHECK(m->cpu.pairValue(0) == 0x1110);
        CHECK(m->cpu.pairValue(3) == 0x1FFF);
        CHECK(m->cpu.flag(Cpu::C));
    }
    SUBCASE("MOVW and the stack pointer") {
        // LDW w1,#$B000; MOVW w2,w1; MOVW SP,w2; MOVW w3,SP; LDW SP,#$BF00
        auto m = run({0x49, 0x00, 0xB0, 0x35, 0x21, 0x36, 0x02, 0x37, 0x03, 0x38, 0x00, 0xBF});
        CHECK(m->cpu.pairValue(2) == 0xB000);
        CHECK(m->cpu.pairValue(3) == 0xB000);
        CHECK(m->cpu.sp == 0xBF00);
    }
}

TEST_CASE("pointer addressing modes") {
    // w1 = $A100, r0 = $11, r6 = $22 (r2/r3 are w1 itself, so they cannot hold data here)
    auto m = run({0x49, 0x00, 0xA1, 0x40, 0x11, 0x46, 0x22,
                  0x32, 0x05,                 // ST [w1+], r0 -> $A100, w1=$A101
                  0x32, 0x65,                 // ST [w1+], r6 -> $A101, w1=$A102
                  0x32, 0x09,                 // ST [w1-], r0 -> $A102, w1=$A101
                  0x32, 0x6D, 0x04,           // ST [w1+4], r6 -> $A105
                  0x31, 0x41,                 // LD r4, [w1] -> [$A101] = $22
                  0x31, 0x5D, 0x04});         // LD r5, [w1+4] -> $22
    CHECK(m->peek(0xA100) == 0x11);
    CHECK(m->peek(0xA101) == 0x22);
    CHECK(m->peek(0xA102) == 0x11);
    CHECK(m->peek(0xA105) == 0x22);
    CHECK(m->cpu.pairValue(1) == 0xA101);
    CHECK(m->cpu.r[4] == 0x22);
    CHECK(m->cpu.r[5] == 0x22);
}

TEST_CASE("post-increment into a half of the pointer pair: the pointer update wins") {
    // Data byte $77 at $A000. LDW w0,#$A000; LD r0,[w0+]
    auto m = machineFromRom(romWithCode({0x48, 0x00, 0xA0, 0x31, 0x04}));
    m->write(0xA000, 0x77);
    test::runUntilHalt(*m);
    CHECK(m->cpu.pairValue(0) == 0xA001);
}

TEST_CASE("stack, CALL and RET") {
    // $10: LD r0,#1; PUSH r0; POP r3; CALL $0020; HALT ... $20: LD r5,#9; RET
    std::vector<uint8_t> rom = romWithCode({0x40, 0x01, 0x78, 0x83, 0x09, 0x20, 0x00});
    rom.resize(0x20, 0x00);
    rom.insert(rom.end(), {0x45, 0x09, 0x02});
    auto m = machineFromRom(rom);
    for (int i = 0; i < 4; ++i) m->cpu.step(*m);  // up to and including CALL
    CHECK(m->cpu.pc == 0x0020);
    CHECK(m->cpu.sp == 0xBFFE);
    CHECK(m->peek(0xBFFE) == 0x17);  // return address $0017, little-endian
    CHECK(m->peek(0xBFFF) == 0x00);
    test::runUntilHalt(*m);
    CHECK(m->cpu.r[3] == 1);
    CHECK(m->cpu.r[5] == 9);
    CHECK(m->cpu.sp == 0xC000);
    CHECK(m->cpu.pc == 0x0018);  // after the HALT at $0017
}

TEST_CASE("JMP and CALL through a pair") {
    std::vector<uint8_t> rom = romWithCode({0x4A, 0x30, 0x00, 0x0B, 0x02});  // LDW w2,#$30; CALL w2
    rom.resize(0x30, 0x00);
    rom.insert(rom.end(), {0x47, 0x42, 0x02});  // LD r7,#$42; RET
    auto m = machineFromRom(rom);
    test::runUntilHalt(*m);
    CHECK(m->cpu.r[7] == 0x42);
    CHECK(m->cpu.pc == 0x0016);
}

TEST_CASE("PUSHF and POPF") {
    // LD r0,#$FF; PUSH r0; POPF -> only defined flag bits
    auto m = run({0x40, 0xFF, 0x78, 0x0D});
    CHECK(m->cpu.f == Cpu::kFlagMask);
    auto m2 = run({0x06, 0x0C, 0x84});  // SEC; PUSHF; POP r4
    CHECK(m2->cpu.r[4] == Cpu::C);
}

TEST_CASE("cycle counts follow the bus-access rule") {
    CHECK(cyclesOf({0x00}) == 1);                    // NOP
    CHECK(cyclesOf({0x40, 0x00}) == 2);              // LD r,#imm
    CHECK(cyclesOf({0x58, 0x00, 0xA0}) == 4);        // LD r,[a16]
    CHECK(cyclesOf({0x60, 0x00, 0xA0}) == 4);        // ST [a16],r
    CHECK(cyclesOf({0x08, 0x10, 0x00}) == 4);        // JMP
    CHECK(cyclesOf({0x09, 0x10, 0x00}) == 6);        // CALL
    CHECK(cyclesOf({0x0B, 0x00}) == 5);              // CALL wP
    CHECK(cyclesOf({0x0A, 0x00}) == 3);              // JMP wP
    CHECK(cyclesOf({0x10, 0x00}) == 3);              // BRA (taken)
    CHECK(cyclesOf({0x11, 0x00}) == 2);              // BZ not taken (Z=0 at reset)
    CHECK(cyclesOf({0x78}) == 2);                    // PUSH
    CHECK(cyclesOf({0x31, 0x00}) == 3);              // LD r,[wP]
    CHECK(cyclesOf({0x32, 0x0C, 0x05}) == 4);        // ST [wP+off],r
    CHECK(cyclesOf({0x34, 0x00, 0x01, 0x00}) == 4);  // ADDW wP,#imm16
    CHECK(cyclesOf({0x28, 0x00, 0x01}) == 3);        // ADD r,#imm
    CHECK(cyclesOf({0xC8, 0x01}) == 2);              // TST r,r
    CHECK(cyclesOf({0xC9, 0x00, 0x01}) == 3);        // TST r,#imm
    CHECK(cyclesOf({0x4C}) == 1);                    // INCW
    CHECK(cyclesOf({0x02}) == 4);                    // RET
    CHECK(cyclesOf({0x03}) == 5);                    // RETI

    auto m = machineFromRom(romWithCode({0x00}));
    CHECK(m->cpu.interrupt(*m) == 6);
}

TEST_CASE("reserved opcodes and bad operand bytes fault") {
    for (uint8_t op : {0x0E, 0x0F, 0x1F, 0x39, 0x3F, 0x54, 0x57, 0xCA, 0xD0, 0xFF}) {
        auto m = machineFromRom(romWithCode({op}));
        m->cpu.step(*m);
        INFO("opcode " << int(op));
        CHECK(m->cpu.faulted);
        CHECK(m->cpu.faultPc == 0x0010);
        CHECK(m->cpu.faultOpcode == op);
    }
    for (const auto& code : std::vector<std::vector<uint8_t>>{
             {0x20, 0x80},              // ADD r8, r0
             {0x28, 0x01, 0x05},        // ADD imm with a non-zero unused nibble
             {0xC8, 0x08},              // TST r0, r8
             {0xC8, 0x80},              // TST r8, r0
             {0xC9, 0x01, 0x05},        // TST imm with a non-zero unused nibble
             {0xC9, 0x80, 0x05},        // TST r8, #5
             {0x0A, 0x04},              // JMP w4
             {0x31, 0x80},              // LD r8, [w0]
             {0x35, 0x40},              // MOVW w4, w0
             {0x33, 0x04},              // ADDW w4, r0
         }) {
        auto m = machineFromRom(romWithCode(code));
        m->cpu.step(*m);
        CHECK(m->cpu.faulted);
    }
    // A faulted CPU stays put.
    auto m = machineFromRom(romWithCode({0xFF}));
    m->runFrame();
    CHECK(m->cpu.faulted);
    CHECK(m->cpu.pc == 0x0010);
}

TEST_CASE("every defined opcode is implemented by the CPU") {
    // Decodes each opcode with valid operands and checks that the CPU does not fault on it.
    for (const cobble::InstrDef& d : cobble::instructionSet()) {
        if (d.enc == cobble::Enc::Implied && (d.opcode == 0x01)) continue;  // HALT tested elsewhere
        for (int k = 0; k < cobble::opcodeSpan(d.enc); ++k) {
            const uint8_t op = uint8_t(d.opcode + k);
            auto m = machineFromRom(romWithCode({op, 0x00, 0x00, 0x00}));
            m->cpu.sp = 0xB000;  // RET/RETI/POP read RAM
            m->cpu.step(*m);
            INFO(d.mnemonic << " opcode " << int(op));
            CHECK_FALSE(m->cpu.faulted);
        }
    }
}
