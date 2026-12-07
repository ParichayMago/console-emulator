// What kind of file the user opened.
#pragma once

#include <string>

// True for an assembly source file (.asm, any letter case), which is built and then run, as opposed
// to a ready-made .cob cartridge.
bool isAssemblySource(const std::string& path);

// How to show `file` in a list of build errors: relative to the folder of the source file being
// built when it lies inside that folder ("player.inc", "gfx/tiles.inc"), otherwise unchanged.
std::string relativeToFolderOf(const std::string& file, const std::string& sourcePath);
