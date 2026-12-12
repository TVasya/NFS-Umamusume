// videotest: decodes one frame with audio::VideoClip (the studio's camera video overlay) and compares it with a
// reference frame decoded by ffmpeg (raw BGRA, same size). Catches row-pitch / padded-frame bugs: a 1316 px wide video
// came out sheared into diagonal lines (Vasya, session 39).
// Usage: videotest <video> <reference.bgra> <time s>    exit 0 = mean difference under 20 (of 255; MF and ffmpeg convert YUV slightly differently, ~9)
#include "../../audio/VideoClip.h"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <vector>

// videotest <video>   (only: it opens; size, fps, length - the fragmented-MP4 length check, session 30)
int main(int argc, char** argv) {
    if (argc < 2 || argc == 3) { printf("usage: videotest <video> [<reference.bgra> <time s>]\n"); return 2; }
    audio::VideoClip clip(argv[1]);
    for (int i = 0; i < 500 && !clip.Ready() && clip.Error().empty(); ++i) Sleep(10);
    if (!clip.Ready()) { printf("FAIL: not opened (%s)\n", clip.Error().c_str()); return 1; }
    const int w = clip.Width(), h = clip.Height();
    printf("opened %dx%d, %.2f fps, %.2f s\n", w, h, clip.Fps(), clip.Length());
    if (argc < 4) return 0;
    const float t = float(atof(argv[3]));
    clip.Want(t);
    std::vector<unsigned> px;
    float ft = -1;
    for (int i = 0; i < 1000; ++i) {
        if (clip.CopyFrame(px, ft) && ft >= t - 0.05f) break;
        Sleep(10);
    }
    if (px.empty()) { printf("FAIL: no frame decoded\n"); return 1; }
    FILE* f = nullptr;
    fopen_s(&f, argv[2], "rb");
    if (!f) { printf("FAIL: no reference %s\n", argv[2]); return 1; }
    std::vector<unsigned> ref(size_t(w) * h);
    const size_t got = fread(ref.data(), 4, ref.size(), f);
    fclose(f);
    if (got != ref.size()) { printf("FAIL: reference is not %dx%d BGRA (%zu pixels)\n", w, h, got); return 1; }
    double sum = 0;
    for (size_t i = 0; i < ref.size(); ++i)
        for (int c = 0; c < 3; ++c) sum += abs(int((px[i] >> (c * 8)) & 255) - int((ref[i] >> (c * 8)) & 255));
    const double mean = sum / (ref.size() * 3.0);
    printf("frame at %.3f s: mean difference %.2f\n", ft, mean);
    return mean < 20 ? 0 : 1;
}
