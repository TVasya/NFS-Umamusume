#include "VoicePlayer.h"
#include "Device.h"
#include <dsound.h>
#include <cstdio>

namespace audio {

bool VoicePlayer::Play(const std::string& wav, float volume) {
    Stop();
    Wav w;
    if (!ReadWav(wav, w)) { printf("[Uma] voice: cannot read %s (16-bit PCM WAV)\n", wav.c_str()); return false; }
    if (!(buf_ = MakeBuffer(w))) return false;
    bytesPerSec_ = float(w.fmt.nAvgBytesPerSec ? w.fmt.nAvgBytesPerSec : 1);
    length_ = float(w.data.size()) / bytesPerSec_;
    buf_->SetVolume(VolumeDb(volume));
    buf_->Play(0, 0, 0);
    return true;
}

void VoicePlayer::Stop() {
    if (!buf_) return;
    buf_->Stop();
    buf_->Release();
    buf_ = nullptr;
    length_ = 0;
}

bool VoicePlayer::Playing() const {
    DWORD st = 0;
    return buf_ && SUCCEEDED(buf_->GetStatus(&st)) && (st & DSBSTATUS_PLAYING);
}

float VoicePlayer::Time() const {
    DWORD play = 0, write = 0;
    if (!Playing() || FAILED(buf_->GetCurrentPosition(&play, &write))) return 0;
    return float(play) / bytesPerSec_;
}

}  // namespace audio
