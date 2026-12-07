// The disassembly shown in the CPU window: instructions, with the source's labels on lines of their own.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "symbol_table.h"

struct ListingLine {
    bool isLabel = false;
    uint16_t addr = 0;
    std::string text;  // "name:" for a label, otherwise the instruction, e.g. "CALL move_basket"
    int length = 0;    // bytes of the instruction (0 for a label line)
    bool valid = true; // false for a reserved opcode or a bad operand byte
};

// Lists `maxLines` lines from `from`, counting label lines. The first line is the instruction at `from`
// unless a label sits there, in which case the label comes first. A label is only listed when the
// instruction it names fits as well. With `symbols` the operands use the source's names too.
std::vector<ListingLine> buildListing(const std::function<uint8_t(uint16_t)>& read, uint16_t from, int maxLines,
                                      const SymbolTable* symbols);
