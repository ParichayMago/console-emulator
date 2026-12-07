// cobble-asm (docs/assembler.md): encodings, expressions, directives and error reporting.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <unistd.h>

#include "helpers.h"
#include "isa.h"

using cobble::assembleSource;
using test::assemble;

namespace {

// Assembles one instruction at $0000 and returns its bytes.
std::vector<uint8_t> bytesOf(const std::string& line) { return assemble(line); }

bool failsWith(const std::string& source, const std::string& fragment) {
    const cobble::AsmResult r = assembleSource(source);
    if (r.ok) return false;
    for (const auto& e : r.errors) {
        if (e.find(fragment) != std::string::npos) return true;
    }
    INFO(test::joinErrors(r));
    return false;
}

}  // namespace

TEST_CASE("encodings match the opcode table") {
    using V = std::vector<uint8_t>;
    CHECK(bytesOf("NOP") == V{0x00});
    CHECK(bytesOf("halt") == V{0x01});
    CHECK(bytesOf("JMP $1234") == V{0x08, 0x34, 0x12});
    CHECK(bytesOf("CALL w3") == V{0x0B, 0x03});
    CHECK(bytesOf("l: BEQ l") == V{0x11, 0xFE});
    CHECK(bytesOf("l: BHS l") == V{0x14, 0xFE});
    CHECK(bytesOf("SBC r6, r1") == V{0x23, 0x61});
    CHECK(bytesOf("CMP r2, #-1") == V{0x2F, 0x20, 0xFF});
    CHECK(bytesOf("MOV r0, r7") == V{0x30, 0x07});
    CHECK(bytesOf("LD r3, [w2]") == V{0x31, 0x32});
    CHECK(bytesOf("LD r3, [w2+]") == V{0x31, 0x36});
    CHECK(bytesOf("LD r3, [w2-]") == V{0x31, 0x3A});
    CHECK(bytesOf("LD r3, [w2 + 10]") == V{0x31, 0x3E, 0x0A});
    CHECK(bytesOf("ST [w2+5], r7") == V{0x32, 0x7E, 0x05});
    CHECK(bytesOf("ADDW w1, r5") == V{0x33, 0x51});
    CHECK(bytesOf("ADDW w3, #$1234") == V{0x34, 0x03, 0x34, 0x12});
    CHECK(bytesOf("MOVW w2, w0") == V{0x35, 0x20});
    CHECK(bytesOf("MOVW SP, w1") == V{0x36, 0x01});
    CHECK(bytesOf("MOVW w1, sp") == V{0x37, 0x01});
    CHECK(bytesOf("LDW SP, #$C000") == V{0x38, 0x00, 0xC0});
    CHECK(bytesOf("LD r5, #$12") == V{0x45, 0x12});
    CHECK(bytesOf("LDW w3, #$ABCD") == V{0x4B, 0xCD, 0xAB});
    CHECK(bytesOf("INCW w2") == V{0x4E});
    CHECK(bytesOf("DECW w1") == V{0x51});
    CHECK(bytesOf("LD r1, [$FF00]") == V{0x59, 0x00, 0xFF});
    CHECK(bytesOf("ST [$A000], r2") == V{0x62, 0x00, 0xA0});
    CHECK(bytesOf("INC r7") == V{0x6F});
    CHECK(bytesOf("POP r0") == V{0x80});
    CHECK(bytesOf("SWAP r7") == V{0xC7});
    CHECK(bytesOf("TST r3, r0") == V{0xC8, 0x30});
    CHECK(bytesOf("TST r3, #4") == V{0xC9, 0x30, 0x04});
    CHECK(bytesOf("tst r7, #-1") == V{0xC9, 0x70, 0xFF});
}

TEST_CASE("disassembling and reassembling every opcode gives the same bytes") {
    for (int op = 0; op < 256; ++op) {
        // Valid operand bytes for whatever the opcode needs.
        std::vector<uint8_t> code = {uint8_t(op), 0x21, 0x07, 0x12};
        if (op == 0x0A || op == 0x0B || op == 0x34 || op == 0x36 || op == 0x37) code[1] = 0x02;
        if ((op >= 0x28 && op <= 0x2F) || op == 0xC9) code[1] = 0x50;
        if (op == 0x31 || op == 0x32) code[1] = 0x6D;  // r6, [w1+off]
        if (op == 0x33) code[1] = 0x41;               // r4, w1
        const uint16_t at = 0x0100;
        auto read = [&](uint16_t a) -> uint8_t {
            const int i = a - at;
            return i >= 0 && i < int(code.size()) ? code[size_t(i)] : 0;
        };
        const cobble::Disassembly d = cobble::disassemble(read, at);
        if (!d.valid) continue;  // reserved opcode
        INFO("opcode " << op << ": " << d.text);
        const cobble::AsmResult r = assembleSource(".org $0100\n " + d.text);
        REQUIRE(r.ok);
        REQUIRE(r.rom.size() == 0x100 + size_t(d.length));
        CHECK(std::vector<uint8_t>(r.rom.begin() + 0x100, r.rom.end()) ==
              std::vector<uint8_t>(code.begin(), code.begin() + d.length));
    }
}

TEST_CASE("expressions") {
    using V = std::vector<uint8_t>;
    CHECK(assemble(".db 1 + 2 * 3, (1 + 2) * 3, 10 / 3, 10 % 3, 7%10") == V{7, 9, 3, 1, 7});
    CHECK(assemble(".db %1010, $1F, 0x10, 'A', '\\n'") == V{10, 0x1F, 0x10, 65, 10});
    CHECK(assemble(".db 1 << 4 | 1, $F0 >> 4 & 3, ~0 & $FF, 6 ^ 3, -1") == V{17, 3, 255, 5, 255});
    CHECK(assemble(".db lo($1234), hi($1234), lo(-2)") == V{0x34, 0x12, 0xFE});
    CHECK(assemble("X = 3\nY = X * 2\n.db Y, %1_0000") == V{6, 16});
}

TEST_CASE("labels, forward references and local labels") {
    const std::string src = R"(
        .org 0
        .dw end, after
first:  BRA @skip
        NOP
@skip:  NOP
second: BRA @skip
@skip:  NOP
after = end + 1
end:
    )";
    const auto rom = assemble(src);
    // first @ 4: BRA +1 -> 7; second @ 8: BRA +0 -> 10; end @ 11
    CHECK(rom == std::vector<uint8_t>{11, 0, 12, 0, 0x10, 0x01, 0x00, 0x00, 0x10, 0x00, 0x00});
}

TEST_CASE("data directives and sections") {
    const auto rom = assemble(R"(
        .ram
var_a:  .ds 2
var_b:  .ds 1
        .rom
        .db "Hi", 0
        .dw var_a, var_b
        .ds 2, $EE
        .align 4
        .pix "0123456789aBcDeF", "....1111"
        .org $20
        .byte 1
        .word $0302
    )");
    std::vector<uint8_t> expected = {'H', 'i', 0, 0x00, 0xA0, 0x02, 0xA0, 0xEE, 0xEE, 0, 0, 0,
                                     0x01, 0x23, 0x45, 0x67, 0x89, 0xAB, 0xCD, 0xEF, 0x00, 0x00, 0x11, 0x11};
    expected.resize(0x20, 0xFF);
    expected.insert(expected.end(), {0x01, 0x02, 0x03});
    CHECK(rom == expected);
}

TEST_CASE(".org, gaps and overlaps") {
    const auto rom = assemble(".db 1\n .org 4\n .db 2");
    CHECK(rom == std::vector<uint8_t>{1, 0xFF, 0xFF, 0xFF, 2});
    CHECK(failsWith(".db 1, 2\n .org 1\n .db 3", "overlaps"));
}

TEST_CASE("include and incbin") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / ("cobble_asm_test_" + std::to_string(::getpid()));
    fs::create_directories(dir / "sub");
    {
        std::ofstream(dir / "sub" / "defs.inc") << "VALUE = 7\n.incbin \"data.bin\"\n";
        std::ofstream(dir / "sub" / "data.bin", std::ios::binary) << "AB";
        std::ofstream(dir / "main.asm") << ".include \"sub/defs.inc\"\n.db VALUE\n";
    }
    const cobble::AsmResult r = cobble::assembleFile((dir / "main.asm").string());
    INFO(test::joinErrors(r));
    CHECK(r.ok);
    CHECK(r.rom == std::vector<uint8_t>{'A', 'B', 7});
    const cobble::AsmResult missing = cobble::assembleSource(".include \"nope.inc\"", "x", dir.string());
    CHECK_FALSE(missing.ok);
    fs::remove_all(dir);
}

TEST_CASE("title") {
    const cobble::AsmResult r = assembleSource(".title \"My Game\"\n NOP");
    CHECK(r.title == "My Game");
}

TEST_CASE("errors are reported with file and line") {
    const cobble::AsmResult r = assembleSource("NOP\n LD r0, missing\n", "game.asm");
    REQUIRE_FALSE(r.ok);
    CHECK(r.errors[0].rfind("game.asm:2: ", 0) == 0);

    CHECK(failsWith("JMP nowhere", "undefined symbol 'nowhere'"));
    CHECK(failsWith("l: .ds 200\n BRA l", "branch target"));
    CHECK(failsWith("ADD r0, w1", "invalid operands for ADD"));
    CHECK(failsWith("FROB r0", "unknown instruction"));
    CHECK(failsWith("a: NOP\na: NOP", "already defined"));
    CHECK(failsWith("LD r0, #256", "out of range"));
    CHECK(failsWith("LD r0, [w0+256]", "out of range"));
    CHECK(failsWith(".ram\n .db 1", ".ram section"));
    CHECK(failsWith(".org $9FFF\n .dw 1", "ROM is full"));
    CHECK(failsWith("r3: NOP", "register name"));
    CHECK(failsWith("LD r0, [r1]", "pointers must be pairs"));
    CHECK(failsWith(".pix \"123\"", "even number"));
    CHECK(failsWith(".pix \"12g4\"", "pixel digit"));
    CHECK(failsWith("@x: NOP", "no enclosing label"));
    CHECK(failsWith(".db 1/0", "division by zero"));
    CHECK(failsWith(".wat", "unknown directive"));
    CHECK(failsWith("LD r0, #\"x", "unterminated"));
}
