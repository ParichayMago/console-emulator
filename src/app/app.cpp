#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>

#include "imgui.h"
#include "imgui_impl_sdl2.h"
#include "imgui_impl_sdlrenderer2.h"
#include "imgui_internal.h"
#include "cart_path.h"
#include "isa.h"
#include "listing.h"
#include "panel_layout.h"
#include "screenshot.h"
#include "sound_view.h"
#include "sound_recorder.h"
#include "wav.h"
#include "tile_inspector.h"

namespace {

constexpr double kFrameSeconds = 1.0 / cobble::kFramesPerSecond;
constexpr size_t kMaxConsoleBytes = 64 * 1024;
constexpr float kPanelMargin = 10;  // gap between panels and the edges of the window
const ImVec4 kErrorColour(1.0f, 0.45f, 0.4f, 1.0f);
const ImVec4 kWarnColour(1.0f, 0.8f, 0.3f, 1.0f);
const ImVec4 kLabelColour(0.6f, 0.95f, 0.6f, 1.0f);
const ImVec4 kChangedColour(1.0f, 0.75f, 0.2f, 1.0f);
const ImVec4 kBreakpointColour(1.0f, 0.45f, 0.45f, 1.0f);
const ImVec4 kDisabledBreakpointColour(0.6f, 0.45f, 0.45f, 1.0f);

const char* kControlsHelp =
    "Arrow keys: d-pad\n"
    "Z: A    X: B\n"
    "Right Shift: Select    Enter: Start\n"
    "A game controller also works.\n"
    "\n"
    "Ctrl+O: open a cartridge or .asm file    Ctrl+1..8: open a recent one\n"
    "Ctrl+R: reset\n"
    "F12: save the screen as a PNG next to the cartridge\n"
    "File > Save tiles as PNG: the tile graphics as a picture for .incpng\n"
    "The open cartridge reloads by itself when its file changes.\n"
    "An open .asm file is rebuilt when it or a file it includes\n"
    "changes; errors are listed in View > Build errors.\n"
    "F5: pause / continue\n"
    "F6: step one frame    F7: step one instruction (while paused)\n"
    "Ctrl+Q: quit";

}  // namespace

App::App(AppOptions options) : options_(std::move(options)) {
    showCpu_ = showConsole_ = options_.showDebugger;
}

App::~App() { shutdown(); }

bool App::init() {
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER | SDL_INIT_GAMECONTROLLER) != 0) {
        std::fprintf(stderr, "cobble: SDL_Init failed: %s\n", SDL_GetError());
        return false;
    }
    if (options_.quitAfterFrames < 0) {
        // Sound is optional: without a usable device the games run silently.
        SDL_AudioSpec want{};
        want.freq = cobble::kSampleRate;
        want.format = AUDIO_S16SYS;
        want.channels = 1;
        want.samples = 512;
        if (SDL_InitSubSystem(SDL_INIT_AUDIO) == 0) {
            audio_ = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);  // no callback: samples are queued
            if (audio_) SDL_PauseAudioDevice(audio_, 0);
        }
        if (!audio_) std::fprintf(stderr, "cobble: no sound: %s\n", SDL_GetError());
    }
    const int scale = std::clamp(options_.scale, 1, 8);
    window_ = SDL_CreateWindow("Cobble", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, cobble::kScreenWidth * scale,
                               cobble::kScreenHeight * scale + 48, SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI);
    if (!window_) {
        std::fprintf(stderr, "cobble: cannot open a window: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetWindowMinimumSize(window_, cobble::kScreenWidth * 2, cobble::kScreenHeight * 2);
    renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_PRESENTVSYNC | SDL_RENDERER_ACCELERATED);
    if (!renderer_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (!renderer_) {
        std::fprintf(stderr, "cobble: cannot create a renderer: %s\n", SDL_GetError());
        return false;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");  // nearest neighbour: crisp pixels
    screen_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, cobble::kScreenWidth,
                                cobble::kScreenHeight);
    if (!screen_) {
        std::fprintf(stderr, "cobble: cannot create the screen texture: %s\n", SDL_GetError());
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    // Window layout is remembered in the user's config folder, not in the working directory.
    if (char* pref = SDL_GetPrefPath("Cobble", "cobble")) {
        iniPath_ = std::string(pref) + "imgui.ini";
        recent_.load(std::string(pref) + "recent.txt");
        SDL_free(pref);
        io.IniFilename = iniPath_.c_str();
    } else {
        io.IniFilename = nullptr;
    }
    ImGui::StyleColorsDark();
    ImGui_ImplSDL2_InitForSDLRenderer(window_, renderer_);
    ImGui_ImplSDLRenderer2_Init(renderer_);

    for (int i = 0; i < SDL_NumJoysticks() && !controller_; ++i) {
        if (SDL_IsGameController(i)) controller_ = SDL_GameControllerOpen(i);
    }
    return true;
}

void App::shutdown() {
    if (ImGui::GetCurrentContext()) {
        ImGui_ImplSDLRenderer2_Shutdown();
        ImGui_ImplSDL2_Shutdown();
        ImGui::DestroyContext();
    }
    if (controller_) SDL_GameControllerClose(controller_);
    if (audio_) SDL_CloseAudioDevice(audio_);
    audio_ = 0;
    if (screen_) SDL_DestroyTexture(screen_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    controller_ = nullptr;
    screen_ = nullptr;
    renderer_ = nullptr;
    window_ = nullptr;
    SDL_Quit();
}

int App::run() {
    if (!init()) return 1;
    if (!options_.cartPath.empty() && !openCartridge(options_.cartPath) && options_.quitAfterFrames >= 0) return 1;
    if (!options_.wavPath.empty() && !startSoundRecording(options_.wavPath)) return 1;

    int exitCode = 0;
    lastCounter_ = SDL_GetPerformanceCounter();
    while (running_) {
        SDL_Event e;
        while (SDL_PollEvent(&e)) handleEvent(e);

        const uint64_t now = SDL_GetPerformanceCounter();
        const double dt = double(now - lastCounter_) / double(SDL_GetPerformanceFrequency());
        lastCounter_ = now;
        const double clock = double(now) / double(SDL_GetPerformanceFrequency());
        if (source_.active()) {
            if (source_.poll(clock)) afterBuild(false);
        } else if (watcher_.poll(clock)) {
            reloadChangedCartridge();
        }

        if (SDL_GetWindowFlags(window_) & SDL_WINDOW_MINIMIZED) {
            SDL_Delay(10);
            continue;
        }

        if (options_.quitAfterFrames >= 0) {
            // Scripted run: emulate as fast as possible, exactly the requested number of frames.
            if (machine_.hasCartridge() && machine_.framesCompleted() < uint64_t(options_.quitAfterFrames)) runOneFrame();
        } else {
            emulate(dt);
        }
        collectDebugOutput();
        playAudio();

        SDL_UpdateTexture(screen_, nullptr, machine_.frame().data(), cobble::kScreenWidth * 4);

        ImGui_ImplSDLRenderer2_NewFrame();
        ImGui_ImplSDL2_NewFrame();
        ImGui::NewFrame();
        drawUi();
        ImGui::Render();

        ImGuiIO& io = ImGui::GetIO();
        SDL_RenderSetScale(renderer_, io.DisplayFramebufferScale.x, io.DisplayFramebufferScale.y);
        SDL_SetRenderDrawColor(renderer_, 24, 24, 28, 255);
        SDL_RenderClear(renderer_);
        drawScreen();
        ImGui_ImplSDLRenderer2_RenderDrawData(ImGui::GetDrawData(), renderer_);

        if (options_.quitAfterFrames >= 0 &&
            (!machine_.hasCartridge() || machine_.framesCompleted() >= uint64_t(options_.quitAfterFrames)) &&
            ImGui::GetFrameCount() > 3) {
            if (!options_.screenshotPath.empty() && !saveWindowBmp(options_.screenshotPath)) exitCode = 1;
            if (!options_.wavPath.empty() && !stopSoundRecording()) exitCode = 1;
            if (machine_.cpu.faulted) exitCode = 3;
            running_ = false;
        }
        SDL_RenderPresent(renderer_);
    }
    if (recorder_.active()) stopSoundRecording();  // closed with a recording running: keep it
    return exitCode;
}

void App::handleEvent(const SDL_Event& e) {
    ImGui_ImplSDL2_ProcessEvent(&e);
    switch (e.type) {
        case SDL_QUIT: running_ = false; break;
        case SDL_WINDOWEVENT:
            if (e.window.event == SDL_WINDOWEVENT_CLOSE && e.window.windowID == SDL_GetWindowID(window_)) running_ = false;
            break;
        case SDL_DROPFILE:
            openCartridge(e.drop.file);
            SDL_free(e.drop.file);
            break;
        case SDL_KEYDOWN:
            if (!e.key.repeat || e.key.keysym.sym == SDLK_F7) handleShortcut(e.key.keysym);
            break;
        case SDL_CONTROLLERDEVICEADDED:
            if (!controller_) controller_ = SDL_GameControllerOpen(e.cdevice.which);
            break;
        case SDL_CONTROLLERDEVICEREMOVED:
            if (controller_ &&
                SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(controller_)) == e.cdevice.which) {
                SDL_GameControllerClose(controller_);
                controller_ = nullptr;
            }
            break;
        default: break;
    }
}

void App::handleShortcut(const SDL_Keysym& key) {
    const bool ctrl = (key.mod & KMOD_CTRL) != 0;
    if (ImGui::GetIO().WantTextInput) return;
    if (ctrl && key.sym == SDLK_o) {
        const std::string start =
            cartPath_.empty() ? std::string() : std::filesystem::path(cartPath_).parent_path().string();
        browser_.open(start);
    } else if (ctrl && key.sym >= SDLK_1 && key.sym <= SDLK_9) {
        const size_t i = size_t(key.sym - SDLK_1);
        std::error_code ec;
        if (i < recent_.paths().size() && std::filesystem::is_regular_file(recent_.paths()[i], ec)) {
            const std::string path = recent_.paths()[i];  // loadCartridge reorders the list
            openCartridge(path);
        }
    } else if (ctrl && key.sym == SDLK_r) {
        reset();
    } else if (ctrl && key.sym == SDLK_q) {
        running_ = false;
    } else if (key.sym == SDLK_F5) {
        setPaused(!paused_);
    } else if (key.sym == SDLK_F6 && paused_ && machine_.hasCartridge()) {
        stepFrame();
    } else if (key.sym == SDLK_F12) {
        saveScreenshot();
    } else if (key.sym == SDLK_F7 && paused_ && machine_.hasCartridge()) {
        stepOne();
    }
}

uint8_t App::readPad() const {
    uint8_t pad = 0;
    // Game keys stay live while ImGui windows are open; only typing into a text field takes them.
    if (!ImGui::GetIO().WantTextInput) {
        const Uint8* k = SDL_GetKeyboardState(nullptr);
        if (k[SDL_SCANCODE_UP]) pad |= cobble::kPadUp;
        if (k[SDL_SCANCODE_DOWN]) pad |= cobble::kPadDown;
        if (k[SDL_SCANCODE_LEFT]) pad |= cobble::kPadLeft;
        if (k[SDL_SCANCODE_RIGHT]) pad |= cobble::kPadRight;
        if (k[SDL_SCANCODE_Z]) pad |= cobble::kPadA;
        if (k[SDL_SCANCODE_X]) pad |= cobble::kPadB;
        if (k[SDL_SCANCODE_RSHIFT]) pad |= cobble::kPadSelect;
        if (k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_KP_ENTER]) pad |= cobble::kPadStart;
    }
    if (controller_) {
        auto button = [&](SDL_GameControllerButton b) { return SDL_GameControllerGetButton(controller_, b) != 0; };
        const int deadZone = 16000;
        const int ax = SDL_GameControllerGetAxis(controller_, SDL_CONTROLLER_AXIS_LEFTX);
        const int ay = SDL_GameControllerGetAxis(controller_, SDL_CONTROLLER_AXIS_LEFTY);
        if (button(SDL_CONTROLLER_BUTTON_DPAD_UP) || ay < -deadZone) pad |= cobble::kPadUp;
        if (button(SDL_CONTROLLER_BUTTON_DPAD_DOWN) || ay > deadZone) pad |= cobble::kPadDown;
        if (button(SDL_CONTROLLER_BUTTON_DPAD_LEFT) || ax < -deadZone) pad |= cobble::kPadLeft;
        if (button(SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || ax > deadZone) pad |= cobble::kPadRight;
        if (button(SDL_CONTROLLER_BUTTON_A)) pad |= cobble::kPadA;
        if (button(SDL_CONTROLLER_BUTTON_B)) pad |= cobble::kPadB;
        if (button(SDL_CONTROLLER_BUTTON_BACK)) pad |= cobble::kPadSelect;
        if (button(SDL_CONTROLLER_BUTTON_START)) pad |= cobble::kPadStart;
    }
    return pad;
}

void App::emulate(double seconds) {
    if (paused_ || !machine_.hasCartridge()) {
        // Time spent stopped is not part of any measurement: start the fps count afresh on resume.
        frameAccumulator_ = 0;
        emulatedFps_ = 0;
        framesThisSecond_ = 0;
        fpsTimer_ = 0;
        return;
    }
    fpsTimer_ += seconds;
    if (fpsTimer_ >= 1.0) {
        emulatedFps_ = float(framesThisSecond_ / fpsTimer_);
        framesThisSecond_ = 0;
        fpsTimer_ = 0;
    }
    // Keep emulated time locked to real time at 60 frames per second; after a stall (window drag,
    // breakpoint in a debugger) drop the backlog instead of fast-forwarding through it.
    frameAccumulator_ = std::min(frameAccumulator_ + seconds, 4 * kFrameSeconds);
    while (frameAccumulator_ >= kFrameSeconds) {
        if (!runOneFrame()) {
            frameAccumulator_ = 0;
            break;
        }
        frameAccumulator_ -= kFrameSeconds;
    }
}

void App::syncBreakpoints() {
    machine_.setBreakpoints(breakpoints_.activeAddresses());
    machine_.setWatchpoints(breakpoints_.activeWatchAddresses());
}

// Runs one frame, or until a breakpoint or a watched write; returns false if it stopped at one (and so paused).
bool App::runOneFrame() {
    watchLine_[0].clear();
    watchLine_[1].clear();
    syncBreakpoints();
    machine_.setPad(readPad());
    const bool finished = machine_.runFrame();
    collectAudio();
    if (!finished) {
        onStop();
        return false;
    }
    ++framesThisSecond_;
    return true;
}

// Frame stepping while paused: starts by executing the instruction the CPU is at, even on a breakpoint.
void App::stepFrame() {
    machine_.stepOverBreakpoint();
    runOneFrame();
    noteStop();
}

// The game has stopped (paused, hit a breakpoint or watch, or finished a step): the Memory panel marks
// what changed since the stop before.
void App::noteStop() {
    marks_.stopped(machine_);
}

// One instruction while paused. A watched write it makes is shown in the CPU panel.
void App::stepOne() {
    syncBreakpoints();
    machine_.setPad(readPad());
    machine_.stepInstruction();
    collectAudio();
    noteWatchHit();
    noteStop();
}

// Fills the CPU panel's lines about the write the machine has just reported, or empties them.
void App::noteWatchHit() {
    watchLine_[0].clear();
    watchLine_[1].clear();
    const std::optional<cobble::WatchHit>& hit = machine_.watchHit();
    if (!hit) return;
    const SymbolTable* symbols = runningSymbols();
    const Breakpoint* w = breakpoints_.activeWatchAt(hit->addr);
    char text[96];
    const std::string what = w ? Breakpoints::place(*w) : std::string();
    if (what.empty()) std::snprintf(text, sizeof text, "WRITE $%04X  %02X -> %02X", hit->addr, hit->oldValue, hit->newValue);
    else std::snprintf(text, sizeof text, "WRITE %s  %02X -> %02X", what.c_str(), hit->oldValue, hit->newValue);
    watchLine_[0] = text;
    // The Memory panel's hex view goes to the byte that changed.
    sendHexView({w ? w->name : std::string(), 0, hit->addr});
    cobble::AddressNamer namer;
    if (symbols) namer = [symbols](uint16_t a) { return symbols->operandName(a); };
    const cobble::Disassembly d =
        cobble::disassemble([this](uint16_t a) { return machine_.peek(a); }, hit->pc, namer);
    std::snprintf(text, sizeof text, "by %04X  %s", hit->pc, d.text.c_str());
    watchLine_[1] = text;
}

void App::onStop() {
    setPaused(true);
    showCpu_ = true;
    noteWatchHit();
    messageDetail_.clear();
    messageIsError_ = false;
    if (machine_.watchHit()) {
        message_ = watchLine_[0] + " (" + watchLine_[1] + ")";
        return;
    }
    const Breakpoint* b = breakpoints_.activeAt(machine_.cpu.pc);
    message_ = "Stopped at breakpoint " + (b ? Breakpoints::describe(*b) : std::string("?"));
}

// The names of the code that is running: only while that is the last good build of the open .asm
// (a build that failed leaves the older one running, with its own names).
const SymbolTable* App::runningSymbols() const {
    return source_.active() && source_.hasGoodBuild() && cartPath_ == source_.path() && !source_.symbols().empty()
               ? &source_.symbols()
               : nullptr;
}

// Takes the sound the console has made since the last call, for the speakers and for a recording. Called
// after every run of the console, so a recording holds exactly what it made whether it ran freely or
// was stepped, and whether or not there are speakers or the sound is switched on.
void App::collectAudio() {
    const std::vector<int16_t> samples = machine_.takeAudio();
    std::string error;
    if (!recorder_.feed(samples, error)) {
        // The recording has ended with what it holds kept in the file; the console carries on.
        const RecordingNotice n = describeEndedEarly(recorder_.path(), recorder_.samples(), error, cobble::kSampleRate);
        message_ = n.message;
        messageDetail_ = n.detail;
        messageIsError_ = n.isError;
        std::fprintf(stderr, "cobble: %s\n", messageDetail_.c_str());
    }
    pendingAudio_.insert(pendingAudio_.end(), samples.begin(), samples.end());
}

// Sends the sound collected since the last call to the speakers. A short head start of silence keeps the
// device from running dry between frames; sound that piles up (the window was busy) is dropped rather
// than played late.
void App::playAudio() {
    const std::vector<int16_t> samples = std::move(pendingAudio_);
    pendingAudio_.clear();
    if (!audio_) return;
    if (paused_ || !soundOn_ || !machine_.hasCartridge()) {
        silenceAudio();
        return;
    }
    if (samples.empty()) return;
    const Uint32 queued = SDL_GetQueuedAudioSize(audio_) / sizeof(int16_t);
    if (queued > 4 * cobble::kSamplesPerFrame) return;
    if (queued == 0) {
        const std::vector<int16_t> lead(2 * cobble::kSamplesPerFrame, 0);
        SDL_QueueAudio(audio_, lead.data(), Uint32(lead.size() * sizeof(int16_t)));
    }
    SDL_QueueAudio(audio_, samples.data(), Uint32(samples.size() * sizeof(int16_t)));
}

// Starts a recording: the WAV file is created now, next to the cartridge or at `path`, so a folder that
// can't be written to shows up at once, and each sample goes into it as it is made.
bool App::startSoundRecording(const std::string& path) {
    if (recorder_.recording()) return true;
    const std::string target = path.empty() ? nextSoundPath(cartPath_.empty() ? "cobble" : cartPath_, std::time(nullptr)) : path;
    std::string error;
    if (!recorder_.start(target, cobble::kSampleRate, error)) {
        message_ = "Could not start recording sound: " + error;
        messageDetail_ = "Could not create " + target + ":\n" + error;
        messageIsError_ = true;
        std::fprintf(stderr, "cobble: %s\n", messageDetail_.c_str());
        return false;
    }
    message_ = "Recording sound to " + std::filesystem::path(target).filename().string();
    messageDetail_ = "Everything the console plays from now on, stepping included, goes into " + target +
                     " until you stop (File > Stop recording sound).";
    messageIsError_ = false;
    return true;
}

// Ends a recording (also one that ended early because the file filled up) and says what the file holds.
// A recording that caught no sound leaves no file. Returns true if the file is complete and has sound in it.
bool App::stopSoundRecording() {
    if (!recorder_.active()) return true;
    const SoundRecorder::Result r = recorder_.finish();
    const RecordingNotice n = describeFinished(r, cobble::kSampleRate);
    message_ = n.message;
    messageDetail_ = n.detail;
    messageIsError_ = n.isError;
    std::fprintf(stderr, "cobble: %s\n", messageDetail_.c_str());
    return r.saved && r.error.empty();
}

void App::silenceAudio() {
    if (audio_) SDL_ClearQueuedAudio(audio_);
}

void App::collectDebugOutput() {
    const std::string out = machine_.takeDebugOutput();
    if (out.empty()) return;
    std::fwrite(out.data(), 1, out.size(), stdout);
    std::fflush(stdout);
    console_ += out;
    if (console_.size() > kMaxConsoleBytes) console_.erase(0, console_.size() - kMaxConsoleBytes);
    scrollConsole_ = true;
}

bool App::loadCartridge(const std::string& path, std::string* errorOut) {
    cobble::Cartridge cart;
    std::string error;
    if (!cobble::loadCartridgeFile(path, cart, error)) {
        if (errorOut) *errorOut = error;
        message_ = "Could not load " + path + ": " + error;
        messageDetail_ = message_;
        messageIsError_ = true;
        std::fprintf(stderr, "cobble: %s\n", message_.c_str());
        return false;
    }
    source_.close();
    installCartridge(cart, path);
    watcher_.watch(path);
    return true;
}

void App::installCartridge(const cobble::Cartridge& cart, const std::string& path) {
    // A reset, reload or rebuild of the running game, or opening it again by another path, keeps the
    // breakpoints, write watches, Memory address and the picture's sprite filter. Another game gets none
    // of them: its addresses and names mean nothing here, and it is shown with its full picture.
    if (!sameCartridgeFile(path, cartPath_)) {
        breakpoints_.clear();
        hexTargetSet_ = false;
        tileLink_.unlink();
        machine_.setSpritesHidden(false);
    }
    machine_.insertCartridge(cart);
    silenceAudio();
    marks_.reset(machine_);
    watchLine_[0].clear();
    watchLine_[1].clear();
    cartPath_ = path;
    cartWarnings_ = cart.warnings;
    for (const std::string& w : cartWarnings_) std::fprintf(stderr, "cobble: %s: warning: %s\n", path.c_str(), w.c_str());
    message_ = cartWarnings_.empty() ? "" : "Loaded with warnings (see View > Cartridge info)";
    messageDetail_.clear();
    messageIsError_ = false;
    console_.clear();
    frameAccumulator_ = 0;
    emulatedFps_ = 0;  // "Running" until a full second of the new game has been measured
    framesThisSecond_ = 0;
    fpsTimer_ = 0;
    recent_.add(path);
    if (!recent_.saveError().empty()) {
        std::fprintf(stderr, "cobble: could not remember recent cartridges: %s\n", recent_.saveError().c_str());
    }
    const std::string title = "Cobble - " + (cart.title.empty() ? std::filesystem::path(path).filename().string() : cart.title);
    SDL_SetWindowTitle(window_, title.c_str());
}

void App::setPaused(bool paused) {
    if (paused_ && !paused) {
        machine_.stepOverBreakpoint();  // continuing from a breakpoint runs its instruction
        watchLine_[0].clear();
        watchLine_[1].clear();
        marks_.resumed();
    } else if (!paused_ && paused) {
        noteStop();
    }
    paused_ = paused;
    // The note added to a reload message while paused is out of date once emulation runs again.
    const std::string hint = " - paused, F5 to start";
    if (!paused && message_.size() >= hint.size() && message_.compare(message_.size() - hint.size(), hint.size(), hint) == 0) {
        message_.erase(message_.size() - hint.size());
        const size_t note = messageDetail_.find("\nEmulation was paused");
        if (note != std::string::npos) messageDetail_.erase(note);
    }
}

// A cartridge the user asked for: load it and let it run, even if the previous game was paused
// (a paused, freshly reset machine shows only a black screen).
bool App::openCartridge(const std::string& path) {
    if (isAssemblySource(path)) return openSource(path);
    if (!loadCartridge(path)) return false;
    setPaused(false);
    return true;
}

// An assembly file: build it and run the result. If it does not build, whatever was running keeps
// running, the errors are listed in the Build errors panel, and the first good build replaces it.
bool App::openSource(const std::string& path) {
    watcher_.stop();
    buildFailed_ = false;
    const bool ok = source_.open(path);
    recent_.add(path);
    if (!recent_.saveError().empty()) {
        std::fprintf(stderr, "cobble: could not remember recent cartridges: %s\n", recent_.saveError().c_str());
    }
    afterBuild(true);
    if (ok) setPaused(false);
    return ok;
}

// Shows the outcome of the build `source_` has just done.
void App::afterBuild(bool initial) {
    char when[16];
    const std::time_t t = std::time(nullptr);
    std::strftime(when, sizeof when, "%H:%M:%S", std::localtime(&t));
    const std::string path = source_.path();
    const std::string name = std::filesystem::path(path).filename().string();

    if (source_.lastBuildSucceeded()) {
        installCartridge(source_.cartridge(), path);
        lastGoodBuildTime_ = when;
        breakpoints_.resolve(runningSymbols());
        resolveMemoryTarget(hexTarget_, runningSymbols());
        if (!initial) {
            message_ = "Rebuilt " + name + " at " + when;
            if (!cartWarnings_.empty()) message_ += " (with warnings, see View > Cartridge info)";
            messageDetail_ = path + " or a file it includes changed on disk and was assembled again.";
            messageIsError_ = false;
            notePausedReload();
            std::fprintf(stderr, "cobble: %s rebuilt\n", name.c_str());
        }
        if (buildPanelAutoOpened_) showBuild_ = false;
        buildPanelAutoOpened_ = false;
        buildFailed_ = false;
        return;
    }

    const auto& errors = source_.diagnostics();
    const std::string running = cartPath_ == path
                                    ? "The previous build (" + lastGoodBuildTime_ + ") is still running."
                                    : "Nothing from this file is running yet.";
    message_ = "Build failed at " + std::string(when) + ": " + std::to_string(errors.size()) +
               (errors.size() == 1 ? " error" : " errors") + " in " + name + " - see View > Build errors";
    messageDetail_.clear();
    for (size_t i = 0; i < errors.size() && i < 15; ++i) {
        messageDetail_ += errors[i].file + (errors[i].line > 0 ? ":" + std::to_string(errors[i].line) : "") + ": " +
                          errors[i].message + "\n";
    }
    if (errors.size() > 15) messageDetail_ += "... and " + std::to_string(errors.size() - 15) + " more\n";
    messageDetail_ += "\n" + running;
    messageIsError_ = true;
    for (const auto& d : errors) {
        std::fprintf(stderr, "%s%s%s: %s\n", d.file.c_str(), d.line > 0 ? ":" : "",
                     d.line > 0 ? std::to_string(d.line).c_str() : "", d.message.c_str());
    }
    if (!buildFailed_) {
        buildPanelAutoOpened_ = !showBuild_;
        showBuild_ = true;
    }
    buildFailed_ = true;
}

void App::notePausedReload() {
    if (!paused_) return;
    // Rebuilding should not break into a debugging session, so the pause stays; but the reset
    // machine has nothing on screen yet, so say why.
    message_ += " - paused, F5 to start";
    messageDetail_ += "\nEmulation was paused and stays paused; the new version starts from reset when you press F5.";
}

void App::reloadChangedCartridge() {
    char when[16];
    const std::time_t t = std::time(nullptr);
    std::strftime(when, sizeof when, "%H:%M:%S", std::localtime(&t));
    const std::string name = std::filesystem::path(cartPath_).filename().string();
    std::string error;
    if (loadCartridge(cartPath_, &error)) {
        message_ = "Reloaded " + name + " at " + when;
        if (!cartWarnings_.empty()) message_ += " (with warnings, see View > Cartridge info)";
        messageDetail_ = cartPath_ + " changed on disk and was loaded again.";
        notePausedReload();
        messageIsError_ = false;
        std::fprintf(stderr, "cobble: %s changed on disk, reloaded\n", cartPath_.c_str());
    } else {
        // The running game is left alone; it is replaced as soon as the file changes again.
        message_ = "Reload of " + name + " failed at " + when + ": " + error;
        messageDetail_ = cartPath_ + " changed on disk but could not be loaded:\n" + error +
                         "\n\nThe previous version is still running. Rebuild the cartridge to try again.";
        messageIsError_ = true;
    }
}

void App::saveScreenshot() {
    if (!machine_.hasCartridge()) {
        message_ = "No cartridge, so no picture to save";
        messageDetail_.clear();
        messageIsError_ = true;
        return;
    }
    const std::string path = nextScreenshotPath(cartPath_, std::time(nullptr));
    std::string error;
    if (writePng(path, machine_.frame().data(), cobble::kScreenWidth, cobble::kScreenHeight, error)) {
        message_ = "Saved " + std::filesystem::path(path).filename().string();
        messageDetail_ = "Screenshot saved as " + path;
        messageIsError_ = false;
    } else {
        message_ = "Could not save screenshot: " + error;
        messageDetail_ = "Could not write " + path + ":\n" + error;
        messageIsError_ = true;
    }
    std::fprintf(stderr, "cobble: %s\n", messageDetail_.c_str());
}

// The 256 tiles in tile RAM as one 128x128 picture next to the cartridge, in the default palette's
// colours, ready for the assembler's .incpng.
void App::saveTiles() {
    messageIsError_ = true;
    if (!machine_.hasCartridge()) {
        message_ = "No cartridge, so no tiles to save";
        messageDetail_.clear();
        return;
    }
    bool empty = true;
    for (uint16_t a = 0xC000; a < 0xE000 && empty; ++a) empty = machine_.peek(a) == 0;
    if (empty) {
        message_ = "Tile RAM is empty, so there is nothing to save yet";
        messageDetail_ = "The game has not copied any tiles into tile RAM ($C000-$DFFF). It does that as it starts: "
                         "let it run for a moment (F5 if paused) and try again.";
        return;
    }
    const std::vector<uint32_t> sheet = tileSheet([this](uint16_t a) { return machine_.peek(a); });
    const std::string path = nextTilesPath(cartPath_, std::time(nullptr));
    std::string error;
    if (writePng(path, sheet.data(), kTileSheetWidth, kTileSheetHeight, error)) {
        message_ = "Saved " + std::filesystem::path(path).filename().string();
        messageDetail_ = "The 256 tiles in tile RAM, 16 to a row, saved as " + path +
                         "\nInclude it in a program with .incpng \"" + std::filesystem::path(path).filename().string() + "\".";
        messageIsError_ = false;
    } else {
        message_ = "Could not save tiles: " + error;
        messageDetail_ = "Could not write " + path + ":\n" + error;
    }
    std::fprintf(stderr, "cobble: %s\n", messageDetail_.c_str());
}

// Only the picture changes: the game's memory and registers are not touched (Machine::setSpritesHidden).
void App::setSpritesHidden(bool hidden) {
    machine_.setSpritesHidden(hidden);
    if (machine_.hasCartridge()) machine_.redrawFrame();
}

void App::reset() {
    if (!machine_.hasCartridge()) return;
    machine_.reset();
    silenceAudio();
    marks_.reset(machine_);
    watchLine_[0].clear();
    watchLine_[1].clear();
    console_.clear();
    frameAccumulator_ = 0;
}

void App::setWindowScale(int scale) {
    // The picture at this size, plus the column of panels beside it if any are open.
    const int w = std::max(cobble::kScreenWidth * scale,
                           bottomReserve_ > 0 ? int(std::ceil(memoryMinWidth() + 2 * kPanelMargin)) : 0) +
                  int(std::ceil(columnReserve_));
    const int h = std::max(cobble::kScreenHeight * scale + int(std::ceil(menuHeight_ + statusHeight_ + bottomReserve_)),
                           int(std::ceil(columnBottom_ + statusHeight_)));
    SDL_SetWindowSize(window_, w, h);
    pictureScale_ = float(scale);
    fitSettleFrames_ = 30;
    lastFitW_ = lastFitH_ = 0;
}

// ---------------------------------------------------------------------------------------------
// Drawing

void App::drawUi() {
    drawMenuBar();
    drawStatusBar();
    for (int i = 0; i < kPanelCount; ++i) {
        PanelState& p = panels_[size_t(i)];
        const bool open = *panelFlag(Panel(i));
        if (open && !p.wasOpen) p.placed = p.userMoved = false;  // just opened: it goes in the column
        p.wasOpen = open;
    }
    layoutPanelColumn();
    if (showCpu_) drawCpuWindow();
    if (showConsole_) drawConsoleWindow();
    if (showCartridge_) drawCartridgeWindow();
    if (showBuild_) drawBuildWindow();
    if (showTiles_) drawTileInspectorWindow();
    else tileLink_.unlink();  // nothing shows the kept pixel any more
    if (showMemory_) drawMemoryWindow();
    if (showAbout_) drawAboutWindow();

    if (!machine_.hasCartridge()) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const std::string waiting = "Waiting for a successful build of " +
                                    std::filesystem::path(source_.path()).filename().string() +
                                    ".\nThe errors are listed in View > Build errors.";
        const char* text = source_.active() ? waiting.c_str()
                           : recent_.paths().empty()
                               ? "No cartridge.\nOpen one with File > Open (Ctrl+O),\nor drop a .cob or .asm file on this window."
                               : "No cartridge.\nOpen one with File > Open (Ctrl+O) or File > Open recent,\nor drop a .cob or .asm file on this window.";
        const ImVec2 size = ImGui::CalcTextSize(text);
        ImGui::GetBackgroundDrawList()->AddText(
            ImVec2(vp->Pos.x + (float(pictureAreaWidth()) - size.x) * 0.5f, vp->Pos.y + (vp->Size.y - size.y) * 0.5f),
            IM_COL32(200, 200, 210, 255), text);
    }
    // A paused console that has not finished a frame since it was loaded or reset has nothing on
    // screen but black; say why instead of leaving a blank picture.
    if (machine_.hasCartridge() && paused_ && machine_.framesCompleted() == 0 && !machine_.cpu.faulted) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const char* text = "Paused before the first frame.\nPress F5 to start, or F6 / F7 to step.";
        const ImVec2 size = ImGui::CalcTextSize(text);
        const ImVec2 pos(vp->Pos.x + (float(pictureAreaWidth()) - size.x) * 0.5f,
                         vp->Pos.y + menuHeight_ + (vp->Size.y - menuHeight_ - statusHeight_ - size.y) * 0.5f);
        ImGui::GetBackgroundDrawList()->AddText(pos, IM_COL32(230, 200, 90, 255), text);
    }

    std::string chosen;
    if (browser_.draw(chosen)) openCartridge(chosen);
}

void App::drawMenuBar() {
    if (!ImGui::BeginMainMenuBar()) return;
    menuHeight_ = ImGui::GetWindowSize().y;
    const bool cart = machine_.hasCartridge();
    if (ImGui::BeginMenu("File")) {
        if (ImGui::MenuItem("Open cartridge...", "Ctrl+O")) {
            browser_.open(cartPath_.empty() ? std::string()
                                            : std::filesystem::path(cartPath_).parent_path().string());
        }
        drawRecentMenu();
        const std::string& reloadPath = source_.active() ? source_.path() : cartPath_;
        if (ImGui::MenuItem("Reload", nullptr, false, !reloadPath.empty())) openCartridge(std::string(reloadPath));
        if (ImGui::MenuItem("Save screenshot", "F12", false, cart)) saveScreenshot();
        if (ImGui::MenuItem("Save tiles as PNG", nullptr, false, cart)) saveTiles();
        if (!recorder_.recording()) {
            if (ImGui::MenuItem("Record sound as WAV", nullptr, false, cart)) startSoundRecording();
        } else {
            char label[64];
            std::snprintf(label, sizeof label, "Stop recording sound and save (%.1f s)",
                          double(recorder_.samples()) / cobble::kSampleRate);
            if (ImGui::MenuItem(label)) stopSoundRecording();
        }
        if (ImGui::MenuItem("Eject", nullptr, false, cart || source_.active())) {
            machine_.ejectCartridge();
            breakpoints_.clear();
            watcher_.stop();
            source_.close();
            if (buildPanelAutoOpened_) showBuild_ = false;
            buildPanelAutoOpened_ = buildFailed_ = false;
            lastGoodBuildTime_.clear();
            message_.clear();
            messageDetail_.clear();
            cartPath_.clear();
            cartWarnings_.clear();
            SDL_SetWindowTitle(window_, "Cobble");
        }
        ImGui::Separator();
        if (ImGui::MenuItem("Quit", "Ctrl+Q")) running_ = false;
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Console")) {
        if (ImGui::MenuItem("Pause", "F5", paused_)) setPaused(!paused_);
        if (ImGui::MenuItem("Reset", "Ctrl+R", false, cart)) reset();
        ImGui::MenuItem("Sound", nullptr, &soundOn_, audio_ != 0);
        ImGui::Separator();
        if (ImGui::MenuItem("Step frame", "F6", false, cart && paused_)) stepFrame();
        if (ImGui::MenuItem("Step instruction", "F7", false, cart && paused_)) stepOne();
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")) {
        for (int s = 1; s <= 6; ++s) {
            const std::string label = std::to_string(s) + "x (" + std::to_string(cobble::kScreenWidth * s) + "x" +
                                      std::to_string(cobble::kScreenHeight * s) + ")";
            if (ImGui::MenuItem(label.c_str())) setWindowScale(s);
        }
        ImGui::Separator();
        ImGui::MenuItem("CPU", nullptr, &showCpu_);
        ImGui::MenuItem("Debug output", nullptr, &showConsole_);
        ImGui::MenuItem("Cartridge info", nullptr, &showCartridge_);
        ImGui::MenuItem("Memory", nullptr, &showMemory_);
        ImGui::MenuItem("Tile inspector", nullptr, &showTiles_);
        bool hide = machine_.spritesHidden();
        if (ImGui::MenuItem("Hide sprites in the picture", nullptr, &hide)) setSpritesHidden(hide);
        ImGui::MenuItem("Build errors", nullptr, &showBuild_);
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Help")) {
        ImGui::MenuItem("Controls and about", nullptr, &showAbout_);
        ImGui::EndMenu();
    }
    ImGui::EndMainMenuBar();
}

void App::drawRecentMenu() {
    if (!ImGui::BeginMenu("Open recent", !recent_.paths().empty())) return;
    std::string open, forget;
    for (size_t i = 0; i < recent_.paths().size(); ++i) {
        const std::string& path = recent_.paths()[i];
        const std::filesystem::path p(path);
        std::error_code ec;
        const bool exists = std::filesystem::is_regular_file(p, ec);
        // "name  (folder)" reads better than a long path; ## keeps labels unique for ImGui.
        const std::string label = p.filename().string() + "  (" + p.parent_path().string() + ")" +
                                  (exists ? "" : "  - missing") + "##recent" + std::to_string(i);
        const std::string shortcut = i < 9 ? "Ctrl+" + std::to_string(i + 1) : "";
        if (exists) {
            if (ImGui::MenuItem(label.c_str(), shortcut.c_str())) open = path;
        } else {
            // A moved or deleted cartridge stays visible (greyed) so it does not vanish unexplained;
            // clicking it removes it.
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            if (ImGui::MenuItem(label.c_str())) forget = path;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s no longer exists. Click to remove it from the list.", path.c_str());
        }
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Clear list")) recent_.clear();
    ImGui::EndMenu();
    if (!forget.empty()) recent_.remove(forget);
    if (!open.empty()) openCartridge(open);
}

void App::drawStatusBar() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    statusHeight_ = ImGui::GetFrameHeight();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x, vp->Pos.y + vp->Size.y - statusHeight_));
    ImGui::SetNextWindowSize(ImVec2(vp->Size.x, statusHeight_));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 2));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0);
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
                                   ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##status", nullptr, flags)) {
        if (!machine_.hasCartridge()) {
            ImGui::TextUnformatted("No cartridge");
        } else if (machine_.cpu.faulted) {
            ImGui::TextColored(kErrorColour, "CPU fault at $%04X (opcode $%02X) - reset with Ctrl+R", machine_.cpu.faultPc,
                               machine_.cpu.faultOpcode);
        } else if (paused_) {
            ImGui::TextColored(kWarnColour, "Paused (F5 to continue)");
        } else {
            if (emulatedFps_ > 0) ImGui::Text("Running  %.0f fps", double(emulatedFps_));
            else ImGui::TextUnformatted("Running");
        }
        if (machine_.spritesHidden()) {
            ImGui::SameLine(0, 24);
            ImGui::TextColored(kWarnColour, "Sprites hidden (View only)");
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("The picture is drawn without sprites. The game's memory is not changed.\nTurn off in View > Hide sprites in the picture.");
        }
        if (!message_.empty()) {
            ImGui::SameLine(0, 24);
            ImGui::TextColored(messageIsError_ ? kErrorColour : kWarnColour, "%s", message_.c_str());
            if (!messageDetail_.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", messageDetail_.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

// Where the picture is in the window, and its scale. False when there is nothing to draw.
bool App::pictureRect(SDL_FRect& rect, float& scale) const {
    if (!machine_.hasCartridge()) return false;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float availW = float(pictureAreaWidth());
    const float availH = vp->Size.y - menuHeight_ - statusHeight_ - bottomReserve_;
    scale = std::min(availW / cobble::kScreenWidth, availH / cobble::kScreenHeight);
    if (scale >= 1.0f) scale = std::floor(scale);  // whole-number scaling keeps every pixel the same size
    if (scale <= 0) return false;
    const float w = cobble::kScreenWidth * scale, h = cobble::kScreenHeight * scale;
    rect = SDL_FRect{(availW - w) * 0.5f, menuHeight_ + (availH - h) * 0.5f, w, h};
    return true;
}

void App::drawScreen() {
    SDL_FRect dst;
    float scale = 0;
    if (!pictureRect(dst, scale)) return;
    // The picture's size is what a window resize left it at, not what a panel taking room beside it
    // has squeezed it to since: the window is grown back to that size (layoutPanelColumn).
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    if (vp->Size.x != viewW_ || vp->Size.y != viewH_) {
        viewW_ = vp->Size.x;
        viewH_ = vp->Size.y;
        pictureScale_ = scale;
    }
    SDL_RenderCopyF(renderer_, screen_, nullptr, &dst);
}

bool* App::panelFlag(Panel panel) {
    switch (panel) {
        case kPanelCpu: return &showCpu_;
        case kPanelConsole: return &showConsole_;
        case kPanelCartridge: return &showCartridge_;
        case kPanelBuild: return &showBuild_;
        case kPanelTiles: return &showTiles_;
        case kPanelMemory: return &showMemory_;
        default: return &showAbout_;
    }
}

// The part of the window left of the column of panels, where the picture goes.
int App::pictureAreaWidth() const {
    return int(ImGui::GetMainViewport()->Size.x - columnReserve_);
}

// Works out, once a frame before the panels are drawn, where each one goes in the column to the right
// of the picture, and makes the window big enough for the picture and the whole column. Panels the
// user has dragged away, and the About panel, stay out of it.
void App::layoutPanelColumn() {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    std::vector<int> members;
    std::vector<PanelRect> sizes;
    for (int i = 0; i < kPanelCount; ++i) {
        const PanelState& p = panels_[size_t(i)];
        if (i == kPanelAbout || i == kPanelMemory || !*panelFlag(Panel(i)) || p.userMoved) continue;
        members.push_back(i);
        sizes.push_back({0, 0, p.w, p.h});
    }
    const PanelColumn column = stackPanelColumn(vp->Size.x, menuHeight_ + kPanelMargin, kPanelMargin, sizes);
    for (size_t k = 0; k < members.size(); ++k) columnPos_[size_t(members[k])] = column.pos[k];
    columnReserve_ = column.width > 0 ? column.width + 2 * kPanelMargin : 0;
    columnBottom_ = column.width > 0 ? column.bottom : 0;
    // The Memory panel sits under the picture, left of the column, unless the user has moved it.
    bottomReserve_ = showMemory_ && !panels_[kPanelMemory].userMoved ? memoryPanelHeight() + 2 * kPanelMargin : 0;

    if (fitSettleFrames_ > 0) {
        --fitSettleFrames_;
        return;
    }
    if (columnReserve_ == 0 && bottomReserve_ == 0) return;
    // Grow (never shrink) to show the picture at the size it has now beside the column and above the
    // Memory panel, and the column from the top to the last panel. A screen too small for that gets as much as it has.
    WindowSize limit{1 << 20, 1 << 20};
    SDL_Rect usable{0, 0, 1 << 20, 1 << 20};
    int top = 30, left = 0, bottom = 0, right = 0;  // the window's frame, if the window manager won't say
    const bool haveScreen = SDL_GetDisplayUsableBounds(SDL_GetWindowDisplayIndex(window_), &usable) == 0;
    SDL_GetWindowBordersSize(window_, &top, &left, &bottom, &right);
    if (haveScreen) limit = {usable.w - left - right, usable.h - top - bottom};
    // A panel the window is too short for is cut down to the window; its content's height is what it needs.
    float cutOff = 0;
    for (int i : members) cutOff += std::max(0.0f, panels_[size_t(i)].wantH - panels_[size_t(i)].h);
    const float picture = std::max(pictureScale_, 1.0f);
    const float pictureW = std::max(cobble::kScreenWidth * picture, bottomReserve_ > 0 ? memoryMinWidth() + 2 * kPanelMargin : 0);
    const int needW = int(std::ceil(pictureW + columnReserve_));
    const int needH = int(std::ceil(std::max(column.bottom + cutOff + statusHeight_,
                                             cobble::kScreenHeight * picture + menuHeight_ + statusHeight_ + bottomReserve_)));
    const WindowSize now{int(vp->Size.x), int(vp->Size.y)};
    const WindowSize want = growWindowToFit(now, limit, needW, needH);
    if ((want.w != now.w || want.h != now.h) && (want.w != lastFitW_ || want.h != lastFitH_)) {
        SDL_SetWindowSize(window_, want.w, want.h);
        if (haveScreen) {  // the new size must not run off the screen
            int x, y;
            SDL_GetWindowPosition(window_, &x, &y);
            const int maxX = usable.x + usable.w - right - want.w, maxY = usable.y + usable.h - bottom - want.h;
            x = std::max(usable.x + left, std::min(x, maxX));
            y = std::max(usable.y + top, std::min(y, maxY));
            SDL_SetWindowPosition(window_, x, y);
        }
        lastFitW_ = want.w;
        lastFitH_ = want.h;
        fitSettleFrames_ = 30;
    }
}

// Called before ImGui::Begin of a panel that lives in the column: puts it in its place, unless the
// user has dragged it somewhere else.
void App::dockPanel(Panel panel) {
    if (panels_[size_t(panel)].userMoved) return;
    const PanelPos pos = columnPos_[size_t(panel)];
    ImGui::SetNextWindowPos(ImVec2(pos.x, pos.y), ImGuiCond_Always);
}

// Called right after ImGui::Begin of a panel. Remembers where the panel is and notices when the user
// drags a column panel away. The About panel, which is not in the column, is moved off any other open
// panel when it has just been opened (keeping where it was if that covers nothing).
void App::keepPanelClear(Panel panel) {
    PanelState& p = panels_[size_t(panel)];
    const ImGuiWindow* win = ImGui::GetCurrentWindowRead();
    if (panel != kPanelAbout) {
        if (ImGui::GetCurrentContext()->MovingWindow == win) p.userMoved = true;
    } else if (!p.placed && !win->Hidden) {
        // An auto-sized panel shown for the first time is invisible for a frame while ImGui measures it;
        // place it once its size is known.
        std::vector<PanelRect> others;
        for (int i = 0; i < kPanelCount; ++i) {
            const PanelState& o = panels_[size_t(i)];
            if (i != panel && *panelFlag(Panel(i)) && o.w > 0) others.push_back({o.x, o.y, o.w, o.h});
        }
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const PanelRect area{vp->Pos.x + kPanelMargin, vp->Pos.y + menuHeight_ + kPanelMargin,
                             vp->Size.x - 2 * kPanelMargin, vp->Size.y - menuHeight_ - statusHeight_ - 2 * kPanelMargin};
        const ImVec2 pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
        const PanelPos best = placePanel(area, size.x, size.y, {pos.x, pos.y}, others);
        if (best.x != pos.x || best.y != pos.y) ImGui::SetWindowPos(ImVec2(best.x, best.y));
        p.placed = true;
    }
    const ImVec2 pos = ImGui::GetWindowPos(), size = ImGui::GetWindowSize();
    p.x = pos.x;
    p.y = pos.y;
    p.w = size.x;
    p.h = size.y;
}

// Width for a panel's text: as wide as its widest line, but never wider than the window allows
// (beyond that it wraps).
float App::panelTextWidth(float widest) const {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float limit = vp->Size.x - 2 * kPanelMargin - 2 * ImGui::GetStyle().WindowPadding.x;
    return std::max(1.0f, std::min(widest, limit)) + 1.0f;  // +1: rounding must not wrap the widest line
}

void App::drawCpuWindow() {
    constexpr int kListingLines = 16;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiStyle& style = ImGui::GetStyle();
    const auto peek = [this](uint16_t a) { return machine_.peek(a); };
    // A game opened from its .asm shows the source's names: only while what is running is that source's
    // last good build (a build that failed leaves the older one running, with its own names).
    const SymbolTable* symbols = runningSymbols();

    // The panel fits its content exactly: as tall as the registers and 16 listing lines, and as wide as
    // the widest line the listing can have, which depends on the longest name in the program (a
    // store to "name+255" is the longest form). The width must not follow the lines on screen, or the
    // panel would change size as you step. Only a window too small for that makes it scroll.
    const std::string longestLine = "*> 0000  00 00 00 00  ST [" + (symbols ? std::string(symbols->longestName(), 'W') : "w0") +
                                    "+255], r7";
    const float contentWidth = ImGui::CalcTextSize(longestLine.c_str()).x + ImGui::GetFontSize() * 0.5f;
    const float maxWidth = vp->Size.x - 2 * kPanelMargin;
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(contentWidth + 2 * style.WindowPadding.x, maxWidth), 0),
                                        ImVec2(maxWidth, std::max(100.0f, vp->Size.y - menuHeight_ - statusHeight_ - 2 * kPanelMargin)));
    dockPanel(kPanelCpu);
    const bool visible = ImGui::Begin("CPU", &showCpu_, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_HorizontalScrollbar);
    keepPanelClear(kPanelCpu);
    if (!visible) {
        ImGui::End();
        return;
    }
    const cobble::Cpu& c = machine_.cpu;
    const bool cart = machine_.hasCartridge();

    if (ImGui::Button(paused_ ? "Continue" : "Pause")) setPaused(!paused_);
    ImGui::SameLine();
    ImGui::BeginDisabled(!paused_ || !cart);
    if (ImGui::Button("Step")) stepOne();
    ImGui::SameLine();
    if (ImGui::Button("Frame")) stepFrame();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!cart);
    if (ImGui::Button("Reset")) reset();
    ImGui::EndDisabled();
    ImGui::Separator();

    for (int i = 0; i < 4; ++i) {
        ImGui::Text("r%d %02X  r%d %02X   w%d %04X", 2 * i, c.r[size_t(2 * i)], 2 * i + 1, c.r[size_t(2 * i + 1)], i,
                    c.pairValue(i));
    }
    ImGui::Text("PC %04X   SP %04X", c.pc, c.sp);
    ImGui::Text("F  %02X    %c %c %c %c %c", c.f, c.flag(cobble::Cpu::I) ? 'I' : '-', c.flag(cobble::Cpu::V) ? 'V' : '-',
                c.flag(cobble::Cpu::N) ? 'N' : '-', c.flag(cobble::Cpu::Z) ? 'Z' : '-', c.flag(cobble::Cpu::C) ? 'C' : '-');
    ImGui::Text("Line %3d  cycle %3d   frame %llu", machine_.line(), machine_.lineCycle(),
                static_cast<unsigned long long>(machine_.framesCompleted()));
    ImGui::Text("%s%s%s", c.halted ? "HALT  " : "", machine_.irqPending() ? "vblank pending  " : "",
                c.faulted ? "FAULTED" : "");
    // The sound channel, dimmed while nothing can be heard; it is read live, so it follows every step.
    const SoundView sound = describeSound(machine_);
    if (!sound.audible) ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextUnformatted(sound.levels.c_str());
    ImGui::TextUnformatted(sound.status.c_str());
    if (!sound.audible) ImGui::PopStyleColor();
    // What the last watched write did (two lines, always there so the panel keeps its height).
    ImGui::PushStyleColor(ImGuiCol_Text, kBreakpointColour);
    ImGui::TextUnformatted(watchLine_[0].empty() ? " " : watchLine_[0].c_str());
    ImGui::TextUnformatted(watchLine_[1].empty() ? " " : watchLine_[1].c_str());
    ImGui::PopStyleColor();
    ImGui::Separator();

    bool atPc = true;
    int shown = 0;
    int clicked = -1;  // address of the listing line the user clicked, to toggle a breakpoint there
    const ImVec4 pcColour(0.5f, 0.9f, 1.0f, 1.0f);
    for (const ListingLine& line : buildListing(peek, c.pc, kListingLines, symbols)) {
        ++shown;
        ImGui::PushID(shown);
        if (line.isLabel) {
            ImGui::PushStyleColor(ImGuiCol_Text, kLabelColour);
            if (ImGui::Selectable(line.text.c_str())) clicked = line.addr;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to set or clear a breakpoint here");
            ImGui::PopID();
            continue;
        }
        char bytes[16] = {};
        int n = 0;
        for (int k = 0; k < line.length && k < 4; ++k) {
            n += std::snprintf(bytes + n, sizeof bytes - size_t(n), "%02X ", peek(uint16_t(line.addr + k)));
        }
        const Breakpoint* bp = breakpoints_.anyAt(line.addr);
        char text[96];
        std::snprintf(text, sizeof text, "%c%c %04X  %-12s %s", bp ? (bp->active() ? '*' : 'o') : ' ', atPc ? '>' : ' ',
                      line.addr, bytes, line.text.c_str());
        const ImVec4 colour = atPc ? pcColour : bp && bp->active() ? kBreakpointColour : bp ? kDisabledBreakpointColour
                                                                                            : ImGui::GetStyleColorVec4(ImGuiCol_Text);
        ImGui::PushStyleColor(ImGuiCol_Text, colour);
        if (ImGui::Selectable(text)) clicked = line.addr;
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to set or clear a breakpoint here");
        ImGui::PopID();
        atPc = false;
    }
    if (clicked >= 0) {
        breakpoints_.toggleAt(uint16_t(clicked), symbols);
        breakpointError_.clear();
    }
    for (; shown < kListingLines; ++shown) ImGui::TextUnformatted(" ");  // keep the panel's height steady
    drawBreakpoints(symbols);
    const ImGuiWindow* win = ImGui::GetCurrentWindowRead();
    panels_[kPanelCpu].wantH = win->ContentSize.y + 2 * win->WindowPadding.y + win->DecoOuterSizeY1 + win->DecoOuterSizeY2 -
                               win->ScrollbarSizes.y;
    ImGui::End();
}

// The breakpoint list and the box for adding one by name or address.
void App::drawBreakpoints(const SymbolTable* symbols) {
    constexpr int kVisibleRows = 3;  // the list scrolls beyond this, so the panel keeps its height
    ImGui::Separator();

    bool submit = false;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    submit |= ImGui::InputTextWithHint("##bpinput", symbols ? "label or $addr" : "$addr", breakpointInput_,
                                       sizeof breakpointInput_, ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Stop at an instruction: a label in the cartridge (%s) or an address below $A000.\n"
                          "Stop after a write that changes a variable or register: a RAM label (%s) or an address from $A000.\n"
                          "You can also click a line of the listing to stop at it.",
                          symbols ? "spawn_apple" : "needs a game opened from its .asm", symbols ? "speed" : "or $A003");
    }
    ImGui::SameLine();
    submit |= ImGui::Button("Add");
    ImGui::BeginDisabled(breakpoints_.empty());
    ImGui::SameLine();
    if (ImGui::Button("Remove all")) breakpoints_.clear();
    ImGui::EndDisabled();
    if (submit) {
        if (breakpoints_.add(breakpointInput_, symbols, breakpointError_)) breakpointInput_[0] = '\0';
    }
    if (!breakpointError_.empty()) ImGui::TextColored(kErrorColour, "%s", breakpointError_.c_str());

    const float rowHeight = ImGui::GetFrameHeightWithSpacing();
    if (ImGui::BeginChild("##breakpoints", ImVec2(0, rowHeight * kVisibleRows + ImGui::GetStyle().WindowPadding.y),
                          ImGuiChildFlags_Borders)) {
        if (breakpoints_.empty()) ImGui::TextDisabled("No breakpoints");
        int remove = -1;
        for (size_t i = 0; i < breakpoints_.all().size(); ++i) {
            const Breakpoint& b = breakpoints_.all()[i];
            ImGui::PushID(int(i));
            bool enabled = b.enabled;
            if (ImGui::Checkbox("##on", &enabled)) breakpoints_.setEnabled(i, enabled);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(enabled ? "Switch off" : "Switch on");
            ImGui::SameLine();
            if (ImGui::SmallButton("x")) remove = int(i);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove");
            ImGui::SameLine();
            std::string text = Breakpoints::describe(b);
            if (b.watch && b.resolved) {
                char value[16];
                std::snprintf(value, sizeof value, "  = %02X", machine_.peek(b.addr));
                text += value;
            }
            if (!b.resolved) text += "  not in this build";
            ImGui::PushStyleColor(ImGuiCol_Text, !b.resolved ? kWarnColour : b.enabled ? kBreakpointColour : kDisabledBreakpointColour);
            ImGui::TextUnformatted(text.c_str());
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
        if (remove >= 0) breakpoints_.remove(size_t(remove));
    }
    ImGui::EndChild();
}

// ---------------------------------------------------------------------------------------------
// The Memory panel: the game's variables, and a hex view of any part of memory.

namespace {
constexpr int kHexRows = 8;           // rows of the hex view in the panel's docked height
constexpr int kHexBytesPerRow = 16;
constexpr int kVariableNameCols = 14;  // longest name shown whole
constexpr int kVariablesCols = kVariableNameCols + 1 + 8 * 3 + 9;  // name, 8 bytes, "= $1234" / "(255)"
constexpr int kHexCols = 6 + kHexBytesPerRow * 3 + 4;
constexpr int kMaxVariableBytes = 64;  // more of a big array is for the hex view
}  // namespace

// The panel docked under the picture is as tall as its hex view's rows need.
float App::memoryPanelHeight() const {
    const ImGuiStyle& st = ImGui::GetStyle();
    return ImGui::GetFrameHeight() + 2 * st.WindowPadding.y + ImGui::GetFrameHeightWithSpacing() +
           2 * st.WindowPadding.y + kHexRows * ImGui::GetTextLineHeightWithSpacing() + 2;
}

float App::memoryMinWidth() const {
    const ImGuiStyle& st = ImGui::GetStyle();
    const float ch = ImGui::CalcTextSize("0").x;
    return ch * (kVariablesCols + kHexCols) + 6 * st.WindowPadding.x + 2 * st.ItemSpacing.x + st.ScrollbarSize;
}

// Points the hex view at a name or address, and remembers it for the next build.
// Points the hex view at a target. Paging keeps the bytes of a tile marked; anything else clears them.
void App::sendHexView(const MemoryTarget& target, bool keepHighlight) {
    if (!keepHighlight) tileLink_.unlink();
    hexTarget_ = target;
    hexTarget_.resolved = true;
    hexTargetSet_ = true;
    hexError_.clear();
}

void App::drawMemoryWindow() {
    PanelState& state = panels_[kPanelMemory];
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoCollapse;
    if (!state.userMoved) {
        // Under the picture, as wide as the space left of the column of panels.
        const float h = memoryPanelHeight();
        ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + kPanelMargin, vp->Pos.y + vp->Size.y - statusHeight_ - kPanelMargin - h),
                                ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(std::max(1.0f, float(pictureAreaWidth()) - 2 * kPanelMargin), h), ImGuiCond_Always);
        flags |= ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
    } else {
        ImGui::SetNextWindowSize(ImVec2(memoryMinWidth(), memoryPanelHeight()), ImGuiCond_FirstUseEver);
    }
    const bool visible = ImGui::Begin("Memory", &showMemory_, flags);
    keepPanelClear(kPanelMemory);
    if (!visible) {
        ImGui::End();
        return;
    }
    const SymbolTable* symbols = runningSymbols();
    const ImGuiStyle& st = ImGui::GetStyle();
    const float ch = ImGui::CalcTextSize("0").x;
    const float varsWidth = ch * kVariablesCols + 2 * st.WindowPadding.x + st.ScrollbarSize;

    // Top row: the variables' heading over their list, then the hex view's controls over the hex view.
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Variables");
    ImGui::SameLine(varsWidth + st.ItemSpacing.x + st.WindowPadding.x);
    ImGui::SetNextItemWidth(ch * 20 + 2 * st.FramePadding.x);
    char typedBefore[sizeof hexInput_];
    std::memcpy(typedBefore, hexInput_, sizeof typedBefore);
    bool go = ImGui::InputTextWithHint("##hexgo", "name or $addr", hexInput_, sizeof hexInput_,
                                       ImGuiInputTextFlags_EnterReturnsTrue);
    // Typing an address is choosing where to look: the Tile inspector's pixel stops steering the view. If
    // the user gives up with Escape, the view goes back to the kept pixel's tile; an address confirmed
    // with Enter (or a variable chosen) ends the link for good (sendHexView).
    if (ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
        TileInspection kept;
        const TileInspection::Hit* hit = keptPixelHit(kept);
        const bool wasSuspended = tileLink_.suspended();
        if (wasSuspended && tileLink_.resume(hit)) showTileBytes(*hit);
        if (wasSuspended) {
            hexInput_[0] = '\0';
            hexError_.clear();
        }
    } else if (std::memcmp(typedBefore, hexInput_, sizeof typedBefore) != 0) {
        tileLink_.suspend();
    }
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("Show memory from a variable (hist), a spot in it (hist+4), a constant (SPRITES) or an address ($E400).\n"
                          "Click a variable's name to show it here. The mouse wheel scrolls.\n"
                          "Orange bytes changed since the game last stopped.");
    }
    ImGui::SameLine();
    go |= ImGui::Button("Go");
    if (go) {
        MemoryTarget t;
        if (parseMemoryTarget(hexInput_, symbols, t, hexError_)) {
            sendHexView(t);
            hexInput_[0] = '\0';
        }
    }
    ImGui::SameLine();
    const int page = kHexBytesPerRow * kHexRows;
    if (ImGui::Button("<")) sendHexView({"", 0, uint16_t((hexTarget_.addr & ~0xF) - page)}, true);
    ImGui::SameLine();
    if (ImGui::Button(">")) sendHexView({"", 0, uint16_t((hexTarget_.addr & ~0xF) + page)}, true);
    ImGui::SameLine();
    if (!hexError_.empty()) {
        ImGui::TextColored(kErrorColour, "%s", hexError_.c_str());
    } else if (!hexTarget_.resolved) {
        ImGui::TextColored(kWarnColour, "'%s' is gone", describeMemoryTarget(hexTarget_).c_str());
    } else if (!paused_) {
        ImGui::TextDisabled("running");
    } else if (marks_.count() > 0) {
        ImGui::TextColored(kChangedColour, "%d byte%s changed", marks_.count(), marks_.count() == 1 ? "" : "s");
    } else {
        ImGui::TextDisabled("no changes");
    }

    drawVariables(symbols, varsWidth);
    ImGui::SameLine();
    drawHexView();
    ImGui::End();
}

void App::drawVariables(const SymbolTable* symbols, float width) {
    const float ch = ImGui::CalcTextSize("0").x;
    if (!ImGui::BeginChild("##variables", ImVec2(width, 0), ImGuiChildFlags_Borders)) {
        ImGui::EndChild();
        return;
    }
    if (!symbols) {
        ImGui::TextDisabled("Names need a game opened\nfrom its .asm file.");
    } else if (symbols->variables().empty()) {
        ImGui::TextDisabled("The program has no variables\n(labels in .ram).");
    }
    const std::vector<Variable> none;
    const std::vector<Variable>& variables = symbols ? symbols->variables() : none;
    const float valueX = ch * (kVariableNameCols + 1);
    for (size_t i = 0; i < variables.size(); ++i) {
        const Variable& v = variables[i];
        ImGui::PushID(int(i));
        const bool shown = hexTarget_.resolved && !hexTarget_.name.empty() && hexTarget_.name == v.name;
        if (ImGui::Selectable(v.name.c_str(), shown, 0, ImVec2(valueX - ImGui::GetStyle().ItemSpacing.x, 0))) {
            sendHexView({v.name, 0, v.addr});
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s at $%04X, %d byte%s\nClick to show it in the hex view", v.name.c_str(), v.addr, v.size, v.size == 1 ? "" : "s");
        const int shownBytes = std::min(v.size, kMaxVariableBytes);
        for (int k = 0; k < shownBytes; ++k) {
            if (k == 0) ImGui::SameLine(valueX);
            else if (k % 8 == 0) ImGui::SetCursorPosX(valueX);  // the next row of a long array lines up under the first
            else ImGui::SameLine(0, 0);
            const uint16_t a = uint16_t(v.addr + k);
            char text[8];
            std::snprintf(text, sizeof text, "%02X ", machine_.peek(a));
            ImGui::PushStyleColor(ImGuiCol_Text, marks_.changed(a) ? kChangedColour : ImGui::GetStyleColorVec4(ImGuiCol_Text));
            ImGui::TextUnformatted(text);
            ImGui::PopStyleColor();
        }
        if (v.size == 1) {
            ImGui::SameLine(0, 0);
            ImGui::TextDisabled("(%u)", machine_.peek(v.addr));
        } else if (v.size == 2) {
            ImGui::SameLine(0, 0);
            ImGui::TextDisabled("= $%04X", machine_.peek(v.addr) | (machine_.peek(uint16_t(v.addr + 1)) << 8));
        } else if (v.size > shownBytes) {
            ImGui::TextDisabled("%*s... %d bytes, see the hex view", kVariableNameCols + 1, "", v.size);
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
}

// Opens the Memory panel on the 32 bytes of a tile, marks them, and marks the byte with the pixel the
// Tile inspector is looking at. The pixel stays selected; nothing else changes.
void App::showTileBytes(const TileInspection::Hit& hit) {
    sendHexView({"", 0, hit.tileAddr});
    tileLink_.link(hit);
    showMemory_ = true;
}

// What is drawn at the kept pixel (in `storage`), or null: no pixel is kept, or nothing is drawn there.
const TileInspection::Hit* App::keptPixelHit(TileInspection& storage) const {
    SDL_FRect pic;
    float scale = 0;
    if (!tilePinned_ || !pictureRect(pic, scale)) return nullptr;
    storage = inspectPixel(machine_, tilePinX_, tilePinY_);
    return storage.shown >= 0 ? &storage.hits[size_t(storage.shown)] : nullptr;
}

// While the hex view is linked to the kept pixel, keeps it on what is drawn there: a pixel kept in another
// tile moves the view to that tile, another pixel of the same tile only moves the frame, and a pixel
// released (or with nothing drawn) takes the marks away. Paging the view by hand is left alone until the
// tile changes.
void App::followKeptPixel(const TileInspection::Hit* kept) {
    if (tileLink_.follow(kept) == TileLink::Follow::Moved) sendHexView({"", 0, tileLink_.start()}, true);
}

void App::drawHexView() {
    if (!ImGui::BeginChild("##hex", ImVec2(0, 0), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::EndChild();
        return;
    }
    if (!hexTargetSet_) {
        // Nothing asked for yet: the first variable, or the start of work RAM.
        const SymbolTable* symbols = runningSymbols();
        if (symbols && !symbols->variables().empty()) {
            const Variable& v = symbols->variables().front();
            sendHexView({v.name, 0, v.addr});
        } else {
            sendHexView({"", 0, cobble::mem::kRamStart});
        }
    }
    const float line = ImGui::GetTextLineHeightWithSpacing();
    int rows = std::max(1, int(ImGui::GetContentRegionAvail().y / line));
    // A name the build no longer has: the bytes are whatever now sits at its old address, not the variable.
    const bool stale = !hexTarget_.resolved;
    if (stale) {
        char old[16];
        std::snprintf(old, sizeof old, "$%04X", hexTarget_.addr);
        ImGui::TextColored(kWarnColour, "'%s' is gone: old address %s", describeMemoryTarget(hexTarget_).c_str(), old);
        --rows;
    }
    if (tileLink_.active()) {
        ImGui::TextColored(kLabelColour, "Following the kept pixel (%d, %d): tile $%02X", tilePinX_, tilePinY_, tileLink_.tile());
        ImGui::SameLine();
        if (ImGui::SmallButton("Unlink")) tileLink_.unlink();
        --rows;
    }
    if (ImGui::IsWindowHovered() && ImGui::GetIO().MouseWheel != 0) {
        const int step = ImGui::GetIO().MouseWheel > 0 ? -kHexBytesPerRow : kHexBytesPerRow;
        sendHexView({"", 0, uint16_t((hexTarget_.addr & ~0xF) + step)}, true);
    }
    const ImVec4 normal = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    const ImVec4 dim = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    const ImVec4 targetColour(0.5f, 0.9f, 1.0f, 1.0f);
    const uint32_t first = hexTarget_.addr & ~0xFu;
    for (int r = 0; r < rows; ++r) {
        const uint32_t base = first + uint32_t(r * kHexBytesPerRow);
        if (base > 0xFFFF) break;
        char head[16];
        std::snprintf(head, sizeof head, "%04X  ", base);
        ImGui::PushStyleColor(ImGuiCol_Text, dim);
        ImGui::TextUnformatted(head);
        ImGui::PopStyleColor();
        for (int k = 0; k < kHexBytesPerRow; ++k) {
            const uint16_t a = uint16_t(base + uint32_t(k));
            char text[8];
            std::snprintf(text, sizeof text, "%02X ", machine_.peek(a));
            ImGui::SameLine(0, 0);
            ImGui::PushStyleColor(ImGuiCol_Text, stale                 ? dim
                                                 : marks_.changed(a)   ? kChangedColour
                                                 : a == hexTarget_.addr ? targetColour
                                                                        : normal);
            ImGui::TextUnformatted(text);
            ImGui::PopStyleColor();
            const int inTile = stale ? -1 : tileLink_.offsetOf(a);
            const bool tileByte = inTile >= 0;
            if (tileByte) {
                const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(lo, ImVec2(hi.x, hi.y), IM_COL32(90, 200, 150, 50));
                if (a == tileLink_.pixelByte()) dl->AddRect(lo, ImVec2(hi.x, hi.y), IM_COL32(255, 255, 255, 255));
            }
            if (ImGui::IsItemHovered()) {
                char tile[160] = "";
                if (tileByte) {
                    std::snprintf(tile, sizeof tile, "\ntile $%02X byte %d: row %d, pixels %d and %d (high nibble is the left)%s",
                                  tileLink_.tile(), inTile, inTile / 4, (inTile % 4) * 2, (inTile % 4) * 2 + 1,
                                  a == tileLink_.pixelByte() ? "\nholds the kept pixel of the Tile inspector" : "");
                }
                ImGui::SetTooltip("$%04X = %02X (%u)%s%s", a, machine_.peek(a), machine_.peek(a),
                                  marks_.changed(a) ? "  changed since the last stop" : "", tile);
            }
        }
    }
    ImGui::EndChild();
}

void App::drawConsoleWindow() {
    const char* hint = "bytes the game writes to the DEBUG register ($FF20)";
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = ImGui::CalcTextSize("Clear").x + 2 * style.FramePadding.x + style.ItemSpacing.x +
                        ImGui::CalcTextSize(hint).x + 2 * style.WindowPadding.x + 2;
    const float height = ImGui::GetTextLineHeightWithSpacing() * 8;
    dockPanel(kPanelConsole);
    ImGui::SetNextWindowSize(ImVec2(width, height), ImGuiCond_FirstUseEver);
    const bool visible = ImGui::Begin("Debug output", &showConsole_);
    keepPanelClear(kPanelConsole);
    if (!visible) {
        ImGui::End();
        return;
    }
    if (ImGui::Button("Clear")) console_.clear();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", hint);
    if (ImGui::BeginChild("log", ImVec2(0, 0), ImGuiChildFlags_Borders)) {
        ImGui::TextUnformatted(console_.data(), console_.data() + console_.size());
        if (scrollConsole_) ImGui::SetScrollHereY(1.0f);
        scrollConsole_ = false;
    }
    ImGui::EndChild();
    ImGui::End();
}

void App::drawCartridgeWindow() {
    // Lines and their colours; the panel sizes itself to the widest one.
    std::vector<std::pair<ImVec4, std::string>> lines;
    const ImVec4 normal = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    if (!machine_.hasCartridge()) {
        lines.push_back({normal, "No cartridge loaded."});
    } else {
        char vectors[96];
        std::snprintf(vectors, sizeof vectors, "Reset vector: $%04X   vblank vector: $%04X",
                      machine_.peek(0) | (machine_.peek(1) << 8), machine_.peek(2) | (machine_.peek(3) << 8));
        lines.push_back({normal, "Title: " + (machine_.title().empty() ? std::string("(none)") : machine_.title())});
        lines.push_back({normal, "File: " + cartPath_});
        lines.push_back({normal, vectors});
        if (cartWarnings_.empty()) lines.push_back({normal, "Header OK."});
        for (const std::string& w : cartWarnings_) lines.push_back({kWarnColour, "Warning: " + w});
    }
    float widest = 0;
    for (const auto& line : lines) widest = std::max(widest, ImGui::CalcTextSize(line.second.c_str()).x);

    dockPanel(kPanelCartridge);
    const bool visible = ImGui::Begin("Cartridge info", &showCartridge_, ImGuiWindowFlags_AlwaysAutoResize);
    keepPanelClear(kPanelCartridge);
    if (visible) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + panelTextWidth(widest));
        for (const auto& line : lines) {
            ImGui::PushStyleColor(ImGuiCol_Text, line.first);
            ImGui::TextUnformatted(line.second.c_str());
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

void App::drawBuildWindow() {
    dockPanel(kPanelBuild);
    ImGui::SetNextWindowSize(ImVec2(440, 170), ImGuiCond_FirstUseEver);
    const bool visible = ImGui::Begin("Build errors", &showBuild_);
    keepPanelClear(kPanelBuild);
    if (!visible) {
        ImGui::End();
        return;
    }
    if (!source_.active()) {
        ImGui::TextDisabled("No .asm file is open. Open one with File > Open (Ctrl+O).");
        ImGui::End();
        return;
    }
    const std::string name = std::filesystem::path(source_.path()).filename().string();
    const auto& errors = source_.diagnostics();
    if (errors.empty()) {
        ImGui::Text("%s built without errors at %s.", name.c_str(), lastGoodBuildTime_.c_str());
    } else {
        ImGui::TextColored(kErrorColour, "%zu %s in %s", errors.size(), errors.size() == 1 ? "error" : "errors", name.c_str());
        ImGui::PushTextWrapPos(0);
        if (cartPath_ == source_.path()) {
            ImGui::TextDisabled("The build from %s is still running. Save the file again to rebuild.", lastGoodBuildTime_.c_str());
        } else {
            ImGui::TextDisabled("Nothing from this file is running yet. Save the file again to rebuild.");
        }
        ImGui::PopTextWrapPos();
        ImGui::Separator();
        if (ImGui::BeginChild("errors", ImVec2(0, 0))) {
            ImGui::PushTextWrapPos(0);
            for (size_t i = 0; i < errors.size(); ++i) {
                const cobble::Diagnostic& d = errors[i];
                std::string where = relativeToFolderOf(d.file, source_.path());
                if (d.line > 0) where += ":" + std::to_string(d.line);
                ImGui::PushID(int(i));
                ImGui::TextColored(kWarnColour, "%s", where.c_str());
                ImGui::SameLine();
                ImGui::TextUnformatted(d.message.c_str());
                ImGui::PopID();
            }
            ImGui::PopTextWrapPos();
        }
        ImGui::EndChild();
    }
    ImGui::End();
}

// Shows which tile the console draws under the pointer (or under the pixel last clicked): its artwork
// in the palette the game has now, where it comes from, and the whole palette with the colours the
// tile uses marked. Every tile and sprite shares the one 16-colour palette; there are no palettes per tile.
void App::drawTileInspectorWindow() {
    constexpr float kCell = 14;        // size of one pixel of the tile artwork
    constexpr float kSwatchW = 24, kSwatchH = 18;
    constexpr int kListed = 3;         // rows of "also here"; the panel keeps its height whatever is under the pointer

    const auto toColour = [](uint32_t argb) { return IM_COL32((argb >> 16) & 255, (argb >> 8) & 255, argb & 255, 255); };
    const ImGuiIO& io = ImGui::GetIO();

    // Which pixel of the picture: the one under the pointer, else the one kept by a click.
    SDL_FRect pic;
    float scale = 0;
    const bool havePicture = pictureRect(pic, scale);
    bool hovering = false;
    int sx = 0, sy = 0;
    if (havePicture && !io.WantCaptureMouse && io.MousePos.x >= pic.x && io.MousePos.y >= pic.y &&
        io.MousePos.x < pic.x + pic.w && io.MousePos.y < pic.y + pic.h) {
        sx = std::clamp(int((io.MousePos.x - pic.x) / scale), 0, cobble::kScreenWidth - 1);
        sy = std::clamp(int((io.MousePos.y - pic.y) / scale), 0, cobble::kScreenHeight - 1);
        hovering = true;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            tilePinned_ = true;
            tilePinX_ = sx;
            tilePinY_ = sy;
        } else if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            tilePinned_ = false;
        }
    }
    if (!hovering && tilePinned_) {
        sx = tilePinX_;
        sy = tilePinY_;
    }
    const bool selected = havePicture && (hovering || tilePinned_);
    const bool pinnedShown = selected && !hovering;

    const TileInspection t = selected ? inspectPixel(machine_, sx, sy) : TileInspection{};
    const TileInspection::Hit* hit = selected && t.shown >= 0 ? &t.hits[size_t(t.shown)] : nullptr;
    const auto palette = paletteEntries(machine_);

    // The Memory panel follows the kept pixel, not the one the pointer happens to be over.
    if (tileLink_.active()) {
        TileInspection kept;
        followKeptPixel(keptPixelHit(kept));
    }

    // Outline the tile in the picture itself.
    if (hit) {
        ImDrawList* bg = ImGui::GetBackgroundDrawList();
        bg->PushClipRect(ImVec2(pic.x, pic.y), ImVec2(pic.x + pic.w, pic.y + pic.h), true);
        const ImU32 colour = pinnedShown ? IM_COL32(90, 220, 255, 255) : IM_COL32(255, 220, 60, 255);
        const ImVec2 a(pic.x + float(hit->left) * scale, pic.y + float(hit->top) * scale);
        const ImVec2 b(a.x + 8 * scale, a.y + 8 * scale);
        bg->AddRect(a, b, IM_COL32(0, 0, 0, 255), 0.0f, 0, 4.0f);  // dark under the colour, so it shows on any art
        bg->AddRect(a, b, colour, 0.0f, 0, 2.0f);
        bg->AddRect(ImVec2(pic.x + float(sx) * scale, pic.y + float(sy) * scale),
                    ImVec2(pic.x + float(sx + 1) * scale, pic.y + float(sy + 1) * scale), IM_COL32(255, 255, 255, 255));
        bg->PopClipRect();
    }

    const float textW = ImGui::CalcTextSize("map $E3FF: column 31, row 31").x;  // the widest line beside the artwork
    const float totalW = std::max(8 * kCell + 12 + textW, 8 * (kSwatchW + 4));

    // As wide as its widest content, always, so the panel does not change size with what is under the pointer.
    ImGui::SetNextWindowSizeConstraints(ImVec2(panelTextWidth(totalW) + 2 * ImGui::GetStyle().WindowPadding.x, 0),
                                        ImVec2(FLT_MAX, FLT_MAX));
    dockPanel(kPanelTiles);
    const bool visible = ImGui::Begin("Tile inspector", &showTiles_, ImGuiWindowFlags_AlwaysAutoResize);
    keepPanelClear(kPanelTiles);
    if (!visible) {
        ImGui::End();
        return;
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + panelTextWidth(totalW));
    ImDrawList* dl = ImGui::GetWindowDrawList();

    bool hideSprites = machine_.spritesHidden();
    if (ImGui::Checkbox("Hide sprites in the picture", &hideSprites)) setSpritesHidden(hideSprites);
    if (!selected) {
        ImGui::TextDisabled(machine_.hasCartridge() ? "Point at the picture to see its tile."
                                                    : "No cartridge.");
        ImGui::TextDisabled("Click to keep a pixel selected (then click its\ntile RAM address to see the bytes), right click to let go.");
    } else {
        ImGui::Text("Pixel %d, %d%s", sx, sy, pinnedShown ? "  (kept)" : "");
        if (pinnedShown) {
            ImGui::SameLine();
            if (ImGui::SmallButton("Release")) tilePinned_ = false;
        }
    }

    // The artwork, as it looks on screen (flips applied), beside what it is.
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    uint16_t used = 0;
    if (hit) {
        const auto art = tilePixels(machine_, hit->tile);
        used = coloursUsed(art);
        const bool sprite = hit->layer == TileInspection::Layer::Sprite;
        for (int py = 0; py < 8; ++py) {
            for (int px = 0; px < 8; ++px) {
                const int ax = hit->flipX ? 7 - px : px, ay = hit->flipY ? 7 - py : py;
                const uint8_t c = art[size_t(ay * 8 + ax)];
                const ImVec2 a(origin.x + float(px) * kCell, origin.y + float(py) * kCell);
                const ImVec2 b(a.x + kCell, a.y + kCell);
                if (sprite && c == 0) {  // transparent: a checkerboard instead of a colour
                    dl->AddRectFilled(a, b, ((px + py) & 1) ? IM_COL32(70, 70, 76, 255) : IM_COL32(100, 100, 108, 255));
                } else {
                    dl->AddRectFilled(a, b, toColour(cobble::paletteToArgb(palette[c])));
                }
            }
        }
        // The pixel is found by where it is stored; on screen a flipped sprite is read from the other side.
        const int shownX = hit->flipX ? 7 - hit->px : hit->px, shownY = hit->flipY ? 7 - hit->py : hit->py;
        const ImVec2 p(origin.x + float(shownX) * kCell, origin.y + float(shownY) * kCell);
        dl->AddRect(p, ImVec2(p.x + kCell, p.y + kCell), IM_COL32(0, 0, 0, 255), 0.0f, 0, 3.0f);
        dl->AddRect(p, ImVec2(p.x + kCell, p.y + kCell), IM_COL32(255, 255, 255, 255), 0.0f, 0, 1.0f);
    } else {
        dl->AddRectFilled(origin, ImVec2(origin.x + 8 * kCell, origin.y + 8 * kCell), IM_COL32(40, 40, 46, 255));
    }
    dl->AddRect(origin, ImVec2(origin.x + 8 * kCell, origin.y + 8 * kCell), IM_COL32(150, 150, 160, 255));
    ImGui::Dummy(ImVec2(8 * kCell, 8 * kCell));
    ImGui::SameLine(0, 12);
    ImGui::BeginGroup();
    // The tile's address in tile RAM: once a pixel is kept, a click shows its 32 bytes in the Memory panel.
    const auto tileAddress = [&](const TileInspection::Hit& h) {
        char label[40];
        std::snprintf(label, sizeof label, "tile RAM $%04X", h.tileAddr);
        if (!pinnedShown) {
            ImGui::TextDisabled("%s", label);
            return;
        }
        ImGui::PushStyleColor(ImGuiCol_Text, kLabelColour);
        ImGui::TextUnformatted(label);
        ImGui::PopStyleColor();
        const ImVec2 lo = ImGui::GetItemRectMin(), hi = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(lo.x, hi.y), hi, IM_COL32(150, 240, 150, 255));
        if (ImGui::IsItemHovered()) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetTooltip("Show these 32 bytes in the Memory panel.\nThe pixel stays kept.");
        }
        if (ImGui::IsItemClicked()) showTileBytes(h);
    };
    if (hit) {
        if (hit->layer == TileInspection::Layer::Sprite) {
            ImGui::Text("Sprite %d", hit->sprite);
            ImGui::Text("Tile $%02X", hit->tile);
            tileAddress(*hit);
            std::string flags;
            if (hit->flipX) flags += "flip X";
            if (hit->flipY) flags += std::string(flags.empty() ? "" : ", ") + "flip Y";
            if (hit->behind) flags += std::string(flags.empty() ? "" : ", ") + "behind";
            ImGui::TextDisabled("%s", flags.empty() ? "no flips" : flags.c_str());
        } else {
            ImGui::TextUnformatted("Background");
            ImGui::Text("Tile $%02X", hit->tile);
            tileAddress(*hit);
            ImGui::TextDisabled("map $%04X: column %d, row %d", hit->mapAddr, hit->column, hit->row);
        }
        const uint16_t rgb = palette[t.colour];
        ImGui::Text("Pixel (%d, %d) of the tile", hit->px, hit->py);
        ImGui::Text("Colour %d  $%03X", t.colour, rgb);
    } else if (selected) {
        ImGui::TextUnformatted("Nothing drawn here");
        ImGui::TextDisabled("The background is off, so this is colour 0.");
        ImGui::Text("Colour 0  $%03X", palette[0]);
    }
    ImGui::EndGroup();

    // The palette: the colours the tile uses have a white frame, the pixel's own colour a thick one.
    ImGui::Spacing();
    ImGui::TextUnformatted("Palette");
    ImGui::SameLine();
    ImGui::TextDisabled(hit ? "(white frame: used by this tile)" : "(shared by every tile)");
    const ImVec2 pal0 = ImGui::GetCursorScreenPos();
    for (int i = 0; i < 16; ++i) {
        const ImVec2 a(pal0.x + float(i % 8) * (kSwatchW + 4), pal0.y + float(i / 8) * (kSwatchH + 4));
        const ImVec2 b(a.x + kSwatchW, a.y + kSwatchH);
        const uint32_t argb = cobble::paletteToArgb(palette[size_t(i)]);
        dl->AddRectFilled(a, b, toColour(argb));
        const bool bright = ((argb >> 16 & 255) * 299 + (argb >> 8 & 255) * 587 + (argb & 255) * 114) / 1000 > 128;
        char label[4];
        std::snprintf(label, sizeof label, "%X", i);
        const ImVec2 sz = ImGui::CalcTextSize(label);
        dl->AddText(ImVec2(a.x + (kSwatchW - sz.x) * 0.5f, a.y + (kSwatchH - sz.y) * 0.5f),
                    bright ? IM_COL32(0, 0, 0, 255) : IM_COL32(255, 255, 255, 255), label);
        if (hit && (used >> i & 1)) dl->AddRect(a, b, IM_COL32(255, 255, 255, 255), 0.0f, 0, 1.0f);
        if (hit && i == t.colour) {
            dl->AddRect(ImVec2(a.x - 2, a.y - 2), ImVec2(b.x + 2, b.y + 2), IM_COL32(255, 220, 60, 255), 0.0f, 0, 2.0f);
        }
    }
    ImGui::Dummy(ImVec2(8 * (kSwatchW + 4), 2 * (kSwatchH + 4)));
    if (ImGui::IsItemHovered()) {
        const ImVec2 m = ImGui::GetMousePos();
        const int col = int((m.x - pal0.x) / (kSwatchW + 4)), row = int((m.y - pal0.y) / (kSwatchH + 4));
        const int i = row * 8 + col;
        if (col >= 0 && col < 8 && row >= 0 && row < 2 && i < 16) {
            const uint16_t rgb = palette[size_t(i)];
            ImGui::SetTooltip("Colour %d  $%03X\nred %d  green %d  blue %d  (of 15)\nat $%04X", i, rgb, rgb >> 8 & 15, rgb >> 4 & 15,
                              rgb & 15, unsigned(cobble::mem::kPalette + 2 * i));
        }
    }

    // What else is at the pixel, and why it is not the one on screen.
    ImGui::Spacing();
    ImGui::TextUnformatted("Also here");
    int rows = 0, others = 0;
    if (selected) {
        for (int i = 0; i < int(t.hits.size()); ++i) {
            if (i == t.shown) continue;
            ++others;
            if (rows >= kListed) continue;
            const TileInspection::Hit& h = t.hits[size_t(i)];
            if (h.layer == TileInspection::Layer::Sprite) {
                ImGui::TextDisabled("Sprite %d, tile $%02X: %s", h.sprite, h.tile, describeHidden(h.hidden));
            } else {
                ImGui::TextDisabled("Background, tile $%02X: %s", h.tile, describeHidden(h.hidden));
            }
            ++rows;
        }
    }
    if (others > rows) {
        ImGui::TextDisabled("and %d more", others - rows);
        ++rows;
    }
    if (rows == 0 && selected) {
        ImGui::TextDisabled("nothing");
        ++rows;
    }
    for (; rows < kListed; ++rows) ImGui::TextUnformatted(" ");
    ImGui::PopTextWrapPos();
    ImGui::End();
}

void App::drawAboutWindow() {
    const char* title = "Cobble emulator";
    const char* specs = "192x128, 16 colours, 3.84 MHz. Spec: docs/cobble.md";
    const float widest = std::max({ImGui::CalcTextSize(title).x, ImGui::CalcTextSize(specs).x,
                                   ImGui::CalcTextSize(kControlsHelp).x});

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - kPanelMargin, vp->Pos.y + vp->Size.y - statusHeight_ - kPanelMargin),
                            ImGuiCond_FirstUseEver, ImVec2(1, 1));
    const bool visible = ImGui::Begin("Controls and about", &showAbout_, ImGuiWindowFlags_AlwaysAutoResize);
    keepPanelClear(kPanelAbout);
    if (visible) {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + panelTextWidth(widest));
        ImGui::TextUnformatted(title);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
        ImGui::TextUnformatted(specs);
        ImGui::PopStyleColor();
        ImGui::Separator();
        ImGui::TextUnformatted(kControlsHelp);
        ImGui::PopTextWrapPos();
    }
    ImGui::End();
}

bool App::saveWindowBmp(const std::string& path) {
    int w = 0, h = 0;
    SDL_GetRendererOutputSize(renderer_, &w, &h);
    SDL_Surface* s = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return false;
    bool ok = SDL_RenderReadPixels(renderer_, nullptr, SDL_PIXELFORMAT_ARGB8888, s->pixels, s->pitch) == 0 &&
              SDL_SaveBMP(s, path.c_str()) == 0;
    if (!ok) std::fprintf(stderr, "cobble: cannot save %s: %s\n", path.c_str(), SDL_GetError());
    SDL_FreeSurface(s);
    return ok;
}
