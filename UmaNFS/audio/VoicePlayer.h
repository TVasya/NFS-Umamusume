// One voice line at a time (shared code): a WAV loaded when played, through the shared DirectSound device. The
// playing position drives the lip sync.
#pragma once
#include <string>

struct IDirectSoundBuffer;

namespace audio {

class VoicePlayer {
public:
    bool Play(const std::string& wav, float volume);  // stops the line before; false if the file is unusable
    void Stop();
    bool Playing() const;
    float Time() const;    // seconds into the line (0 when not playing)
    float Length() const { return length_; }
    ~VoicePlayer() { Stop(); }

private:
    IDirectSoundBuffer* buf_ = nullptr;
    float bytesPerSec_ = 1, length_ = 0;
};

}  // namespace audio
