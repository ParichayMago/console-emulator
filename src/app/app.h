// The emulator window: SDL2 + Dear ImGui front end around cobble::Machine.
#pragma once

#include <SDL.h>

#include <array>
#include <string>
#include <vector>

#include "breakpoints.h"
#include "file_browser.h"
#include "file_watcher.h"
#include "live_source.h"
#include "recent_files.h"
#include "machine.h"
#include "memory_view.h"
#include "panel_layout.h"
#include "tile_inspector.h"
#include "sound_recorder.h"

struct AppOptions {
    std::string cartPath;
    int scale = 4;
    int quitAfterFrames = -1;   // >= 0: quit after this many emulated frames
    std::string screenshotPath; // with quitAfterFrames: save the window as BMP before quitting
    std::string wavPath;        // with quitAfterFrames: save the sound of the whole run here as a WAV file
    bool showDebugger = false;  // open the CPU and debug output windows at start
};

class App {
public:
    explicit App(AppOptions options);
    ~App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    // Opens the window and runs until it is closed. Returns the process exit code.
    int run();

private:
    bool init();
    void shutdown();
    void handleEvent(const SDL_Event& e);
    void handleShortcut(const SDL_Keysym& key);
    uint8_t readPad() const;
    void emulate(double seconds);
    bool runOneFrame();
    void stepFrame();
    void syncBreakpoints();
    void stepOne();
    void onStop();
    void noteWatchHit();
    const SymbolTable* runningSymbols() const;
    void collectDebugOutput();
    void collectAudio();
    void playAudio();
    bool startSoundRecording(const std::string& path = "");
    bool stopSoundRecording();
    void silenceAudio();
    bool loadCartridge(const std::string& path, std::string* errorOut = nullptr);
    void installCartridge(const cobble::Cartridge& cart, const std::string& path);
    bool openCartridge(const std::string& path);
    bool openSource(const std::string& path);
    void afterBuild(bool initial);
    void notePausedReload();
    void setPaused(bool paused);
    void reloadChangedCartridge();
    void saveScreenshot();
    void saveTiles();
    void reset();
    void setWindowScale(int scale);

    enum Panel { kPanelCpu, kPanelConsole, kPanelCartridge, kPanelBuild, kPanelTiles, kPanelMemory, kPanelAbout, kPanelCount };
    bool* panelFlag(Panel panel);
    void keepPanelClear(Panel panel);
    void layoutPanelColumn();
    void dockPanel(Panel panel);
    int pictureAreaWidth() const;
    float panelTextWidth(float widest) const;

    void drawUi();
    void drawMenuBar();
    void drawRecentMenu();
    void drawStatusBar();
    void drawCpuWindow();
    void drawBreakpoints(const SymbolTable* symbols);
    void drawMemoryWindow();
    void drawVariables(const SymbolTable* symbols, float width);
    void drawHexView();
    void sendHexView(const MemoryTarget& target, bool keepHighlight = false);
    void showTileBytes(const TileInspection::Hit& hit);
    void followKeptPixel(const TileInspection::Hit* kept);
    const TileInspection::Hit* keptPixelHit(TileInspection& storage) const;
    void noteStop();
    float memoryPanelHeight() const;
    float memoryMinWidth() const;
    void drawConsoleWindow();
    void drawCartridgeWindow();
    void drawBuildWindow();
    void drawAboutWindow();
    void drawTileInspectorWindow();
    void setSpritesHidden(bool hidden);
    bool pictureRect(SDL_FRect& rect, float& scale) const;
    void drawScreen();
    bool saveWindowBmp(const std::string& path);

    AppOptions options_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* screen_ = nullptr;
    SDL_GameController* controller_ = nullptr;
    SDL_AudioDeviceID audio_ = 0;  // 0: no sound device (the console still runs, silently)
    bool soundOn_ = true;
    std::vector<int16_t> pendingAudio_;  // made by the console, not yet sent to the speakers
    SoundRecorder recorder_;  // while recording, the sound goes straight to the file, not into memory
    std::string iniPath_;

    cobble::Machine machine_;
    std::string cartPath_;
    std::vector<std::string> cartWarnings_;
    std::string message_;        // last load error or notice, shown in the status bar
    std::string messageDetail_;  // longer explanation, shown when hovering the message
    bool messageIsError_ = false;

    bool running_ = true;
    bool paused_ = false;
    double frameAccumulator_ = 0;
    uint64_t lastCounter_ = 0;
    float menuHeight_ = 0;
    float statusHeight_ = 0;
    float emulatedFps_ = 0;
    int framesThisSecond_ = 0;
    double fpsTimer_ = 0;

    bool showCpu_ = false;
    bool showConsole_ = false;
    bool showCartridge_ = false;
    bool showBuild_ = false;
    bool showMemory_ = false;
    bool showTiles_ = false;
    bool tilePinned_ = false;  // a pixel of the picture was clicked in the Tile inspector and stays selected
    int tilePinX_ = 0, tilePinY_ = 0;
    bool showAbout_ = false;
    struct PanelState {
        bool wasOpen = false;
        bool placed = false;     // checked against the other open panels since it was opened (the About panel)
        bool userMoved = false;  // dragged out of the column since it was opened
        float x = 0, y = 0, w = 0, h = 0;
        float wantH = 0;  // the height its content needs, which a window too short for it cuts down to h
    };
    std::array<PanelState, kPanelCount> panels_{};
    std::array<PanelPos, kPanelCount> columnPos_{};  // where each panel goes in the column right of the picture
    float columnReserve_ = 0;    // width at the right of the window the column takes from the picture
    float bottomReserve_ = 0;    // height at the bottom of the window the Memory panel takes from the picture
    float columnBottom_ = 0;     // below the last panel of the column
    float pictureScale_ = 0;     // size the picture had when the window was last resized: the size to keep
    float viewW_ = 0, viewH_ = 0;  // window size when the picture was last drawn
    int fitSettleFrames_ = 0;    // frames to wait for the window to take a new size
    int lastFitW_ = 0, lastFitH_ = 0;
    bool scrollConsole_ = false;
    std::string console_;
    FileBrowser browser_;
    RecentFiles recent_;
    FileWatcher watcher_;  // the open .cob file, reloaded automatically when it changes
    Breakpoints breakpoints_;
    char breakpointInput_[96] = "";
    std::string breakpointError_;
    MemoryMarks marks_;         // the bytes that changed between the last two stops
    MemoryTarget hexTarget_;    // where the Memory panel's hex view starts
    bool hexTargetSet_ = false;
    TileLink tileLink_;         // the tile of the kept pixel, marked in the hex view and followed while linked
    char hexInput_[64] = "";
    std::string hexError_;
    std::string watchLine_[2];  // the last write that stopped the game: what changed, and what wrote it
    LiveSource source_;    // the open .asm file, rebuilt automatically when it or an include changes
    std::string lastGoodBuildTime_;  // "HH:MM:SS" of the build now running, for the Build errors panel
    bool buildFailed_ = false;           // the last build of the open source had errors
    bool buildPanelAutoOpened_ = false;  // the Build errors panel was opened by a failed build, not by the user
};
