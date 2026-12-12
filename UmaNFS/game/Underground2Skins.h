#pragma once
#include <cstdio>
// writes dst = src (a CARS\TEXTURES.BIN) with composite skin slots 2..upTo added (copies of slot 1); added = textures
// added (0: src has them all, dst not written). false + a line in log on failure. (Ug2Online's AddSkinSlots)
bool AddSkinSlots(const char* src, const char* dst, int upTo, int* added, FILE* log);
