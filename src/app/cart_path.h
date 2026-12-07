// What kind of file the user opened.
#pragma once

#include <string>

// True for an assembly source file (.asm, any letter case), which is built and then run, as opposed
// to a ready-made .cob cartridge.
bool isAssemblySource(const std::string& path);

// How to show `file` in a list of build errors: relative to the folder of the source file being
// built when it lies inside that folder ("player.inc", "gfx/tiles.inc"), otherwise unchanged.
std::string relativeToFolderOf(const std::string& file, const std::string& sourcePath);

// True when both paths name the same existing file, however each is written (relative or absolute,
// through a symbolic link, with "./" or "..") and false if either is empty or does not exist. How the
// front end tells reopening the game it is running (a reset, a reload, a rebuild, the recent list)
// from switching to another game.
bool sameCartridgeFile(const std::string& a, const std::string& b);
