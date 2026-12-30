#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace ae {

// Decoded sound: 16-bit samples, channels interleaved.
struct AudioClip {
    int channels = 0;
    int sampleRate = 0;
    std::vector<int16_t> samples;

    double seconds() const {
        return channels > 0 && sampleRate > 0 ? static_cast<double>(samples.size()) / channels / sampleRate : 0.0;
    }
    // WAV, MP3, FLAC or Ogg Vorbis.
    bool load(const std::filesystem::path& path, std::string& error);
    bool saveWav(const std::filesystem::path& path) const;
};

}  // namespace ae
