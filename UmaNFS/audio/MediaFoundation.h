#pragma once
// Media Foundation, loaded only when something uses it (studio music, video overlay, MP4 render): build.ps1 delay-loads
// MFPlat.dll / MFReadWrite.dll, so a Windows without them (N editions) or a Wine without them still loads the mod.
// Call StartMediaFoundation() before any other MF function and use none when it fails: a delay-loaded call into a
// missing DLL is a crash.
#include <windows.h>
#include <mfapi.h>

namespace audio {

inline HRESULT StartMediaFoundation() {
    static const bool there = LoadLibraryW(L"MFPlat.dll") && LoadLibraryW(L"MFReadWrite.dll");  // kept loaded
    return there ? MFStartup(MF_VERSION, MFSTARTUP_LITE) : HRESULT_FROM_WIN32(ERROR_MOD_NOT_FOUND);
}

}  // namespace audio
