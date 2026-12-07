// The breakpoints of the CPU window: stops at an instruction, and stops after a write that changes a
// variable or register. One set by a label's name follows the label when the source is rebuilt and the
// code or the variable moves; one set by address stays where it is.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "symbol_table.h"

struct Breakpoint {
    std::string name;      // the label it was set on; empty for a plain address
    uint16_t addr = 0;     // where it stops (for a name that is not found, where it last was)
    bool watch = false;    // stops after a write to addr changes its value, not at an instruction at addr
    bool enabled = true;
    bool resolved = true;  // false: a name the latest build does not have

    bool active() const { return enabled && resolved; }
};

class Breakpoints {
public:
    const std::vector<Breakpoint>& all() const { return list_; }
    bool empty() const { return list_.empty(); }

    // Adds a breakpoint from what the user typed: a label name ("spawn_apple", "spawn_apple@free"), or
    // an address ("$02A4" or "0x02A4"). Cartridge addresses (below $A000) get a stop at the instruction
    // there; work RAM, video memory and I/O (from $A000) get a stop on a write that changes it. One
    // that is already there is switched on instead.
    // Returns false and sets `error` when the text names nothing; `symbols` is null for a game that
    // has no names.
    bool add(const std::string& text, const SymbolTable* symbols, std::string& error);

    // For a click on the listing line at `addr`: removes the instruction breakpoint there, or adds one,
    // on the label that sits at `addr` if there is one so that it follows the label.
    void toggleAt(uint16_t addr, const SymbolTable* symbols);

    // The write watch on `addr` that is on, if any.
    const Breakpoint* activeWatchAt(uint16_t addr) const;
    // The instruction breakpoint at `addr` that is on, if any.
    const Breakpoint* activeAt(uint16_t addr) const;
    // Any instruction breakpoint at `addr`, on or off, if any.
    const Breakpoint* anyAt(uint16_t addr) const;

    void setEnabled(size_t index, bool enabled);
    void remove(size_t index);
    void clear() { list_.clear(); }

    // Finds the named breakpoints again in a new build. `symbols` is null when the build has no names.
    void resolve(const SymbolTable* symbols);

    // The addresses of the instructions to stop at.
    std::vector<uint16_t> activeAddresses() const;
    // The addresses to stop after a changing write to.
    std::vector<uint16_t> activeWatchAddresses() const;

    // "spawn_apple ($02A4)" or "$02A4": where it is.
    static std::string place(const Breakpoint& b);
    // The same, with "write " in front for one that watches writes.
    static std::string describe(const Breakpoint& b);

private:
    std::vector<Breakpoint> list_;
};
