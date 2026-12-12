#include "Device.h"
#include <dsound.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace audio {
namespace {

// DirectSound needs a window: the game's top-level window in this process.
BOOL CALLBACK FindOwnWindow(HWND h, LPARAM out) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == GetCurrentProcessId() && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) {
        *(HWND*)out = h;
        return FALSE;
    }
    return TRUE;
}

}  // namespace

bool ReadWav(const std::string& path, Wav& w) {
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") || !f) return false;
    char riff[12];
    bool ok = fread(riff, 1, 12, f) == 12 && !memcmp(riff, "RIFF", 4) && !memcmp(riff + 8, "WAVE", 4);
    bool haveFmt = false;
    while (ok) {
        char id[4]; uint32_t size;
        if (fread(id, 1, 4, f) != 4 || fread(&size, 4, 1, f) != 1) break;
        if (!memcmp(id, "fmt ", 4)) {
            std::vector<char> b(size);
            if (fread(b.data(), 1, size, f) != size) { ok = false; break; }
            memcpy(&w.fmt, b.data(), std::min<size_t>(size, 16));
            haveFmt = true;
        } else if (!memcmp(id, "data", 4)) {
            w.data.resize(size);
            ok = fread(w.data.data(), 1, size, f) == size;
            break;
        } else {
            fseek(f, (size + 1) & ~1u, SEEK_CUR);
        }
    }
    fclose(f);
    return ok && haveFmt && w.fmt.wFormatTag == WAVE_FORMAT_PCM && w.fmt.wBitsPerSample == 16 && !w.data.empty();
}

IDirectSound8* Device() {
    static IDirectSound8* ds = nullptr;
    static bool tried = false;
    if (ds || tried) return ds;
    tried = true;
    HWND wnd = nullptr;
    EnumWindows(FindOwnWindow, (LPARAM)&wnd);
    if (FAILED(DirectSoundCreate8(nullptr, &ds, nullptr)) || !ds) { printf("[Uma] sound: no DirectSound\n"); ds = nullptr; return nullptr; }
    if (FAILED(ds->SetCooperativeLevel(wnd ? wnd : GetDesktopWindow(), DSSCL_PRIORITY))) {
        printf("[Uma] sound: SetCooperativeLevel failed\n");
        ds->Release(); ds = nullptr;
    }
    return ds;
}

IDirectSoundBuffer* MakeBuffer(const Wav& w) {
    IDirectSound8* ds = Device();
    if (!ds) return nullptr;
    DSBUFFERDESC d{};
    d.dwSize = sizeof d;
    // GLOBALFOCUS: keep playing when the window loses focus, like the game's own audio
    d.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLFREQUENCY | DSBCAPS_GLOBALFOCUS | DSBCAPS_STATIC | DSBCAPS_GETCURRENTPOSITION2;
    d.dwBufferBytes = DWORD(w.data.size());
    d.lpwfxFormat = const_cast<WAVEFORMATEX*>(&w.fmt);
    IDirectSoundBuffer* b = nullptr;
    if (FAILED(ds->CreateSoundBuffer(&d, &b, nullptr)) || !b) return nullptr;
    void* p1; DWORD n1;
    if (SUCCEEDED(b->Lock(0, 0, &p1, &n1, nullptr, nullptr, DSBLOCK_ENTIREBUFFER))) {
        memcpy(p1, w.data.data(), n1);
        b->Unlock(p1, n1, nullptr, 0);
    }
    return b;
}

long VolumeDb(float volume) {  // 20*log10(volume) dB
    return std::max<long>(long(2000.0f * std::log10(std::max(volume, 0.001f))), DSBVOLUME_MIN);
}

}  // namespace audio
