// ae_imgdiff: compares a rendered image against a reference ("golden") image.
//
//   ae_imgdiff <actual.png> <expected.png> [--diff out.png]
//              [--threshold 16] [--max-bad 0.005]
//
// A pixel counts as different when any channel differs by more than
// `threshold` (0..255). The images match when at most `max-bad` (a fraction)
// of the pixels differ. Exact equality is too strict for rendering: GPUs and
// driver versions differ slightly in rounding and texture filtering, so small
// per-pixel differences are expected and real bugs show up as large regions.
//
// --diff writes an image that shows the actual render darkened, with the
// differing pixels in bright red, so you can see what changed.
//
// Exit codes: 0 match, 1 mismatch, 2 usage or file error.

#include <stb_image.h>
#include <stb_image_write.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <actual.png> <expected.png> [--diff out.png] [--threshold N] [--max-bad F]\n",
                     argv[0]);
        return 2;
    }
    std::string diffPath;
    int threshold = 16;
    double maxBad = 0.005;
    for (int i = 3; i + 1 < argc; i += 2) {
        const std::string flag = argv[i];
        if (flag == "--diff") diffPath = argv[i + 1];
        else if (flag == "--threshold") threshold = std::atoi(argv[i + 1]);
        else if (flag == "--max-bad") maxBad = std::atof(argv[i + 1]);
        else {
            std::fprintf(stderr, "unknown option %s\n", flag.c_str());
            return 2;
        }
    }

    int aw = 0, ah = 0, bw = 0, bh = 0, channels = 0;
    unsigned char* a = stbi_load(argv[1], &aw, &ah, &channels, 4);
    unsigned char* b = stbi_load(argv[2], &bw, &bh, &channels, 4);
    if (a == nullptr || b == nullptr) {
        std::fprintf(stderr, "cannot read %s\n", a == nullptr ? argv[1] : argv[2]);
        return 2;
    }
    if (aw != bw || ah != bh) {
        std::fprintf(stderr, "size differs: %dx%d vs %dx%d\n", aw, ah, bw, bh);
        return 1;
    }

    const size_t pixels = static_cast<size_t>(aw) * static_cast<size_t>(ah);
    size_t bad = 0;
    int worst = 0;
    std::vector<unsigned char> diff(pixels * 4);
    for (size_t p = 0; p < pixels; ++p) {
        int d = 0;
        for (int c = 0; c < 3; ++c) {
            d = std::max(d, std::abs(int(a[p * 4 + c]) - int(b[p * 4 + c])));
        }
        worst = std::max(worst, d);
        const bool isBad = d > threshold;
        bad += isBad ? 1 : 0;
        for (int c = 0; c < 3; ++c) {
            diff[p * 4 + c] = isBad ? (c == 0 ? 255 : 0) : static_cast<unsigned char>(a[p * 4 + c] / 4);
        }
        diff[p * 4 + 3] = 255;
    }

    const double fraction = static_cast<double>(bad) / static_cast<double>(pixels);
    const bool match = fraction <= maxBad;
    std::printf("%s: %zu of %zu pixels differ by more than %d (%.3f%%, allowed %.3f%%); largest difference %d\n",
                match ? "MATCH" : "MISMATCH", bad, pixels, threshold, fraction * 100.0, maxBad * 100.0, worst);
    if (!diffPath.empty()) {
        stbi_write_png(diffPath.c_str(), aw, ah, 4, diff.data(), aw * 4);
    }
    stbi_image_free(a);
    stbi_image_free(b);
    return match ? 0 : 1;
}
