// videotest: decodes one frame with audio::VideoClip (the studio's camera video overlay) and compares it with a
// reference frame decoded by ffmpeg (raw BGRA, same size). Catches row-pitch / padded-frame bugs: a 1316 px wide video
// came out sheared into diagonal lines (Vasya, session 39).
// Usage: videotest <video> <reference.bgra> <time s>    exit 0 = mean difference under 20 (of 255; MF and ffmpeg convert YUV slightly differently, ~9)
#include "../../audio/VideoClip.h"
#include <windows.h>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

// videotest <video>   (only: it opens; size, fps, length - the fragmented-MP4 length check, session 30)
// videotest <video> scrub: the playhead dragged back and forth, 60 times a second as the studio asks; the picture must
// follow while dragging, and stand on the wanted frame once it stops
static int Scrub(audio::VideoClip& clip) {
    std::vector<unsigned> px; float ft = -1;
    const float fr = 1.0f / clip.Fps(), len = clip.Length();
    int fails = 0;
    auto settle = [&](float t, const char* what) {
        clip.Want(t);
        int ms = 0;
        for (; ms < 5000; ms += 5) {  // the frame at t; a first frame that starts late; past the last frame the last one
            Sleep(5);
            if (!clip.CopyFrame(px, ft)) continue;
            if ((ft <= t + 1e-3f && t < ft + fr * 1.1f) || (t < ft && ft < fr * 2) || (t > len - fr * 2 && ft > len - fr * 3)) break;
        }
        if (ms >= 5000) { printf("FAIL %s: wanted %.3f, stuck on %.3f\n", what, t, ft); ++fails; }
        return ms;
    };
    auto drag = [&](float a, float b, float speed, const char* what) {  // speed: video seconds per second
        int shown = 0, asked = 0; float last = -1, lag = 0;
        const float step = speed / 60 * (b > a ? 1 : -1);
        for (float t = a; b > a ? t < b : t > b; t += step) {
            clip.Want(t); Sleep(16); ++asked;
            if (clip.CopyFrame(px, ft)) { if (ft != last) { ++shown; last = ft; } lag = std::max(lag, std::fabs(ft - t)); }
        }
        const int ms = settle(b, what);
        printf("%-22s %3d pictures in %3d steps, furthest behind %.2f s, settled in %d ms\n", what, shown, asked, lag, ms);
        if (shown < asked / 12) { printf("FAIL %s: hardly moved\n", what); ++fails; }
    };
    settle(0, "open");
    drag(0, len * 0.5f, 1, "play");
    drag(len * 0.5f, len * 0.1f, 1, "back");
    drag(len * 0.9f, len * 0.2f, 3, "back, fast");
    drag(len * 0.2f, len * 0.9f, 3, "forward, fast");
    int worst = 0;
    unsigned r = 12345;
    for (int i = 0; i < 30; ++i) {  // jumps, some to a neighbour while the last one is still being read
        r = r * 1103515245u + 12345u;
        const float t = (r >> 8 & 0xffff) / 65535.0f * (len - fr);
        clip.Want(t); Sleep(i % 3 * 10);
        worst = std::max(worst, settle(std::max(0.0f, t - fr * (i % 4)), "jump"));
    }
    settle(len, "end"); settle(0, "start");
    printf("jumps: slowest %d ms\n%s\n", worst, fails ? "videotest scrub: FAILED" : "videotest scrub: passed");
    return fails ? 1 : 0;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool scrub = argc == 3 && !strcmp(argv[2], "scrub");
    if (argc < 2 || (argc == 3 && !scrub)) { printf("usage: videotest <video> [<reference.bgra> <time s>]\n"); return 2; }
    audio::VideoClip clip(argv[1]);
    for (int i = 0; i < 500 && !clip.Ready() && clip.Error().empty(); ++i) Sleep(10);
    if (!clip.Ready()) { printf("FAIL: not opened (%s)\n", clip.Error().c_str()); return 1; }
    const int w = clip.Width(), h = clip.Height();
    printf("opened %dx%d, %.2f fps, %.2f s\n", w, h, clip.Fps(), clip.Length());
    if (scrub) return Scrub(clip);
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
