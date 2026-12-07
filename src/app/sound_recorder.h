// A recording of the console's sound into a WAV file, as the front end uses it: it starts, is fed the
// samples as the console makes them, and finishes. If the file runs out of room the recording ends
// there, keeping what it has, and the console carries on.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "wav.h"

class SoundRecorder {
public:
    // What a finished recording left behind.
    struct Result {
        std::string path;     // the file ("" if no recording had been started)
        uint64_t samples = 0; // what the file holds; always what it really holds
        bool saved = false;   // the file exists and has sound in it (an empty one is deleted)
        std::string error;    // why it ended early or could not be finished ("" if all went well)
    };

    // The most samples a recording takes (WavWriter::kMaxSamples unless lowered). Applies to the next start().
    void setLimit(uint64_t maxSamples) { limit_ = maxSamples; }

    // Creates the file. Starting again while one is running finishes that one first.
    bool start(const std::string& path, int sampleRate, std::string& error);

    // Adds what the console made. Does nothing when no recording is running. Returns false when this call
    // ended the recording because the file filled up or could not be written; `error` says why, and the
    // samples written so far stay in the file. Afterwards recording() is false and feed() does nothing.
    bool feed(const std::vector<int16_t>& samples, std::string& error);

    // Ends the recording (a no-op if one already ended) and reports what the file holds.
    Result finish();

    bool recording() const { return file_.isOpen(); }  // taking samples
    bool active() const { return active_; }            // started and not yet finished, even if it ended early
    uint64_t samples() const { return file_.sampleCount(); }
    const std::string& path() const { return file_.path(); }

private:
    WavWriter file_;
    uint64_t limit_ = WavWriter::kMaxSamples;
    bool active_ = false;
    std::string failure_;
};

// What the status bar says about a recording, and the longer text shown when hovering over it. The
// message always names the WAV file and how much sound is in it, so a take, a partial one included, can
// be found and opened from it.
struct RecordingNotice {
    std::string message;
    std::string detail;
    bool isError = false;
};

// For a recording that has finished: saved whole, ended early (the file filled up or could not be
// written) with part of it saved, or empty (no file is left).
RecordingNotice describeFinished(const SoundRecorder::Result& result, int sampleRate);

// For the moment a recording ends early, while the game keeps running; `path` and `samples` are what the
// file holds.
RecordingNotice describeEndedEarly(const std::string& path, uint64_t samples, const std::string& error, int sampleRate);
