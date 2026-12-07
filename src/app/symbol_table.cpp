#include "symbol_table.h"

#include <algorithm>

namespace {

constexpr uint16_t kRamStart = 0xA000, kRamEnd = 0xC000;
constexpr uint16_t kVideoRegions[][2] = {{0xC000, 0xE000}, {0xE000, 0xE400}, {0xE400, 0xE500}, {0xE500, 0xE520}};
constexpr unsigned kLastVariableReach = 16;  // how far past the last variable still counts as part of it

// Ordinary names before local ones ("routine@label"), then alphabetical.
void sortNames(std::vector<std::string>& names) {
    std::sort(names.begin(), names.end(), [](const std::string& a, const std::string& b) {
        const bool la = a.find('@') != std::string::npos, lb = b.find('@') != std::string::npos;
        return la != lb ? lb : a < b;
    });
}

}  // namespace

SymbolTable::SymbolTable(const std::map<std::string, int64_t>& symbols, const std::set<std::string>& labels,
                         const std::map<uint16_t, int>& ramBlocks) {
    for (const auto& [name, value] : symbols) {
        if (value < 0 || value > 0xFFFF) continue;
        if (labels.count(name)) {
            labels_[uint16_t(value)].push_back(name);
            byName_[name] = uint16_t(value);
        }
        else if (value >= 0xC000) {
            constants_[uint16_t(value)].push_back(name);
            byName_[name] = uint16_t(value);
        }
    }
    for (auto& entry : labels_) sortNames(entry.second);
    for (auto& entry : constants_) sortNames(entry.second);
    for (const auto& [addr, names] : labels_) {
        if (addr < kRamStart || addr >= kRamEnd) continue;
        const auto block = ramBlocks.find(addr);
        if (!ramBlocks.empty() && block == ramBlocks.end()) continue;
        for (const std::string& name : names) {
            variables_.push_back({name, addr, block == ramBlocks.end() ? 1 : std::min<int>(block->second, kRamEnd - addr)});
        }
    }
}

size_t SymbolTable::longestName() const {
    size_t longest = 0;
    for (const auto* names : {&labels_, &constants_}) {
        for (const auto& entry : *names) {
            for (const std::string& n : entry.second) longest = std::max(longest, n.size());
        }
    }
    return longest;
}

std::optional<uint16_t> SymbolTable::addressOf(const std::string& label) const {
    const auto it = byName_.find(label);
    if (it == byName_.end()) return std::nullopt;
    return it->second;
}

std::vector<std::string> SymbolTable::labelsAt(uint16_t addr) const {
    const auto it = labels_.find(addr);
    return it == labels_.end() ? std::vector<std::string>() : it->second;
}

std::string SymbolTable::operandName(uint16_t addr) const {
    const auto exact = labels_.find(addr);
    if (exact != labels_.end()) return exact->second.front();

    if (addr >= kRamStart && addr < kRamEnd) {
        auto next = labels_.upper_bound(addr);
        if (next == labels_.begin()) return "";
        const auto base = std::prev(next);
        if (base->first < kRamStart) return "";
        const unsigned offset = addr - base->first;
        const bool insideVariable = next != labels_.end() && next->first < kRamEnd;
        if (!insideVariable && offset >= kLastVariableReach) return "";
        return base->second.front() + "+" + std::to_string(offset);
    }

    if (addr >= 0xC000) {
        const auto named = constants_.find(addr);
        if (named != constants_.end()) return named->second.front();
        for (const auto& region : kVideoRegions) {
            if (addr < region[0] || addr >= region[1]) continue;
            auto next = constants_.upper_bound(addr);
            if (next == constants_.begin()) return "";
            const auto base = std::prev(next);
            if (base->first < region[0]) return "";
            return base->second.front() + "+" + std::to_string(addr - base->first);
        }
    }
    return "";
}
