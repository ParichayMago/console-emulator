// Saving the console's sound as a WAV file: the file format and where recordings are put.
#include <doctest/doctest.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <unistd.h>

#include "helpers.h"
#include "wav.h"

namespace fs = std::filesystem;

namespace {

struct TempDir {
    fs::path path = fs::temp_directory_path() / ("cobble_wav_test_" + std::to_string(::getpid()));
    TempDir() { fs::create_directories(path); }
    ~TempDir() { fs::remove_all(path); }
};

uint32_t le32(const std::vector<uint8_t>& b, size_t at) {
    return uint32_t(b[at]) | uint32_t(b[at + 1]) << 8 | uint32_t(b[at + 2]) << 16 | uint32_t(b[at + 3]) << 24;
}
uint16_t le16(const std::vector<uint8_t>& b, size_t at) { return uint16_t(b[at] | b[at + 1] << 8); }

std::time_t localTime(int year, int month, int day, int hour, int minute, int second) {
    std::tm tm{};
    tm.tm_year = year - 1900;
    tm.tm_mon = month - 1;
    tm.tm_mday = day;
    tm.tm_hour = hour;
    tm.tm_min = minute;
    tm.tm_sec = second;
    tm.tm_isdst = -1;
    return std::mktime(&tm);
}

}  // namespace

TEST_CASE("wav: the header describes 16-bit mono PCM and the samples follow, little-endian") {
    const std::vector<int16_t> samples = {0, 1, -1, 1024, -1024, 32767, -32768};
    const std::vector<uint8_t> w = encodeWav(samples, 48000);
    REQUIRE(w.size() == 44 + 14);
    CHECK(std::memcmp(&w[0], "RIFF", 4) == 0);
    CHECK(le32(w, 4) == w.size() - 8);
    CHECK(std::memcmp(&w[8], "WAVE", 4) == 0);
    CHECK(std::memcmp(&w[12], "fmt ", 4) == 0);
    CHECK(le32(w, 16) == 16);
    CHECK(le16(w, 20) == 1);      // PCM
    CHECK(le16(w, 22) == 1);      // mono
    CHECK(le32(w, 24) == 48000);  // sample rate
    CHECK(le32(w, 28) == 96000);  // bytes per second
    CHECK(le16(w, 32) == 2);      // bytes per sample
    CHECK(le16(w, 34) == 16);     // bits per sample
    CHECK(std::memcmp(&w[36], "data", 4) == 0);
    CHECK(le32(w, 40) == 14);
    for (size_t i = 0; i < samples.size(); ++i) CHECK(int16_t(le16(w, 44 + 2 * i)) == samples[i]);
}

TEST_CASE("wav: no samples is still a valid, empty file") {
    const std::vector<uint8_t> w = encodeWav({}, 48000);
    REQUIRE(w.size() == 44);
    CHECK(le32(w, 4) == 36);
    CHECK(le32(w, 40) == 0);
}

namespace {

std::vector<uint8_t> readFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

}  // namespace

TEST_CASE("wav: a streamed file is the same as one encoded in one go") {
    TempDir dir;
    const fs::path path = dir.path / "tone.wav";
    std::vector<int16_t> all;
    WavWriter w;
    std::string error;
    REQUIRE(w.open(path.string(), 48000, error));
    CHECK(w.isOpen());
    for (int chunk = 0; chunk < 50; ++chunk) {
        std::vector<int16_t> part;
        for (int i = 0; i < chunk * 7 % 31; ++i) part.push_back(int16_t(chunk * 1000 + i - 20000));  // sizes include 0
        REQUIRE(w.append(part, error));
        all.insert(all.end(), part.begin(), part.end());
    }
    CHECK(w.sampleCount() == all.size());
    REQUIRE(w.close(error));
    CHECK_FALSE(w.isOpen());
    CHECK(readFile(path) == encodeWav(all, 48000));
}

TEST_CASE("wav: the file is a complete WAV after every append, before it is closed") {
    TempDir dir;
    const fs::path path = dir.path / "tone.wav";
    WavWriter w;
    std::string error;
    REQUIRE(w.open(path.string(), 48000, error));
    CHECK(readFile(path) == encodeWav({}, 48000));
    REQUIRE(w.append({1, 2, 3}, error));
    CHECK(readFile(path) == encodeWav({1, 2, 3}, 48000));
    REQUIRE(w.append({4, 5}, error));
    CHECK(readFile(path) == encodeWav({1, 2, 3, 4, 5}, 48000));
}

TEST_CASE("wav: closing twice, or a writer never opened, is harmless; opening again starts a new file") {
    TempDir dir;
    std::string error;
    WavWriter never;
    CHECK(never.close(error));
    CHECK_FALSE(never.append({1}, error));  // not open

    WavWriter w;
    REQUIRE(w.open((dir.path / "a.wav").string(), 48000, error));
    REQUIRE(w.append({9}, error));
    CHECK(w.close(error));
    CHECK(w.close(error));
    REQUIRE(w.open((dir.path / "b.wav").string(), 48000, error));
    CHECK(w.sampleCount() == 0);
    REQUIRE(w.append({7, 7}, error));
    REQUIRE(w.close(error));
    CHECK(readFile(dir.path / "a.wav") == encodeWav({9}, 48000));
    CHECK(readFile(dir.path / "b.wav") == encodeWav({7, 7}, 48000));
}

TEST_CASE("wav: a file that cannot be created is reported when it is opened") {
    TempDir dir;
    WavWriter w;
    std::string error;
    CHECK_FALSE(w.open((dir.path / "no_such_folder" / "x.wav").string(), 48000, error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(w.isOpen());
}

TEST_CASE("wav: a full disk is reported rather than ignored") {
    if (!fs::exists("/dev/full")) return;  // accepts the open and fails every write
    WavWriter w;
    std::string error;
    CHECK_FALSE(w.open("/dev/full", 48000, error));
    CHECK_FALSE(error.empty());
    CHECK_FALSE(w.isOpen());
}

TEST_CASE("wav: recordings are named after the cartridge and never overwrite an earlier one") {
    TempDir dir;
    const std::string cart = (dir.path / "orchard.cob").string();
    const std::time_t t = localTime(2026, 12, 7, 13, 6, 27);
    const std::string first = nextSoundPath(cart, t);
    CHECK(first == (dir.path / "orchard-sound-2026-12-07-130627.wav").string());
    std::ofstream(first) << "x";
    CHECK(nextSoundPath(cart, t) == (dir.path / "orchard-sound-2026-12-07-130627-2.wav").string());
}

TEST_CASE("wav: when the disk fills up part-way through a write, the count and the header match what is in the file") {
    TempDir dir;
    const fs::path path = dir.path / "full.wav";
    std::vector<int16_t> first(3000), second(3000);
    for (size_t i = 0; i < first.size(); ++i) first[i] = int16_t(i % 5000 - 2500);
    for (size_t i = 0; i < second.size(); ++i) second[i] = int16_t(-int(i % 4000));

    WavWriter w;
    std::string error;
    {
        test::FileSizeLimit limit(10001);  // room for 4978 samples, and one stray byte
        REQUIRE(w.open(path.string(), 48000, error));
        REQUIRE(w.append(first, error));
        CHECK_FALSE(w.append(second, error));  // only part of this fits
        CHECK_FALSE(error.empty());
        CHECK_FALSE(w.isOpen());
    }
    CHECK(w.sampleCount() == (10000 - 44) / 2);

    std::vector<int16_t> expected = first;
    expected.insert(expected.end(), second.begin(), second.begin() + long(w.sampleCount() - first.size()));
    CHECK(readFile(path) == encodeWav(expected, 48000));  // no stray byte, sizes right, every sample the right one
}
