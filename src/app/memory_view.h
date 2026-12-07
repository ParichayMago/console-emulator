// What the Memory panel needs besides drawing: where its hex view points, and which bytes changed
// since the game last stopped.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "machine.h"
#include "symbol_table.h"

// Where the hex view starts: an address, or a name with an offset ("hist", "hist+4", "SPRITES-2").
struct MemoryTarget {
    std::string name;  // empty for a plain address
    int offset = 0;    // from the name
    uint16_t addr = 0;     // for a name that is gone, where it was
    bool resolved = true;  // false: the name is not in the latest build, and addr is only where it used to be
};

// Reads what the user typed: "$E400", "0xE400", a label or constant of the source, optionally followed
// by +N or -N (decimal, $hex or 0xhex). `symbols` is null for a game without names. Returns false and
// sets `error` when the text is not one of those.
bool parseMemoryTarget(const std::string& text, const SymbolTable* symbols, MemoryTarget& out, std::string& error);

// Finds a named target's address in a new build; one that is only an address stays. Returns false when
// the name is not in `symbols`: the address is left as it was and `resolved` becomes false, so a view
// can say so instead of passing the old address off as the name. It becomes true again when a build has
// the name again.
bool resolveMemoryTarget(MemoryTarget& target, const SymbolTable* symbols);

// "hist+4", or "$E400" for one with no name.
std::string describeMemoryTarget(const MemoryTarget& target);

// The bytes of work RAM and video memory that changed between one stop of the game and the next.
// Whatever the game does while it runs is not marked until it stops again.
class MemoryMarks {
public:
    static constexpr uint16_t kStart = cobble::mem::kRamStart;
    static constexpr uint16_t kEnd = cobble::mem::kVideoEnd;

    // Forget everything: the memory as it is now is the state to compare with, and nothing is marked.
    void reset(const cobble::Machine& machine);
    // The game has stopped: marks what differs from the previous stop, which this one replaces.
    void stopped(const cobble::Machine& machine);
    // The game runs again: the marks are out of date.
    void resumed();

    bool changed(uint16_t addr) const { return addr >= kStart && addr < kEnd && changed_[size_t(addr - kStart)]; }
    int count() const { return count_; }

private:
    std::vector<uint8_t> baseline_ = std::vector<uint8_t>(kEnd - kStart);
    std::vector<bool> changed_ = std::vector<bool>(kEnd - kStart);
    int count_ = 0;
};
