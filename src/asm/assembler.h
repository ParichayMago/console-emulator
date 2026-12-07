// cobble-asm: assembler for the Cobble CPU (syntax in docs/assembler.md).
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace cobble {

struct AsmResult {
    bool ok = false;
    std::vector<uint8_t> rom;          // ROM image starting at $0000
    std::string title;                 // from .title, empty if none
    std::vector<std::string> errors;   // "file:line: message"
    std::map<std::string, int64_t> symbols;
};

// Assembles a source file; .include and .incbin paths are relative to the including file.
AsmResult assembleFile(const std::string& path);

// Assembles source text. name is used in messages; baseDir resolves .include and .incbin.
AsmResult assembleSource(const std::string& source, const std::string& name = "<source>",
                         const std::string& baseDir = ".");

}  // namespace cobble
