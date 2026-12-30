#include "adventure/assets/AudioClip.h"

#include "adventure/assets/Importers.h"

#define DR_WAV_IMPLEMENTATION
#include <dr_wav.h>
#define DR_MP3_IMPLEMENTATION
#include <dr_mp3.h>
#define DR_FLAC_IMPLEMENTATION
#include <dr_flac.h>
#include <stb_vorbis.c>
// stb_vorbis leaves short macros behind that break other headers.
#undef L
#undef C
#undef R

#include <algorithm>
#include <cctype>
#include <cstdlib>

namespace ae {

bool AudioClip::load(const std::filesystem::path& path, std::string& error) {
    *this = {};
    std::vector<uint8_t> file;
    if (!readFileBytes(path, file)) {
        error = "can't read the file";
        return false;
    }
    std::string ext = path.extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });

    int16_t* data = nullptr;
    uint64_t frames = 0;
    if (ext == ".ogg") {
        const int count = stb_vorbis_decode_memory(file.data(), static_cast<int>(file.size()), &channels, &sampleRate, &data);
        frames = count > 0 ? static_cast<uint64_t>(count) : 0;
    } else {
        unsigned int c = 0;
        unsigned int rate = 0;
        if (ext == ".mp3") {
            drmp3_config config{};
            drmp3_uint64 n = 0;
            data = drmp3_open_memory_and_read_pcm_frames_s16(file.data(), file.size(), &config, &n, nullptr);
            c = config.channels;
            rate = config.sampleRate;
            frames = n;
        } else if (ext == ".flac") {
            drflac_uint64 n = 0;
            data = drflac_open_memory_and_read_pcm_frames_s16(file.data(), file.size(), &c, &rate, &n, nullptr);
            frames = n;
        } else {
            drwav_uint64 n = 0;
            data = drwav_open_memory_and_read_pcm_frames_s16(file.data(), file.size(), &c, &rate, &n, nullptr);
            frames = n;
        }
        channels = static_cast<int>(c);
        sampleRate = static_cast<int>(rate);
    }
    if (data != nullptr && frames > 0 && channels > 0 && sampleRate > 0) {
        samples.assign(data, data + frames * static_cast<uint64_t>(channels));
    }
    std::free(data);  // they all allocate with malloc
    if (samples.empty()) {
        *this = {};
        error = "not a sound file we can read";
        return false;
    }
    return true;
}

bool AudioClip::saveWav(const std::filesystem::path& path) const {
    drwav_data_format format{};
    format.container = drwav_container_riff;
    format.format = DR_WAVE_FORMAT_PCM;
    format.channels = static_cast<drwav_uint32>(channels);
    format.sampleRate = static_cast<drwav_uint32>(sampleRate);
    format.bitsPerSample = 16;
    drwav wav;
#ifdef _WIN32
    const bool opened = drwav_init_file_write_w(&wav, path.c_str(), &format, nullptr);
#else
    const bool opened = drwav_init_file_write(&wav, path.c_str(), &format, nullptr);
#endif
    if (!opened) {
        return false;
    }
    const drwav_uint64 frames = samples.size() / static_cast<size_t>(channels);
    const bool ok = drwav_write_pcm_frames(&wav, frames, samples.data()) == frames;
    return drwav_uninit(&wav) == DRWAV_SUCCESS && ok;
}

bool importAudio(const std::filesystem::path& source, const std::filesystem::path& output, std::string& error) {
    AudioClip clip;
    if (!clip.load(source, error)) {
        return false;
    }
    auto thumb = output;
    thumb += ".thumb";
    if (!clip.saveWav(output) || !saveThumbnail(thumb, audioThumbnail(clip))) {
        error = "could not write " + output.string();
        return false;
    }
    return true;
}

}  // namespace ae
