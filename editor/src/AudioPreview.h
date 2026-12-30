#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

struct SDL_AudioStream;

namespace ae::editor {

// Plays one sound at a time, to hear what an asset sounds like.
class AudioPreview {
public:
    ~AudioPreview() { stop(); }

    // `wav` is an imported sound. On failure `error` says why.
    bool play(uint64_t asset, const std::filesystem::path& wav, std::string& error);
    void stop();
    bool playing(uint64_t asset) const;

private:
    SDL_AudioStream* m_stream = nullptr;
    uint64_t m_asset = 0;
};

}  // namespace ae::editor
