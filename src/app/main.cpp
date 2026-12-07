// cobble: the Cobble console emulator.
#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <vector>
#include <string>

#include "app.h"
#include "assembler.h"
#include "cart_path.h"
#include "cartridge.h"
#include "machine.h"
#include "wav.h"

namespace {

void usage(FILE* to) {
    std::fprintf(to,
                 "usage: cobble [options] [cartridge.cob | game.asm]\n"
                 "\n"
                 "Opens the Cobble emulator window, optionally with a cartridge loaded. A .asm file is\n"
                 "assembled and run, and assembled again whenever it or a file it includes is saved.\n"
                 "\n"
                 "options:\n"
                 "  --debug            open the CPU and debug output windows\n"
                 "  --scale N          initial window size as a multiple of 192x128 (1-8, default 4)\n"
                 "  --frames N         run N frames as fast as possible, then quit\n"
                 "  --screenshot FILE  with --frames, save a BMP picture before quitting: of the whole\n"
                 "                     window, or of the 192x128 console screen with --headless\n"
                 "  --wav FILE         with --frames, save the sound of the whole run as a WAV file (mono,\n"
                 "                     16 bit, 48000 Hz). Nothing presses buttons in a scripted run\n"
                 "  --headless         no window: just run the console (needs --frames); prints the\n"
                 "                     game's debug output and exits with status 3 on a CPU fault\n"
                 "  -h, --help         show this help\n");
}

bool parseInt(const char* s, int& out) {
    char* end = nullptr;
    const long v = std::strtol(s, &end, 10);
    if (!*s || *end || v < 0 || v > 100000000) return false;
    out = int(v);
    return true;
}

int runHeadless(const AppOptions& opt) {
    cobble::Cartridge cart;
    std::string error;
    if (isAssemblySource(opt.cartPath)) {
        const cobble::CartridgeBuild build = cobble::buildCartridgeFromSource(opt.cartPath);
        for (const std::string& e : build.errors) std::fprintf(stderr, "%s\n", e.c_str());
        if (!build.ok) return 1;
        if (!cobble::parseCartridge(build.file, cart, error)) {
            std::fprintf(stderr, "cobble: %s\n", error.c_str());
            return 1;
        }
    } else if (!cobble::loadCartridgeFile(opt.cartPath, cart, error)) {
        std::fprintf(stderr, "cobble: %s\n", error.c_str());
        return 1;
    }
    for (const std::string& w : cart.warnings) std::fprintf(stderr, "cobble: warning: %s\n", w.c_str());
    cobble::Machine machine;
    machine.insertCartridge(cart);
    WavWriter sound;
    if (!opt.wavPath.empty() && !sound.open(opt.wavPath, cobble::kSampleRate, error)) {
        std::fprintf(stderr, "cobble: cannot create %s: %s\n", opt.wavPath.c_str(), error.c_str());
        return 1;
    }
    bool soundOk = true;
    for (int i = 0; i < opt.quitAfterFrames; ++i) {
        machine.runFrame();
        if (sound.isOpen() && !sound.append(machine.takeAudio(), error)) {
            std::fprintf(stderr, "cobble: cannot write %s: %s\n", opt.wavPath.c_str(), error.c_str());
            soundOk = false;
        }
        const std::string out = machine.takeDebugOutput();
        std::fwrite(out.data(), 1, out.size(), stdout);
        if (machine.cpu.faulted) break;
    }
    std::fflush(stdout);

    int code = 0;
    if (!sound.close(error)) {
        std::fprintf(stderr, "cobble: cannot finish %s: %s\n", opt.wavPath.c_str(), error.c_str());
        soundOk = false;
    }
    if (!soundOk) code = 1;
    if (!opt.screenshotPath.empty()) {
        SDL_Surface* s = SDL_CreateRGBSurfaceWithFormatFrom(const_cast<uint32_t*>(machine.frame().data()),
                                                            cobble::kScreenWidth, cobble::kScreenHeight, 32,
                                                            cobble::kScreenWidth * 4, SDL_PIXELFORMAT_ARGB8888);
        if (!s || SDL_SaveBMP(s, opt.screenshotPath.c_str()) != 0) {
            std::fprintf(stderr, "cobble: cannot save %s: %s\n", opt.screenshotPath.c_str(), SDL_GetError());
            code = 1;
        }
        if (s) SDL_FreeSurface(s);
    }
    if (machine.cpu.faulted) {
        std::fprintf(stderr, "cobble: CPU fault at $%04X (opcode $%02X) after %llu frames\n", machine.cpu.faultPc,
                     machine.cpu.faultOpcode, static_cast<unsigned long long>(machine.framesCompleted()));
        code = 3;
    }
    return code;
}

}  // namespace

int main(int argc, char** argv) {
    AppOptions opt;
    bool headless = false;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto value = [&]() -> const char* {
            if (i + 1 >= argc) {
                std::fprintf(stderr, "cobble: %s needs a value\n", a.c_str());
                std::exit(2);
            }
            return argv[++i];
        };
        if (a == "-h" || a == "--help") {
            usage(stdout);
            return 0;
        } else if (a == "--scale") {
            if (!parseInt(value(), opt.scale) || opt.scale < 1 || opt.scale > 8) {
                std::fprintf(stderr, "cobble: --scale needs a number from 1 to 8\n");
                return 2;
            }
        } else if (a == "--frames") {
            if (!parseInt(value(), opt.quitAfterFrames)) {
                std::fprintf(stderr, "cobble: --frames needs a non-negative number\n");
                return 2;
            }
        } else if (a == "--screenshot") {
            opt.screenshotPath = value();
        } else if (a == "--wav") {
            opt.wavPath = value();
        } else if (a == "--debug") {
            opt.showDebugger = true;
        } else if (a == "--headless") {
            headless = true;
        } else if (!a.empty() && a[0] == '-') {
            std::fprintf(stderr, "cobble: unknown option %s\n", a.c_str());
            usage(stderr);
            return 2;
        } else if (opt.cartPath.empty()) {
            opt.cartPath = a;
        } else {
            std::fprintf(stderr, "cobble: only one cartridge can be given\n");
            return 2;
        }
    }
    if (!opt.screenshotPath.empty() && opt.quitAfterFrames < 0) {
        std::fprintf(stderr, "cobble: --screenshot needs --frames\n");
        return 2;
    }
    if (!opt.wavPath.empty() && opt.quitAfterFrames < 0) {
        std::fprintf(stderr, "cobble: --wav needs --frames\n");
        return 2;
    }
    if (headless) {
        if (opt.quitAfterFrames < 0 || opt.cartPath.empty()) {
            std::fprintf(stderr, "cobble: --headless needs --frames and a cartridge\n");
            return 2;
        }
        return runHeadless(opt);
    }
    App app(opt);
    return app.run();
}
