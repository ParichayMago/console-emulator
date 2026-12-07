// Cartridge (.cob) files (docs/cobble.md, section 6).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cobble {

constexpr size_t kCartHeaderSize = 64;
constexpr size_t kMinRomSize = 4;
constexpr size_t kMaxRomSize = 0xA000;  // 40 KiB, $0000-$9FFF
constexpr uint8_t kCartVersion = 1;
constexpr size_t kCartTitleSize = 32;

struct Cartridge {
    std::string title;
    std::vector<uint8_t> rom;
    std::vector<std::string> warnings;  // problems that do not stop the game from running
};

uint16_t romChecksum(const std::vector<uint8_t>& rom);

// Parses a whole .cob file. On failure returns false and sets error.
bool parseCartridge(const std::vector<uint8_t>& file, Cartridge& out, std::string& error);

// Reads and parses a .cob file from disk.
bool loadCartridgeFile(const std::string& path, Cartridge& out, std::string& error);

// Builds a .cob file from a ROM image (title is truncated to 32 bytes). ROM images shorter than
// 4 bytes are padded with $FF; the caller must keep rom.size() <= kMaxRomSize.
std::vector<uint8_t> buildCartridge(const std::string& title, std::vector<uint8_t> rom);

}  // namespace cobble
