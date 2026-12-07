// The Orchard cartridge (carts/orchard): a complete game, played here by scripted controller input.
#include <set>

#include "helpers.h"

namespace {

constexpr uint16_t kMap = 0xE000;
constexpr uint16_t kSprites = 0xE400;
constexpr int kApple = 8, kAppleLost = 9, kSky = 1;  // tile numbers, from orchard.asm

struct Orchard {
    cobble::AsmResult asmResult;
    std::unique_ptr<cobble::Machine> m;

    Orchard() {
        asmResult = cobble::assembleFile(COBBLE_SOURCE_DIR "/carts/orchard/orchard.asm");
        INFO(test::joinErrors(asmResult));
        REQUIRE(asmResult.ok);
        cobble::Cartridge cart;
        std::string error;
        REQUIRE(cobble::parseCartridge(cobble::buildCartridge(asmResult.title, asmResult.rom), cart, error));
        m = std::make_unique<cobble::Machine>();
        m->insertCartridge(cart);
    }

    uint16_t sym(const char* name) const {
        const auto it = asmResult.symbols.find(name);
        REQUIRE(it != asmResult.symbols.end());
        return uint16_t(it->second);
    }
    uint8_t var(const char* name, int offset = 0) const { return m->peek(uint16_t(sym(name) + offset)); }
    void setVar(const char* name, uint8_t value, int offset = 0) { m->write(uint16_t(sym(name) + offset), value); }

    void frames(int n, uint8_t pad = 0) {
        m->setPad(pad);
        for (int i = 0; i < n; ++i) m->runFrame();
        REQUIRE_FALSE(m->cpu.faulted);
    }
    void pressStart() {
        frames(3, cobble::kPadStart);
        frames(1);
    }

    int score() const { return var("score_digits") * 100 + var("score_digits", 1) * 10 + var("score_digits", 2); }
    uint8_t basketX() const { return var("basket_x"); }
    uint8_t tile(int col, int row) const { return m->peek(uint16_t(kMap + row * 32 + col)); }
    std::string text(int col, int row, int len) const {
        std::string s;
        for (int i = 0; i < len; ++i) s += char(tile(col + i, row));
        return s;
    }
    uint8_t appleY(int slot) const { return m->peek(uint16_t(kSprites + (2 + slot) * 4)); }
    uint8_t appleX(int slot) const { return m->peek(uint16_t(kSprites + (2 + slot) * 4 + 1)); }
    int applesFalling() const {
        int n = 0;
        for (int i = 0; i < 4; ++i) n += appleY(i) != 0;
        return n;
    }

    // Puts an apple in slot 0 at Y, with its left edge at sprite X, and holds off new apples.
    void dropApple(int y, int x) {
        m->write(kSprites + 2 * 4, uint8_t(y));
        m->write(kSprites + 2 * 4 + 1, uint8_t(x));
        setVar("spawn_timer", 250);
    }

    // The player: runs towards the lowest apple on the screen.
    uint8_t chase() const {
        int lowest = 0, centre = 0;
        for (int i = 0; i < 4; ++i) {
            if (appleY(i) > lowest) {
                lowest = appleY(i);
                centre = appleX(i) + 4;
            }
        }
        if (!lowest) return 0;
        const int basketCentre = basketX() + 8;
        return centre < basketCentre - 2 ? cobble::kPadLeft : centre > basketCentre + 2 ? cobble::kPadRight : 0;
    }
    void playWell(int n) {
        for (int i = 0; i < n; ++i) frames(1, chase());
    }
};

}  // namespace

TEST_CASE("orchard: the cartridge builds with its font and opens on the title screen") {
    Orchard g;
    CHECK(g.asmResult.title == "Orchard");
    CHECK(g.asmResult.symbols.at("screen_map_end") - g.asmResult.symbols.at("screen_map") == 24 * 16);
    g.frames(5);
    CHECK(g.var("state") == 0);
    CHECK(g.text(8, 6, 7) == "ORCHARD");
    CHECK(g.text(4, 8, 16) == "CATCH THE APPLES");
    CHECK(g.text(6, 10, 11) == "PRESS START");
    CHECK(g.text(1, 0, 5) == "SCORE");
    CHECK(g.text(7, 0, 3) == "000");
    // The text really is white on black where the banner is.
    CHECK(test::pixel(*g.m, 0, 44) == test::paletteColour(0));
    CHECK(test::pixel(*g.m, 0, 4) == test::paletteColour(0));
    CHECK(test::pixel(*g.m, 0, 120) == test::paletteColour(8));  // grass
    bool white = false;
    for (int x = 0; x < 192; ++x) white |= test::pixel(*g.m, x, 52) == test::paletteColour(1);
    CHECK(white);
    // Three lives, nothing falling, the basket on the grass.
    CHECK(g.tile(19, 0) == kApple);
    CHECK(g.tile(21, 0) == kApple);
    CHECK(g.tile(23, 0) == kApple);
    CHECK(g.m->peek(kSprites) == 112);
    CHECK(g.applesFalling() == 0);
}

TEST_CASE("orchard: nothing happens on the title screen until Start") {
    Orchard g;
    g.frames(400, cobble::kPadLeft | cobble::kPadRight | cobble::kPadA);
    CHECK(g.var("state") == 0);
    CHECK(g.applesFalling() == 0);
    CHECK(g.basketX() == 92);
    g.pressStart();
    CHECK(g.var("state") == 1);
    CHECK(g.text(8, 6, 7) != "ORCHARD");
    for (int row = 5; row <= 11; ++row) {
        for (int col = 0; col < 24; ++col) CHECK(g.tile(col, row) == kSky);
    }
}

TEST_CASE("orchard: Left and Right move the basket, which stops at the edges of the screen") {
    Orchard g;
    g.pressStart();
    g.setVar("spawn_timer", 250);
    const int start = g.basketX();
    g.frames(5, cobble::kPadRight);
    CHECK(g.basketX() == start + 15);
    CHECK(g.m->peek(kSprites + 1) == g.basketX());           // left half
    CHECK(g.m->peek(kSprites + 4 + 1) == g.basketX() + 8);   // right half
    CHECK(g.m->peek(kSprites + 4 + 3) == 1);                 // flipped copy of the same tile
    g.frames(100, cobble::kPadRight);
    CHECK(g.basketX() == 184);  // its right edge is the right edge of the screen
    g.frames(10, cobble::kPadRight);
    CHECK(g.basketX() == 184);
    g.frames(2, cobble::kPadLeft);
    CHECK(g.basketX() == 178);
    g.frames(100, cobble::kPadLeft);
    CHECK(g.basketX() == 8);
    g.frames(3, cobble::kPadLeft | cobble::kPadRight);  // both at once cancel out
    CHECK(g.basketX() == 8);
    g.frames(4, cobble::kPadRight);
    CHECK(g.basketX() == 20);
}

TEST_CASE("orchard: apples start under the trees at random columns and fall") {
    Orchard g;
    g.pressStart();
    std::set<int> columns;
    int spawned = 0;
    int previousY[4] = {};
    for (int i = 0; i < 3000; ++i) {
        g.frames(1, g.chase());
        for (int s = 0; s < 4; ++s) {
            const int y = g.appleY(s);
            if (y && !previousY[s]) {
                ++spawned;
                CHECK(y > 24);  // appears under the trees at Y 24 and has already moved this frame
                CHECK(y <= 24 + 3);
                CHECK(g.appleX(s) >= 8);
                CHECK(g.appleX(s) <= 192);
                columns.insert(g.appleX(s));
            } else if (y && previousY[s]) {
                CHECK(y > previousY[s]);  // always moving down
            }
            previousY[s] = y;
        }
        CHECK(g.applesFalling() <= 4);
    }
    CHECK(spawned > 40);
    CHECK(columns.size() > 30);
    CHECK(*columns.begin() < 40);       // reaches both sides of the screen
    CHECK(*columns.rbegin() > 160);
}

TEST_CASE("orchard: an apple counts as caught when its middle is over the basket") {
    Orchard g;
    g.pressStart();
    const int bx = g.basketX();

    SUBCASE("middle over the left edge of the basket") {
        g.dropApple(100, bx - 4);
        g.frames(6);
        CHECK(g.score() == 1);
        CHECK(g.appleY(0) == 0);
        CHECK(g.var("misses") == 0);
    }
    SUBCASE("middle over the right edge of the basket") {
        g.dropApple(100, bx + 11);
        g.frames(6);
        CHECK(g.score() == 1);
        CHECK(g.appleY(0) == 0);
    }
    SUBCASE("middle just left of the basket: it falls on to the grass and is a miss") {
        g.dropApple(100, bx - 5);
        g.frames(6);
        CHECK(g.score() == 0);
        CHECK(g.appleY(0) != 0);
        g.frames(20);
        CHECK(g.appleY(0) == 0);
        CHECK(g.var("misses") == 1);
        CHECK(g.score() == 0);
    }
    SUBCASE("middle just right of the basket") {
        g.dropApple(100, bx + 12);
        g.frames(25);
        CHECK(g.score() == 0);
        CHECK(g.var("misses") == 1);
    }
    SUBCASE("an apple still high above the basket is not caught yet") {
        g.dropApple(60, bx);
        g.frames(10);
        CHECK(g.score() == 0);
        CHECK(g.appleY(0) == 70);
    }
}

namespace {

// What the sound channel is doing, from the registers and the audio since the last call.
struct Heard {
    bool sounding = false;
    int pitch = 0;
};

Heard listen(Orchard& g, int frames) {
    g.m->takeAudio();
    g.frames(frames);
    Heard h;
    for (int16_t v : g.m->takeAudio()) h.sounding |= v != 0;
    h.pitch = g.m->peek(cobble::io::kSndFreq) | (g.m->peek(cobble::io::kSndFreq + 1) << 8);
    return h;
}

}  // namespace

TEST_CASE("orchard: it is silent until an apple is caught, then plays a short catch sound") {
    Orchard g;
    CHECK_FALSE(listen(g, 5).sounding);  // the title screen
    g.pressStart();
    CHECK_FALSE(listen(g, 40).sounding);  // nothing has been caught yet

    g.dropApple(100, g.basketX());
    const Heard caught = listen(g, 5);
    REQUIRE(g.score() == 1);
    CHECK(caught.sounding);
    CHECK(caught.pitch == 988);
    CHECK(g.m->peek(cobble::io::kSndDecay) == 1);

    CHECK(listen(g, 3).sounding);  // still playing a few frames later...
    g.frames(8);                   // ...and over a few frames after that: it is a short sound
    CHECK_FALSE(listen(g, 10).sounding);
    CHECK(g.m->peek(cobble::io::kSndLen) == 0);
}

TEST_CASE("orchard: a missed apple makes no sound") {
    Orchard g;
    g.pressStart();
    g.dropApple(100, g.basketX() + 40);
    CHECK_FALSE(listen(g, 30).sounding);
    CHECK(g.var("misses") == 1);
}

TEST_CASE("orchard: the score is shown at the top and carries between digits") {
    Orchard g;
    g.pressStart();
    auto catchOne = [&] {
        g.dropApple(100, g.basketX());
        g.frames(6);
    };
    catchOne();
    CHECK(g.text(7, 0, 3) == "001");

    g.setVar("score_digits", 0, 0);
    g.setVar("score_digits", 0, 1);
    g.setVar("score_digits", 9, 2);
    catchOne();
    CHECK(g.score() == 10);
    CHECK(g.text(7, 0, 3) == "010");

    g.setVar("score_digits", 0, 0);
    g.setVar("score_digits", 9, 1);
    g.setVar("score_digits", 9, 2);
    catchOne();
    CHECK(g.score() == 100);
    CHECK(g.text(7, 0, 3) == "100");

    g.setVar("score_digits", 9, 0);
    g.setVar("score_digits", 9, 1);
    g.setVar("score_digits", 9, 2);
    catchOne();
    CHECK(g.score() == 999);
    CHECK(g.text(7, 0, 3) == "999");
}

TEST_CASE("orchard: the game speeds up every ten apples, up to level 7") {
    Orchard g;
    g.pressStart();
    auto speedAt = [&](int tens, int hundreds) {
        g.setVar("score_digits", uint8_t(hundreds), 0);
        g.setVar("score_digits", uint8_t(tens), 1);
        g.dropApple(30, 8);
        const int before = g.appleY(0);
        g.frames(1);
        const int after = g.appleY(0);
        g.setVar("spawn_timer", 250);
        return after - before;
    };
    CHECK(speedAt(0, 0) == 1);
    CHECK(speedAt(3, 0) == 1);
    CHECK(speedAt(4, 0) == 2);
    CHECK(speedAt(7, 0) == 2);
    CHECK(speedAt(9, 0) == 2);
    CHECK(speedAt(0, 1) == 2);

    // Apples also come sooner: 64 frames apart at the start, 3 fewer per level, 43 at level 7.
    auto gapAt = [&](int tens) {
        g.setVar("score_digits", 0, 0);
        g.setVar("score_digits", uint8_t(tens), 1);
        g.setVar("spawn_timer", 1);
        g.m->write(kSprites + 2 * 4, 0);
        g.frames(1);
        return int(g.var("spawn_timer"));
    };
    CHECK(gapAt(0) == 64);
    CHECK(gapAt(1) == 61);
    CHECK(gapAt(7) == 43);
    CHECK(gapAt(9) == 43);
}

TEST_CASE("orchard: a player who keeps up scores a lot and does not lose") {
    Orchard g;
    g.pressStart();
    g.playWell(3000);
    CHECK(g.var("state") == 1);
    CHECK(g.var("misses") <= 1);
    CHECK(g.score() > 40);
    CHECK(g.text(7, 0, 3).find_first_not_of("0123456789") == std::string::npos);
    CHECK(g.text(7, 0, 3) == std::string{char('0' + g.var("score_digits")), char('0' + g.var("score_digits", 1)),
                                         char('0' + g.var("score_digits", 2))});
}

TEST_CASE("orchard: three misses end the game until Start is pressed") {
    Orchard g;
    g.pressStart();
    int misses = 0;
    int frame = 0;
    // Stand still under the first apples: whatever falls beside the basket is a miss.
    g.setVar("basket_x", 8);
    for (; frame < 3000 && g.var("state") == 1; ++frame) {
        g.frames(1, cobble::kPadLeft);
        const int now = g.var("misses");
        CHECK(now >= misses);
        CHECK(now <= misses + 1);
        if (now != misses) {
            misses = now;
            for (int life = 0; life < 3; ++life) {
                CHECK(g.tile(19 + 2 * life, 0) == (life < 3 - misses ? kApple : kAppleLost));
            }
        }
    }
    REQUIRE(g.var("state") == 2);
    CHECK(g.var("misses") == 3);
    CHECK(g.applesFalling() == 0);
    CHECK(g.text(7, 7, 9) == "GAME OVER");
    CHECK(g.text(6, 9, 11) == "PRESS START");
    const int finalScore = g.score();

    SUBCASE("it stays over, whatever else is pressed") {
        g.frames(600, cobble::kPadLeft | cobble::kPadRight | cobble::kPadA | cobble::kPadB | cobble::kPadSelect);
        CHECK(g.var("state") == 2);
        CHECK(g.applesFalling() == 0);
        CHECK(g.score() == finalScore);
        CHECK(g.text(7, 7, 9) == "GAME OVER");
        CHECK(g.var("misses") == 3);
    }
    SUBCASE("Start begins a new game") {
        g.frames(50);
        g.pressStart();
        CHECK(g.var("state") == 1);
        CHECK(g.var("misses") == 0);
        CHECK(g.score() == 0);
        CHECK(g.text(7, 0, 3) == "000");
        CHECK(g.tile(19, 0) == kApple);
        CHECK(g.tile(21, 0) == kApple);
        CHECK(g.tile(23, 0) == kApple);
        CHECK(g.basketX() == 92);
        for (int row = 5; row <= 11; ++row) {
            for (int col = 0; col < 24; ++col) CHECK(g.tile(col, row) == kSky);
        }
        // and apples fall again
        g.frames(40);
        CHECK(g.applesFalling() == 1);
    }
}

TEST_CASE("orchard: the first apples depend on when Start is pressed") {
    std::set<int> firstColumns;
    for (int wait = 0; wait < 6; ++wait) {
        Orchard g;
        g.frames(5 + wait * 7);
        g.pressStart();
        g.frames(40);
        REQUIRE(g.applesFalling() == 1);
        firstColumns.insert(g.appleX(0));
    }
    CHECK(firstColumns.size() >= 4);
}

TEST_CASE("orchard: every frame's work fits inside the vertical blank") {
    Orchard g;
    uint64_t worst = 0;
    auto measure = [&](uint8_t pad) {
        g.m->setPad(pad);
        g.m->runFrame();  // returns at the start of vblank, where the program wakes up
        const uint64_t before = g.m->totalCycles();
        for (int i = 0; i < 100000 && !g.m->cpu.halted; ++i) g.m->stepInstruction();
        REQUIRE(g.m->cpu.halted);
        worst = std::max(worst, g.m->totalCycles() - before);
    };
    for (int i = 0; i < 5; ++i) measure(0);
    measure(cobble::kPadStart);
    measure(cobble::kPadStart);
    for (int i = 0; i < 1500; ++i) measure(g.chase());
    g.setVar("basket_x", 8);
    for (int i = 0; i < 1500 && g.var("state") == 1; ++i) measure(cobble::kPadLeft);  // misses, game over
    for (int i = 0; i < 5; ++i) measure(0);
    CHECK(g.var("state") == 2);
    // vertical blank is 32 lines of 400 cycles; stay well inside it
    CHECK(worst < 6000);
}

TEST_CASE("orchard: a breakpoint on spawn_apple@free stops the moment an apple appears") {
    Orchard g;
    g.pressStart();
    REQUIRE(g.applesFalling() == 0);
    const uint16_t free = g.sym("spawn_apple@free");
    g.m->setBreakpoints({free});

    int frames = 0;
    bool stopped = false;
    for (; frames < 600 && !stopped; ++frames) stopped = !g.m->runFrame();
    REQUIRE(stopped);
    CHECK(g.m->cpu.pc == free);
    CHECK(g.applesFalling() == 0);  // not created yet

    g.m->stepOverBreakpoint();
    g.m->setBreakpoints({});
    g.m->runFrame();
    CHECK(g.applesFalling() == 1);
}

TEST_CASE("orchard: a breakpoint on spawn_apple stops once per frame while playing") {
    Orchard g;
    g.pressStart();
    g.m->setBreakpoints({g.sym("spawn_apple")});
    const uint64_t firstFrame = g.m->framesCompleted();
    for (int i = 0; i < 20; ++i) {
        REQUIRE_FALSE(g.m->runFrame());
        CHECK(g.m->cpu.pc == g.sym("spawn_apple"));
        g.m->stepOverBreakpoint();
        REQUIRE(g.m->runFrame());  // the rest of that frame
    }
    CHECK(g.m->framesCompleted() == firstFrame + 20);
}

TEST_CASE("orchard: a write watch on state stops on the instruction that starts the game, with both values") {
    Orchard g;
    g.frames(5);
    g.m->setWatchpoints({g.sym("state")});
    g.m->setPad(cobble::kPadStart);
    bool stopped = false;
    for (int i = 0; i < 10 && !stopped; ++i) stopped = !g.m->runFrame();
    REQUIRE(stopped);
    REQUIRE(g.m->watchHit().has_value());
    CHECK(g.m->watchHit()->addr == g.sym("state"));
    CHECK(g.m->watchHit()->oldValue == 0);
    CHECK(g.m->watchHit()->newValue == 1);
    CHECK(g.var("state") == 1);
}

namespace {

// Plays a short game with a catch in it, running the console in the given way, and returns every sample
// it made. Whatever the way, the console is given the same buttons at the same frames.
enum class Run { Frames, Instructions, BreakpointStops };

std::vector<int16_t> playWithCatch(Run how) {
    Orchard g;
    std::vector<int16_t> sound;
    auto take = [&] {
        const std::vector<int16_t> made = g.m->takeAudio();
        sound.insert(sound.end(), made.begin(), made.end());
    };
    int stops = 0;
    if (how == Run::BreakpointStops) g.m->setBreakpoints({g.sym("play_catch")});
    auto frames = [&](int n, uint8_t pad) {
        g.m->setPad(pad);
        for (int i = 0; i < n; ++i) {
            const uint64_t target = g.m->framesCompleted() + 1;
            if (how == Run::Frames) {
                g.m->runFrame();
                take();
            } else if (how == Run::Instructions) {
                while (g.m->framesCompleted() < target) {
                    g.m->stepInstruction();
                    take();
                }
            } else {
                while (!g.m->runFrame()) {  // stopped at the breakpoint: look, then carry on
                    ++stops;
                    take();
                    g.m->stepOverBreakpoint();
                }
                take();
            }
        }
        REQUIRE_FALSE(g.m->cpu.faulted);
    };
    frames(3, cobble::kPadStart);
    frames(1, 0);
    g.dropApple(100, g.basketX());
    frames(30, 0);
    REQUIRE(g.score() == 1);
    if (how == Run::BreakpointStops) REQUIRE(stops == 1);  // the catch was a stop in the middle of a frame
    return sound;
}

}  // namespace

TEST_CASE("orchard: stepping through frames gives the same sound samples as running them") {
    const std::vector<int16_t> running = playWithCatch(Run::Frames);
    bool heard = false;
    for (int16_t v : running) heard |= v != 0;
    REQUIRE(heard);  // the catch is in there, so equal means something

    CHECK(playWithCatch(Run::Instructions) == running);
    CHECK(playWithCatch(Run::BreakpointStops) == running);
}
