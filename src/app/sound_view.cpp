#include "sound_view.h"

#include <cstdio>
#include <string>

namespace {

std::string format(const char* fmt, int a = 0, int b = 0) {
    char text[96];
    std::snprintf(text, sizeof text, fmt, a, b);
    return text;
}

}  // namespace

SoundView describeSound(const cobble::Machine& machine) {
    using namespace cobble::io;
    const int freq = machine.peek(kSndFreq) | (machine.peek(kSndFreq + 1) << 8);
    const int vol = machine.peek(kSndVol) & 15;
    const int len = machine.peek(kSndLen);
    const int decay = machine.peek(kSndDecay);

    SoundView v;
    v.audible = len > 0 && freq > 0 && vol > 0;
    v.levels = format("Sound %5d Hz  vol %2d  ", freq, vol) + std::string(size_t(vol), '#') + std::string(size_t(15 - vol), '.');

    const std::string framesLeft = std::to_string(len) + (len == 1 ? " frame left" : " frames left");
    if (v.audible) {
        v.status = "playing, " + framesLeft;
        if (decay > 0) v.status += decay == 1 ? ", vol -1 every frame" : format(", vol -1 every %d frames", decay);
    } else if (len == 0) {
        v.status = vol == 0 && decay > 0 ? "quiet: length ended, volume faded to 0" : "quiet: length 0 (tone over)";
    } else if (vol == 0) {
        v.status = (decay > 0 ? "quiet: volume faded to 0, " : "quiet: volume 0, ") + framesLeft;
    } else {
        v.status = "quiet: pitch 0, " + framesLeft;
    }
    return v;
}
