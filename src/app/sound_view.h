// What the CPU panel shows about the sound channel (docs/cobble.md section 4.6): the pitch and volume as
// they are now, and, when nothing can be heard, why not.
#pragma once

#include <string>

#include "machine.h"

struct SoundView {
    bool audible = false;  // the channel is making sound at this moment
    std::string levels;    // "Sound  988 Hz  vol 10  ##########....."
    std::string status;    // "playing, 4 frames left, vol -1 every frame" or "quiet: faded out ..."
};

// Reads the sound registers without side effects, so it can be called while stepping.
SoundView describeSound(const cobble::Machine& machine);
