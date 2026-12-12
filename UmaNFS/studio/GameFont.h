#pragma once
// The game's own menu font for the studio panel (GameFont.cpp).
#include <d3d9.h>
#include <string>
struct ImFont;
struct ImFontAtlas;

namespace studio {
// reads the glyph sheet (png) and its table (fnt); false if either is missing
bool LoadGameFont(IDirect3DDevice9* dev, const std::string& png, const std::string& fnt);
// a font drawn from that sheet; merge a TTF after it for the characters the sheet lacks
ImFont* AddGameFont(ImFontAtlas* atlas, float size);
}  // namespace studio
