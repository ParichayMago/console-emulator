#include "cpu.h"

namespace cobble {

void Cpu::reset(Bus& bus) {
    r.fill(0);
    f = 0;
    sp = kResetSp;
    halted = false;
    faulted = false;
    faultPc = 0;
    faultOpcode = 0;
    pc = uint16_t(bus.read(kResetVector) | (bus.read(kResetVector + 1) << 8));
}

uint8_t Cpu::read(Bus& bus, uint16_t addr) {
    ++cycles_;
    return bus.read(addr);
}

void Cpu::write(Bus& bus, uint16_t addr, uint8_t v) {
    ++cycles_;
    bus.write(addr, v);
}

uint8_t Cpu::fetch(Bus& bus) { return read(bus, pc++); }

uint16_t Cpu::fetch16(Bus& bus) {
    const uint8_t lo = fetch(bus);
    return uint16_t(lo | (fetch(bus) << 8));
}

void Cpu::push(Bus& bus, uint8_t v) { write(bus, --sp, v); }

uint8_t Cpu::pop(Bus& bus) { return read(bus, sp++); }

void Cpu::pushPc(Bus& bus) {
    push(bus, uint8_t(pc >> 8));
    push(bus, uint8_t(pc));
}

void Cpu::popPc(Bus& bus) {
    const uint8_t lo = pop(bus);
    pc = uint16_t(lo | (pop(bus) << 8));
}

void Cpu::setZN(uint8_t v) {
    setFlag(Z, v == 0);
    setFlag(N, (v & 0x80) != 0);
}

uint8_t Cpu::add(uint8_t a, uint8_t b, bool carryIn) {
    const unsigned sum = unsigned(a) + b + (carryIn ? 1 : 0);
    const uint8_t res = uint8_t(sum);
    setFlag(C, sum > 0xFF);
    setFlag(V, (~(a ^ b) & (a ^ res) & 0x80) != 0);
    setZN(res);
    return res;
}

uint8_t Cpu::sub(uint8_t a, uint8_t b, bool borrowIn) {
    const int diff = int(a) - int(b) - (borrowIn ? 1 : 0);
    const uint8_t res = uint8_t(diff);
    setFlag(C, diff < 0);
    setFlag(V, ((a ^ b) & (a ^ res) & 0x80) != 0);
    setZN(res);
    return res;
}

// op: 0 ADD, 1 ADC, 2 SUB, 3 SBC, 4 AND, 5 OR, 6 XOR, 7 CMP, 8 TST (AND that keeps the register)
void Cpu::alu(int op, int rd, uint8_t value) {
    uint8_t& d = r[rd];
    switch (op) {
        case 0: d = add(d, value, false); break;
        case 1: d = add(d, value, flag(C)); break;
        case 2: d = sub(d, value, false); break;
        case 3: d = sub(d, value, flag(C)); break;
        case 4: d &= value; setZN(d); break;
        case 5: d |= value; setZN(d); break;
        case 6: d ^= value; setZN(d); break;
        case 7: sub(d, value, false); break;
        case 8: setZN(uint8_t(d & value)); break;
    }
}

// cond: opcode - $10
bool Cpu::branchTaken(int cond) const {
    const bool c = flag(C), z = flag(Z), n = flag(N), v = flag(V);
    switch (cond) {
        case 0x0: return true;
        case 0x1: return z;
        case 0x2: return !z;
        case 0x3: return c;
        case 0x4: return !c;
        case 0x5: return n;
        case 0x6: return !n;
        case 0x7: return v;
        case 0x8: return !v;
        case 0x9: return n != v;
        case 0xA: return n == v;
        case 0xB: return !z && n == v;
        case 0xC: return z || n != v;
        case 0xD: return !c && !z;
        case 0xE: return c || z;
    }
    return false;
}

void Cpu::fault(uint16_t at, uint8_t opcode) {
    faulted = true;
    faultPc = at;
    faultOpcode = opcode;
    pc = at;
}

int Cpu::interrupt(Bus& bus) {
    cycles_ = 0;
    halted = false;
    pushPc(bus);
    push(bus, f);
    setFlag(I, false);
    const uint8_t lo = read(bus, kVblankVector);
    pc = uint16_t(lo | (read(bus, kVblankVector + 1) << 8));
    return cycles_ + 1;
}

int Cpu::step(Bus& bus) {
    if (halted || faulted) return 0;
    cycles_ = 0;
    const uint16_t at = pc;
    const uint8_t op = fetch(bus);

    // Register or pair number folded into the opcode's low bits.
    const int rn = op & 7;
    const int pn = op & 3;

    if (op >= 0x10 && op <= 0x1E) {
        const int8_t rel = int8_t(fetch(bus));
        if (branchTaken(op - 0x10)) {
            pc = uint16_t(pc + rel);
            ++cycles_;
        }
        return cycles_;
    }
    if (op >= 0x20 && op <= 0x27) {
        const uint8_t regs = fetch(bus);
        const int d = regs >> 4, s = regs & 15;
        if (d > 7 || s > 7) { fault(at, op); return cycles_; }
        alu(op - 0x20, d, r[s]);
        return cycles_;
    }
    if (op >= 0x28 && op <= 0x2F) {
        const uint8_t regs = fetch(bus);
        const uint8_t imm = fetch(bus);
        const int d = regs >> 4;
        if (d > 7 || (regs & 15) != 0) { fault(at, op); return cycles_; }
        alu(op - 0x28, d, imm);
        return cycles_;
    }

    if (op == 0xC8) {
        const uint8_t regs = fetch(bus);
        const int d = regs >> 4, s = regs & 15;
        if (d > 7 || s > 7) { fault(at, op); return cycles_; }
        alu(8, d, r[s]);
        return cycles_;
    }
    if (op == 0xC9) {
        const uint8_t regs = fetch(bus);
        const uint8_t imm = fetch(bus);
        const int d = regs >> 4;
        if (d > 7 || (regs & 15) != 0) { fault(at, op); return cycles_; }
        alu(8, d, imm);
        return cycles_;
    }

    switch (op & 0xF8) {
        case 0x40: r[rn] = fetch(bus); return cycles_;
        case 0x58: r[rn] = read(bus, fetch16(bus)); return cycles_;
        case 0x60: write(bus, fetch16(bus), r[rn]); return cycles_;
        case 0x68: {
            const uint8_t v = uint8_t(r[rn] + 1);
            r[rn] = v;
            setZN(v);
            setFlag(V, v == 0x80);
            return cycles_;
        }
        case 0x70: {
            const uint8_t v = uint8_t(r[rn] - 1);
            r[rn] = v;
            setZN(v);
            setFlag(V, v == 0x7F);
            return cycles_;
        }
        case 0x78: push(bus, r[rn]); return cycles_;
        case 0x80: r[rn] = pop(bus); return cycles_;
        case 0x88: {
            const uint8_t v = r[rn];
            setFlag(C, (v & 0x80) != 0);
            r[rn] = uint8_t(v << 1);
            setZN(r[rn]);
            return cycles_;
        }
        case 0x90: {
            const uint8_t v = r[rn];
            setFlag(C, (v & 1) != 0);
            r[rn] = uint8_t(v >> 1);
            setZN(r[rn]);
            return cycles_;
        }
        case 0x98: {
            const uint8_t v = r[rn];
            setFlag(C, (v & 1) != 0);
            r[rn] = uint8_t((v >> 1) | (v & 0x80));
            setZN(r[rn]);
            return cycles_;
        }
        case 0xA0: {
            const uint8_t v = r[rn];
            const bool oldC = flag(C);
            setFlag(C, (v & 0x80) != 0);
            r[rn] = uint8_t((v << 1) | (oldC ? 1 : 0));
            setZN(r[rn]);
            return cycles_;
        }
        case 0xA8: {
            const uint8_t v = r[rn];
            const bool oldC = flag(C);
            setFlag(C, (v & 1) != 0);
            r[rn] = uint8_t((v >> 1) | (oldC ? 0x80 : 0));
            setZN(r[rn]);
            return cycles_;
        }
        case 0xB0: r[rn] = uint8_t(~r[rn]); setZN(r[rn]); return cycles_;
        case 0xB8: r[rn] = sub(0, r[rn], false); return cycles_;
        case 0xC0: r[rn] = uint8_t((r[rn] << 4) | (r[rn] >> 4)); setZN(r[rn]); return cycles_;
        default: break;
    }

    switch (op & 0xFC) {
        case 0x48: setPair(pn, fetch16(bus)); return cycles_;
        case 0x4C: {
            const uint16_t v = uint16_t(pairValue(pn) + 1);
            setPair(pn, v);
            setFlag(Z, v == 0);
            return cycles_;
        }
        case 0x50: {
            const uint16_t v = uint16_t(pairValue(pn) - 1);
            setPair(pn, v);
            setFlag(Z, v == 0);
            return cycles_;
        }
        default: break;
    }

    switch (op) {
        case 0x00: return cycles_;
        case 0x01: halted = true; return cycles_;
        case 0x02: popPc(bus); return cycles_ + 1;
        case 0x03:
            f = pop(bus) & kFlagMask;
            popPc(bus);
            return cycles_ + 1;
        case 0x04: setFlag(I, true); return cycles_;
        case 0x05: setFlag(I, false); return cycles_;
        case 0x06: setFlag(C, true); return cycles_;
        case 0x07: setFlag(C, false); return cycles_;
        case 0x08: pc = fetch16(bus); return cycles_ + 1;
        case 0x09: {
            const uint16_t target = fetch16(bus);
            pushPc(bus);
            pc = target;
            return cycles_ + 1;
        }
        case 0x0A:
        case 0x0B: {
            const uint8_t p = fetch(bus);
            if (p > 3) { fault(at, op); return cycles_; }
            if (op == 0x0B) pushPc(bus);
            pc = pairValue(p);
            return cycles_ + 1;
        }
        case 0x0C: push(bus, f); return cycles_;
        case 0x0D: f = pop(bus) & kFlagMask; return cycles_;

        case 0x30: {
            const uint8_t regs = fetch(bus);
            const int d = regs >> 4, s = regs & 15;
            if (d > 7 || s > 7) { fault(at, op); return cycles_; }
            r[d] = r[s];
            return cycles_;
        }
        case 0x31:
        case 0x32: {
            const uint8_t ptr = fetch(bus);
            const int rr = ptr >> 4, mode = (ptr >> 2) & 3, p = ptr & 3;
            if (rr > 7) { fault(at, op); return cycles_; }
            const uint16_t base = pairValue(p);
            const uint16_t addr = mode == 3 ? uint16_t(base + fetch(bus)) : base;
            if (op == 0x31) {
                r[rr] = read(bus, addr);
            } else {
                write(bus, addr, r[rr]);
            }
            if (mode == 1) setPair(p, uint16_t(base + 1));
            if (mode == 2) setPair(p, uint16_t(base - 1));
            return cycles_;
        }
        case 0x33: {
            const uint8_t regs = fetch(bus);
            const int s = regs >> 4, p = regs & 15;
            if (s > 7 || p > 3) { fault(at, op); return cycles_; }
            const unsigned sum = unsigned(pairValue(p)) + r[s];
            setPair(p, uint16_t(sum));
            setFlag(C, sum > 0xFFFF);
            setFlag(Z, uint16_t(sum) == 0);
            return cycles_;
        }
        case 0x34: {
            const uint8_t p = fetch(bus);
            const uint16_t imm = fetch16(bus);
            if (p > 3) { fault(at, op); return cycles_; }
            const unsigned sum = unsigned(pairValue(p)) + imm;
            setPair(p, uint16_t(sum));
            setFlag(C, sum > 0xFFFF);
            setFlag(Z, uint16_t(sum) == 0);
            return cycles_;
        }
        case 0x35: {
            const uint8_t regs = fetch(bus);
            const int d = regs >> 4, s = regs & 15;
            if (d > 3 || s > 3) { fault(at, op); return cycles_; }
            setPair(d, pairValue(s));
            return cycles_;
        }
        case 0x36:
        case 0x37: {
            const uint8_t p = fetch(bus);
            if (p > 3) { fault(at, op); return cycles_; }
            if (op == 0x36) sp = pairValue(p); else setPair(p, sp);
            return cycles_;
        }
        case 0x38: sp = fetch16(bus); return cycles_;
        default: break;
    }

    fault(at, op);
    return cycles_;
}

}  // namespace cobble
