// cobble-asm: assembles a Cobble program into a .cob cartridge file.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include "assembler.h"
#include "cartridge.h"

namespace {

void usage(FILE* to) {
    std::fprintf(to,
                 "usage: cobble-asm [options] input.asm -o output.cob\n"
                 "\n"
                 "options:\n"
                 "  -o FILE        cartridge file to write (required)\n"
                 "  --title TEXT   cartridge title (overrides .title; default: input file name)\n"
                 "  --symbols FILE also write every symbol and its value, one per line\n"
                 "  -h, --help     show this help\n");
}

std::string stem(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    const size_t dot = name.find_last_of('.');
    return dot == std::string::npos || dot == 0 ? name : name.substr(0, dot);
}

}  // namespace

int main(int argc, char** argv) {
    std::string input, output, title, symbols;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&]() -> std::string {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "cobble-asm: %s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") {
            usage(stdout);
            return 0;
        } else if (a == "-o") {
            output = value();
        } else if (a == "--title") {
            title = value();
        } else if (a == "--symbols") {
            symbols = value();
        } else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "cobble-asm: unknown option %s\n", a.c_str());
            usage(stderr);
            return 2;
        } else if (input.empty()) {
            input = a;
        } else {
            std::fprintf(stderr, "cobble-asm: only one input file is allowed\n");
            return 2;
        }
    }
    if (input.empty() || output.empty()) {
        usage(stderr);
        return 2;
    }

    const cobble::AsmResult res = cobble::assembleFile(input);
    for (const std::string& e : res.errors) std::fprintf(stderr, "%s\n", e.c_str());
    if (!res.ok) {
        std::fprintf(stderr, "cobble-asm: %zu error(s), no cartridge written\n", res.errors.size());
        return 1;
    }
    if (res.rom.size() < cobble::kMinRomSize) {
        std::fprintf(stderr, "%s: program is empty; it needs at least the reset and vblank vectors\n", input.c_str());
        return 1;
    }
    if (title.empty()) title = res.title.empty() ? stem(input) : res.title;
    if (title.size() > cobble::kCartTitleSize) title.resize(cobble::kCartTitleSize);

    const std::vector<uint8_t> file = cobble::buildCartridge(title, res.rom);
    std::ofstream out(output, std::ios::binary);
    out.write(reinterpret_cast<const char*>(file.data()), std::streamsize(file.size()));
    if (!out) {
        std::fprintf(stderr, "cobble-asm: cannot write %s\n", output.c_str());
        return 1;
    }

    if (!symbols.empty()) {
        std::ofstream sym(symbols);
        for (const auto& [name, value] : res.symbols) {
            char buf[32];
            std::snprintf(buf, sizeof buf, "$%04llX ", static_cast<unsigned long long>(value & 0xFFFF));
            sym << buf << name << "\n";
        }
        if (!sym) {
            std::fprintf(stderr, "cobble-asm: cannot write %s\n", symbols.c_str());
            return 1;
        }
    }
    return 0;
}
