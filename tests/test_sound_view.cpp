// The CPU panel's sound readout: pitch and volume now, and why the channel is quiet when it is.
#include "helpers.h"
#include "sound_view.h"

namespace {

std::unique_ptr<cobble::Machine> idle() { return test::machineFromAsm("@l: BRA @l"); }

void tone(cobble::Machine& m, int hz, int vol, int len, int decay = 0) {
    m.write(0xFF40, uint8_t(hz));
    m.write(0xFF41, uint8_t(hz >> 8));
    m.write(0xFF42, uint8_t(vol));
    m.write(0xFF44, uint8_t(decay));
    m.write(0xFF43, uint8_t(len));
}

}  // namespace

TEST_CASE("sound view: a fresh console is quiet") {
    auto m = idle();
    const SoundView v = describeSound(*m);
    CHECK_FALSE(v.audible);
    CHECK(v.levels == "Sound     0 Hz  vol  0  ...............");
    CHECK(v.status == "quiet: length 0 (tone over)");
}

TEST_CASE("sound view: shows pitch, volume, frames left and the fade while playing") {
    auto m = idle();
    tone(*m, 988, 10, 10, 1);
    SoundView v = describeSound(*m);
    CHECK(v.audible);
    CHECK(v.levels == "Sound   988 Hz  vol 10  ##########.....");
    CHECK(v.status == "playing, 10 frames left, vol -1 every frame");

    tone(*m, 440, 15, 1, 3);
    v = describeSound(*m);
    CHECK(v.levels == "Sound   440 Hz  vol 15  ###############");
    CHECK(v.status == "playing, 1 frame left, vol -1 every 3 frames");

    tone(*m, 440, 4, 7);
    CHECK(describeSound(*m).status == "playing, 7 frames left");
}

TEST_CASE("sound view: follows a fading tone frame by frame until it goes quiet, and says why") {
    auto m = idle();
    m->runFrame();
    tone(*m, 988, 3, 6, 1);
    std::vector<std::string> seen;
    std::vector<bool> audible;
    for (int f = 0; f < 5; ++f) {
        m->runFrame();
        const SoundView v = describeSound(*m);
        seen.push_back(v.status);
        audible.push_back(v.audible);
    }
    CHECK(audible == std::vector<bool>{true, true, false, false, false});
    CHECK(seen[0] == "playing, 5 frames left, vol -1 every frame");
    CHECK(seen[1] == "playing, 4 frames left, vol -1 every frame");
    CHECK(seen[2] == "quiet: volume faded to 0, 3 frames left");
    CHECK(seen[4] == "quiet: volume faded to 0, 1 frame left");
    m->runFrame();
    CHECK(describeSound(*m).status == "quiet: length ended, volume faded to 0");
    CHECK(describeSound(*m).levels == "Sound   988 Hz  vol  0  ...............");  // the pitch stays visible
}

TEST_CASE("sound view: each way of being quiet is named") {
    auto m = idle();
    tone(*m, 988, 0, 5);
    CHECK(describeSound(*m).status == "quiet: volume 0, 5 frames left");
    tone(*m, 0, 8, 5);
    CHECK(describeSound(*m).status == "quiet: pitch 0, 5 frames left");
    tone(*m, 988, 8, 0);
    CHECK(describeSound(*m).status == "quiet: length 0 (tone over)");
}

TEST_CASE("sound view: reading it changes nothing") {
    auto m = idle();
    tone(*m, 988, 8, 5, 2);
    const uint64_t cycles = m->totalCycles();
    describeSound(*m);
    describeSound(*m);
    CHECK(m->totalCycles() == cycles);
    CHECK(m->peek(0xFF42) == 8);
    CHECK(m->peek(0xFF43) == 5);
}
