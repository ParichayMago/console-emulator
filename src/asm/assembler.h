// cobble-asm: assembler for the Cobble CPU (syntax in docs/assembler.md).
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace cobble {

struct Diagnostic {
    std::string file;
    int line = 0;  // 1-based; 0 when the problem is with the whole file
    std::string message;
};

struct AsmResult {
    bool ok = false;
    std::vector<uint8_t> rom;          // ROM image starting at $0000
    std::string title;                 // from .title, empty if none
    std::vector<std::string> errors;   // "file:line: message"
    std::vector<Diagnostic> diagnostics;  // the same errors, one entry each
    // Every file the assembly read or tried to read (the source itself, .include and .incbin files),
    // in the order first needed and including ones that could not be read, so a caller knows which
    // files a rebuild depends on even when the build failed.
    std::vector<std::string> dependencies;
    std::map<std::string, int64_t> symbols;
    // The names in `symbols` that are labels (an address), not constants. Local labels are listed
    // as "routine@name", the way they appear in `symbols`.
    std::set<std::string> labels;
    // The space reserved in .ram by each .ds, by its first address: the variables and their sizes.
    std::map<uint16_t, int> ramBlocks;
};

// Assembles a source file; .include and .incbin paths are relative to the including file.
AsmResult assembleFile(const std::string& path);

// Assembles source text. name is used in messages; baseDir resolves .include and .incbin.
AsmResult assembleSource(const std::string& source, const std::string& name = "<source>",
                         const std::string& baseDir = ".");

// A source file assembled into a complete .cob file.
struct CartridgeBuild {
    bool ok = false;
    std::vector<uint8_t> file;               // the .cob file; empty unless ok
    std::string title;                       // the title written to the cartridge header
    std::vector<std::string> errors;         // "file:line: message"
    std::vector<Diagnostic> diagnostics;
    std::vector<std::string> dependencies;   // see AsmResult
    std::map<std::string, int64_t> symbols;
    std::set<std::string> labels;            // see AsmResult
    std::map<uint16_t, int> ramBlocks;       // see AsmResult
};

// assembleFile plus the cartridge header. The title is titleOverride, else .title, else the file's
// name without its extension; an empty program is an error.
CartridgeBuild buildCartridgeFromSource(const std::string& path, const std::string& titleOverride = "");

}  // namespace cobble
