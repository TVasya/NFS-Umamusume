#include "Track.h"
#include "Device.h"
#include "MediaFoundation.h"
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <dsound.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace audio {
namespace {
double Now() {
    LARGE_INTEGER q, f; QueryPerformanceCounter(&q); QueryPerformanceFrequency(&f);
    return double(q.QuadPart) / double(f.QuadPart);
}
template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }
}  // namespace

Track::~Track() { Release(); }

void Track::Release() {
    if (buffer_) { buffer_->Stop(); buffer_->Release(); buffer_ = nullptr; }
    playing_ = false;
    peaks_.clear();
    length_ = 0;
}

void Track::Load(const std::string& path) {
    // (pending_: decoded, not yet taken by Sync - without it the next frame's Load started the decode again)
    if (path == path_ && (Ready() || loading_ || pending_)) return;
    Release();
    error_.clear();
    path_ = path;
    const unsigned gen = ++gen_;
    { std::lock_guard<std::mutex> l(m_); pending_ = false; pcm_.clear(); }
    if (path.empty()) { loading_ = false; return; }
    loading_ = true;
    // the worker outlives nothing it uses: it checks the generation before handing its result over
    std::thread(&Track::Decode, this, path, gen).detach();
}

// Media Foundation: the file's first audio stream as 16-bit PCM (at most stereo), whole, into memory
void Track::Decode(std::string path, unsigned gen) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string err;
    std::vector<char> pcm;
    UINT32 rate = 0, ch = 0;
    if (FAILED(StartMediaFoundation())) err = "Media Foundation unavailable";
    else {
        IMFSourceReader* reader = nullptr;
        IMFMediaType* want = nullptr;
        IMFMediaType* got = nullptr;
        std::wstring w(path.begin(), path.end());
        {   // the path may have non-ASCII letters: through the ANSI code page
            const int n = MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, nullptr, 0);
            if (n > 0) { w.resize(n); MultiByteToWideChar(CP_ACP, 0, path.c_str(), -1, &w[0], n); w.resize(n - 1); }
        }
        HRESULT hr = MFCreateSourceReaderFromURL(w.c_str(), nullptr, &reader);
        if (FAILED(hr)) err = "cannot open (format not supported?)";
        if (!err.empty()) {}
        else {
            reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
            reader->SetStreamSelection(MF_SOURCE_READER_FIRST_AUDIO_STREAM, TRUE);
            MFCreateMediaType(&want);
            want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            want->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
            want->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, nullptr, want);
            if (SUCCEEDED(hr)) hr = reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_AUDIO_STREAM, &got);
            if (FAILED(hr) || !got) err = "no audio stream it can decode";
            else {
                got->GetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, &rate);
                got->GetUINT32(MF_MT_AUDIO_NUM_CHANNELS, &ch);
                if (!rate || !ch) err = "unknown sample rate";
            }
            while (err.empty()) {
                DWORD flags = 0;
                IMFSample* sample = nullptr;
                hr = reader->ReadSample(MF_SOURCE_READER_FIRST_AUDIO_STREAM, 0, nullptr, &flags, nullptr, &sample);
                if (FAILED(hr)) { err = "decode error"; break; }
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { SafeRelease(sample); break; }
                if (!sample) continue;
                IMFMediaBuffer* buf = nullptr;
                if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf))) {
                    BYTE* p = nullptr; DWORD n = 0;
                    if (SUCCEEDED(buf->Lock(&p, nullptr, &n))) { pcm.insert(pcm.end(), reinterpret_cast<char*>(p), reinterpret_cast<char*>(p) + n); buf->Unlock(); }
                    buf->Release();
                }
                sample->Release();
                if (gen != gen_) break;  // another file picked meanwhile
            }
        }
        SafeRelease(got); SafeRelease(want); SafeRelease(reader);
        MFShutdown();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    if (err.empty() && pcm.empty()) err = "no audio in it";
    // more than 2 channels: keep the first two (DirectSound's plain PCM buffer)
    if (err.empty() && ch > 2) {
        std::vector<char> st;
        const size_t frames = pcm.size() / (2 * ch);
        st.resize(frames * 4);
        for (size_t f = 0; f < frames; ++f) memcpy(&st[f * 4], &pcm[f * 2 * ch], 4);
        pcm.swap(st); ch = 2;
    }
    std::lock_guard<std::mutex> l(m_);
    if (gen != gen_) return;
    if (!err.empty()) { error_ = err; printf("[Uma] studio audio %s: %s\n", path.c_str(), err.c_str()); }
    else { pcm_.swap(pcm); rate_ = int(rate); channels_ = int(ch); pending_ = true; }
    loading_ = false;
}

void Track::Stop() {
    if (buffer_ && playing_) buffer_->Stop();
    playing_ = false;
}

void Track::Sync(float time, float offset, bool playing, bool scrubbed, float frameLen, float volume) {
    {   // a decoded file: its DirectSound buffer and waveform (game thread)
        std::lock_guard<std::mutex> l(m_);
        if (pending_) {
            pending_ = false;
            Wav w;
            w.fmt.wFormatTag = WAVE_FORMAT_PCM; w.fmt.nChannels = WORD(channels_); w.fmt.nSamplesPerSec = DWORD(rate_);
            w.fmt.wBitsPerSample = 16; w.fmt.nBlockAlign = WORD(channels_ * 2); w.fmt.nAvgBytesPerSec = DWORD(rate_ * channels_ * 2);
            w.data.swap(pcm_);
            const size_t frames = w.data.size() / w.fmt.nBlockAlign;
            length_ = float(double(frames) / rate_);
            const size_t per = std::max<size_t>(1, size_t(rate_ / kPeakRate));
            peaks_.assign(frames / per + 1, 0.0f);
            const int16_t* s = reinterpret_cast<const int16_t*>(w.data.data());
            for (size_t f = 0; f < frames; ++f) {
                int a = 0;
                for (int c = 0; c < channels_; ++c) a = std::max(a, std::abs(int(s[f * channels_ + c])));
                float& pk = peaks_[f / per];
                pk = std::max(pk, a / 32768.0f);
            }
            buffer_ = MakeBuffer(w);
            float loudest = 0;
            for (float pk : peaks_) loudest = std::max(loudest, pk);
            if (!buffer_) error_ = "no sound device";
            else if (loudest == 0) error_ = "the file is silent (every sample is 0)";  // Vasya's first test track
            else printf("[Uma] studio audio %s: %.1f s, %d Hz, %d ch\n", path_.c_str(), length_, rate_, channels_);
            lastVolume_ = 1;
        }
    }
    if (!buffer_) return;
    const long vol = VolumeDb(volume);
    if (vol != lastVolume_) { buffer_->SetVolume(vol); lastVolume_ = vol; }
    const DWORD bps = DWORD(rate_ * channels_ * 2), align = DWORD(channels_ * 2);
    const float local = time - offset;
    auto seek = [&](float s) {
        DWORD pos = DWORD(double(s) * bps);
        pos -= pos % align;
        buffer_->SetCurrentPosition(pos);
    };
    if (playing) {
        if (local < 0 || local >= length_) { Stop(); return; }
        DWORD play = 0;
        buffer_->GetCurrentPosition(&play, nullptr);
        const float cur = float(double(play) / bps);
        DWORD status = 0;
        buffer_->GetStatus(&status);
        // follow the playhead: start, or jump when it is off by more than ~2 frames at 30 fps (a loop, a seek)
        if (!playing_ || !(status & DSBSTATUS_PLAYING) || std::fabs(cur - local) > 0.08f) {
            seek(local);
            buffer_->Play(0, 0, 0);
            playing_ = true;
        }
        scrubStop_ = 0;
    } else if (scrubbed && local >= 0 && local < length_) {
        seek(local);
        buffer_->Play(0, 0, 0);
        playing_ = true;
        scrubStop_ = Now() + std::max(frameLen, 0.06f);
    } else if (playing_ && (scrubStop_ == 0 || Now() >= scrubStop_)) {
        Stop();
    }
}

void Track::ReadPcm(long long first, int count, std::vector<short>& out) {
    out.assign(size_t(std::max(0, count)) * channels_, 0);
    if (!buffer_ || count <= 0 || first < 0) return;
    const DWORD align = DWORD(channels_ * 2);
    void *p1 = nullptr, *p2 = nullptr; DWORD n1 = 0, n2 = 0;
    if (SUCCEEDED(buffer_->Lock(DWORD(first * align), DWORD(count) * align, &p1, &n1, &p2, &n2, 0))) {
        memcpy(out.data(), p1, std::min<size_t>(n1, out.size() * 2));
        buffer_->Unlock(p1, n1, p2, n2);
    }
}

std::string Track::Debug() const {
    if (!buffer_) return "no buffer";
    DWORD st = 0, play = 0, wr = 0; LONG vol = 0;
    const HRESULT h1 = buffer_->GetStatus(&st), h2 = buffer_->GetCurrentPosition(&play, &wr), h3 = buffer_->GetVolume(&vol);
    char b[160];
    sprintf_s(b, "status %08lX (hr %08lX) play %lu (hr %08lX) vol %ld (hr %08lX)", st, h1, play, h2, vol, h3);
    return b;
}

std::vector<std::string> ListAudio(const std::string& dir) {
    std::vector<std::string> out;
    for (const char* ext : {"wav", "mp3", "ogg", "flac", "m4a", "wma"}) {
        WIN32_FIND_DATAA f;
        HANDLE h = FindFirstFileA((dir + "\\*." + ext).c_str(), &f);
        if (h == INVALID_HANDLE_VALUE) continue;
        do if (!(f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) out.push_back(f.cFileName); while (FindNextFileA(h, &f));
        FindClose(h);
    }
    std::sort(out.begin(), out.end());
    return out;
}

}  // namespace audio
