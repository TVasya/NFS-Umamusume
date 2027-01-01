#include "Recorder.h"
#include "../audio/MediaFoundation.h"
#include <windows.h>
#include <d3dx9.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")

namespace studio {
namespace {
const LONGLONG kSecond = 10000000;  // Media Foundation time: 100 ns
std::wstring Wide(const std::string& s) {
    const int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w(n > 0 ? n : 1, L'\0');
    if (n > 0) MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, &w[0], n);
    w.resize(wcslen(w.c_str()));
    return w;
}
}  // namespace

bool Recorder::Start(IDirect3DDevice9* dev, const std::string& dir, const std::string& name, float fps, bool png, bool mp4, const Audio* audio) {
    Finish();
    error_.clear();
    dir_ = dir; name_ = name; fps_ = std::max(1.0f, fps); png_ = png;
    IDirect3DSurface9* bb = nullptr;
    if (!dev || FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) { error_ = "no back buffer"; return false; }
    D3DSURFACE_DESC d; bb->GetDesc(&d); bb->Release();
    w_ = int(d.Width) & ~1; h_ = int(d.Height) & ~1;  // H.264 wants even sizes
    // the copy surfaces, made once (a plain render target: the back buffer may be multisampled)
    if (FAILED(dev->CreateRenderTarget(d.Width, d.Height, d.Format, D3DMULTISAMPLE_NONE, 0, FALSE, &rt_, nullptr)) ||
        FAILED(dev->CreateOffscreenPlainSurface(d.Width, d.Height, d.Format, D3DPOOL_SYSTEMMEM, &mem_, nullptr))) {
        error_ = "cannot make the copy surfaces"; Finish(); return false;
    }
    if (d.Format != D3DFMT_X8R8G8B8 && d.Format != D3DFMT_A8R8G8B8 && mp4) { error_ = "back buffer not 32-bit: MP4 off"; mp4 = false; }
    if (mp4) {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);  // the game thread may have COM already (any mode is fine)
        HRESULT hr = audio::StartMediaFoundation();
        mfStarted_ = SUCCEEDED(hr);
        IMFAttributes* at = nullptr;
        if (mfStarted_) MFCreateAttributes(&at, 1);
        if (at) at->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, TRUE);
        if (SUCCEEDED(hr)) hr = MFCreateSinkWriterFromURL(Wide(dir + "\\" + name + ".mp4").c_str(), nullptr, at, &writer_);
        if (at) at->Release();
        IMFMediaType *out = nullptr, *in = nullptr;
        const UINT32 rateN = UINT32(std::lround(fps_ * 1000)), rateD = 1000;
        if (SUCCEEDED(hr)) {  // H.264, ~ 0.25 bit per pixel per frame (1080p30: ~16 Mbit/s)
            MFCreateMediaType(&out);
            out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
            out->SetUINT32(MF_MT_AVG_BITRATE, UINT32(std::min(60.0e6, std::max(4.0e6, double(w_) * h_ * fps_ * 0.25))));
            out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            MFSetAttributeSize(out, MF_MT_FRAME_SIZE, w_, h_);
            MFSetAttributeRatio(out, MF_MT_FRAME_RATE, rateN, rateD);
            MFSetAttributeRatio(out, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            // colour (Vasya session 41: the MP4 looked washed out): untagged, Media Foundation converted with BT.601
            // while players read 1080p as BT.709 (red FF0000 came back E80001). BT.709 limited range, tagged in the
            // stream; checked off-game: colour patches decode back within 1-2 levels
            out->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT709);
            out->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235);
            out->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            out->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_709);
            hr = writer_->AddStream(out, &videoStream_);
        }
        if (SUCCEEDED(hr)) {  // our frames: BGRX top-down (a positive stride)
            MFCreateMediaType(&in);
            in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
            in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
            in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
            in->SetUINT32(MF_MT_DEFAULT_STRIDE, UINT32(w_ * 4));
            MFSetAttributeSize(in, MF_MT_FRAME_SIZE, w_, h_);
            MFSetAttributeRatio(in, MF_MT_FRAME_RATE, rateN, rateD);
            MFSetAttributeRatio(in, MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
            in->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_0_255);  // the back buffer: full-range sRGB
            in->SetUINT32(MF_MT_VIDEO_PRIMARIES, MFVideoPrimaries_BT709);
            in->SetUINT32(MF_MT_TRANSFER_FUNCTION, MFVideoTransFunc_sRGB);
            hr = writer_->SetInputMediaType(videoStream_, in, nullptr);
        }
        if (out) out->Release();
        if (in) in->Release();
        if (FAILED(hr)) { char b[96]; sprintf_s(b, "MP4 video encoder not available (%08lX)", hr); error_ = b; if (writer_) { writer_->Release(); writer_ = nullptr; } }
        // the audio track: AAC 192 kbit/s (the encoder takes 44.1 / 48 kHz, 1-2 channels)
        if (writer_ && audio && audio->read && (audio->rate == 44100 || audio->rate == 48000) && audio->channels >= 1 && audio->channels <= 2) {
            IMFMediaType *ao = nullptr, *ai = nullptr;
            MFCreateMediaType(&ao);
            ao->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
            ao->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_AAC);
            ao->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
            ao->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, audio->rate);
            ao->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, audio->channels);
            ao->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, 24000);
            HRESULT ha = writer_->AddStream(ao, &audioStream_);
            if (SUCCEEDED(ha)) {
                MFCreateMediaType(&ai);
                ai->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                ai->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
                ai->SetUINT32(MF_MT_AUDIO_BITS_PER_SAMPLE, 16);
                ai->SetUINT32(MF_MT_AUDIO_SAMPLES_PER_SECOND, audio->rate);
                ai->SetUINT32(MF_MT_AUDIO_NUM_CHANNELS, audio->channels);
                ai->SetUINT32(MF_MT_AUDIO_BLOCK_ALIGNMENT, audio->channels * 2);
                ai->SetUINT32(MF_MT_AUDIO_AVG_BYTES_PER_SECOND, audio->rate * audio->channels * 2);
                ha = writer_->SetInputMediaType(audioStream_, ai, nullptr);
            }
            if (ao) ao->Release();
            if (ai) ai->Release();
            haveAudio_ = SUCCEEDED(ha);
            if (haveAudio_) audio_ = *audio;
            else printf("[Uma] studio render: no AAC encoder (%08lX), MP4 without sound\n", ha);
        } else if (writer_ && audio && audio->read) printf("[Uma] studio render: audio at %d Hz / %d ch cannot be AAC, MP4 without sound\n", audio->rate, audio->channels);
        if (writer_ && FAILED(writer_->BeginWriting())) { error_ = "MP4 writer did not start"; writer_->Release(); writer_ = nullptr; }
    }
    on_ = png_ || writer_;
    if (!on_ && error_.empty()) error_ = "nothing to write";
    if (!on_) Finish();
    return on_;
}

void Recorder::WriteAudioUpTo(double seconds) {
    if (!haveAudio_ || !writer_) return;
    const long long until = (long long)(seconds * audio_.rate);
    const int ch = audio_.channels;
    std::vector<short> buf;
    while (audioDone_ < until) {
        const int n = int(std::min<long long>(until - audioDone_, audio_.rate / 10));  // 0.1 s pieces
        // timeline sample -> track sample: the track starts at offset; before / after it: silence
        const long long first = audioDone_ - (long long)(double(audio_.offset) * audio_.rate);
        std::vector<short> pcm(size_t(n) * ch, 0);
        const long long total = (long long)(double(audio_.length) * audio_.rate);
        const long long a = std::max<long long>(0, first), b = std::min<long long>(total, first + n);
        if (b > a) {
            audio_.read(a, int(b - a), buf);
            std::copy(buf.begin(), buf.begin() + std::min<size_t>(buf.size(), size_t(b - a) * ch), pcm.begin() + size_t(a - first) * ch);
        }
        IMFMediaBuffer* mb = nullptr;
        const DWORD bytes = DWORD(pcm.size() * 2);
        if (SUCCEEDED(MFCreateMemoryBuffer(bytes, &mb))) {
            BYTE* p = nullptr;
            mb->Lock(&p, nullptr, nullptr); memcpy(p, pcm.data(), bytes); mb->Unlock();
            mb->SetCurrentLength(bytes);
            IMFSample* s = nullptr;
            if (SUCCEEDED(MFCreateSample(&s))) {
                s->AddBuffer(mb);
                s->SetSampleTime(audioDone_ * kSecond / audio_.rate);
                s->SetSampleDuration(LONGLONG(n) * kSecond / audio_.rate);
                writer_->WriteSample(audioStream_, s);
                s->Release();
            }
            mb->Release();
        }
        audioDone_ += n;
    }
}

bool Recorder::AddFrame(IDirect3DDevice9* dev, int i) {
    if (!on_ || !dev) return false;
    IDirect3DSurface9* bb = nullptr;
    if (FAILED(dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb)) || !bb) return false;
    const bool ok = SUCCEEDED(dev->StretchRect(bb, nullptr, rt_, nullptr, D3DTEXF_NONE)) && SUCCEEDED(dev->GetRenderTargetData(rt_, mem_));
    bb->Release();
    if (!ok) return false;
    if (png_) {
        // UG2 keeps depth-of-field terms in the back buffer's alpha (~0 on the world): PNG frames came out fully
        // transparent (Vasya). Opaque before saving; the MP4 ignores alpha anyway
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(mem_->LockRect(&lr, nullptr, 0))) {
            D3DSURFACE_DESC d; mem_->GetDesc(&d);
            if (d.Format == D3DFMT_A8R8G8B8)
                for (UINT y = 0; y < d.Height; ++y) {
                    BYTE* row = static_cast<BYTE*>(lr.pBits) + size_t(y) * lr.Pitch;
                    for (UINT x = 0; x < d.Width; ++x) row[x * 4 + 3] = 255;
                }
            mem_->UnlockRect();
        }
        char n[32]; sprintf_s(n, "_%04d.png", i);
        D3DXSaveSurfaceToFileA((dir_ + "\\" + name_ + n).c_str(), D3DXIFF_PNG, mem_, nullptr, nullptr);
    }
    if (writer_) {
        D3DLOCKED_RECT lr;
        if (SUCCEEDED(mem_->LockRect(&lr, nullptr, D3DLOCK_READONLY))) {
            const DWORD bytes = DWORD(w_ * h_ * 4);
            IMFMediaBuffer* mb = nullptr;
            if (SUCCEEDED(MFCreateMemoryBuffer(bytes, &mb))) {
                BYTE* p = nullptr;
                mb->Lock(&p, nullptr, nullptr);
                for (int y = 0; y < h_; ++y) memcpy(p + size_t(y) * w_ * 4, static_cast<const BYTE*>(lr.pBits) + size_t(y) * lr.Pitch, size_t(w_) * 4);
                mb->Unlock();
                mb->SetCurrentLength(bytes);
                IMFSample* s = nullptr;
                if (SUCCEEDED(MFCreateSample(&s))) {
                    s->AddBuffer(mb);
                    s->SetSampleTime(LONGLONG(double(i) * kSecond / fps_));
                    s->SetSampleDuration(LONGLONG(double(kSecond) / fps_));
                    writer_->WriteSample(videoStream_, s);
                    s->Release();
                }
                mb->Release();
            }
            mem_->UnlockRect();
        }
        WriteAudioUpTo(double(i + 1) / fps_);
    }
    return true;
}

void Recorder::Finish() {
    if (writer_) { writer_->Finalize(); writer_->Release(); writer_ = nullptr; }
    if (mfStarted_) { MFShutdown(); mfStarted_ = false; }
    if (rt_) { rt_->Release(); rt_ = nullptr; }
    if (mem_) { mem_->Release(); mem_ = nullptr; }
    on_ = false; haveAudio_ = false; audioDone_ = 0;
}

}  // namespace studio
