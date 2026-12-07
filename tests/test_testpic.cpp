// The test cartridge assembles, runs without faulting and draws its picture.
#include "helpers.h"

using test::paletteColour;
using test::pixel;

namespace {

std::unique_ptr<cobble::Machine> loadTestpic() {
    const cobble::AsmResult r = cobble::assembleFile(COBBLE_SOURCE_DIR "/carts/testpic/testpic.asm");
    INFO(test::joinErrors(r));
    REQUIRE(r.ok);
    CHECK(r.title == "Cobble Test Picture");
    cobble::Cartridge cart;
    std::string error;
    REQUIRE(cobble::parseCartridge(cobble::buildCartridge(r.title, r.rom), cart, error));
    auto m = std::make_unique<cobble::Machine>();
    m->insertCartridge(cart);
    return m;
}

}  // namespace

TEST_CASE("test picture") {
    auto m = loadTestpic();
    for (int i = 0; i < 3; ++i) m->runFrame();
    REQUIRE_FALSE(m->cpu.faulted);
    CHECK(m->takeDebugOutput() == "Cobble test picture: ready\n");

    CHECK(pixel(*m, 0, 0) == paletteColour(10));     // high sky
    CHECK(pixel(*m, 74, 8) == paletteColour(1));     // the C of COBBLE
    CHECK(pixel(*m, 160, 32) == paletteColour(6));   // middle of the sun
    CHECK(pixel(*m, 0, 104) == paletteColour(1));    // highlight of a cobble
    CHECK(pixel(*m, 42, 92) == paletteColour(14));   // the person's hair (sprite 0 at screen 40,92)
}

TEST_CASE("test picture responds to the d-pad and moves the clouds") {
    auto m = loadTestpic();
    for (int i = 0; i < 4; ++i) m->runFrame();
    CHECK(m->peek(0xE401) == 48);
    const uint8_t cloudX = m->peek(0xE409);

    m->setPad(cobble::kPadRight);
    for (int i = 0; i < 20; ++i) m->runFrame();
    const int moved = m->peek(0xE401) - 48;
    CHECK(moved >= 19);
    CHECK(moved <= 20);
    CHECK(m->peek(0xE405) == m->peek(0xE401));  // legs follow the head
    CHECK(m->peek(0xE403) == 0);

    m->setPad(cobble::kPadLeft);
    m->runFrame();
    m->runFrame();
    CHECK(m->peek(0xE403) == 1);  // facing left: flipped

    CHECK(uint8_t(cloudX - m->peek(0xE409)) >= 5);
    CHECK_FALSE(m->cpu.faulted);
}
