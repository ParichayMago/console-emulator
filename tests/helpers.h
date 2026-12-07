#pragma once

#include <doctest/doctest.h>

#include <sys/resource.h>

#include <csignal>
#include <memory>
#include <string>
#include <vector>

#include "assembler.h"
#include "cartridge.h"
#include "machine.h"

namespace test {

inline std::string joinErrors(const cobble::AsmResult& r) {
    std::string s;
    for (const auto& e : r.errors) s += e + "\n";
    return s;
}

inline std::vector<uint8_t> assemble(const std::string& source) {
    const cobble::AsmResult r = cobble::assembleSource(source);
    INFO(joinErrors(r));
    REQUIRE(r.ok);
    return r.rom;
}

inline std::unique_ptr<cobble::Machine> machineFromRom(std::vector<uint8_t> rom) {
    cobble::Cartridge cart;
    cart.rom = std::move(rom);
    auto m = std::make_unique<cobble::Machine>();
    m->insertCartridge(cart);
    return m;
}

// Assembles a program whose code starts right after the two vectors. The reset vector points at
// the first line of `body`; the vblank vector at a label `vblank` if the body defines one.
inline std::unique_ptr<cobble::Machine> machineFromAsm(const std::string& body, bool hasVblank = false) {
    const std::string src = std::string("        .org 0\n        .dw main\n        .dw ") +
                            (hasVblank ? "vblank" : "0") + "\nmain:\n" + body + "\n";
    return machineFromRom(assemble(src));
}

// Steps until the CPU halts or faults (or a step limit is reached).
inline void runUntilHalt(cobble::Machine& m, int maxSteps = 100000) {
    for (int i = 0; i < maxSteps && !m.cpu.halted && !m.cpu.faulted; ++i) m.stepInstruction();
}

inline uint32_t paletteColour(int index) { return cobble::paletteToArgb(cobble::kDefaultPalette[size_t(index)]); }

inline uint32_t pixel(const cobble::Machine& m, int x, int y) {
    return m.frame()[size_t(y * cobble::kScreenWidth + x)];
}

// While alive, no file this process writes can grow past `bytes`: a write that would is refused with "File
// too large", as on a full disk, instead of the process being killed.
struct FileSizeLimit {
    rlimit saved{};
    void (*savedHandler)(int) = SIG_DFL;
    explicit FileSizeLimit(rlim_t bytes) {
        getrlimit(RLIMIT_FSIZE, &saved);
        savedHandler = std::signal(SIGXFSZ, SIG_IGN);
        rlimit limit = saved;
        limit.rlim_cur = bytes;
        setrlimit(RLIMIT_FSIZE, &limit);
    }
    ~FileSizeLimit() {
        setrlimit(RLIMIT_FSIZE, &saved);
        std::signal(SIGXFSZ, savedHandler);
    }
};

}  // namespace test
