#include "AudioPreview.h"

#include <adventure/assets/AudioClip.h>

#include <SDL3/SDL.h>

#include <string_view>

namespace ae::editor {

bool AudioPreview::play(uint64_t asset, const std::filesystem::path& wav, std::string& error) {
    stop();
    AudioClip clip;
    if (!clip.load(wav, error)) {
        return false;
    }
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        error = std::string("no sound output (") + SDL_GetError() + "); see \"Sound\" in docs/BUILDING.md";
        return false;
    }
    const char* driver = SDL_GetCurrentAudioDriver();
    if (driver == nullptr || std::string_view(driver) == "dummy" || std::string_view(driver) == "disk") {
        // SDL only includes the sound systems whose headers were there when it was built.
        error = "this build has no sound output (see \"Sound\" in docs/BUILDING.md)";
        return false;
    }
    const SDL_AudioSpec spec{SDL_AUDIO_S16, clip.channels, clip.sampleRate};
    m_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (m_stream == nullptr ||
        !SDL_PutAudioStreamData(m_stream, clip.samples.data(), static_cast<int>(clip.samples.size() * sizeof(int16_t))) ||
        !SDL_FlushAudioStream(m_stream) || !SDL_ResumeAudioStreamDevice(m_stream)) {
        error = SDL_GetError();
        stop();
        return false;
    }
    m_asset = asset;
    return true;
}

void AudioPreview::stop() {
    SDL_DestroyAudioStream(m_stream);
    m_stream = nullptr;
    m_asset = 0;
}

bool AudioPreview::playing(uint64_t asset) const {
    return m_stream != nullptr && m_asset == asset && SDL_GetAudioStreamAvailable(m_stream) > 0;
}

}  // namespace ae::editor
