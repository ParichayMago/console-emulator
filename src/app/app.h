// The emulator window: SDL2 + Dear ImGui front end around cobble::Machine.
#pragma once

#include <SDL.h>

#include <array>
#include <string>
#include <vector>

#include "file_browser.h"
#include "file_watcher.h"
#include "recent_files.h"
#include "machine.h"

struct AppOptions {
    std::string cartPath;
    int scale = 4;
    int quitAfterFrames = -1;   // >= 0: quit after this many emulated frames
    std::string screenshotPath; // with quitAfterFrames: save the window as BMP before quitting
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
    void runOneFrame();
    void collectDebugOutput();
    bool loadCartridge(const std::string& path, std::string* errorOut = nullptr);
    bool openCartridge(const std::string& path);
    void setPaused(bool paused);
    void reloadChangedCartridge();
    void saveScreenshot();
    void reset();
    void setWindowScale(int scale);

    enum Panel { kPanelCpu, kPanelConsole, kPanelCartridge, kPanelAbout, kPanelCount };
    bool* panelFlag(Panel panel);
    void keepPanelClear(Panel panel);
    float panelTextWidth(float widest) const;

    void drawUi();
    void drawMenuBar();
    void drawRecentMenu();
    void drawStatusBar();
    void drawCpuWindow();
    void drawConsoleWindow();
    void drawCartridgeWindow();
    void drawAboutWindow();
    void drawScreen();
    bool saveWindowBmp(const std::string& path);

    AppOptions options_;
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* screen_ = nullptr;
    SDL_GameController* controller_ = nullptr;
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
    bool showAbout_ = false;
    struct PanelState {
        bool wasOpen = false;
        bool placed = false;  // checked against the other open panels since it was opened
        float x = 0, y = 0, w = 0, h = 0;
    };
    std::array<PanelState, kPanelCount> panels_{};
    bool scrollConsole_ = false;
    std::string console_;
    FileBrowser browser_;
    RecentFiles recent_;
    FileWatcher watcher_;  // the open cartridge file, reloaded automatically when it changes
};
