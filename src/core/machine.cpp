#include "machine.h"

#include <algorithm>

namespace cobble {

const std::array<uint16_t, 16> kDefaultPalette = {
    0x000, 0xFFF, 0x888, 0x444, 0xC33, 0xF94, 0xFE5, 0x7C3,
    0x274, 0x3BE, 0x25A, 0x124, 0xA5C, 0xF9B, 0xA63, 0xFCA,
};

uint32_t paletteToArgb(uint16_t rgb12) {
    const uint32_t r = ((rgb12 >> 8) & 15) * 17;
    const uint32_t g = ((rgb12 >> 4) & 15) * 17;
    const uint32_t b = (rgb12 & 15) * 17;
    return 0xFF000000u | (r << 16) | (g << 8) | b;
}

Machine::Machine() { reset(); }

void Machine::insertCartridge(const Cartridge& cart) {
    rom_ = cart.rom;
    if (rom_.size() > 0xA000) rom_.resize(0xA000);
    title_ = cart.title;
    hasCart_ = true;
    reset();
}

void Machine::ejectCartridge() {
    rom_.clear();
    title_.clear();
    hasCart_ = false;
    reset();
}

void Machine::reset() {
    ram_.fill(0);
    video_.fill(0);
    for (int i = 0; i < 16; ++i) {
        video_[mem::kPalette - mem::kTiles + 2 * i] = uint8_t(kDefaultPalette[i]);
        video_[mem::kPalette - mem::kTiles + 2 * i + 1] = uint8_t(kDefaultPalette[i] >> 8);
    }
    scx_ = scy_ = 0;
    vctrl_ = 0x03;
    frameCounter_ = 0;
    irqPending_ = false;
    rand_ = 0xACE1;
    dmaSrc_ = dmaDst_ = dmaLen_ = 0;
    dmaActive_ = false;
    dmaStall_ = 0;
    debugOut_.clear();
    sndFreq_ = 0;
    sndVol_ = sndLen_ = sndDecay_ = sndDecayCount_ = 0;
    sndPhase_ = 0;
    sampleCycles_ = 0;
    audio_.clear();
    line_ = 0;
    lineCycle_ = 0;
    totalCycles_ = 0;
    framesCompleted_ = 0;
    frameDone_ = false;
    skipBreakpointAt_ = -1;
    watchHit_.reset();
    frame_.fill(paletteToArgb(kDefaultPalette[0]));
    cpu.reset(*this);
    startLine();
}

bool Machine::atBreakpoint() const {
    if (breakpoints_.empty() || cpu.halted || cpu.faulted) return false;
    if (irqPending_ && cpu.flag(Cpu::I)) return false;  // the next step enters the handler, not the code at PC
    if (int(cpu.pc) == skipBreakpointAt_) return false;
    for (uint16_t b : breakpoints_) {
        if (b == cpu.pc) return true;
    }
    return false;
}

bool Machine::runFrame() {
    frameDone_ = false;
    while (!frameDone_) {
        if (atBreakpoint()) return false;
        stepInstruction();
        if (watchHit_) return false;
    }
    return true;
}

int Machine::stepInstruction() {
    skipBreakpointAt_ = -1;
    watchHit_.reset();
    instructionPc_ = cpu.pc;
    int cycles;
    if (cpu.faulted || cpu.halted) {
        cycles = kCyclesPerLine - lineCycle_;
    } else if (irqPending_ && cpu.flag(Cpu::I)) {
        irqPending_ = false;
        cycles = cpu.interrupt(*this);
    } else {
        cycles = cpu.step(*this);
    }
    cycles += dmaStall_;
    dmaStall_ = 0;
    tick(cycles);
    return cycles;
}

void Machine::tick(int cycles) {
    totalCycles_ += uint64_t(cycles);
    makeSamples(cycles);
    lineCycle_ += cycles;
    while (lineCycle_ >= kCyclesPerLine) {
        lineCycle_ -= kCyclesPerLine;
        line_ = (line_ + 1) % kLinesPerFrame;
        startLine();
    }
}

void Machine::startLine() {
    if (line_ < kVisibleLines) renderLine(line_);
    if (line_ == kVisibleLines) {
        irqPending_ = true;
        cpu.halted = false;
        ++frameCounter_;
        ++framesCompleted_;
        if (sndLen_ > 0) {
            if (sndDecay_ > 0 && ++sndDecayCount_ >= sndDecay_) {
                sndDecayCount_ = 0;
                if (sndVol_ > 0) --sndVol_;
            }
            --sndLen_;
        }
        frameDone_ = true;
    }
}

// One sample for every 80 cycles that pass, from the sound registers as they are at that moment.
void Machine::makeSamples(int cycles) {
    sampleCycles_ += cycles;
    while (sampleCycles_ >= kCyclesPerSample) {
        sampleCycles_ -= kCyclesPerSample;
        int16_t sample = 0;
        if (sndLen_ > 0 && sndFreq_ > 0 && sndVol_ > 0) {
            sndPhase_ += uint32_t((uint64_t(sndFreq_) << 32) / kSampleRate);
            const int amplitude = sndVol_ * 1024;
            sample = int16_t((sndPhase_ & 0x80000000u) ? amplitude : -amplitude);
        }
        audio_.push_back(sample);
    }
    if (audio_.size() > size_t(kSampleRate)) audio_.erase(audio_.begin(), audio_.end() - kSampleRate);
}

void Machine::redrawFrame() {
    for (int y = 0; y < kVisibleLines; ++y) renderLine(y);
}

void Machine::renderLine(int y) {
    const uint8_t* tiles = &video_[0];
    const uint8_t* map = &video_[mem::kMap - mem::kTiles];
    const uint8_t* sprites = &video_[mem::kSprites - mem::kTiles];
    const uint8_t* pal = &video_[mem::kPalette - mem::kTiles];

    auto tilePixel = [tiles](int tile, int px, int py) -> uint8_t {
        const uint8_t b = tiles[tile * 32 + py * 4 + (px >> 1)];
        return (px & 1) ? (b & 15) : (b >> 4);
    };

    std::array<uint8_t, kScreenWidth> bg{};
    if (vctrl_ & 1) {
        const int vy = (y + scy_) & 255;
        const uint8_t* row = map + (vy >> 3) * 32;
        for (int x = 0; x < kScreenWidth; ++x) {
            const int vx = (x + scx_) & 255;
            bg[size_t(x)] = tilePixel(row[vx >> 3], vx & 7, vy & 7);
        }
    }

    std::array<uint8_t, kScreenWidth> out = bg;
    if ((vctrl_ & 2) && !spritesHidden_) {
        // Highest number first, so lower-numbered sprites end up on top.
        for (int i = 63; i >= 0; --i) {
            const uint8_t* s = sprites + 4 * i;
            const int top = int(s[0]) - 8, left = int(s[1]) - 8;
            const uint8_t tile = s[2], attr = s[3];
            if (y < top || y >= top + 8) continue;
            int row = y - top;
            if (attr & 2) row = 7 - row;
            for (int col = 0; col < 8; ++col) {
                const int x = left + col;
                if (x < 0 || x >= kScreenWidth) continue;
                const uint8_t c = tilePixel(tile, (attr & 1) ? 7 - col : col, row);
                if (c == 0) continue;
                if ((attr & 4) && bg[size_t(x)] != 0) continue;
                out[size_t(x)] = c;
            }
        }
    }

    std::array<uint32_t, 16> argb;
    for (int i = 0; i < 16; ++i) argb[size_t(i)] = paletteToArgb(uint16_t(pal[2 * i] | (pal[2 * i + 1] << 8)));
    uint32_t* dst = &frame_[size_t(y * kScreenWidth)];
    for (int x = 0; x < kScreenWidth; ++x) dst[x] = argb[out[size_t(x)]];
}

uint8_t Machine::readIo(uint16_t addr, bool sideEffects) {
    switch (addr) {
        case io::kPad: return pad_;
        case io::kScx: return scx_;
        case io::kScy: return scy_;
        case io::kLine: return uint8_t(line_);
        case io::kVctrl: return vctrl_;
        case io::kIrq: return irqPending_ ? 1 : 0;
        case io::kRand:
            if (sideEffects) rand_ = uint16_t((rand_ >> 1) ^ ((rand_ & 1) ? 0xB400 : 0));
            return uint8_t(rand_);
        case io::kFrame: return frameCounter_;
        case io::kDmaSrc: return uint8_t(dmaSrc_);
        case io::kDmaSrc + 1: return uint8_t(dmaSrc_ >> 8);
        case io::kDmaDst: return uint8_t(dmaDst_);
        case io::kDmaDst + 1: return uint8_t(dmaDst_ >> 8);
        case io::kDmaLen: return uint8_t(dmaLen_);
        case io::kDmaLen + 1: return uint8_t(dmaLen_ >> 8);
        case io::kDmaCtl: return 0;
        case io::kDebug: return 0;
        case io::kSndFreq: return uint8_t(sndFreq_);
        case io::kSndFreq + 1: return uint8_t(sndFreq_ >> 8);
        case io::kSndVol: return sndVol_;
        case io::kSndLen: return sndLen_;
        case io::kSndDecay: return sndDecay_;
        default: return 0xFF;
    }
}

uint8_t Machine::read(uint16_t addr) {
    if (addr < mem::kRamStart) return addr < rom_.size() ? rom_[addr] : 0xFF;
    if (addr < mem::kTiles) return ram_[addr - mem::kRamStart];
    if (addr < mem::kVideoEnd) return video_[addr - mem::kTiles];
    if (addr >= 0xFF00) return readIo(addr, true);
    return 0xFF;
}

uint8_t Machine::peek(uint16_t addr) const {
    if (addr >= 0xFF00) return const_cast<Machine*>(this)->readIo(addr, false);
    return const_cast<Machine*>(this)->read(addr);
}

void Machine::write(uint16_t addr, uint8_t value) {
    if (watchpoints_.empty() || watchHit_ || std::find(watchpoints_.begin(), watchpoints_.end(), addr) == watchpoints_.end()) {
        store(addr, value);
        return;
    }
    const uint8_t before = peek(addr);
    store(addr, value);
    const uint8_t after = peek(addr);
    if (after != before) watchHit_ = WatchHit{addr, before, after, instructionPc_};
}

void Machine::store(uint16_t addr, uint8_t value) {
    if (addr < mem::kRamStart) return;
    if (addr < mem::kTiles) {
        ram_[addr - mem::kRamStart] = value;
        return;
    }
    if (addr < mem::kVideoEnd) {
        // Palette high bytes only keep the red nibble.
        if (addr >= mem::kPalette && (addr - mem::kPalette) % 2 == 1) value &= 0x0F;
        video_[addr - mem::kTiles] = value;
        return;
    }
    switch (addr) {
        case io::kScx: scx_ = value; break;
        case io::kScy: scy_ = value; break;
        case io::kVctrl: vctrl_ = value & 0x03; break;
        case io::kIrq:
            if (value & 1) irqPending_ = false;
            break;
        case io::kRand:
            rand_ ^= uint16_t(value * 257);
            if (rand_ == 0) rand_ = 0xACE1;
            break;
        case io::kDmaSrc: dmaSrc_ = uint16_t((dmaSrc_ & 0xFF00) | value); break;
        case io::kDmaSrc + 1: dmaSrc_ = uint16_t((dmaSrc_ & 0x00FF) | (value << 8)); break;
        case io::kDmaDst: dmaDst_ = uint16_t((dmaDst_ & 0xFF00) | value); break;
        case io::kDmaDst + 1: dmaDst_ = uint16_t((dmaDst_ & 0x00FF) | (value << 8)); break;
        case io::kDmaLen: dmaLen_ = uint16_t((dmaLen_ & 0xFF00) | value); break;
        case io::kDmaLen + 1: dmaLen_ = uint16_t((dmaLen_ & 0x00FF) | (value << 8)); break;
        case io::kDmaCtl: runDma(value); break;
        case io::kDebug: debugOut_ += char(value); break;
        case io::kSndFreq: sndFreq_ = uint16_t((sndFreq_ & 0xFF00) | value); break;
        case io::kSndFreq + 1: sndFreq_ = uint16_t((sndFreq_ & 0x00FF) | (value << 8)); break;
        case io::kSndVol:
            sndVol_ = value & 0x0F;
            sndDecayCount_ = 0;
            break;
        case io::kSndDecay:
            sndDecay_ = value;
            sndDecayCount_ = 0;
            break;
        case io::kSndLen:
            if (sndLen_ == 0) sndPhase_ = 0;
            sndLen_ = value;
            break;
        default: break;
    }
}

void Machine::runDma(uint8_t command) {
    if (dmaActive_ || (command != 1 && command != 2)) return;
    dmaActive_ = true;
    const uint8_t fill = uint8_t(dmaSrc_);
    const uint16_t src = dmaSrc_, dst = dmaDst_, len = dmaLen_;
    for (uint32_t i = 0; i < len; ++i) {
        const uint8_t v = command == 1 ? read(uint16_t(src + i)) : fill;
        write(uint16_t(dst + i), v);
    }
    dmaStall_ += int(len) * (command == 1 ? 2 : 1);
    dmaActive_ = false;
}

std::vector<int16_t> Machine::takeAudio() {
    std::vector<int16_t> out;
    out.swap(audio_);
    return out;
}

std::string Machine::takeDebugOutput() {
    std::string out;
    out.swap(debugOut_);
    return out;
}

}  // namespace cobble
