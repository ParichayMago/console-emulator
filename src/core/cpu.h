// The Cobble CPU (docs/cobble.md, section 1).
#pragma once

#include <array>
#include <cstdint>

namespace cobble {

class Bus {
public:
    virtual ~Bus() = default;
    virtual uint8_t read(uint16_t addr) = 0;
    virtual void write(uint16_t addr, uint8_t value) = 0;
};

constexpr uint16_t kResetVector = 0x0000;
constexpr uint16_t kVblankVector = 0x0002;
constexpr uint16_t kResetSp = 0xC000;

class Cpu {
public:
    enum Flag : uint8_t { C = 0x01, Z = 0x02, N = 0x04, V = 0x08, I = 0x80 };
    static constexpr uint8_t kFlagMask = C | Z | N | V | I;

    std::array<uint8_t, 8> r{};
    uint16_t sp = kResetSp;
    uint16_t pc = 0;
    uint8_t f = 0;

    bool halted = false;   // waiting in HALT for the next vblank
    bool faulted = false;  // stopped by a reserved opcode or bad operand
    uint16_t faultPc = 0;  // address of the faulting instruction
    uint8_t faultOpcode = 0;

    // Resets registers and loads PC from the reset vector (2 bus reads, not counted as cycles).
    void reset(Bus& bus);

    // Executes one instruction and returns the cycles it took.
    // Returns 0 without doing anything if the CPU is halted or faulted.
    int step(Bus& bus);

    // Takes the vblank interrupt (the caller checks that I is set). Returns 6.
    int interrupt(Bus& bus);

    bool flag(Flag fl) const { return (f & fl) != 0; }
    void setFlag(Flag fl, bool on) { f = on ? (f | fl) : (f & ~fl); }

    uint16_t pairValue(int p) const { return uint16_t(r[2 * p] | (r[2 * p + 1] << 8)); }
    void setPair(int p, uint16_t v) {
        r[2 * p] = uint8_t(v);
        r[2 * p + 1] = uint8_t(v >> 8);
    }

private:
    uint8_t read(Bus& bus, uint16_t addr);
    void write(Bus& bus, uint16_t addr, uint8_t v);
    uint8_t fetch(Bus& bus);
    uint16_t fetch16(Bus& bus);
    void push(Bus& bus, uint8_t v);
    uint8_t pop(Bus& bus);
    void pushPc(Bus& bus);
    void popPc(Bus& bus);

    void setZN(uint8_t v);
    uint8_t add(uint8_t a, uint8_t b, bool carryIn);
    uint8_t sub(uint8_t a, uint8_t b, bool borrowIn);
    void alu(int op, int rd, uint8_t value);
    bool branchTaken(int cond) const;
    void fault(uint16_t at, uint8_t opcode);

    int cycles_ = 0;
};

}  // namespace cobble
