#include "breakpoints.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace {

std::string trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

// "$02A4" or "0x02A4".
constexpr uint16_t kFirstDataAddress = 0xA000;  // work RAM, video memory and I/O: nothing runs from here

bool parseAddress(const std::string& text, uint16_t& out, bool& tooBig) {
    size_t i = 0;
    if (!text.empty() && text[0] == '$') i = 1;
    else if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) i = 2;
    else return false;
    if (i >= text.size()) return false;
    unsigned long value = 0;
    for (; i < text.size(); ++i) {
        if (!std::isxdigit(static_cast<unsigned char>(text[i]))) return false;
        value = value * 16 + unsigned(std::isdigit(static_cast<unsigned char>(text[i])) ? text[i] - '0'
                                                                                        : std::tolower(text[i]) - 'a' + 10);
        if (value > 0xFFFF) {
            tooBig = true;
            return false;
        }
    }
    out = uint16_t(value);
    return true;
}

}  // namespace

bool Breakpoints::add(const std::string& rawText, const SymbolTable* symbols, std::string& error) {
    const std::string text = trim(rawText);
    error.clear();
    if (text.empty()) {
        error = "Type a label name or an address such as $02A4.";
        return false;
    }

    uint16_t addr = 0;
    bool tooBig = false;
    if (parseAddress(text, addr, tooBig)) {
        const bool watch = addr >= kFirstDataAddress;
        for (Breakpoint& b : list_) {
            if (b.name.empty() && b.addr == addr && b.watch == watch) {
                b.enabled = true;
                return true;
            }
        }
        Breakpoint b;
        b.addr = addr;
        b.watch = watch;
        list_.push_back(b);
        return true;
    }
    if (tooBig) {
        error = "'" + text + "' is beyond the 16-bit address space.";
        return false;
    }

    if (!symbols || symbols->empty()) {
        error = "No names to look up: open the game from its .asm file, or type an address such as $02A4.";
        return false;
    }
    const std::optional<uint16_t> found = symbols->addressOf(text);
    if (!found) {
        error = "No label called '" + text + "' in this program.";
        return false;
    }
    const bool watch = *found >= kFirstDataAddress;
    for (Breakpoint& b : list_) {
        if (b.name == text && b.watch == watch) {
            b.enabled = true;
            return true;
        }
    }
    Breakpoint b;
    b.name = text;
    b.addr = *found;
    b.watch = watch;
    list_.push_back(b);
    return true;
}

void Breakpoints::toggleAt(uint16_t addr, const SymbolTable* symbols) {
    for (size_t i = 0; i < list_.size(); ++i) {
        if (!list_[i].watch && list_[i].resolved && list_[i].addr == addr) {
            list_.erase(list_.begin() + long(i));
            return;
        }
    }
    Breakpoint b;
    b.addr = addr;
    if (symbols) {
        const std::vector<std::string> names = symbols->labelsAt(addr);
        if (!names.empty()) b.name = names.front();
    }
    list_.push_back(b);
}

const Breakpoint* Breakpoints::activeAt(uint16_t addr) const {
    for (const Breakpoint& b : list_) {
        if (!b.watch && b.active() && b.addr == addr) return &b;
    }
    return nullptr;
}

const Breakpoint* Breakpoints::activeWatchAt(uint16_t addr) const {
    for (const Breakpoint& b : list_) {
        if (b.watch && b.active() && b.addr == addr) return &b;
    }
    return nullptr;
}

const Breakpoint* Breakpoints::anyAt(uint16_t addr) const {
    for (const Breakpoint& b : list_) {
        if (!b.watch && b.resolved && b.addr == addr) return &b;
    }
    return nullptr;
}

void Breakpoints::setEnabled(size_t index, bool enabled) {
    if (index < list_.size()) list_[index].enabled = enabled;
}

void Breakpoints::remove(size_t index) {
    if (index < list_.size()) list_.erase(list_.begin() + long(index));
}

void Breakpoints::resolve(const SymbolTable* symbols) {
    for (Breakpoint& b : list_) {
        if (b.name.empty()) continue;
        const std::optional<uint16_t> found = symbols ? symbols->addressOf(b.name) : std::nullopt;
        b.resolved = found.has_value();
        if (found) b.addr = *found;
    }
}

std::vector<uint16_t> Breakpoints::activeAddresses() const {
    std::vector<uint16_t> out;
    for (const Breakpoint& b : list_) {
        if (!b.watch && b.active() && std::find(out.begin(), out.end(), b.addr) == out.end()) out.push_back(b.addr);
    }
    return out;
}

std::vector<uint16_t> Breakpoints::activeWatchAddresses() const {
    std::vector<uint16_t> out;
    for (const Breakpoint& b : list_) {
        if (b.watch && b.active() && std::find(out.begin(), out.end(), b.addr) == out.end()) out.push_back(b.addr);
    }
    return out;
}

std::string Breakpoints::place(const Breakpoint& b) {
    char addr[16];
    std::snprintf(addr, sizeof addr, "$%04X", b.addr);
    return b.name.empty() ? std::string(addr) : b.name + " (" + addr + ")";
}

std::string Breakpoints::describe(const Breakpoint& b) {
    return b.watch ? "write " + place(b) : place(b);
}
