#pragma once
// Uma Studio render output (animator, Vasya: PNG / MP4): the back buffer of each rendered timeline frame, taken
// before the panel is drawn, as a PNG sequence and / or an MP4 (H.264 video + AAC audio from the timeline's audio
// track), encoded by Windows Media Foundation (built into Windows). Shared code: D3D9 + Media Foundation, no game.
#include <d3d9.h>
#include <functional>
#include <string>
#include <vector>

struct IMFSinkWriter;

namespace studio {

class Recorder {
public:
    struct Audio {  // 16-bit PCM source for the MP4's sound (rate 44100 / 48000, 1-2 ch); read(firstSample, count, out)
        int rate = 0, channels = 0;
        float offset = 0;  // the track starts here on the timeline (s)
        float length = 0;
        std::function<void(long long first, int count, std::vector<short>& out)> read;
    };
    ~Recorder() { Finish(); }
    // dir must exist. png: dir\<name>_0000.png ...; mp4: dir\<name>.mp4. False (Error()) if nothing can be written
    bool Start(IDirect3DDevice9* dev, const std::string& dir, const std::string& name, float fps, bool png, bool mp4, const Audio* audio);
    // the back buffer now = frame i (0-based, in order)
    bool AddFrame(IDirect3DDevice9* dev, int i);
    void Finish();
    bool On() const { return on_; }
    const std::string& Error() const { return error_; }
    int Width() const { return w_; }
    int Height() const { return h_; }

private:
    bool on_ = false, png_ = false;
    std::string dir_, name_, error_;
    float fps_ = 30;
    int w_ = 0, h_ = 0;
    IMFSinkWriter* writer_ = nullptr;
    unsigned long videoStream_ = 0, audioStream_ = 0;
    bool haveAudio_ = false, mfStarted_ = false;
    Audio audio_;
    long long audioDone_ = 0;  // samples written
    IDirect3DSurface9 *rt_ = nullptr, *mem_ = nullptr;
    void WriteAudioUpTo(double seconds);
};

}  // namespace studio
