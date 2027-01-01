#include "VideoClip.h"
#include "MediaFoundation.h"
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
    if (!frameNew_ || !frame_ || !dev) return tex_;
    frameNew_ = false;
    if (!tex_ && FAILED(dev->CreateTexture(UINT(w_), UINT(h_), 1, 0, D3DFMT_X8R8G8B8, D3DPOOL_MANAGED, &tex_, nullptr))) { tex_ = nullptr; return nullptr; }
    D3DLOCKED_RECT r;
    if (SUCCEEDED(tex_->LockRect(0, &r, nullptr, 0))) {
        for (int y = 0; y < h_; ++y) memcpy(static_cast<char*>(r.pBits) + size_t(r.Pitch) * y, &(*frame_)[size_t(y) * w_], size_t(w_) * 4);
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
    const bool mf = SUCCEEDED(StartMediaFoundation());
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
        // The run: decoded frames in a row, oldest first. One step per turn of the loop (show / seek / read one sample),
        // always for the newest wish: a drag of the playhead never waits for an old one, and what was read on the way
        // stays usable. Before (Vasya session 41): going back, each new wish threw the reading away before a frame came
        // out, so nothing moved until the drag stopped; and a frame read but not shown counted as shown, so the picture
        // stuck until the playhead was wobbled.
        struct Frame { float t, end; std::shared_ptr<std::vector<unsigned>> pix; };
        std::deque<Frame> run;
        constexpr size_t kCacheBytes = 160u << 20;
        size_t keep = std::max<size_t>(6, std::min<size_t>(120, kCacheBytes / (size_t(w_) * h_ * 4)));
        const size_t ahead = std::min<size_t>(4, keep / 2);  // frames read ahead of the wanted one
        bool eos = false, sought = false;  // sought: the run starts right where the last seek landed (nothing dropped)
        float seekT = -1;                  // the wish of the last seek
        float pos = -1;                    // the sample read last (-1: none since the seek)
        float landed = -1, keyGap = 1;     // where the last seek really went; the longest way from a key frame seen
        float shown = -1, t = 0;
        auto Seek = [&](float to) {
            PROPVARIANT pv; PropVariantInit(&pv);
            pv.vt = VT_I8; pv.hVal.QuadPart = LONGLONG(double(to) * 1e7);
            reader->SetCurrentPosition(GUID_NULL, pv);  // (to the key frame before)
            PropVariantClear(&pv);
            run.clear(); eos = false; sought = true; seekT = landed = to; pos = -1;
        };
        // one sample into the run; pictures are copied out only near the wanted time (skipping to it stays fast)
        auto Read = [&]() {
            DWORD flags = 0; LONGLONG ts = 0;
            IMFSample* s = nullptr;
            if (FAILED(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr, &flags, &ts, &s))) { eos = true; return; }
            if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED) {  // the real (padded) frame layout
                IMFMediaType* now = nullptr;
                if (SUCCEEDED(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, &now))) {
                    UINT32 w = 0, h = 0;
                    ReadLayout(now, w, h);
                    printf("[Uma] studio video %s: decoded as %ux%u, picture %ux%u at %d,%d\n", path_.c_str(), bufW, bufH, w, h, apX, apY);
                    now->Release();
                }
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM) { SafeRelease(s); eos = true; return; }
            if (!s) return;
            LONGLONG dur = 0;
            s->GetSampleDuration(&dur);
            Frame f;
            f.t = float(double(ts) / 1e7); f.end = f.t + (dur > 0 ? float(double(dur) / 1e7) : 1.0f / fps_);
            if (pos < 0) keyGap = std::max(keyGap, landed - f.t);
            pos = f.t;
            if (f.end < t - float(keep) / std::max(1.0f, fps_)) { s->Release(); run.clear(); sought = false; return; }  // far before it yet
            while (run.size() >= keep) {  // the oldest goes, its memory is used again
                if (run.front().pix.use_count() == 1) f.pix = std::move(run.front().pix);
                run.pop_front(); sought = false;
            }
            if (!f.pix) f.pix = std::make_shared<std::vector<unsigned>>();
            bool ok = false;
            IMFMediaBuffer* buf = nullptr;
            if (SUCCEEDED(s->GetBufferByIndex(0, &buf))) {
                IMF2DBuffer* b2 = nullptr;
                BYTE* p = nullptr; LONG pitch = stride; DWORD len = 0;
                bool locked = false;
                const int fh = int(bufH ? bufH : UINT32(h_));
                if (SUCCEEDED(buf->QueryInterface(IID_PPV_ARGS(&b2))) && SUCCEEDED(b2->Lock2D(&p, &pitch))) locked = true;
                else {
                    SafeRelease(b2);  // (it does not lock this way: the plain lock, and its unlock below)
                    if (SUCCEEDED(buf->Lock(&p, nullptr, &len))) {
                        locked = true;
                        if (len && fh && len % DWORD(fh) == 0 && LONG(len / fh) >= w_ * 4) pitch = pitch < 0 ? -LONG(len / fh) : LONG(len / fh);
                        if (pitch < 0) p += size_t(-pitch) * (fh - 1);  // bottom-up: start at the top row
                    }
                }
                // only whole rows of the picture, inside the frame (a bad layout must not read past it)
                if (locked && apX >= 0 && apY >= 0 && apY + h_ <= fh && LONG(apX + w_) * 4 <= (pitch < 0 ? -pitch : pitch)) {
                    f.pix->resize(size_t(w_) * h_);
                    const BYTE* top = p + LONG_PTR(pitch) * apY + LONG_PTR(apX) * 4;
                    for (int y = 0; y < h_; ++y) memcpy(&(*f.pix)[size_t(y) * w_], top + LONG_PTR(pitch) * y, size_t(w_) * 4);
                    ok = true;
                }
                if (locked) { if (b2) b2->Unlock2D(); else buf->Unlock(); }
                SafeRelease(b2);
                buf->Release();
            }
            s->Release();
            if (ok) run.push_back(std::move(f));
        };
        bool idle = true;
        while (!quit_) {
            {
                std::unique_lock<std::mutex> l(m_);
                if (idle) cv_.wait(l, [&] { return quit_ || wantNew_; });
                if (quit_) break;
                if (wantNew_) { t = std::max(0.0f, std::min(want_, std::max(0.0f, length_ - 0.5f / fps_))); wantNew_ = false; }
            }
            idle = false;
            try {
                // the frame covering t: the last one that starts by then; before the first one after a seek for this
                // very time (a video whose first frame starts late) that first one; past the last frame the last
                int at = -1;
                for (int i = int(run.size()) - 1; i >= 0 && at < 0; --i) if (run[i].t <= t + 1e-4f) at = i;
                if (at < 0 && !run.empty() && sought && t >= seekT - 1e-4f) at = 0;
                if (at == int(run.size()) - 1 && at >= 0 && t >= run[at].end - 1e-4f && !eos) at = -1;  // later than the run: read on
                if (at >= 0) {
                    if (run[at].t != shown) {
                        std::lock_guard<std::mutex> l(m_);
                        frame_ = run[at].pix; frameT_ = shown = run[at].t; frameNew_ = true;
                    }
                    if (!eos && run.size() - 1 - at < ahead) Read(); else idle = true;
                    continue;
                }
                // back only when the reading has passed t: a playhead dragged back meets the reading on its way there
                const bool back = seekT < 0 || (run.empty() ? pos > t : t < run.front().t);
                const bool ahead1s = !run.empty() && t > run.back().end + keyGap && t > seekT + 1.0f;  // nearer: reading on is quicker
                if (back || ahead1s) { Seek(t); Read(); continue; }
                if (eos) {  // no frame that late (the length in the header is longer than the video): its last one
                    if (run.empty() && pos >= 0 && pos < t) { t = pos; Seek(t); Read(); }
                    else if (run.empty() && pos < 0 && landed > 0) { Seek(std::max(0.0f, landed - 1.0f)); seekT = t; Read(); }
                    else idle = true;
                    continue;
                }
                Read();
            } catch (const std::bad_alloc&) {  // the game is short of memory: a shorter run
                run.clear(); sought = false; seekT = -1;
                keep = std::max<size_t>(2, keep / 2);
                printf("[Uma] studio video: low on memory, keeping %zu frames\n", keep);
                idle = keep <= 2;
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
