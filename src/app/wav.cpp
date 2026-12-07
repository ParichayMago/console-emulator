#include "wav.h"

#include <cerrno>
#include <algorithm>
#include <cstring>
#include <filesystem>
#include <system_error>

#include "screenshot.h"

namespace {

void put32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(uint8_t(v >> (8 * i)));
}

void put16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v >> 8));
}

void putTag(std::vector<uint8_t>& out, const char* tag) { out.insert(out.end(), tag, tag + 4); }

}  // namespace

std::vector<uint8_t> encodeWav(const std::vector<int16_t>& samples, int sampleRate) {
    const uint32_t dataBytes = uint32_t(samples.size() * 2);
    std::vector<uint8_t> out;
    out.reserve(44 + dataBytes);
    putTag(out, "RIFF");
    put32(out, 36 + dataBytes);
    putTag(out, "WAVE");
    putTag(out, "fmt ");
    put32(out, 16);
    put16(out, 1);  // PCM
    put16(out, 1);  // mono
    put32(out, uint32_t(sampleRate));
    put32(out, uint32_t(sampleRate) * 2);
    put16(out, 2);   // bytes per sample frame
    put16(out, 16);  // bits per sample
    putTag(out, "data");
    put32(out, dataBytes);
    for (int16_t s : samples) put16(out, uint16_t(s));
    return out;
}

WavWriter::~WavWriter() {
    std::string ignored;
    close(ignored);
}

bool WavWriter::open(const std::string& path, int sampleRate, std::string& error) {
    close(error);
    errno = 0;
    file_ = std::fopen(path.c_str(), "wb");
    if (!file_) {
        error = errno ? std::strerror(errno) : "could not create the WAV file";
        return false;
    }
    path_ = path;
    count_ = 0;
    const std::vector<uint8_t> header = encodeWav({}, sampleRate);
    if (std::fwrite(header.data(), 1, header.size(), file_) != header.size() || std::fflush(file_) != 0) {
        error = errno ? std::strerror(errno) : "could not write the WAV file";
        std::fclose(file_);
        file_ = nullptr;
        return false;
    }
    return true;
}

// Rewrites the two size fields of the header for the samples written so far, and returns to the end.
bool WavWriter::writeSizes(std::string& error) {
    const uint32_t dataBytes = uint32_t(count_ * 2);
    std::vector<uint8_t> riff, data;
    put32(riff, 36 + dataBytes);
    put32(data, dataBytes);
    errno = 0;
    const bool ok = std::fseek(file_, 4, SEEK_SET) == 0 && std::fwrite(riff.data(), 1, 4, file_) == 4 &&
                    std::fseek(file_, 40, SEEK_SET) == 0 && std::fwrite(data.data(), 1, 4, file_) == 4 &&
                    std::fflush(file_) == 0 && std::fseek(file_, 0, SEEK_END) == 0;
    if (!ok) error = errno ? std::strerror(errno) : "could not write the WAV file";
    return ok;
}

// After a failed write the stream cannot be trusted: bytes it accepted may never have reached the disk. Give
// up on it and take the file as it is: count the samples really in it, drop a half sample at the end, and
// put that count in the header (a header write does not make the file any bigger, so it works on a full disk).
void WavWriter::recoverAfterFailure() {
    if (file_) std::fclose(file_);  // its own flush may fail too; the file size below is what counts
    file_ = nullptr;
    namespace fs = std::filesystem;
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path_, ec);
    if (ec) return;
    count_ = size > 44 ? (size - 44) / 2 : 0;
    fs::resize_file(path_, 44 + count_ * 2, ec);
    std::FILE* f = std::fopen(path_.c_str(), "r+b");
    if (!f) return;
    std::vector<uint8_t> riff, data;
    put32(riff, uint32_t(36 + count_ * 2));
    put32(data, uint32_t(count_ * 2));
    if (std::fseek(f, 4, SEEK_SET) == 0) std::fwrite(riff.data(), 1, 4, f);
    if (std::fseek(f, 40, SEEK_SET) == 0) std::fwrite(data.data(), 1, 4, f);
    std::fclose(f);
}

bool WavWriter::append(const std::vector<int16_t>& samples, std::string& error) {
    if (!file_) {
        error = "the WAV file is not open";
        return false;
    }
    if (samples.empty()) return true;
    const uint64_t room = count_ < maxSamples_ ? maxSamples_ - count_ : 0;
    const size_t fit = size_t(std::min<uint64_t>(room, samples.size()));
    std::vector<uint8_t> bytes;
    bytes.reserve(fit * 2);
    for (size_t i = 0; i < fit; ++i) put16(bytes, uint16_t(samples[i]));
    errno = 0;
    const size_t written = fit ? std::fwrite(bytes.data(), 1, bytes.size(), file_) : 0;
    count_ += written / 2;
    if (written != bytes.size()) {
        const std::string why = errno ? std::strerror(errno) : "could not write the WAV file";
        recoverAfterFailure();
        error = why;
        return false;
    }
    if (fit < samples.size()) {
        const std::string why = "the file is full at " + std::to_string(maxSamples_ * 2) + " bytes";
        close(error);
        error = why;
        return false;
    }
    if (!writeSizes(error)) {
        recoverAfterFailure();
        return false;
    }
    return true;
}

bool WavWriter::close(std::string& error) {
    if (!file_) return true;
    if (!writeSizes(error)) {
        recoverAfterFailure();
        return false;
    }
    const bool closed = std::fclose(file_) == 0;
    file_ = nullptr;
    if (!closed) {
        error = errno ? std::strerror(errno) : "could not write the WAV file";
        recoverAfterFailure();
    }
    return closed;
}

std::string nextSoundPath(const std::string& cartPath, std::time_t when) {
    return nextSiblingPath(cartPath, "-sound", ".wav", when);
}
