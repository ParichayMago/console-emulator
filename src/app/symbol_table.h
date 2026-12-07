// Names from an assembly program, for showing addresses the way the source wrote them.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <optional>
#include <string>
#include <vector>

class SymbolTable {
public:
    SymbolTable() = default;
    // `symbols` is AsmResult::symbols and `labels` AsmResult::labels (the symbols that are addresses).
    SymbolTable(const std::map<std::string, int64_t>& symbols, const std::set<std::string>& labels);

    bool empty() const { return labels_.empty() && constants_.empty(); }

    // The name to show for an address used as an instruction operand, or "" for none:
    //  * a label at exactly that address ("move_basket", "spawn_apple@free" for a local label);
    //  * inside work RAM, a variable and the distance into it ("score_digits+1");
    //  * in video memory and I/O ($C000 and up), a constant of the source that has that value ("PAD",
    //    "VCTRL"), or in tile RAM, the map or the sprite table the nearest constant below with the
    //    distance ("SPRITES+5").
    // Ordinary labels win over local ones, then names sort alphabetically.
    std::string operandName(uint16_t addr) const;

    // The length of the longest name that operandName or labelsAt can return, without any "+offset".
    size_t longestName() const;

    // Labels at exactly this address, ordinary ones first; empty if there are none.
    std::vector<std::string> labelsAt(uint16_t addr) const;

    // The address of the label with exactly this name (local labels as "routine@name"), or the value of
    // a constant of the source that is an address in video memory or I/O ($C000 and up, like "PAD").
    std::optional<uint16_t> addressOf(const std::string& label) const;

private:
    std::map<std::string, uint16_t> byName_;                  // labels and those constants, by name
    std::map<uint16_t, std::vector<std::string>> labels_;     // by address
    std::map<uint16_t, std::vector<std::string>> constants_;  // non-labels with values from $C000 up
};
