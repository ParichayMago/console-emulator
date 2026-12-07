// Saving the console's sound as a WAV file.
#pragma once

#include <cstdint>
#include <cstdio>
#include <ctime>
#include <string>
#include <vector>

// A complete WAV file: 16-bit signed mono PCM at `sampleRate`, one value per sample.
std::vector<uint8_t> encodeWav(const std::vector<int16_t>& samples, int sampleRate);

// A WAV file written as the samples arrive, so a long recording never has to be held in memory. The
// file is a valid WAV (sizes in the header included) after every append, so a recording that is cut short
// by a crash or a full disk still plays.
class WavWriter {
public:
    WavWriter() = default;
    ~WavWriter();
    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;

    // Creates (or replaces) the file and writes the header. On failure returns false and sets error.
    bool open(const std::string& path, int sampleRate, std::string& error);
    // The most samples the file will take: by default as many as a WAV file can hold (just under 4 GiB, about
    // 12 hours of this sound). A smaller limit makes a full file easy to test. Set it before open().
    static constexpr uint64_t kMaxSamples = (0xFFFFFFFFull - 36) / 2;
    void setMaxSamples(uint64_t maxSamples) { maxSamples_ = maxSamples; }

    // Adds samples to the end. If the file fills up (the limit) the samples that still fit are written, then
    // it returns false with the reason in error; so it does when a write fails (disk full). Either way the
    // file keeps everything written, with a correct header, and the writer is closed.
    bool append(const std::vector<int16_t>& samples, std::string& error);
    // Finishes the file. Safe to call again, or on a writer that was never opened.
    bool close(std::string& error);

    bool isOpen() const { return file_ != nullptr; }
    uint64_t sampleCount() const { return count_; }
    const std::string& path() const { return path_; }

private:
    bool writeSizes(std::string& error);
    void recoverAfterFailure();

    std::FILE* file_ = nullptr;
    std::string path_;
    uint64_t count_ = 0;
    uint64_t maxSamples_ = kMaxSamples;
};

// Path for a new recording next to the cartridge: "<folder>/<cartridge name>-sound-YYYY-MM-DD-HHMMSS.wav",
// numbered like the screenshots when it exists, so an earlier recording is never overwritten.
std::string nextSoundPath(const std::string& cartPath, std::time_t when);
