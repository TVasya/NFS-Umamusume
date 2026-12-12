// Uma Studio audio track (animator, Vasya: "I always add premade audio and animate everything following it").
// One file per scene from <game>\UmaStudio\audio: WAV / MP3 / OGG / FLAC / M4A / WMA, decoded by Windows Media
// Foundation (built into Windows; OGG needs the Web Media Extensions Windows 11 ships with) to 16-bit PCM on a worker
// thread, played through our DirectSound device (audio/Device.h) in step with the timeline: playing follows the
// playhead (re-synced when it drifts or jumps), scrubbing plays one frame's worth (Blender's audio scrubbing).
// Shared code: no game addresses.
#pragma once
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct IDirectSoundBuffer;

namespace audio {

class Track {
public:
    ~Track();
    // start decoding a file (full path); "" unloads. The old one stops at once
    void Load(const std::string& path);
    const std::string& Path() const { return path_; }
    bool Loading() const { return loading_; }
    bool Ready() const { return buffer_ != nullptr; }
    const std::string& Error() const { return error_; }
    float Length() const { return length_; }  // seconds
    // the waveform: the loudest sample (0..1) of each 1 / kPeakRate s, mono
    static constexpr int kPeakRate = 200;
    const std::vector<float>& Peaks() const { return peaks_; }
    // every frame, on the game thread: the playhead (s, timeline time; the track starts at offset), playing, whether
    // the playhead was moved by hand this frame (scrub: one frame's worth plays), the frame length, volume 0..1
    void Sync(float time, float offset, bool playing, bool scrubbed, float frameLen, float volume);
    void Stop();
    std::string Debug() const;
    // the decoded sound (render output): rate, channels, and count sample frames from first as 16-bit PCM
    int Rate() const { return rate_; }
    int Channels() const { return channels_; }
    void ReadPcm(long long first, int count, std::vector<short>& out);  // the DirectSound buffer's state (status, play cursor) for the log

private:
    std::string path_, error_;
    std::atomic<bool> loading_{false};
    std::thread worker_;
    std::mutex m_;
    // decoded, waiting for the game thread to make the buffer
    bool pending_ = false;
    std::vector<char> pcm_;
    int rate_ = 44100, channels_ = 2;
    IDirectSoundBuffer* buffer_ = nullptr;
    std::vector<float> peaks_;
    float length_ = 0;
    bool playing_ = false;
    double scrubStop_ = 0;  // when a scrub snippet ends (QPC seconds)
    long lastVolume_ = 1;
    void Decode(std::string path, unsigned gen);
    std::atomic<unsigned> gen_{0};
    void Release();
};

// the audio files in a folder (names only: wav, mp3, ogg, flac, m4a, wma)
std::vector<std::string> ListAudio(const std::string& dir);

}  // namespace audio
