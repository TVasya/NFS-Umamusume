#include "Game.h"
#include "Underground2.h"
#include <windows.h>

namespace game {

Game* Current = nullptr;

Game* Detect() {
    auto base = (uintptr_t)GetModuleHandleA(nullptr);
    auto dos = (IMAGE_DOS_HEADER*)base;
    auto nt = (IMAGE_NT_HEADERS*)(base + dos->e_lfanew);
    uint32_t entry = uint32_t(base + nt->OptionalHeader.AddressOfEntryPoint);
    switch (entry) {
    case Underground2::kEntryPoint: return new Underground2();
    // later: MostWanted, Carbon, ProStreet
    default: return nullptr;
    }
}

}  // namespace game
