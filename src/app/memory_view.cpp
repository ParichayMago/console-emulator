#include "memory_view.h"

#include <cctype>
#include <cstdio>

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// A number: decimal, $hex or 0xhex. Returns false when `text` is not one or does not fit.
bool parseNumber(const std::string& text, long& out) {
    if (text.empty()) return false;
    size_t i = 0;
    int base = 10;
    if (text[0] == '$') {
        base = 16;
        i = 1;
    } else if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        base = 16;
        i = 2;
    }
    if (i >= text.size()) return false;
    long value = 0;
    for (; i < text.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(text[i]);
        int digit;
        if (std::isdigit(c)) digit = c - '0';
        else if (base == 16 && std::isxdigit(c)) digit = std::tolower(c) - 'a' + 10;
        else return false;
        value = value * base + digit;
        if (value > 0xFFFFF) return false;
    }
    out = value;
    return true;
}

}  // namespace

bool parseMemoryTarget(const std::string& rawText, const SymbolTable* symbols, MemoryTarget& out, std::string& error) {
    const std::string text = trim(rawText);
    error.clear();
    if (text.empty()) {
        error = "Type a name or an address such as $A000.";
        return false;
    }

    long number;
    if ((text[0] == '$' || (text.size() > 1 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')))) {
        if (!parseNumber(text, number)) {
            error = "'" + text + "' is not an address.";
            return false;
        }
        if (number > 0xFFFF) {
            error = "'" + text + "' is beyond the 16-bit address space.";
            return false;
        }
        out = {"", 0, uint16_t(number)};
        return true;
    }

    // name, or name+N / name-N
    std::string name = text;
    long offset = 0;
    const size_t sign = text.find_first_of("+-");
    if (sign != std::string::npos) {
        name = trim(text.substr(0, sign));
        if (!parseNumber(trim(text.substr(sign + 1)), offset)) {
            error = "'" + trim(text.substr(sign + 1)) + "' is not a number.";
            return false;
        }
        if (text[sign] == '-') offset = -offset;
    }
    if (!symbols || symbols->empty()) {
        error = "No names to look up: open the game from its .asm file, or type an address such as $A000.";
        return false;
    }
    const std::optional<uint16_t> base = symbols->addressOf(name);
    if (!base) {
        error = "No label called '" + name + "' in this program.";
        return false;
    }
    out = {name, int(offset), uint16_t(*base + offset)};
    return true;
}

bool resolveMemoryTarget(MemoryTarget& target, const SymbolTable* symbols) {
    if (target.name.empty()) return true;
    const std::optional<uint16_t> base = symbols ? symbols->addressOf(target.name) : std::nullopt;
    target.resolved = base.has_value();
    if (!base) return false;
    target.addr = uint16_t(*base + target.offset);
    return true;
}

std::string describeMemoryTarget(const MemoryTarget& target) {
    if (target.name.empty()) {
        char text[16];
        std::snprintf(text, sizeof text, "$%04X", target.addr);
        return text;
    }
    if (target.offset == 0) return target.name;
    return target.name + (target.offset > 0 ? "+" : "-") + std::to_string(target.offset > 0 ? target.offset : -target.offset);
}

void MemoryMarks::reset(const cobble::Machine& machine) {
    for (uint16_t a = kStart; a < kEnd; ++a) baseline_[size_t(a - kStart)] = machine.peek(a);
    changed_.assign(changed_.size(), false);
    count_ = 0;
}

void MemoryMarks::stopped(const cobble::Machine& machine) {
    count_ = 0;
    for (uint16_t a = kStart; a < kEnd; ++a) {
        const uint8_t now = machine.peek(a);
        const bool differs = now != baseline_[size_t(a - kStart)];
        changed_[size_t(a - kStart)] = differs;
        if (differs) ++count_;
        baseline_[size_t(a - kStart)] = now;
    }
}

void MemoryMarks::resumed() {
    changed_.assign(changed_.size(), false);
    count_ = 0;
}
