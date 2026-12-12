// Footstep sounds (shared code, no game addresses): one-shot WAVs played through our own DirectSound device, a few
// overlapping voices, random pick and slight pitch variation per step. Steps are triggered by the gait phase
// (gameplay decides when a foot lands), loudness by her speed.
#pragma once
#include <string>
#include <vector>

struct IDirectSound8;
struct IDirectSoundBuffer;

namespace audio {

class Footsteps {
public:
    // files: WAV paths (16-bit PCM, mono or stereo). Returns how many loaded.
    int Load(const std::vector<std::string>& files);
    void Step(float volume);  // volume 0..1
    bool Ready() const { return !sounds_.empty(); }
    ~Footsteps();

private:
    IDirectSound8* ds_ = nullptr;  // shared (audio/Device), not owned
    std::vector<IDirectSoundBuffer*> sounds_;          // master buffers (never played)
    std::vector<IDirectSoundBuffer*> voices_;          // duplicates being played, reused when stopped
    std::vector<unsigned> rates_;
    unsigned rng_ = 12345;
    int last_ = -1;
};

}  // namespace audio
