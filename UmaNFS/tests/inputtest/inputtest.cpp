// UmaInputTest.asi — UG2 test: can we take driving input away from the player car and keep the menus?
// Hotkeys (in game, free roam):
//   F9  = variant A: keep Player input mode, disable only the car controller's input (car+0x30 vtable +24)
//   F10 = variant B: Car::SetControlMode(0) (what BBFM does) — expected to break menus
//   F11 = restore (enable input / SetControlMode(1) + Player::SetInputMode(current mode))
// Every change and every input-mode change is logged to scripts\UmaInputTest.log with the joy handlers for
// pause (189), engage (191), map menus (192/193), SMS (194) on the player's port.
// Addresses: SPEED2.EXE 1.2 IDB (see re/ug2/NOTES.md). Everything runs on the game thread from the main loop.
#include <windows.h>
#include <cstdio>
#include <cstdint>
#include <share.h>

namespace {
constexpr uintptr_t kPlayersByIndex    = 0x008900B4;  // Player* [] (BBFM GameProfile)
constexpr uintptr_t kSetInputMode      = 0x00605C70;  // thiscall Player::SetInputMode(int mode)
constexpr uintptr_t kSetControlMode    = 0x005EBA30;  // thiscall Car::SetControlMode(int mode)
constexpr uintptr_t kIsJoyHandlerAdded = 0x005794E0;  // cdecl IsJoyHandlerAdded(port, event)
constexpr uintptr_t kMainLoopCall      = 0x005812ED;  // E8 call in MainLoop (BBFM timeStepCall), chained

constexpr int kPlayerCar = 0x04, kPlayerPort = 0x08, kPlayerMode = 0x22C;
constexpr int kCarControlMode = 0x24, kCarInput = 0x30;

FILE* g_log;
uintptr_t g_origTarget;
int g_variant;      // 0 none, 1 A, 2 B
int g_lastMode = -1;

template <class T> T& At(uintptr_t p, int off) { return *reinterpret_cast<T*>(p + off); }

uintptr_t Player() { return *reinterpret_cast<uintptr_t*>(kPlayersByIndex); }

void Log(const char* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a; va_start(a, fmt); vfprintf(g_log, fmt, a); va_end(a);
    fputc('\n', g_log); fflush(g_log);
}

void LogState(const char* why) {
    uintptr_t p = Player();
    if (!p) { Log("%s: no player", why); return; }
    uintptr_t car = At<uintptr_t>(p, kPlayerCar);
    int port = At<int>(p, kPlayerPort);
    auto added = reinterpret_cast<bool(__cdecl*)(int, int)>(kIsJoyHandlerAdded);
    Log("%s: mode=%d port=%d car=%p ctrl=%d input=%p | pause189=%d engage191=%d map192=%d map193=%d sms194=%d",
        why, At<int>(p, kPlayerMode), port, (void*)car, car ? At<int>(car, kCarControlMode) : -1,
        car ? (void*)At<uintptr_t>(car, kCarInput) : nullptr,
        added(port, 189), added(port, 191), added(port, 192), added(port, 193), added(port, 194));
}

void InputCall(uintptr_t car, int vtOff) {
    uintptr_t in = At<uintptr_t>(car, kCarInput);
    if (!in) return;
    auto fn = *reinterpret_cast<void(__thiscall**)(uintptr_t)>(*reinterpret_cast<uintptr_t*>(in) + vtOff);
    fn(in);
}

void Tick() {
    uintptr_t p = Player();
    if (!p) return;
    uintptr_t car = At<uintptr_t>(p, kPlayerCar);
    if (!car) return;

    if (GetAsyncKeyState(VK_F9) & 1) {
        InputCall(car, 24); g_variant = 1; LogState("F9 variant A (input disabled)");
    }
    if (GetAsyncKeyState(VK_F10) & 1) {
        reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(kSetControlMode)(car, 0);
        g_variant = 2; LogState("F10 variant B (SetControlMode 0)");
    }
    if (GetAsyncKeyState(VK_F11) & 1) {
        if (g_variant == 2) {
            reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(kSetControlMode)(car, 1);
            reinterpret_cast<void(__thiscall*)(uintptr_t, int)>(kSetInputMode)(p, At<int>(p, kPlayerMode));
        } else {
            InputCall(car, 20);
        }
        g_variant = 0; LogState("F11 restore");
    }

    int mode = At<int>(p, kPlayerMode);
    if (mode != g_lastMode) {
        char why[64]; sprintf_s(why, "input mode %d -> %d", g_lastMode, mode);
        g_lastMode = mode;
        // SetInputMode re-enables the car input when it enters a driving mode: keep variant A in force
        if (g_variant == 1 && mode >= 2 && mode <= 5) InputCall(car, 24);
        LogState(why);
    }
}

// sub_57EAD0: int __cdecl (float realDt) — turns real time into world ticks (IDA 2026-11-09)
int __cdecl Hook_MainLoopCall(float realDt) {
    int r = reinterpret_cast<int(__cdecl*)(float)>(g_origTarget)(realDt);
    Tick();
    return r;
}

void Install() {
    char path[MAX_PATH]; GetModuleFileNameA(nullptr, path, MAX_PATH);
    char* s = strrchr(path, '\\'); strcpy_s(s + 1, path + MAX_PATH - (s + 1), "scripts\\UmaInputTest.log");
    g_log = _fsopen(path, "w", _SH_DENYNO);

    auto* call = reinterpret_cast<uint8_t*>(kMainLoopCall);
    if (call[0] != 0xE8) { Log("main loop call at %p is not E8 (%02X), not installed", call, call[0]); return; }
    g_origTarget = kMainLoopCall + 5 + *reinterpret_cast<int32_t*>(call + 1);  // chain whoever hooked it first
    DWORD old; VirtualProtect(call, 5, PAGE_EXECUTE_READWRITE, &old);
    *reinterpret_cast<int32_t*>(call + 1) = int32_t(uintptr_t(&Hook_MainLoopCall) - (kMainLoopCall + 5));
    VirtualProtect(call, 5, old, &old);
    Log("installed, chained to %p. F9 = variant A, F10 = variant B, F11 = restore", (void*)g_origTarget);
}
}  // namespace

BOOL APIENTRY DllMain(HMODULE, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) Install();
    return TRUE;
}
