#include "isa.h"

#include <array>
#include <cstdio>

namespace cobble {

const std::vector<InstrDef>& instructionSet() {
    static const std::vector<InstrDef> defs = {
        {"NOP", Enc::Implied, 0x00},
        {"HALT", Enc::Implied, 0x01},
        {"RET", Enc::Implied, 0x02},
        {"RETI", Enc::Implied, 0x03},
        {"EI", Enc::Implied, 0x04},
        {"DI", Enc::Implied, 0x05},
        {"SEC", Enc::Implied, 0x06},
        {"CLC", Enc::Implied, 0x07},
        {"JMP", Enc::Abs16, 0x08},
        {"CALL", Enc::Abs16, 0x09},
        {"JMP", Enc::PairByte, 0x0A},
        {"CALL", Enc::PairByte, 0x0B},
        {"PUSHF", Enc::Implied, 0x0C},
        {"POPF", Enc::Implied, 0x0D},

        {"BRA", Enc::Rel8, 0x10},
        {"BZ", Enc::Rel8, 0x11},
        {"BNZ", Enc::Rel8, 0x12},
        {"BC", Enc::Rel8, 0x13},
        {"BNC", Enc::Rel8, 0x14},
        {"BN", Enc::Rel8, 0x15},
        {"BNN", Enc::Rel8, 0x16},
        {"BV", Enc::Rel8, 0x17},
        {"BNV", Enc::Rel8, 0x18},
        {"BLT", Enc::Rel8, 0x19},
        {"BGE", Enc::Rel8, 0x1A},
        {"BGT", Enc::Rel8, 0x1B},
        {"BLE", Enc::Rel8, 0x1C},
        {"BHI", Enc::Rel8, 0x1D},
        {"BLS", Enc::Rel8, 0x1E},

        {"ADD", Enc::Regs, 0x20},
        {"ADC", Enc::Regs, 0x21},
        {"SUB", Enc::Regs, 0x22},
        {"SBC", Enc::Regs, 0x23},
        {"AND", Enc::Regs, 0x24},
        {"OR", Enc::Regs, 0x25},
        {"XOR", Enc::Regs, 0x26},
        {"CMP", Enc::Regs, 0x27},
        {"ADD", Enc::RegsImm8, 0x28},
        {"ADC", Enc::RegsImm8, 0x29},
        {"SUB", Enc::RegsImm8, 0x2A},
        {"SBC", Enc::RegsImm8, 0x2B},
        {"AND", Enc::RegsImm8, 0x2C},
        {"OR", Enc::RegsImm8, 0x2D},
        {"XOR", Enc::RegsImm8, 0x2E},
        {"CMP", Enc::RegsImm8, 0x2F},

        {"MOV", Enc::Regs, 0x30},
        {"LD", Enc::PtrLoad, 0x31},
        {"ST", Enc::PtrStore, 0x32},
        {"ADDW", Enc::PairReg, 0x33},
        {"ADDW", Enc::PairImm16, 0x34},
        {"MOVW", Enc::PairPair, 0x35},
        {"MOVW", Enc::SpPair, 0x36},
        {"MOVW", Enc::PairSp, 0x37},
        {"LDW", Enc::SpImm16, 0x38},

        {"LD", Enc::OpRegImm8, 0x40},
        {"LDW", Enc::OpPairImm16, 0x48},
        {"INCW", Enc::OpPair, 0x4C},
        {"DECW", Enc::OpPair, 0x50},
        {"LD", Enc::OpRegAbs, 0x58},
        {"ST", Enc::OpAbsReg, 0x60},
        {"INC", Enc::OpReg, 0x68},
        {"DEC", Enc::OpReg, 0x70},
        {"PUSH", Enc::OpReg, 0x78},
        {"POP", Enc::OpReg, 0x80},
        {"SHL", Enc::OpReg, 0x88},
        {"SHR", Enc::OpReg, 0x90},
        {"ASR", Enc::OpReg, 0x98},
        {"ROL", Enc::OpReg, 0xA0},
        {"ROR", Enc::OpReg, 0xA8},
        {"NOT", Enc::OpReg, 0xB0},
        {"NEG", Enc::OpReg, 0xB8},
        {"SWAP", Enc::OpReg, 0xC0},
        {"TST", Enc::Regs, 0xC8},
        {"TST", Enc::RegsImm8, 0xC9},
    };
    return defs;
}

int opcodeSpan(Enc enc) {
    switch (enc) {
        case Enc::OpRegImm8:
        case Enc::OpRegAbs:
        case Enc::OpAbsReg:
        case Enc::OpReg:
            return 8;
        case Enc::OpPairImm16:
        case Enc::OpPair:
            return 4;
        default:
            return 1;
    }
}

int instructionLength(Enc enc, uint8_t secondByte) {
    switch (enc) {
        case Enc::Implied:
        case Enc::OpPair:
        case Enc::OpReg:
            return 1;
        case Enc::Rel8:
        case Enc::PairByte:
        case Enc::Regs:
        case Enc::PairReg:
        case Enc::PairPair:
        case Enc::SpPair:
        case Enc::PairSp:
        case Enc::OpRegImm8:
            return 2;
        case Enc::PtrLoad:
        case Enc::PtrStore:
            return ((secondByte >> 2) & 3) == kPtrOffset ? 3 : 2;
        case Enc::Abs16:
        case Enc::RegsImm8:
        case Enc::SpImm16:
        case Enc::OpPairImm16:
        case Enc::OpRegAbs:
        case Enc::OpAbsReg:
            return 3;
        case Enc::PairImm16:
            return 4;
    }
    return 1;
}

namespace {

struct DecodeEntry {
    const InstrDef* def = nullptr;
    int reg = 0;  // register or pair number folded into the opcode
};

const std::array<DecodeEntry, 256>& decodeTable() {
    static const std::array<DecodeEntry, 256> table = [] {
        std::array<DecodeEntry, 256> t{};
        for (const InstrDef& d : instructionSet()) {
            for (int i = 0; i < opcodeSpan(d.enc); ++i) t[d.opcode + i] = {&d, i};
        }
        return t;
    }();
    return table;
}

std::string hex8(unsigned v) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "$%02X", v & 0xFF);
    return buf;
}

std::string hex16(unsigned v) {
    char buf[8];
    std::snprintf(buf, sizeof buf, "$%04X", v & 0xFFFF);
    return buf;
}

std::string reg(int n) { return "r" + std::to_string(n); }
std::string pair(int n) { return "w" + std::to_string(n); }

}  // namespace

Disassembly disassemble(const std::function<uint8_t(uint16_t)>& read, uint16_t addr, const AddressNamer& name) {
    Disassembly out;
    const uint8_t op = read(addr);
    const DecodeEntry& e = decodeTable()[op];
    if (!e.def) {
        out.text = "??? " + hex8(op);
        return out;
    }
    const uint8_t b1 = read(uint16_t(addr + 1));
    const uint8_t b2 = read(uint16_t(addr + 2));
    const uint8_t b3 = read(uint16_t(addr + 3));
    const unsigned w12 = b1 | (b2 << 8);
    const unsigned w23 = b2 | (b3 << 8);
    const int hi = b1 >> 4, lo = b1 & 15;
    out.length = instructionLength(e.def->enc, b1);
    out.valid = true;

    auto ptrText = [&]() {
        const int mode = (b1 >> 2) & 3, p = b1 & 3;
        switch (mode) {
            case kPtrPlain: return "[" + pair(p) + "]";
            case kPtrPostInc: return "[" + pair(p) + "+]";
            case kPtrPostDec: return "[" + pair(p) + "-]";
            default: return "[" + pair(p) + "+" + std::to_string(b2) + "]";
        }
    };
    auto bad = [&](bool cond) { if (cond) out.valid = false; };
    auto target = [&](unsigned a) {
        const std::string n = name ? name(uint16_t(a)) : std::string();
        return n.empty() ? hex16(a) : n;
    };

    std::string ops;
    switch (e.def->enc) {
        case Enc::Implied: break;
        case Enc::Abs16: ops = target(w12); break;
        case Enc::Rel8: ops = target(uint16_t(addr + 2 + int8_t(b1))); break;
        case Enc::PairByte: ops = pair(b1 & 3); bad(b1 > 3); break;
        case Enc::Regs: ops = reg(hi & 7) + ", " + reg(lo & 7); bad(hi > 7 || lo > 7); break;
        case Enc::RegsImm8: ops = reg(hi & 7) + ", #" + hex8(b2); bad(hi > 7 || lo != 0); break;
        case Enc::PtrLoad: ops = reg(hi & 7) + ", " + ptrText(); bad(hi > 7); break;
        case Enc::PtrStore: ops = ptrText() + ", " + reg(hi & 7); bad(hi > 7); break;
        case Enc::PairReg: ops = pair(lo & 3) + ", " + reg(hi & 7); bad(hi > 7 || lo > 3); break;
        case Enc::PairImm16: ops = pair(b1 & 3) + ", #" + hex16(w23); bad(b1 > 3); break;
        case Enc::PairPair: ops = pair(hi & 3) + ", " + pair(lo & 3); bad(hi > 3 || lo > 3); break;
        case Enc::SpPair: ops = "SP, " + pair(b1 & 3); bad(b1 > 3); break;
        case Enc::PairSp: ops = pair(b1 & 3) + ", SP"; bad(b1 > 3); break;
        case Enc::SpImm16: ops = "SP, #" + hex16(w12); break;
        case Enc::OpRegImm8: ops = reg(e.reg) + ", #" + hex8(b1); break;
        case Enc::OpPairImm16: ops = pair(e.reg) + ", #" + hex16(w12); break;
        case Enc::OpPair: ops = pair(e.reg); break;
        case Enc::OpRegAbs: ops = reg(e.reg) + ", [" + target(w12) + "]"; break;
        case Enc::OpAbsReg: ops = "[" + target(w12) + "], " + reg(e.reg); break;
        case Enc::OpReg: ops = reg(e.reg); break;
    }
    out.text = e.def->mnemonic;
    if (!ops.empty()) out.text += " " + ops;
    if (!out.valid) out.text += "  (bad operand)";
    return out;
}

}  // namespace cobble
