#include "sound_recorder.h"

#include <cstdio>
#include <filesystem>
#include <system_error>

bool SoundRecorder::start(const std::string& path, int sampleRate, std::string& error) {
    finish();
    failure_.clear();
    file_.setMaxSamples(limit_);
    if (!file_.open(path, sampleRate, error)) return false;
    active_ = true;
    return true;
}

bool SoundRecorder::feed(const std::vector<int16_t>& samples, std::string& error) {
    if (!file_.isOpen()) return true;
    if (file_.append(samples, error)) return true;
    failure_ = error;
    return false;
}

SoundRecorder::Result SoundRecorder::finish() {
    Result r;
    if (!active_) return r;
    active_ = false;
    r.path = file_.path();
    r.samples = file_.sampleCount();
    std::string closeError;
    const bool closed = file_.close(closeError);
    r.error = !failure_.empty() ? failure_ : closed ? "" : closeError;
    failure_.clear();
    if (r.samples == 0) {
        std::error_code ec;
        std::filesystem::remove(r.path, ec);
    } else {
        r.saved = true;
    }
    return r;
}

namespace {

std::string lengthText(uint64_t samples, int sampleRate) {
    char text[32];
    std::snprintf(text, sizeof text, "%.2f s", double(samples) / sampleRate);
    return text;
}

std::string fileName(const std::string& path) { return std::filesystem::path(path).filename().string(); }

}  // namespace

RecordingNotice describeEndedEarly(const std::string& path, uint64_t samples, const std::string& error, int sampleRate) {
    RecordingNotice n;
    n.isError = true;
    n.message = "Saved " + fileName(path) + " (" + lengthText(samples, sampleRate) + "), but the recording ended early: " + error;
    n.detail = "Writing " + path + " stopped: " + error + "\nThe " + lengthText(samples, sampleRate) +
               " recorded until then are saved in it, and it opens as a normal WAV. The game keeps running.";
    return n;
}

RecordingNotice describeFinished(const SoundRecorder::Result& r, int sampleRate) {
    RecordingNotice n;
    if (!r.saved) {
        n.isError = true;
        n.message = "The recording is empty, so no WAV file was saved";
        n.detail = "The console made no sound while recording: it did not run (it was paused) or no cartridge was loaded.";
        if (!r.error.empty()) n.detail += "\n" + r.error;
    } else if (!r.error.empty()) {
        n = describeEndedEarly(r.path, r.samples, r.error, sampleRate);
    } else {
        n.message = "Saved " + fileName(r.path) + " (" + lengthText(r.samples, sampleRate) + ")";
        n.detail = "Sound saved as " + r.path + ": " + lengthText(r.samples, sampleRate) + ", mono, 16 bit, " +
                   std::to_string(sampleRate) + " Hz.";
    }
    return n;
}
