#include "app.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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

namespace {

constexpr double kFrameSeconds = 1.0 / cobble::kFramesPerSecond;
constexpr size_t kMaxConsoleBytes = 64 * 1024;
constexpr float kPanelMargin = 10;  // gap between panels and the edges of the window
const ImVec4 kErrorColour(1.0f, 0.45f, 0.4f, 1.0f);
const ImVec4 kWarnColour(1.0f, 0.8f, 0.3f, 1.0f);
const ImVec4 kLabelColour(0.6f, 0.95f, 0.6f, 1.0f);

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
            if (machine_.cpu.faulted) exitCode = 3;
            running_ = false;
        }
        SDL_RenderPresent(renderer_);
    }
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
        runOneFrame();
    } else if (key.sym == SDLK_F12) {
        saveScreenshot();
    } else if (key.sym == SDLK_F7 && paused_ && machine_.hasCartridge()) {
        machine_.setPad(readPad());
        machine_.stepInstruction();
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
        runOneFrame();
        frameAccumulator_ -= kFrameSeconds;
    }
}

void App::runOneFrame() {
    machine_.setPad(readPad());
    machine_.runFrame();
    ++framesThisSecond_;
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
    machine_.insertCartridge(cart);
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

void App::reset() {
    if (!machine_.hasCartridge()) return;
    machine_.reset();
    console_.clear();
    frameAccumulator_ = 0;
}

void App::setWindowScale(int scale) {
    SDL_SetWindowSize(window_, cobble::kScreenWidth * scale,
                      cobble::kScreenHeight * scale + int(std::ceil(menuHeight_ + statusHeight_)));
}

// ---------------------------------------------------------------------------------------------
// Drawing

void App::drawUi() {
    drawMenuBar();
    drawStatusBar();
    for (int i = 0; i < kPanelCount; ++i) {
        PanelState& p = panels_[size_t(i)];
        const bool open = *panelFlag(Panel(i));
        if (open && !p.wasOpen) p.placed = false;  // just opened: find it a free spot
        p.wasOpen = open;
    }
    if (showCpu_) drawCpuWindow();
    if (showConsole_) drawConsoleWindow();
    if (showCartridge_) drawCartridgeWindow();
    if (showBuild_) drawBuildWindow();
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
            ImVec2(vp->Pos.x + (vp->Size.x - size.x) * 0.5f, vp->Pos.y + (vp->Size.y - size.y) * 0.5f),
            IM_COL32(200, 200, 210, 255), text);
    }
    // A paused console that has not finished a frame since it was loaded or reset has nothing on
    // screen but black; say why instead of leaving a blank picture.
    if (machine_.hasCartridge() && paused_ && machine_.framesCompleted() == 0 && !machine_.cpu.faulted) {
        const ImGuiViewport* vp = ImGui::GetMainViewport();
        const char* text = "Paused before the first frame.\nPress F5 to start, or F6 / F7 to step.";
        const ImVec2 size = ImGui::CalcTextSize(text);
        const ImVec2 pos(vp->Pos.x + (vp->Size.x - size.x) * 0.5f,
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
        if (ImGui::MenuItem("Eject", nullptr, false, cart || source_.active())) {
            machine_.ejectCartridge();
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
        ImGui::Separator();
        if (ImGui::MenuItem("Step frame", "F6", false, cart && paused_)) runOneFrame();
        if (ImGui::MenuItem("Step instruction", "F7", false, cart && paused_)) machine_.stepInstruction();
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
        if (!message_.empty()) {
            ImGui::SameLine(0, 24);
            ImGui::TextColored(messageIsError_ ? kErrorColour : kWarnColour, "%s", message_.c_str());
            if (!messageDetail_.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", messageDetail_.c_str());
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}

void App::drawScreen() {
    if (!machine_.hasCartridge()) return;
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float availW = vp->Size.x;
    const float availH = vp->Size.y - menuHeight_ - statusHeight_;
    float scale = std::min(availW / cobble::kScreenWidth, availH / cobble::kScreenHeight);
    if (scale >= 1.0f) scale = std::floor(scale);  // whole-number scaling keeps every pixel the same size
    if (scale <= 0) return;
    const float w = cobble::kScreenWidth * scale, h = cobble::kScreenHeight * scale;
    SDL_FRect dst{(availW - w) * 0.5f, menuHeight_ + (availH - h) * 0.5f, w, h};
    SDL_RenderCopyF(renderer_, screen_, nullptr, &dst);
}

bool* App::panelFlag(Panel panel) {
    switch (panel) {
        case kPanelCpu: return &showCpu_;
        case kPanelConsole: return &showConsole_;
        case kPanelCartridge: return &showCartridge_;
        case kPanelBuild: return &showBuild_;
        default: return &showAbout_;
    }
}

// Called right after ImGui::Begin of a panel. When the panel has just been opened, moves it off any
// other open panel (keeping where it was if that covers nothing), then remembers where it is.
void App::keepPanelClear(Panel panel) {
    PanelState& p = panels_[size_t(panel)];
    const ImGuiWindow* win = ImGui::GetCurrentWindowRead();
    // An auto-sized panel shown for the first time is invisible for a frame while ImGui measures it;
    // place it once its size is known.
    if (!p.placed && !win->Hidden) {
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
    const SymbolTable* symbols = source_.active() && source_.hasGoodBuild() && cartPath_ == source_.path() &&
                                         !source_.symbols().empty()
                                     ? &source_.symbols()
                                     : nullptr;

    // The panel fits its content exactly: as tall as the registers and 16 listing lines, and as wide as
    // the widest line the listing can have, which depends on the longest name in the program (a
    // store to "name+255" is the longest form). The width must not follow the lines on screen, or the
    // panel would change size as you step. Only a window too small for that makes it scroll.
    const std::string longestLine = "> 0000  00 00 00 00  ST [" + (symbols ? std::string(symbols->longestName(), 'W') : "w0") +
                                    "+255], r7";
    const float contentWidth = ImGui::CalcTextSize(longestLine.c_str()).x + ImGui::GetFontSize() * 0.5f;
    const float maxWidth = vp->Size.x - 2 * kPanelMargin;
    ImGui::SetNextWindowSizeConstraints(ImVec2(std::min(contentWidth + 2 * style.WindowPadding.x, maxWidth), 0),
                                        ImVec2(maxWidth, std::max(100.0f, vp->Size.y - menuHeight_ - statusHeight_ - 2 * kPanelMargin)));
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + vp->Size.x - kPanelMargin, vp->Pos.y + menuHeight_ + kPanelMargin),
                            ImGuiCond_FirstUseEver, ImVec2(1, 0));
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
    if (ImGui::Button("Step")) machine_.stepInstruction();
    ImGui::SameLine();
    if (ImGui::Button("Frame")) runOneFrame();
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
    ImGui::Separator();

    bool atPc = true;
    int shown = 0;
    for (const ListingLine& line : buildListing(peek, c.pc, kListingLines, symbols)) {
        ++shown;
        if (line.isLabel) {
            ImGui::TextColored(kLabelColour, "%s", line.text.c_str());
            continue;
        }
        char bytes[16] = {};
        int n = 0;
        for (int k = 0; k < line.length && k < 4; ++k) {
            n += std::snprintf(bytes + n, sizeof bytes - size_t(n), "%02X ", peek(uint16_t(line.addr + k)));
        }
        if (atPc) {
            ImGui::TextColored(ImVec4(0.5f, 0.9f, 1.0f, 1.0f), "> %04X  %-12s %s", line.addr, bytes, line.text.c_str());
            atPc = false;
        } else {
            ImGui::Text("  %04X  %-12s %s", line.addr, bytes, line.text.c_str());
        }
    }
    for (; shown < kListingLines; ++shown) ImGui::TextUnformatted(" ");  // keep the panel's height steady
    ImGui::End();
}

void App::drawConsoleWindow() {
    const char* hint = "bytes the game writes to the DEBUG register ($FF20)";
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float width = ImGui::CalcTextSize("Clear").x + 2 * style.FramePadding.x + style.ItemSpacing.x +
                        ImGui::CalcTextSize(hint).x + 2 * style.WindowPadding.x + 2;
    const float height = ImGui::GetTextLineHeightWithSpacing() * 14;
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + kPanelMargin, vp->Pos.y + vp->Size.y - statusHeight_ - height - kPanelMargin),
                            ImGuiCond_FirstUseEver);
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

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + kPanelMargin, vp->Pos.y + menuHeight_ + kPanelMargin), ImGuiCond_FirstUseEver);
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
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(ImVec2(vp->Pos.x + kPanelMargin, vp->Pos.y + vp->Size.y - statusHeight_ - 170 - kPanelMargin),
                            ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSize(ImVec2(std::min(560.0f, vp->Size.x - 2 * kPanelMargin), 170), ImGuiCond_FirstUseEver);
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
