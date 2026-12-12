// Our own DirectSound device, shared by footsteps and voice lines (shared code, no game addresses), and the WAV
// reader both use.
#pragma once
#include <windows.h>
#include <mmsystem.h>
#include <string>
#include <vector>

struct IDirectSound8;
struct IDirectSoundBuffer;

namespace audio {

struct Wav { WAVEFORMATEX fmt{}; std::vector<char> data; };

// 16-bit PCM WAV (mono or stereo); false if unreadable or another format
bool ReadWav(const std::string& path, Wav& w);
// the device, created on first use (nullptr if DirectSound is unavailable)
IDirectSound8* Device();
// a static buffer holding the whole WAV (volume + frequency control, keeps playing without focus); nullptr on failure
IDirectSoundBuffer* MakeBuffer(const Wav& w);
// volume 0..1 -> DirectSound hundredths of dB
long VolumeDb(float volume);

}  // namespace audio
