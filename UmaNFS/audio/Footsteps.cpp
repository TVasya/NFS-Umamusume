#include "Footsteps.h"
#include "Device.h"
#include <dsound.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace audio {

int Footsteps::Load(const std::vector<std::string>& files) {
    if (!(ds_ = Device())) return 0;
    for (const auto& p : files) {
        Wav w;
        if (!ReadWav(p, w)) { printf("[Uma] footsteps: cannot read %s (16-bit PCM WAV)\n", p.c_str()); continue; }
        IDirectSoundBuffer* b = MakeBuffer(w);
        if (!b) continue;
        sounds_.push_back(b);
        rates_.push_back(w.fmt.nSamplesPerSec);
    }
    printf("[Uma] footsteps: %zu of %zu sounds loaded\n", sounds_.size(), files.size());
    return int(sounds_.size());
}

void Footsteps::Step(float volume) {
    if (sounds_.empty() || volume <= 0.001f) return;
    rng_ = rng_ * 1103515245u + 12345u;
    int i = int((rng_ >> 16) % sounds_.size());
    if (sounds_.size() > 1 && i == last_) i = (i + 1) % int(sounds_.size());  // no immediate repeat
    last_ = i;
    IDirectSoundBuffer* v = nullptr;
    for (auto*& slot : voices_) {  // reuse a finished voice
        DWORD st = 0;
        if (slot && SUCCEEDED(slot->GetStatus(&st)) && !(st & DSBSTATUS_PLAYING)) { slot->Release(); slot = nullptr; }
    }
    if (FAILED(ds_->DuplicateSoundBuffer(sounds_[i], &v)) || !v) return;
    v->SetVolume(VolumeDb(volume));
    rng_ = rng_ * 1103515245u + 12345u;
    float pitch = 0.94f + 0.12f * float((rng_ >> 16) & 0xFFFF) / 65535.0f;
    v->SetFrequency(DWORD(rates_[i] * pitch));
    v->Play(0, 0, 0);
    bool stored = false;
    for (auto*& slot : voices_) if (!slot) { slot = v; stored = true; break; }
    if (!stored) voices_.push_back(v);
}

Footsteps::~Footsteps() {
    for (auto* v : voices_) if (v) v->Release();
    for (auto* s : sounds_) s->Release();
}

}  // namespace audio
