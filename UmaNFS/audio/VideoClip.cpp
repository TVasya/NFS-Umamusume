#include "VideoClip.h"
#include <windows.h>
#include <d3d9.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "propsys.lib")

namespace audio {
namespace {
template <class T> void SafeRelease(T*& p) { if (p) { p->Release(); p = nullptr; } }
std::wstring Wide(const std::string& s) {  // the path may have non-ASCII letters: through the ANSI code page
    std::wstring w;
    const int n = MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, nullptr, 0);
    if (n > 0) { w.resize(n); MultiByteToWideChar(CP_ACP, 0, s.c_str(), -1, &w[0], n); w.resize(n - 1); }
    return w;
}
}  // namespace

VideoClip::VideoClip(const std::string& path) : path_(path) { worker_ = std::thread(&VideoClip::Run, this); }

VideoClip::~VideoClip() {
    quit_ = true;
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    SafeRelease(tex_);
}

void VideoClip::Want(float t) {
    std::lock_guard<std::mutex> l(m_);
    if (t == want_ && !wantNew_) return;
    want_ = t; wantNew_ = true;
    cv_.notify_all();
}

IDirect3DTexture9* VideoClip::Texture(IDirect3DDevice9* dev) {
    std::lock_guard<std::mutex> l(m_);
    if (!frameNew_ || frame_.empty() || !dev) return tex_;
    frameNew_ = false;
    if (!tex_ && FAILED(dev->CreateTexture(UINT(w_), UINT(h_), 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &tex_, nullptr))) { tex_ = nullptr; return nullptr; }
    D3DLOCKED_RECT r;
    if (SUCCEEDED(tex_->LockRect(0, &r, nullptr, 0))) {
        for (int y = 0; y < h_; ++y) memcpy(static_cast<char*>(r.pBits) + size_t(r.Pitch) * y, &frame_[size_t(y) * w_], size_t(w_) * 4);
        tex_->UnlockRect(0);
    }
    shownT_ = frameT_;
    return tex_;
}

// the worker: opens the file (RGB32 through MF's video processing), then follows want_
void VideoClip::Run() {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IMFSourceReader* reader = nullptr;
    IMFAttributes* attr = nullptr;
    IMFMediaType* want = nullptr;
    IMFMediaType* got = nullptr;
    // The decoded frame's layout. A width the decoder does not like (1316: not a multiple of 16) comes as a padded
    // frame (1328 x 1088) with the picture in its aperture, and the H.264 decoder may announce that only with its
    // first frame (MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED): read again then, or rows are copied with the wrong
    // pitch and the picture shears into diagonal lines (Vasya's video, session 39).
    LONG stride = 0;               // bytes per row of the decoded frame (from the type; Lock2D's pitch wins)
    UINT32 bufW = 0, bufH = 0;     // the decoded frame (padded)
    int apX = 0, apY = 0;          // where the picture starts in it
    auto ReadLayout = [&](IMFMediaType* t, UINT32& w, UINT32& h) {
        MFGetAttributeSize(t, MF_MT_FRAME_SIZE, &bufW, &bufH);
        w = bufW; h = bufH; apX = apY = 0;
        MFVideoArea area = {};
        UINT32 n = 0;
        if (SUCCEEDED(t->GetBlob(MF_MT_MINIMUM_DISPLAY_APERTURE, reinterpret_cast<UINT8*>(&area), sizeof area, &n)) && n == sizeof area &&
            area.Area.cx > 0 && area.Area.cy > 0) {
            apX = area.OffsetX.value; apY = area.OffsetY.value;
            w = UINT32(area.Area.cx); h = UINT32(area.Area.cy);
        }
        UINT32 st = 0;
        stride = SUCCEEDED(t->GetUINT32(MF_MT_DEFAULT_STRIDE, &st)) ? LONG(st) : 0;
        if (!stride) stride = LONG(bufW * 4);
    };
    std::string err;
    const bool mf = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    if (!mf) err = "Media Foundation unavailable";
    else {
        MFCreateAttributes(&attr, 2);
        attr->SetUINT32(MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING, TRUE);  // YUV -> RGB32
        if (FAILED(MFCreateSourceReaderFromURL(Wide(path_).c_str(), attr, &reader))) err = "cannot open (format not supported?)";
    }
    if (err.empty()) {
        reader->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
        reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
        MFCreateMediaType(&want);
        want->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
        want->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
        HRESULT hr = reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, want);
        if (SUCCEEDED(hr)) hr = reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &got);
        if (FAILED(hr) || !got) err = "no video stream it can decode";
        else {
            UINT32 w = 0, h = 0, num = 0, den = 0;
            MFGetAttributeSize(got, MF_MT_FRAME_SIZE, &w, &h);
            if (SUCCEEDED(MFGetAttributeRatio(got, MF_MT_FRAME_RATE, &num, &den)) && num && den) fps_ = float(double(num) / den);
            // the picture may sit in a padded frame (1316x1080 decodes as 1328x1088): the visible area is the aperture
            ReadLayout(got, w, h);
            PROPVARIANT pv; PropVariantInit(&pv);
            if (SUCCEEDED(reader->GetPresentationAttribute(MF_SOURCE_READER_MEDIASOURCE, MF_PD_DURATION, &pv)) && pv.vt == VT_UI8)
                length_ = float(double(pv.uhVal.QuadPart) / 1e7);
            PropVariantClear(&pv);
            if (length_ <= 0) {  // no duration in the header (fragmented MP4 from YouTube downloaders, Vasya's
                // POOTIS ENGAGE.mp4): walk the compressed samples (no decoding) to the last one's end
                IMFSourceReader* scan = nullptr;
                if (SUCCEEDED(MFCreateSourceReaderFromURL(Wide(path_).c_str(), nullptr, &scan))) {
                    scan->SetStreamSelection(MF_SOURCE_READER_ALL_STREAMS, FALSE);
                    scan->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE);
                    LONGLONG last = 0;
                    while (!quit_) {
                        DWORD fl = 0; LONGLONG ts = 0; IMFSample* s = nullptr;
                        if (FAILED(scan->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &fl, &ts, &s))) break;
                        if (fl & MF_SOURCE_READERF_ENDOFSTREAM) { SafeRelease(s); break; }
                        if (!s) continue;
                        LONGLONG d = 0; s->GetSampleDuration(&d);
                        last = std::max(last, ts + d);
                        s->Release();
                    }
                    scan->Release();
                    length_ = float(double(last) / 1e7);
                }
            }
            w_ = int(w); h_ = int(h);
            if (!w || !h) err = "unknown frame size";
        }
    }
    if (!err.empty()) { error_ = err; printf("[Uma] studio video %s: %s\n", path_.c_str(), err.c_str()); }
    else {
        printf("[Uma] studio video %s: %dx%d, %.2f fps, %.1f s\n", path_.c_str(), w_, h_, fps_, length_);
        ready_ = true;
        float curT = -1, curEnd = -1;  // the frame decoded last: its time and where it ends
        bool eos = false;
        std::vector<unsigned> pix;
        while (!quit_) {
            float t;
            {
                std::unique_lock<std::mutex> l(m_);
                cv_.wait(l, [&] { return quit_ || wantNew_; });
                if (quit_) break;
                t = want_; wantNew_ = false;
            }
            t = std::max(0.0f, std::min(t, std::max(0.0f, length_ - 0.5f / fps_)));
            if (curT >= 0 && t >= curT && (t < curEnd || eos)) continue;  // already shown
            if (curT < 0 || t < curT || t > curEnd + 1.0f) {  // back, or far ahead: seek (to the key frame before)
                PROPVARIANT pv; PropVariantInit(&pv);
                pv.vt = VT_I8; pv.hVal.QuadPart = LONGLONG(double(t) * 1e7);
                reader->SetCurrentPosition(GUID_NULL, pv);
                PropVariantClear(&pv);
                eos = false;
            }
            for (int n = 0; n < 2000 && !quit_; ++n) {  // read forward to the frame covering t
                DWORD flags = 0; LONGLONG ts = 0;
                IMFSample* s = nullptr;
                if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s))) { eos = true; break; }
                if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { SafeRelease(s); eos = true; break; }
                if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {  // the real (padded) frame layout
                    IMFMediaType* now = nullptr;
                    if (SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &now))) {
                        UINT32 w = 0, h = 0;
                        ReadLayout(now, w, h);
                        printf("[Uma] studio video %s: decoded as %ux%u, picture %ux%u at %d,%d\n", path_.c_str(), bufW, bufH, w, h, apX, apY);
                        now->Release();
                    }
                }
                if (!s) continue;
                LONGLONG dur = 0;
                s->GetSampleDuration(&dur);
                const float st = float(double(ts) / 1e7), en = st + (dur > 0 ? float(double(dur) / 1e7) : 1.0f / fps_);
                const bool hit = en > t + 1e-4f;
                if (hit) {
                    IMFMediaBuffer* buf = nullptr;
                    if (SUCCEEDED(s->GetBufferByIndex(0, &buf))) {
                        IMF2DBuffer* b2 = nullptr;
                        BYTE* p = nullptr; LONG pitch = stride; DWORD len = 0;
                        bool locked = false;
                        const int fh = int(bufH ? bufH : UINT32(h_));
                        if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch))) locked = true;
                        else if (SUCCEEDED(buf->Lock(&p, nullptr, &len))) {
                            locked = true;
                            if (len && fh && len % DWORD(fh) == 0 && LONG(len / fh) >= w_ * 4) pitch = pitch < 0 ? -LONG(len / fh) : LONG(len / fh);
                            if (pitch < 0) p += size_t(-pitch) * (fh - 1);  // bottom-up: start at the top row
                        }
                        // only whole rows of the picture, inside the frame (a bad layout must not read past it)
                        const bool fits = locked && apX >= 0 && apY >= 0 && apY + h_ <= fh && LONG(apX + w_) * 4 <= (pitch < 0 ? -pitch : pitch);
                        if (fits) {
                            pix.resize(size_t(w_) * h_);
                            const BYTE* top = p + LONG_PTR(pitch) * apY + LONG_PTR(apX) * 4;
                            for (int y = 0; y < h_; ++y) memcpy(&pix[size_t(y) * w_], top + LONG_PTR(pitch) * y, size_t(w_) * 4);
                        }
                        if (locked) {
                            if (b2) b2->Unlock2D(); else buf->Unlock();
                        }
                        SafeRelease(b2);
                        buf->Release();
                    }
                    std::lock_guard<std::mutex> l(m_);
                    frame_.swap(pix); frameT_ = st; frameNew_ = true;
                }
                s->Release();
                curT = st; curEnd = en;
                if (hit) break;
                {   // a newer wish meanwhile (scrubbing back): go again from the top
                    std::lock_guard<std::mutex> l(m_);
                    if (wantNew_ && want_ < t) break;
                }
            }
        }
    }
    SafeRelease(got); SafeRelease(want); SafeRelease(reader); SafeRelease(attr);
    if (mf) MFShutdown();
    if (SUCCEEDED(co)) CoUninitialize();
}

std::vector<std::string> ListVideo(const std::string& dir) {
    std::vector<std::string> out;
    for (const char* ext : {"mp4", "mov", "m4v", "wmv", "avi", "mkv", "webm"}) {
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
