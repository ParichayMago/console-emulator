#include "cartridge.h"

#include <cstdio>
#include <fstream>
#include <iterator>

namespace cobble {

uint16_t romChecksum(const std::vector<uint8_t>& rom) {
    uint32_t sum = 0;
    for (uint8_t b : rom) sum += b;
    return uint16_t(sum);
}

bool parseCartridge(const std::vector<uint8_t>& file, Cartridge& out, std::string& error) {
    out = Cartridge{};
    if (file.size() < kCartHeaderSize) {
        error = "file is too short to be a Cobble cartridge (" + std::to_string(file.size()) + " bytes)";
        return false;
    }
    if (file[0] != 'C' || file[1] != 'O' || file[2] != 'B' || file[3] != 'L') {
        error = "not a Cobble cartridge (magic is not \"COBL\")";
        return false;
    }
    if (file[4] != kCartVersion) {
        error = "unsupported cartridge format version " + std::to_string(file[4]);
        return false;
    }
    const size_t romSize = size_t(file[6] | (file[7] << 8));
    if (romSize < kMinRomSize || romSize > kMaxRomSize) {
        error = "ROM size " + std::to_string(romSize) + " is outside 4..40960 bytes";
        return false;
    }
    if (file.size() < kCartHeaderSize + romSize) {
        error = "file is truncated: header says " + std::to_string(romSize) + " ROM bytes but only " +
                std::to_string(file.size() - kCartHeaderSize) + " follow";
        return false;
    }

    out.rom.assign(file.begin() + kCartHeaderSize, file.begin() + kCartHeaderSize + romSize);
    for (size_t i = 16; i < 16 + kCartTitleSize && file[i] != 0; ++i) out.title += char(file[i]);

    const uint16_t stored = uint16_t(file[8] | (file[9] << 8));
    const uint16_t actual = romChecksum(out.rom);
    if (stored != actual) {
        char buf[96];
        std::snprintf(buf, sizeof buf, "checksum mismatch: header says $%04X, ROM sums to $%04X", stored, actual);
        out.warnings.push_back(buf);
    }
    if (file[5] != 0) out.warnings.push_back("flags byte is not zero");
    bool reservedClear = true;
    for (size_t i = 10; i < 16; ++i) reservedClear &= file[i] == 0;
    for (size_t i = 48; i < 64; ++i) reservedClear &= file[i] == 0;
    if (!reservedClear) out.warnings.push_back("reserved header bytes are not zero");
    if (file.size() > kCartHeaderSize + romSize) {
        out.warnings.push_back(std::to_string(file.size() - kCartHeaderSize - romSize) +
                               " extra bytes after the ROM image were ignored");
    }
    return true;
}

bool loadCartridgeFile(const std::string& path, Cartridge& out, std::string& error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        error = "cannot open " + path;
        return false;
    }
    std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) {
        error = "error reading " + path;
        return false;
    }
    return parseCartridge(data, out, error);
}

std::vector<uint8_t> buildCartridge(const std::string& title, std::vector<uint8_t> rom) {
    while (rom.size() < kMinRomSize) rom.push_back(0xFF);
    std::vector<uint8_t> file(kCartHeaderSize, 0);
    file[0] = 'C';
    file[1] = 'O';
    file[2] = 'B';
    file[3] = 'L';
    file[4] = kCartVersion;
    file[6] = uint8_t(rom.size());
    file[7] = uint8_t(rom.size() >> 8);
    const uint16_t sum = romChecksum(rom);
    file[8] = uint8_t(sum);
    file[9] = uint8_t(sum >> 8);
    for (size_t i = 0; i < title.size() && i < kCartTitleSize; ++i) file[16 + i] = uint8_t(title[i]);
    file.insert(file.end(), rom.begin(), rom.end());
    return file;
}

}  // namespace cobble
