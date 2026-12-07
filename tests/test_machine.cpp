// Memory map, timing, interrupts, I/O registers, DMA and video (docs/cobble.md sections 1.4, 2-5).
#include "helpers.h"

using cobble::Machine;
using test::machineFromAsm;
using test::paletteColour;
using test::pixel;

namespace {

// A program that just waits forever, so tests can set up memory and look at frames.
std::unique_ptr<Machine> idleMachine() { return machineFromAsm("@w: HALT\n BRA @w"); }

// Two frames: the first frame after reset composed line 0 before the test touched memory.
void showFrame(Machine& m) {
    m.runFrame();
    m.runFrame();
}

void fillTile(Machine& m, int tile, uint8_t colour) {
    for (int i = 0; i < 32; ++i) m.write(uint16_t(0xC000 + tile * 32 + i), uint8_t(colour << 4 | colour));
}

}  // namespace

TEST_CASE("memory map") {
    auto m = test::machineFromRom({0x10, 0x00, 0x00, 0x00, 0xAB});
    CHECK(m->read(0x0004) == 0xAB);
    m->write(0x0004, 0x00);
    CHECK(m->read(0x0004) == 0xAB);   // ROM is read-only
    CHECK(m->read(0x0005) == 0xFF);   // past the ROM image
    CHECK(m->read(0x9FFF) == 0xFF);
    m->write(0xA000, 0x12);
    m->write(0xBFFF, 0x34);
    CHECK(m->read(0xA000) == 0x12);
    CHECK(m->read(0xBFFF) == 0x34);
    m->write(0xC000, 0x56);
    m->write(0xE51F, 0xFF);
    CHECK(m->read(0xC000) == 0x56);
    CHECK(m->read(0xE51F) == 0x0F);   // palette high byte keeps only red
    m->write(0xE520, 0x99);
    CHECK(m->read(0xE520) == 0xFF);   // unmapped
    CHECK(m->read(0xFEFF) == 0xFF);
    CHECK(m->read(0xFF01) == 0xFF);   // unused I/O
    CHECK(m->read(0xFF45) == 0xFF);   // reserved for more sound
    CHECK(m->read(0xFF7F) == 0xFF);
}

TEST_CASE("reset state") {
    auto m = idleMachine();
    CHECK(m->read(cobble::io::kVctrl) == 0x03);
    CHECK(m->read(cobble::io::kScx) == 0);
    CHECK(m->read(cobble::io::kIrq) == 0);
    for (int i = 0; i < 16; ++i) {
        const uint16_t v = uint16_t(m->read(uint16_t(0xE500 + 2 * i)) | (m->read(uint16_t(0xE501 + 2 * i)) << 8));
        CHECK(v == cobble::kDefaultPalette[size_t(i)]);
    }
}

TEST_CASE("frame timing: 160 lines of 400 cycles") {
    auto m = machineFromAsm("@l: BRA @l");  // 3 cycles per instruction
    m->runFrame();
    CHECK(m->line() == 128);
    const uint64_t first = m->totalCycles();
    CHECK(first >= 128 * 400);
    CHECK(first < 128 * 400 + 3);
    m->runFrame();
    const uint64_t second = m->totalCycles() - first;
    CHECK(second > 64000 - 3);
    CHECK(second < 64000 + 3);
    CHECK(m->framesCompleted() == 2);
}

TEST_CASE("HALT waits for the start of vertical blank") {
    auto m = machineFromAsm("HALT\n LD r0, [$FF04]\n LD r1, [$FF09]\n HALT");
    test::runUntilHalt(*m);
    while (m->cpu.halted) m->stepInstruction();
    test::runUntilHalt(*m);
    CHECK(m->cpu.r[0] == 128);
    CHECK(m->cpu.r[1] == 1);
    CHECK(m->irqPending());  // interrupts disabled: the request stays pending
}

TEST_CASE("vblank interrupt") {
    auto m = machineFromAsm(R"(
        LD r0, #0
        ST [$A000], r0
        SEC
        EI
@loop:  HALT
        BRA @loop
vblank:
        PUSH r0
        LD r0, [$A000]
        INC r0
        ST [$A000], r0
        LD r0, [$FF06]
        ST [$A001], r0
        POP r0
        RETI
    )", true);
    // runFrame stops at the start of vblank, before the handler runs, so four frames run three handlers.
    for (int i = 0; i < 4; ++i) m->runFrame();
    CHECK(m->peek(0xA000) == 3);
    CHECK(m->peek(0xA001) == 0);       // pending was cleared when the interrupt was taken
    CHECK(m->cpu.flag(cobble::Cpu::I));  // RETI restored I
    CHECK(m->cpu.flag(cobble::Cpu::C));  // and the other flags
    CHECK(m->cpu.sp == 0xC000);
}

TEST_CASE("a pending vblank can be cleared through IRQ") {
    auto m = machineFromAsm("HALT\n LD r0, [$FF06]\n LD r1, #1\n ST [$FF06], r1\n LD r2, [$FF06]\n NOP\n HALT");
    test::runUntilHalt(*m);
    while (m->cpu.halted) m->stepInstruction();
    test::runUntilHalt(*m);
    CHECK(m->cpu.r[0] == 1);
    CHECK(m->cpu.r[2] == 0);
}

TEST_CASE("controller") {
    auto m = machineFromAsm("LD r0, [$FF00]\n HALT");
    m->setPad(cobble::kPadLeft | cobble::kPadA | cobble::kPadStart);
    test::runUntilHalt(*m);
    CHECK(m->cpu.r[0] == 0x94);
}

TEST_CASE("RAND follows the documented shift register") {
    auto m = idleMachine();
    uint16_t s = 0xACE1;
    for (int i = 0; i < 100; ++i) {
        s = uint16_t((s >> 1) ^ ((s & 1) ? 0xB400 : 0));
        CHECK(m->read(cobble::io::kRand) == uint8_t(s));
    }
    CHECK(m->peek(cobble::io::kRand) == uint8_t(s));  // peeking does not advance
    m->write(cobble::io::kRand, 0x5A);
    s ^= 0x5A5A;
    s = uint16_t((s >> 1) ^ ((s & 1) ? 0xB400 : 0));
    CHECK(m->read(cobble::io::kRand) == uint8_t(s));
}

TEST_CASE("DMA copy and fill") {
    auto m = test::machineFromRom({0x10, 0x00, 0x00, 0x00, 1, 2, 3, 4, 5});
    m->write(0xFF10, 0x04);  // source $0004
    m->write(0xFF11, 0x00);
    m->write(0xFF12, 0x00);  // destination $A000
    m->write(0xFF13, 0xA0);
    m->write(0xFF14, 5);
    m->write(0xFF15, 0);
    m->write(0xFF16, 1);
    for (int i = 0; i < 5; ++i) CHECK(m->peek(uint16_t(0xA000 + i)) == i + 1);
    CHECK(m->read(0xFF10) == 0x04);  // registers keep their values

    m->write(0xFF10, 0xEE);  // fill value
    m->write(0xFF12, 0x01);
    m->write(0xFF14, 3);
    m->write(0xFF16, 2);
    CHECK(m->peek(0xA000) == 1);
    CHECK(m->peek(0xA001) == 0xEE);
    CHECK(m->peek(0xA003) == 0xEE);
    CHECK(m->peek(0xA004) == 5);

    m->write(0xFF16, 7);  // unknown command: nothing
    CHECK(m->peek(0xA001) == 0xEE);
}

TEST_CASE("DMA stalls the CPU") {
    auto m = machineFromAsm(R"(
        LD r0, #0
        ST [$FF14], r0
        LD r0, #1
        ST [$FF15], r0      ; 256 bytes
        LD r0, #1
        ST [$FF16], r0      ; copy
        HALT
    )");
    for (int i = 0; i < 5; ++i) m->stepInstruction();
    const uint64_t before = m->totalCycles();
    CHECK(m->stepInstruction() == 4 + 512);
    CHECK(m->totalCycles() - before == 516);
}

TEST_CASE("debug output") {
    auto m = machineFromAsm("LD r0, #'h'\n ST [$FF20], r0\n LD r0, #'i'\n ST [$FF20], r0\n HALT");
    test::runUntilHalt(*m);
    CHECK(m->takeDebugOutput() == "hi");
    CHECK(m->takeDebugOutput().empty());
}

TEST_CASE("background tiles, nibble order and palette") {
    auto m = idleMachine();
    // Tile 1: first row = pixels 1,2,3,4,5,6,7,8
    m->write(0xC020, 0x12);
    m->write(0xC021, 0x34);
    m->write(0xC022, 0x56);
    m->write(0xC023, 0x78);
    m->write(0xE000 + 1, 1);  // map column 1, row 0
    m->write(0xE502, 0x0F);   // palette 1 = $F0F (magenta)
    m->write(0xE503, 0x0F);
    showFrame(*m);
    CHECK(pixel(*m, 0, 0) == paletteColour(0));
    CHECK(pixel(*m, 8, 0) == 0xFFFF00FFu);
    for (int i = 1; i < 8; ++i) CHECK(pixel(*m, 8 + i, 0) == paletteColour(i + 1));
    CHECK(pixel(*m, 8, 1) == paletteColour(0));
}

TEST_CASE("scrolling wraps around the 256x256 map") {
    auto m = idleMachine();
    fillTile(*m, 1, 4);
    m->write(0xE000 + 31 * 32 + 31, 1);  // bottom-right corner of the map
    m->write(cobble::io::kScx, 248);
    m->write(cobble::io::kScy, 248);
    showFrame(*m);
    CHECK(pixel(*m, 0, 0) == paletteColour(4));
    CHECK(pixel(*m, 7, 7) == paletteColour(4));
    CHECK(pixel(*m, 8, 0) == paletteColour(0));
    CHECK(pixel(*m, 0, 8) == paletteColour(0));
}

TEST_CASE("sprites") {
    auto m = idleMachine();
    // Tile 2: a single pixel of colour 6 at (0,0), colour 7 at (7,7)
    m->write(0xC040, 0x60);
    m->write(0xC05F, 0x07);
    fillTile(*m, 3, 5);
    auto sprite = [&](int n, int y, int x, int tile, int attr) {
        m->write(uint16_t(0xE400 + 4 * n), uint8_t(y));
        m->write(uint16_t(0xE401 + 4 * n), uint8_t(x));
        m->write(uint16_t(0xE402 + 4 * n), uint8_t(tile));
        m->write(uint16_t(0xE403 + 4 * n), uint8_t(attr));
    };

    SUBCASE("position is offset by 8 and colour 0 is transparent") {
        fillTile(*m, 0, 9);  // background: tile 0 everywhere, colour 9
        sprite(0, 18, 28, 2, 0);
        showFrame(*m);
        CHECK(pixel(*m, 20, 10) == paletteColour(6));
        CHECK(pixel(*m, 27, 17) == paletteColour(7));
        CHECK(pixel(*m, 21, 10) == paletteColour(9));
    }
    SUBCASE("flips") {
        sprite(0, 8, 8, 2, 1);    // flip X at (0,0)
        sprite(1, 8, 24, 2, 2);   // flip Y at (16,0)
        showFrame(*m);
        CHECK(pixel(*m, 7, 0) == paletteColour(6));
        CHECK(pixel(*m, 0, 7) == paletteColour(7));
        CHECK(pixel(*m, 16, 7) == paletteColour(6));
        CHECK(pixel(*m, 23, 0) == paletteColour(7));
    }
    SUBCASE("partly off the left and top edges") {
        sprite(0, 1, 1, 3, 0);  // top-left at (-7,-7): only (0,0) visible
        showFrame(*m);
        CHECK(pixel(*m, 0, 0) == paletteColour(5));
        CHECK(pixel(*m, 1, 0) == paletteColour(0));
        CHECK(pixel(*m, 0, 1) == paletteColour(0));
    }
    SUBCASE("X or Y of 0 hides a sprite") {
        sprite(0, 0, 50, 3, 0);
        sprite(1, 50, 0, 3, 0);
        showFrame(*m);
        for (int y = 0; y < cobble::kScreenHeight; ++y)
            for (int x = 0; x < cobble::kScreenWidth; ++x) REQUIRE(pixel(*m, x, y) == paletteColour(0));
    }
    SUBCASE("lower numbers are on top") {
        fillTile(*m, 4, 8);
        sprite(5, 20, 20, 4, 0);
        sprite(2, 20, 24, 3, 0);
        showFrame(*m);
        CHECK(pixel(*m, 12, 12) == paletteColour(8));  // only sprite 5
        CHECK(pixel(*m, 17, 12) == paletteColour(5));  // overlap: sprite 2 wins
    }
    SUBCASE("behind the background") {
        fillTile(*m, 1, 4);
        m->write(0xE000, 1);       // map (0,0) opaque colour 4, rest tile 0 (colour 0)
        sprite(0, 12, 12, 3, 4);   // covers (4..11, 4..11) behind background
        showFrame(*m);
        CHECK(pixel(*m, 5, 5) == paletteColour(4));   // background colour non-zero wins
        CHECK(pixel(*m, 9, 9) == paletteColour(5));   // background colour 0 lets the sprite show
    }
    SUBCASE("VCTRL turns layers off") {
        fillTile(*m, 0, 9);
        sprite(0, 18, 18, 3, 0);
        m->write(cobble::io::kVctrl, 0x01);
        showFrame(*m);
        CHECK(pixel(*m, 12, 12) == paletteColour(9));
        m->write(cobble::io::kVctrl, 0x02);
        showFrame(*m);
        CHECK(pixel(*m, 12, 12) == paletteColour(5));
        CHECK(pixel(*m, 0, 0) == paletteColour(0));
    }
}

TEST_CASE("lines are composed at their start, so mid-frame changes affect lines below") {
    // Wait for line 64, then scroll: the top half is unscrolled, the bottom half scrolled.
    auto m = machineFromAsm(R"(
@top:   HALT
        LD r1, #0
        ST [$FF02], r1
@wait:  LD r0, [$FF04]
        CMP r0, #64
        BNZ @wait
        LD r1, #8
        ST [$FF02], r1
        BRA @top
    )");
    fillTile(*m, 1, 4);
    m->write(0xE000 + 8 * 32 + 1, 1);  // map row 8 (y 64..71), column 1
    m->write(0xE000 + 0 * 32 + 1, 1);  // map row 0, column 1
    for (int i = 0; i < 3; ++i) m->runFrame();
    CHECK(pixel(*m, 8, 0) == paletteColour(4));   // unscrolled: column 1 at x 8
    CHECK(pixel(*m, 0, 66) == paletteColour(4));  // scrolled by 8 from line 65 on
}

TEST_CASE("palette conversion") {
    CHECK(cobble::paletteToArgb(0x000) == 0xFF000000u);
    CHECK(cobble::paletteToArgb(0xFFF) == 0xFFFFFFFFu);
    CHECK(cobble::paletteToArgb(0x25A) == 0xFF2255AAu);
}

namespace {

// Runs whole frames of an idle machine and returns the audio they made.
std::vector<int16_t> audioOf(cobble::Machine& m, int frames) {
    m.takeAudio();
    for (int i = 0; i < frames; ++i) m.runFrame();
    return m.takeAudio();
}

const char* kIdle = "@l: BRA @l";

// The first frame after reset is short (it ends at the first vblank), so run it before measuring.
std::unique_ptr<cobble::Machine> idleSoundMachine() {
    auto m = machineFromAsm(kIdle);
    m->runFrame();
    return m;
}

}  // namespace

TEST_CASE("sound: the registers read back what was written, and reset clears them") {
    auto m = machineFromAsm(kIdle);
    CHECK(m->read(0xFF40) == 0);
    CHECK(m->read(0xFF41) == 0);
    CHECK(m->read(0xFF42) == 0);
    CHECK(m->read(0xFF43) == 0);
    m->write(0xFF40, 0xB8);
    m->write(0xFF41, 0x01);
    m->write(0xFF42, 0xFA);
    m->write(0xFF43, 7);
    CHECK(m->read(cobble::io::kSndFreq) == 0xB8);
    CHECK(m->read(cobble::io::kSndFreq + 1) == 0x01);
    CHECK(m->read(cobble::io::kSndVol) == 0x0A);  // only bits 0-3
    CHECK(m->read(cobble::io::kSndLen) == 7);
    m->write(0xFF44, 0xF3);
    CHECK(m->read(cobble::io::kSndDecay) == 0xF3);
    m->reset();
    CHECK(m->read(0xFF44) == 0);
    CHECK(m->read(0xFF40) == 0);
    CHECK(m->read(0xFF41) == 0);
    CHECK(m->read(0xFF42) == 0);
    CHECK(m->read(0xFF43) == 0);
}

TEST_CASE("sound: a machine that never plays anything is silent, 800 samples a frame") {
    auto m = idleSoundMachine();
    const auto audio = audioOf(*m, 3);
    CHECK(audio.size() == 3 * cobble::kSamplesPerFrame);
    for (int16_t v : audio) CHECK(v == 0);
}

TEST_CASE("sound: a tone is a square wave of the written pitch and volume") {
    auto m = idleSoundMachine();
    m->write(0xFF40, 480 & 0xFF);  // 480 Hz: exactly 100 samples a cycle
    m->write(0xFF41, 480 >> 8);
    m->write(0xFF42, 5);
    m->write(0xFF43, 10);
    const auto audio = audioOf(*m, 2);
    REQUIRE(audio.size() == 1600);
    int rises = 0;
    for (size_t i = 0; i < audio.size(); ++i) {
        CHECK(std::abs(audio[i]) == 5 * 1024);
        if (i > 0 && audio[i - 1] < 0 && audio[i] > 0) ++rises;
    }
    CHECK(audio[0] < 0);  // starts low
    CHECK(rises == 16);  // 1600 samples are 16 cycles of 100 samples
}

TEST_CASE("sound: the tone lasts SNDLEN frames, counted down at every vblank") {
    auto m = machineFromAsm(kIdle);
    m->write(0xFF40, 0xB8);
    m->write(0xFF41, 0x01);
    m->write(0xFF42, 8);
    m->write(0xFF43, 3);
    m->takeAudio();
    for (int f = 0; f < 5; ++f) {
        m->runFrame();
        const auto audio = m->takeAudio();
        bool anySound = false;
        for (int16_t v : audio) anySound |= v != 0;
        // runFrame returns at the start of a vblank, which is also when the counter goes down
        CHECK(m->read(cobble::io::kSndLen) == (f < 3 ? 3 - 1 - f : 0));
        CHECK(anySound == (f < 3));
    }
}

TEST_CASE("sound: writing 0 to SNDLEN stops the tone, and volume 0 or pitch 0 are silent") {
    auto m = machineFromAsm(kIdle);
    auto sounds = [&] {
        for (int16_t v : audioOf(*m, 1)) {
            if (v != 0) return true;
        }
        return false;
    };
    m->write(0xFF40, 0xB8);
    m->write(0xFF41, 0x01);
    m->write(0xFF42, 8);
    m->write(0xFF43, 200);
    CHECK(sounds());
    m->write(0xFF42, 0);
    CHECK_FALSE(sounds());
    m->write(0xFF42, 8);
    CHECK(sounds());
    m->write(0xFF40, 0);
    m->write(0xFF41, 0);
    CHECK_FALSE(sounds());
    m->write(0xFF40, 0xB8);
    m->write(0xFF41, 0x01);
    CHECK(sounds());
    m->write(0xFF43, 0);
    CHECK_FALSE(sounds());
}

TEST_CASE("sound: rewriting SNDLEN during a tone does not break the wave") {
    auto start = [] {
        auto m = machineFromAsm(kIdle);
        m->write(0xFF40, 0xB8);
        m->write(0xFF41, 0x01);
        m->write(0xFF42, 8);
        m->write(0xFF43, 100);
        return m;
    };
    auto plain = start();
    auto rewritten = start();
    audioOf(*plain, 1);
    audioOf(*rewritten, 1);
    rewritten->write(0xFF43, 100);
    CHECK(audioOf(*rewritten, 1) == audioOf(*plain, 1));
}

TEST_CASE("sound: audio is made while the CPU is halted, and unread audio is capped at one second") {
    auto m = machineFromAsm("HALT\n@l: BRA @l");
    m->write(0xFF40, 0xB8);
    m->write(0xFF41, 0x01);
    m->write(0xFF42, 8);
    m->write(0xFF43, 255);
    for (int i = 0; i < 100; ++i) m->runFrame();  // nobody takes the audio
    const auto audio = m->takeAudio();
    CHECK(audio.size() == size_t(cobble::kSampleRate));
}

namespace {

int loudness(const std::vector<int16_t>& audio) {
    int peak = 0;
    for (int16_t v : audio) peak = std::max(peak, std::abs(int(v)));
    return peak / 1024;  // the volume setting it was played at
}

void startTone(cobble::Machine& m, int vol, int decay, int len) {
    m.write(0xFF40, 0xB8);
    m.write(0xFF41, 0x01);
    m.write(0xFF42, uint8_t(vol));
    m.write(0xFF44, uint8_t(decay));
    m.write(0xFF43, uint8_t(len));
}

}  // namespace

TEST_CASE("sound: without a decay the volume stays where it was set") {
    auto m = idleSoundMachine();
    startTone(*m, 9, 0, 20);
    for (int f = 0; f < 5; ++f) CHECK(loudness(audioOf(*m, 1)) == 9);
    CHECK(m->read(cobble::io::kSndVol) == 9);
}

TEST_CASE("sound: SNDDECAY steps the volume down every that many frames") {
    auto m = idleSoundMachine();
    startTone(*m, 6, 2, 12);
    std::vector<int> heard;
    for (int f = 0; f < 12; ++f) heard.push_back(loudness(audioOf(*m, 1)));
    CHECK(heard == std::vector<int>{6, 6, 5, 5, 4, 4, 3, 3, 2, 2, 1, 1});
    CHECK(m->read(cobble::io::kSndVol) == 0);  // SNDVOL shows the current volume
    CHECK(m->read(cobble::io::kSndLen) == 0);
}

TEST_CASE("sound: with SNDDECAY 1 and SNDLEN equal to SNDVOL the tone fades out as the length ends") {
    auto m = idleSoundMachine();
    startTone(*m, 5, 1, 5);
    std::vector<int> heard;
    for (int f = 0; f < 7; ++f) heard.push_back(loudness(audioOf(*m, 1)));
    CHECK(heard == std::vector<int>{5, 4, 3, 2, 1, 0, 0});
    CHECK(m->read(cobble::io::kSndVol) == 0);
    CHECK(m->read(cobble::io::kSndLen) == 0);
}

TEST_CASE("sound: the volume stops falling at 0 and the decay stops when the tone ends") {
    auto m = idleSoundMachine();
    startTone(*m, 3, 1, 20);
    for (int f = 0; f < 6; ++f) m->runFrame();
    CHECK(m->read(cobble::io::kSndVol) == 0);
    CHECK(m->read(cobble::io::kSndLen) == 14);

    startTone(*m, 9, 1, 2);
    for (int f = 0; f < 6; ++f) m->runFrame();
    CHECK(m->read(cobble::io::kSndVol) == 7);  // two steps while it played, none after
}

TEST_CASE("sound: writing SNDVOL starts the fade again from a fresh step") {
    auto m = idleSoundMachine();
    startTone(*m, 8, 3, 100);
    m->runFrame();
    m->runFrame();
    m->write(0xFF42, 8);  // two of the three frames of the first step are gone; they no longer count
    m->runFrame();
    m->runFrame();
    CHECK(m->read(cobble::io::kSndVol) == 8);
    m->runFrame();
    CHECK(m->read(cobble::io::kSndVol) == 7);
}
