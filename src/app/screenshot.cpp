#include "screenshot.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <vector>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

namespace fs = std::filesystem;

std::string nextScreenshotPath(const std::string& cartPath, std::time_t when) {
    const fs::path cart(cartPath);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y-%m-%d-%H%M%S", std::localtime(&when));
    const std::string base = cart.stem().string() + "-" + stamp;
    std::error_code ec;
    fs::path candidate = cart.parent_path() / (base + ".png");
    for (int n = 2; fs::exists(candidate, ec); ++n) {
        candidate = cart.parent_path() / (base + "-" + std::to_string(n) + ".png");
    }
    return candidate.string();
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
