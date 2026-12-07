#include "screenshot.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

#include "machine.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace fs = std::filesystem;

std::string nextSiblingPath(const std::string& cartPath, const std::string& label, const std::string& extension,
                            std::time_t when) {
    const fs::path cart(cartPath);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", std::localtime(&when));
    const std::string base = cart.stem().string() + label + "-" + stamp;
    std::error_code ec;
    fs::path candidate = cart.parent_path() / (base + extension);
    for (int n = 2; fs::exists(candidate, ec); ++n) {
        candidate = cart.parent_path() / (base + "-" + std::to_string(n) + extension);
    }
    return candidate.string();
}

std::string nextScreenshotPath(const std::string& cartPath, std::time_t when) {
    return nextSiblingPath(cartPath, "", ".png", when);
}

std::string nextTilesPath(const std::string& cartPath, std::time_t when) {
    return nextSiblingPath(cartPath, "-tiles", ".png", when);
}

std::vector<uint32_t> tileSheet(const std::function<uint8_t(uint16_t)>& peek) {
    std::vector<uint32_t> sheet(size_t(kTileSheetWidth) * size_t(kTileSheetHeight));
    for (int tile = 0; tile < 256; ++tile) {
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                const uint8_t byte = peek(uint16_t(0xC000 + tile * 32 + y * 4 + x / 2));
                const int index = x % 2 == 0 ? byte >> 4 : byte & 15;
                const size_t px = size_t((tile / 16) * 8 + y) * kTileSheetWidth + size_t((tile % 16) * 8 + x);
                sheet[px] = cobble::paletteToArgb(cobble::kDefaultPalette[size_t(index)]);
            }
        }
    }
    return sheet;
}

bool writePng(const std::string& path, const uint32_t* argb, int width, int height, std::string& error) {
    std::vector<uint8_t> rgb(size_t(width) * size_t(height) * 3);
    for (size_t i = 0; i < size_t(width) * size_t(height); ++i) {
        rgb[3 * i + 0] = uint8_t(argb[i] >> 16);
        rgb[3 * i + 1] = uint8_t(argb[i] >> 8);
        rgb[3 * i + 2] = uint8_t(argb[i]);
    }
    errno = 0;
    if (!stbi_write_png(path.c_str(), width, height, 3, rgb.data(), width * 3)) {
        error = errno ? std::strerror(errno) : "could not write the PNG file";
        return false;
    }
    return true;
}
