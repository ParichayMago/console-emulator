// Instruction set description shared by the assembler and the disassembler.
// The CPU itself decodes opcodes on its own (cpu.cpp); tests check that both agree with docs/cobble.md.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cobble {

// How an instruction's operands are written in assembly and encoded in bytes.
enum class Enc {
    Implied,      // OP                         [op]
    Abs16,        // OP a16                     [op lo hi]
    Rel8,         // OP target                  [op rel]
    PairByte,     // OP wP                      [op p]
    Regs,         // OP rd, rs                  [op d<<4|s]
    RegsImm8,     // OP rd, #imm8               [op d<<4 imm]
    PtrLoad,      // OP r, [wP...]              [op r<<4|mode<<2|p (off)]
    PtrStore,     // OP [wP...], r              [op r<<4|mode<<2|p (off)]
    PairReg,      // OP wP, rs                  [op s<<4|p]
    PairImm16,    // OP wP, #imm16              [op p lo hi]
    PairPair,     // OP wD, wS                  [op d<<4|s]
    SpPair,       // OP SP, wP                  [op p]
    PairSp,       // OP wP, SP                  [op p]
    SpImm16,      // OP SP, #imm16              [op lo hi]
    OpRegImm8,    // OP r, #imm8                [op+r imm]
    OpPairImm16,  // OP wP, #imm16              [op+p lo hi]
    OpPair,       // OP wP                      [op+p]
    OpRegAbs,     // OP r, [a16]                [op+r lo hi]
    OpAbsReg,     // OP [a16], r                [op+r lo hi]
    OpReg,        // OP r                       [op+r]
};

struct InstrDef {
    const char* mnemonic;
    Enc enc;
    uint8_t opcode;  // base opcode; register-in-opcode encodings add the register number
};

// Pointer addressing modes of the ptr operand byte.
enum PtrMode : uint8_t { kPtrPlain = 0, kPtrPostInc = 1, kPtrPostDec = 2, kPtrOffset = 3 };

const std::vector<InstrDef>& instructionSet();

// Number of opcodes folded into one definition (8 for registers, 4 for pairs, else 1).
int opcodeSpan(Enc enc);

// Length in bytes of the instruction starting with these bytes (second byte needed for ptr modes).
int instructionLength(Enc enc, uint8_t secondByte);

struct Disassembly {
    std::string text;  // e.g. "LD r0, [w1+]"; "??? $FF" for reserved opcodes
    int length = 1;
    bool valid = false;
};

// Gives the name to show for an address used as an operand (JMP and CALL targets, branch targets and
// [address] operands), or an empty string to show it as hex.
using AddressNamer = std::function<std::string(uint16_t)>;

// Disassembles the instruction at addr; read() must not have side effects.
Disassembly disassemble(const std::function<uint8_t(uint16_t)>& read, uint16_t addr, const AddressNamer& name = {});

}  // namespace cobble
