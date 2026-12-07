// The whole console: memory map, video, I/O registers, DMA and the CPU (docs/cobble.md).
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cartridge.h"
#include "cpu.h"

namespace cobble {

constexpr int kScreenWidth = 192;
constexpr int kScreenHeight = 128;
constexpr int kCyclesPerLine = 400;
constexpr int kLinesPerFrame = 160;
constexpr int kVisibleLines = 128;
constexpr int kCyclesPerFrame = kCyclesPerLine * kLinesPerFrame;  // 64,000
constexpr int kFramesPerSecond = 60;
constexpr int kCpuHz = kCyclesPerFrame * kFramesPerSecond;         // 3,840,000
constexpr int kSampleRate = 48000;                                 // audio output: mono, signed 16 bit
constexpr int kCyclesPerSample = kCpuHz / kSampleRate;             // 80
constexpr int kSamplesPerFrame = kSampleRate / kFramesPerSecond;   // 800

namespace mem {
constexpr uint16_t kRamStart = 0xA000;
constexpr uint16_t kTiles = 0xC000;
constexpr uint16_t kMap = 0xE000;
constexpr uint16_t kSprites = 0xE400;
constexpr uint16_t kPalette = 0xE500;
constexpr uint16_t kVideoEnd = 0xE520;  // first address after video memory
constexpr uint16_t kRamSize = 0x2000;
constexpr uint16_t kVideoSize = kVideoEnd - kTiles;
}  // namespace mem

namespace io {
constexpr uint16_t kPad = 0xFF00;
constexpr uint16_t kScx = 0xFF02;
constexpr uint16_t kScy = 0xFF03;
constexpr uint16_t kLine = 0xFF04;
constexpr uint16_t kVctrl = 0xFF05;
constexpr uint16_t kIrq = 0xFF06;
constexpr uint16_t kRand = 0xFF08;
constexpr uint16_t kFrame = 0xFF09;
constexpr uint16_t kDmaSrc = 0xFF10;
constexpr uint16_t kDmaDst = 0xFF12;
constexpr uint16_t kDmaLen = 0xFF14;
constexpr uint16_t kDmaCtl = 0xFF16;
constexpr uint16_t kDebug = 0xFF20;
constexpr uint16_t kSndFreq = 0xFF40;
constexpr uint16_t kSndVol = 0xFF42;
constexpr uint16_t kSndLen = 0xFF43;
constexpr uint16_t kSndDecay = 0xFF44;
}  // namespace io

enum PadButton : uint8_t {
    kPadUp = 0x01,
    kPadDown = 0x02,
    kPadLeft = 0x04,
    kPadRight = 0x08,
    kPadA = 0x10,
    kPadB = 0x20,
    kPadSelect = 0x40,
    kPadStart = 0x80,
};

extern const std::array<uint16_t, 16> kDefaultPalette;

// Converts a $0RGB palette value to 0xAARRGGBB.
uint32_t paletteToArgb(uint16_t rgb12);

// A write that changed a watched address.
struct WatchHit {
    uint16_t addr = 0;
    uint8_t oldValue = 0, newValue = 0;
    uint16_t pc = 0;  // the instruction that wrote (the CPU is now past it)
};

class Machine : public Bus {
public:
    Machine();

    // Copies the cartridge's ROM into the machine and resets it.
    void insertCartridge(const Cartridge& cart);
    void ejectCartridge();
    bool hasCartridge() const { return hasCart_; }
    const std::string& title() const { return title_; }

    void reset();

    // Runs until the next frame is complete (the start of vertical blank) and returns true. If an
    // instruction at a breakpoint is about to execute, stops before it and returns false; so does an
    // instruction that has just changed a watched address (see watchHit()). The frame is then
    // unfinished, and the next runFrame carries on with it.
    bool runFrame();

    // The addresses runFrame stops at. They survive reset() and cartridge changes.
    void setBreakpoints(std::vector<uint16_t> addresses) { breakpoints_ = std::move(addresses); }
    const std::vector<uint16_t>& breakpoints() const { return breakpoints_; }
    // The addresses runFrame stops after a write that changes their value, whoever wrote: the CPU or
    // a DMA transfer it started. Writes that leave the value as it was, and writes to ROM, do not count.
    void setWatchpoints(std::vector<uint16_t> addresses) { watchpoints_ = std::move(addresses); }
    const std::vector<uint16_t>& watchpoints() const { return watchpoints_; }
    // The first watched change made by the last instruction run (stepInstruction or runFrame), if any.
    const std::optional<WatchHit>& watchHit() const { return watchHit_; }

    // The next runFrame does not stop at a breakpoint at the current PC (for resuming from one). Any
    // instruction executed, or a reset, ends this.
    void stepOverBreakpoint() { skipBreakpointAt_ = cpu.pc; }

    // Executes one CPU instruction, taking a pending interrupt first if enabled. A halted or faulted
    // CPU instead idles to the end of the current line. Returns the cycles that passed.
    int stepInstruction();

    // Bus interface: reads and writes with all side effects (I/O, DMA, RAND).
    uint8_t read(uint16_t addr) override;
    void write(uint16_t addr, uint8_t value) override;

    // Reads memory the way the CPU would see it, without side effects (for debuggers).
    uint8_t peek(uint16_t addr) const;

    void setPad(uint8_t buttons) { pad_ = buttons; }
    uint8_t pad() const { return pad_; }

    // A debugging aid for the picture only: with sprites hidden the picture is composed without them,
    // whatever VCTRL says. Nothing the game can see changes (no memory, register or timing). The
    // setting survives reset() and cartridge changes; the front end decides when to clear it. It
    // applies to lines drawn from now on; call redrawFrame() to apply it to the picture at once.
    void setSpritesHidden(bool hidden) { spritesHidden_ = hidden; }
    bool spritesHidden() const { return spritesHidden_; }
    // Draws every visible line again from the video memory and registers as they are now. For a
    // paused console, whose picture would otherwise not change until the next frame.
    void redrawFrame();

    // The last composed picture, one 0xAARRGGBB value per pixel, row by row.
    const std::array<uint32_t, kScreenWidth * kScreenHeight>& frame() const { return frame_; }

    // Returns and clears the audio made since the last call: kSampleRate mono samples per second of
    // emulated time, kSamplesPerFrame per frame. Samples nobody takes are dropped, oldest first, once
    // more than a second has piled up.
    std::vector<int16_t> takeAudio();

    // Returns and clears everything written to the DEBUG register since the last call.
    std::string takeDebugOutput();

    Cpu cpu;

    uint64_t totalCycles() const { return totalCycles_; }
    uint64_t framesCompleted() const { return framesCompleted_; }
    int line() const { return line_; }
    int lineCycle() const { return lineCycle_; }
    bool irqPending() const { return irqPending_; }

private:
    bool atBreakpoint() const;
    void store(uint16_t addr, uint8_t value);
    void tick(int cycles);
    void startLine();
    void renderLine(int y);
    void runDma(uint8_t command);
    uint8_t readIo(uint16_t addr, bool sideEffects);
    void makeSamples(int cycles);

    std::vector<uint8_t> rom_;
    std::string title_;
    bool hasCart_ = false;

    std::array<uint8_t, mem::kRamSize> ram_{};
    std::array<uint8_t, mem::kVideoSize> video_{};  // $C000-$E51F

    uint8_t pad_ = 0;
    uint8_t scx_ = 0, scy_ = 0, vctrl_ = 0x03, frameCounter_ = 0;
    bool irqPending_ = false;
    uint16_t rand_ = 0xACE1;
    uint16_t dmaSrc_ = 0, dmaDst_ = 0, dmaLen_ = 0;
    bool dmaActive_ = false;
    bool spritesHidden_ = false;
    int dmaStall_ = 0;
    std::string debugOut_;
    uint16_t sndFreq_ = 0;
    uint8_t sndVol_ = 0, sndLen_ = 0, sndDecay_ = 0, sndDecayCount_ = 0;
    uint32_t sndPhase_ = 0;
    int sampleCycles_ = 0;
    std::vector<int16_t> audio_;
    std::vector<uint16_t> breakpoints_;
    int skipBreakpointAt_ = -1;
    std::vector<uint16_t> watchpoints_;
    std::optional<WatchHit> watchHit_;
    uint16_t instructionPc_ = 0;

    int line_ = 0;
    int lineCycle_ = 0;
    uint64_t totalCycles_ = 0;
    uint64_t framesCompleted_ = 0;
    bool frameDone_ = false;

    std::array<uint32_t, kScreenWidth * kScreenHeight> frame_{};
};

}  // namespace cobble
