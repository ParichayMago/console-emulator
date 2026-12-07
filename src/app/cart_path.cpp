#include "cart_path.h"

#include <cctype>
#include <filesystem>
#include <system_error>

bool isAssemblySource(const std::string& path) {
    const std::string ext = ".asm";
    if (path.size() <= ext.size()) return false;
    for (size_t i = 0; i < ext.size(); ++i) {
        const char c = path[path.size() - ext.size() + i];
        if (std::tolower(static_cast<unsigned char>(c)) != ext[i]) return false;
    }
    return true;
}

std::string relativeToFolderOf(const std::string& file, const std::string& sourcePath) {
    namespace fs = std::filesystem;
    fs::path base = fs::path(sourcePath).parent_path();
    if (base.empty()) base = ".";
    const fs::path rel = fs::path(file).lexically_normal().lexically_relative(base.lexically_normal());
    if (rel.empty() || rel == "." || *rel.begin() == "..") return file;
    return rel.string();
}

bool sameCartridgeFile(const std::string& a, const std::string& b) {
    if (a.empty() || b.empty()) return false;
    if (a == b) return true;
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) && !ec;
}
