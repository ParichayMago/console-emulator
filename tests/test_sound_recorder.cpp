// A recording that runs out of room part-way: the console keeps running and the file holds, and says
// it holds, exactly what was written before the end, as a WAV that opens cleanly.
#include <doctest/doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

#include "helpers.h"
#include "sound_recorder.h"
#include "wav.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("cobble_rec_test_" + std::to_string(::getpid()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() { fs::remove_all(path); }
};

std::vector<uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
    return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}

// A game that plays a fading 440 Hz note for 10 frames and then idles.
std::unique_ptr<cobble::Machine> beeper() {
    return test::machineFromAsm(
        "        LDW w0, #440\n"
        "        ST [$FF40], r0\n"
        "        ST [$FF41], r1\n"
        "        LD r0, #10\n"
        "        ST [$FF42], r0\n"
        "        LD r0, #1\n"
        "        ST [$FF44], r0\n"
        "        LD r0, #10\n"
        "        ST [$FF43], r0\n"
        "@l:     HALT\n"
        "        BRA @l\n");
}

// Everything the beeper makes in `frames` frames, with no recorder involved.
std::vector<int16_t> beeperSound(int frames) {
    auto m = beeper();
    for (int i = 0; i < frames; ++i) m->runFrame();
    return m->takeAudio();
}

// The whole file is a well-formed WAV: the sizes in its header match the bytes that are there.
void checkWellFormed(const std::vector<uint8_t>& file, size_t samples) {
    REQUIRE(file.size() == 44 + 2 * samples);
    CHECK(std::memcmp(&file[0], "RIFF", 4) == 0);
    CHECK(le32(file, 4) == file.size() - 8);
    CHECK(std::memcmp(&file[8], "WAVE", 4) == 0);
    CHECK(std::memcmp(&file[36], "data", 4) == 0);
    CHECK(le32(file, 40) == 2 * samples);
}

}  // namespace

TEST_CASE("a file with a size limit takes the samples that fit, then reports it is full") {
    TempDir dir;
    const fs::path path = dir.path / "x.wav";
    WavWriter w;
    w.setMaxSamples(5);
    std::string error;
    REQUIRE(w.open(path.string(), 48000, error));
    REQUIRE(w.append({1, 2, 3}, error));
    CHECK(w.isOpen());
    CHECK_FALSE(w.append({4, 5, 6, 7}, error));  // 4 and 5 fit
    CHECK(error.find("full") != std::string::npos);
    CHECK_FALSE(w.isOpen());
    CHECK(w.sampleCount() == 5);
    CHECK(readFile(path) == encodeWav({1, 2, 3, 4, 5}, 48000));
    CHECK_FALSE(w.append({8}, error));  // closed: nothing more is written
    CHECK(readFile(path) == encodeWav({1, 2, 3, 4, 5}, 48000));
}

TEST_CASE("a file filled exactly to its limit is fine until one more sample arrives") {
    TempDir dir;
    WavWriter w;
    w.setMaxSamples(4);
    std::string error;
    REQUIRE(w.open((dir.path / "x.wav").string(), 48000, error));
    REQUIRE(w.append({1, 2, 3, 4}, error));
    CHECK(w.isOpen());
    CHECK(w.append({}, error));  // nothing to add is not a failure
    CHECK_FALSE(w.append({5}, error));
    CHECK(w.sampleCount() == 4);
    CHECK(readFile(dir.path / "x.wav") == encodeWav({1, 2, 3, 4}, 48000));
}

TEST_CASE("a recording that runs out of room: the console keeps running and the saved audio opens cleanly") {
    TempDir dir;
    const fs::path path = dir.path / "game-sound.wav";
    constexpr size_t kLimit = 2000;  // two and a half frames of sound
    constexpr int kFrames = 15;

    const std::vector<int16_t> everything = beeperSound(kFrames);
    REQUIRE(everything.size() > kLimit);

    SoundRecorder recorder;
    recorder.setLimit(kLimit);
    std::string error;
    REQUIRE(recorder.start(path.string(), cobble::kSampleRate, error));

    auto m = beeper();
    int endedAt = -1, ended = 0;
    for (int frame = 0; frame < kFrames; ++frame) {
        REQUIRE(m->runFrame());  // the console is not affected by what happens to the recording
        REQUIRE_FALSE(m->cpu.faulted);
        std::string why;
        if (!recorder.feed(m->takeAudio(), why)) {
            ++ended;
            endedAt = frame;
            error = why;
        }
    }
    CHECK(m->framesCompleted() == kFrames);       // it ran every frame
    CHECK(ended == 1);                            // the recording ended once, in the frame that filled the file...
    CHECK(endedAt == 2);                          // ...which is the third (640 + 800 + 800 samples)
    CHECK(error.find("full") != std::string::npos);
    CHECK_FALSE(recorder.recording());
    CHECK(recorder.active());                     // not finished until asked: the front end still has to report it
    CHECK(recorder.samples() == kLimit);

    const SoundRecorder::Result r = recorder.finish();
    CHECK(r.saved);
    CHECK(r.samples == kLimit);                   // what it says it saved...
    CHECK(r.path == path.string());
    CHECK(r.error.find("full") != std::string::npos);

    const std::vector<uint8_t> file = readFile(path);
    checkWellFormed(file, kLimit);                // ...is what is there, as a clean WAV...
    CHECK(file == encodeWav(std::vector<int16_t>(everything.begin(), everything.begin() + kLimit), cobble::kSampleRate));
    CHECK_FALSE(recorder.active());               // ...and it is over
    CHECK(recorder.finish().path.empty());        // finishing again reports nothing new
}

TEST_CASE("a recording with room for everything finishes without an error") {
    TempDir dir;
    const fs::path path = dir.path / "ok.wav";
    SoundRecorder recorder;
    std::string error;
    REQUIRE(recorder.start(path.string(), cobble::kSampleRate, error));
    auto m = beeper();
    for (int i = 0; i < 12; ++i) {
        m->runFrame();
        REQUIRE(recorder.feed(m->takeAudio(), error));
    }
    const SoundRecorder::Result r = recorder.finish();
    CHECK(r.saved);
    CHECK(r.error.empty());
    CHECK(readFile(path) == encodeWav(beeperSound(12), cobble::kSampleRate));
}

TEST_CASE("a recording with no room at all leaves no file, and says why") {
    TempDir dir;
    const fs::path path = dir.path / "none.wav";
    SoundRecorder recorder;
    recorder.setLimit(0);
    std::string error;
    REQUIRE(recorder.start(path.string(), cobble::kSampleRate, error));
    CHECK_FALSE(recorder.feed({1, 2, 3}, error));
    const SoundRecorder::Result r = recorder.finish();
    CHECK_FALSE(r.saved);
    CHECK(r.samples == 0);
    CHECK_FALSE(r.error.empty());
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("a recording that was never fed leaves no file") {
    TempDir dir;
    const fs::path path = dir.path / "empty.wav";
    SoundRecorder recorder;
    std::string error;
    REQUIRE(recorder.start(path.string(), cobble::kSampleRate, error));
    CHECK(fs::exists(path));
    const SoundRecorder::Result r = recorder.finish();
    CHECK_FALSE(r.saved);
    CHECK(r.error.empty());
    CHECK_FALSE(fs::exists(path));
}

TEST_CASE("after a recording ran out of room a new one can be started, and the old file is left alone") {
    TempDir dir;
    SoundRecorder recorder;
    recorder.setLimit(3);
    std::string error;
    REQUIRE(recorder.start((dir.path / "a.wav").string(), cobble::kSampleRate, error));
    CHECK_FALSE(recorder.feed({1, 2, 3, 4}, error));

    recorder.setLimit(WavWriter::kMaxSamples);
    REQUIRE(recorder.start((dir.path / "b.wav").string(), cobble::kSampleRate, error));
    CHECK(recorder.recording());
    REQUIRE(recorder.feed({9, 9, 9, 9}, error));
    CHECK(recorder.finish().samples == 4);

    CHECK(readFile(dir.path / "a.wav") == encodeWav({1, 2, 3}, cobble::kSampleRate));
    CHECK(readFile(dir.path / "b.wav") == encodeWav({9, 9, 9, 9}, cobble::kSampleRate));
}

TEST_CASE("the status message names the WAV file and its length, whole or partial") {
    SoundRecorder::Result whole;
    whole.path = "/games/orchard-sound-2026-12-07-130627.wav";
    whole.samples = 72000;
    whole.saved = true;
    RecordingNotice n = describeFinished(whole, 48000);
    CHECK(n.message == "Saved orchard-sound-2026-12-07-130627.wav (1.50 s)");
    CHECK_FALSE(n.isError);
    CHECK(n.detail.find("/games/orchard-sound-2026-12-07-130627.wav") != std::string::npos);

    SoundRecorder::Result partial = whole;
    partial.samples = 2000;
    partial.error = "the file is full at 4000 bytes";
    for (const RecordingNotice& p : {describeFinished(partial, 48000),
                                     describeEndedEarly(partial.path, partial.samples, partial.error, 48000)}) {
        CHECK(p.isError);
        CHECK(p.message.find("orchard-sound-2026-12-07-130627.wav (0.04 s)") != std::string::npos);
        CHECK(p.message.find("ended early") != std::string::npos);
        CHECK(p.message.find("Saved orchard-sound-2026-12-07-130627.wav (0.04 s)") == 0);  // the take comes first, so a narrow window cuts the reason, not the file
        CHECK(p.message.find("the file is full") != std::string::npos);
        CHECK(p.message.find("/games/") == std::string::npos);  // the name, not the whole path
        CHECK(p.detail.find("/games/orchard-sound-2026-12-07-130627.wav") != std::string::npos);
    }

    SoundRecorder::Result empty;
    empty.path = whole.path;
    n = describeFinished(empty, 48000);
    CHECK(n.isError);
    CHECK(n.message.find("empty") != std::string::npos);
}

TEST_CASE("a recording that hits a full disk: what it says it saved is what the WAV holds") {
    TempDir dir;
    const fs::path path = dir.path / "disk-sound.wav";
    const std::vector<int16_t> everything = beeperSound(15);

    SoundRecorder recorder;
    std::string error;
    SoundRecorder::Result r;
    auto m = beeper();
    {
        test::FileSizeLimit limit(5001);  // two and a bit frames of sound
        REQUIRE(recorder.start(path.string(), cobble::kSampleRate, error));
        int ended = 0;
        for (int frame = 0; frame < 15; ++frame) {
            REQUIRE(m->runFrame());
            std::string why;
            if (!recorder.feed(m->takeAudio(), why)) {
                ++ended;
                error = why;
            }
        }
        CHECK(ended == 1);
        r = recorder.finish();
    }
    CHECK(m->framesCompleted() == 15);
    CHECK(r.saved);
    CHECK_FALSE(r.error.empty());
    CHECK(r.samples == (5000 - 44) / 2);

    const std::vector<uint8_t> file = readFile(path);
    checkWellFormed(file, size_t(r.samples));
    CHECK(file == encodeWav(std::vector<int16_t>(everything.begin(), everything.begin() + long(r.samples)), cobble::kSampleRate));
}
