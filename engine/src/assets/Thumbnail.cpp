#include "adventure/assets/AudioClip.h"
#include "adventure/assets/Importers.h"
#include "adventure/assets/Model.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>

namespace ae {

namespace {

constexpr int N = kThumbnailSize;

Thumbnail blank() {
    return Thumbnail(static_cast<size_t>(N * N * 4), 0);
}

void put(Thumbnail& t, int x, int y, glm::vec3 color) {
    uint8_t* p = &t[static_cast<size_t>((y * N + x) * 4)];
    for (int i = 0; i < 3; ++i) {
        p[i] = static_cast<uint8_t>(std::clamp(color[i], 0.0f, 1.0f) * 255.0f);
    }
    p[3] = 255;
}

// The nearest pixel, repeating outside 0..1, as linear light.
glm::vec3 sample(const Picture& picture, glm::vec2 uv) {
    const auto at = [](float t, int size) {
        const float wrapped = std::isfinite(t) ? t - std::floor(t) : 0.0f;
        return std::min(static_cast<int>(wrapped * static_cast<float>(size)), size - 1);
    };
    const uint8_t* p = &picture.rgba[static_cast<size_t>((at(uv.y, picture.height) * picture.width + at(uv.x, picture.width)) * 4)];
    return glm::pow(glm::vec3(p[0], p[1], p[2]) / 255.0f, glm::vec3(2.2f));
}

}  // namespace

Thumbnail textureThumbnail(const std::vector<uint8_t>& rgba, int width, int height) {
    // Fit it inside the square, keeping its shape. Small pixel art is scaled
    // up by a whole number so it stays sharp.
    const int longest = std::max(width, height);
    const bool enlarge = longest <= N;
    const int zoom = enlarge ? N / longest : 1;
    const int w = enlarge ? width * zoom : std::max(1, width * N / longest);
    const int h = enlarge ? height * zoom : std::max(1, height * N / longest);
    const std::vector<uint8_t> scaled =
        enlarge ? std::vector<uint8_t>() : shrinkImage(rgba, width, height, w, h, /*color=*/true);
    Thumbnail out = blank();
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            const uint8_t* from = enlarge ? &rgba[static_cast<size_t>((y / zoom * width + x / zoom) * 4)]
                                          : &scaled[static_cast<size_t>((y * w + x) * 4)];
            std::copy(from, from + 4, &out[static_cast<size_t>(((y + (N - h) / 2) * N + x + (N - w) / 2) * 4)]);
        }
    }
    return out;
}

Thumbnail modelThumbnail(const ModelData& model, const std::vector<Picture>& embedded) {
    // Look at it from above and to the side, from far enough to see all of it.
    const glm::vec3 center = (model.min + model.max) * 0.5f;
    const float radius = std::max(glm::length(model.max - model.min) * 0.5f, 1e-6f);
    const glm::vec3 eye = center + glm::normalize(glm::vec3(0.6f, 0.45f, 1.0f)) * radius * 2.5f;
    const glm::mat4 view = glm::lookAt(eye, center, glm::vec3(0, 1, 0));
    const float scale = N * 0.5f / radius;
    const glm::vec3 light = glm::normalize(glm::vec3(0.4f, 0.9f, 0.6f));

    Thumbnail out = blank();
    std::vector<float> depth(static_cast<size_t>(N * N), -1e30f);
    const auto project = [&](const glm::vec3& p) {
        const glm::vec3 v(view * glm::vec4(p, 1.0f));
        return glm::vec3(N * 0.5f + v.x * scale, N * 0.5f - v.y * scale, v.z);
    };
    for (const Submesh& s : model.submeshes) {
        const Picture* picture =
            s.embedded >= 0 && static_cast<size_t>(s.embedded) < embedded.size() ? &embedded[static_cast<size_t>(s.embedded)] : nullptr;
        const glm::vec3 base = s.texture.empty() || picture != nullptr ? glm::vec3(s.color) : glm::vec3(s.color) * 0.8f;
        for (uint32_t i = s.firstIndex; i + 2 < s.firstIndex + s.indexCount; i += 3) {
            const Vertex* v[3];
            glm::vec3 p[3];
            for (uint32_t k = 0; k < 3; ++k) {
                v[k] = &model.mesh.vertices[model.mesh.indices[i + k]];
                p[k] = project(v[k]->position);
            }
            const auto edge = [](const glm::vec3& a, const glm::vec3& b, float x, float y) {
                return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
            };
            const float area = edge(p[0], p[1], p[2].x, p[2].y);
            if (!(area < 0.0f)) {
                continue;  // facing away (screen y is down, which flips the winding), or empty
            }
            const auto range = [&](int axis, int& from, int& to) {
                from = std::clamp(static_cast<int>(std::floor(std::min({p[0][axis], p[1][axis], p[2][axis]}))), 0, N - 1);
                to = std::clamp(static_cast<int>(std::ceil(std::max({p[0][axis], p[1][axis], p[2][axis]}))), 0, N - 1);
            };
            int x0, x1, y0, y1;
            range(0, x0, x1);
            range(1, y0, y1);
            for (int y = y0; y <= y1; ++y) {
                for (int x = x0; x <= x1; ++x) {
                    const float px = static_cast<float>(x) + 0.5f;
                    const float py = static_cast<float>(y) + 0.5f;
                    const float a = edge(p[1], p[2], px, py) / area;
                    const float b = edge(p[2], p[0], px, py) / area;
                    const float c = 1.0f - a - b;
                    if (a < 0.0f || b < 0.0f || c < 0.0f) {
                        continue;
                    }
                    const float z = p[0].z * a + p[1].z * b + p[2].z * c;
                    float& nearest = depth[static_cast<size_t>(y * N + x)];
                    if (z <= nearest) {
                        continue;
                    }
                    nearest = z;
                    const glm::vec3 n = v[0]->normal * a + v[1]->normal * b + v[2]->normal * c;
                    const float lit = 0.25f + 0.75f * std::max(0.0f, glm::dot(glm::normalize(n + 1e-9f), light));
                    glm::vec3 color = base * lit;
                    if (picture != nullptr) {
                        color *= sample(*picture, v[0]->uv * a + v[1]->uv * b + v[2]->uv * c);
                    }
                    // Colors are linear in glTF; the preview is sRGB.
                    put(out, x, y, glm::pow(glm::max(color, glm::vec3(0.0f)), glm::vec3(1.0f / 2.2f)));
                }
            }
        }
    }
    return out;
}

Thumbnail audioThumbnail(const AudioClip& clip) {
    Thumbnail out = blank();
    const size_t frames = clip.samples.size() / static_cast<size_t>(clip.channels);
    for (int x = 0; x < N; ++x) {
        // The loudest sample in this column's slice of the sound.
        const size_t from = frames * static_cast<size_t>(x) / N;
        const size_t to = std::max(from + 1, frames * static_cast<size_t>(x + 1) / N);
        int peak = 0;
        for (size_t f = from; f < std::min(to, frames); ++f) {
            for (int c = 0; c < clip.channels; ++c) {
                peak = std::max(peak, std::abs(int{clip.samples[f * static_cast<size_t>(clip.channels) + static_cast<size_t>(c)]}));
            }
        }
        const int half = std::max(1, peak * (N / 2 - 6) / 32768);
        for (int y = N / 2 - half; y < N / 2 + half; ++y) {
            put(out, x, y, {0.45f, 0.75f, 1.0f});
        }
    }
    return out;
}

bool saveThumbnail(const std::filesystem::path& path, const Thumbnail& thumbnail) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(thumbnail.data()), static_cast<std::streamsize>(thumbnail.size()));
    out.close();
    return static_cast<bool>(out);
}

bool loadThumbnail(const std::filesystem::path& path, Thumbnail& out) {
    return readFileBytes(path, out) && out.size() == static_cast<size_t>(N * N * 4);
}

}  // namespace ae
