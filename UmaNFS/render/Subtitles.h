// Subtitles for voice lines (shared code, no game addresses), in the look of the NFS menus as Ug2Online draws them
// (L:\IDAAI\Ug2Online\client\src\uistyle.h, from UI_PauseOptionsMain.fng): see-through black box with a pale lime
// frame, text slanted like the game's Conduit ITC Italic (Bahnschrift SemiBold, a Windows font, sheared), the speaker
// in lime. Drawn at the game's overlay point (Game::InstallOverlay) over everything it drew; without one, inside
// EndScene (vtable hook, chained).
#pragma once
#include <string>

struct IDirect3DDevice9;

namespace render {

namespace subtitles {

// every frame, game thread: hooks EndScene once (draws itself if the hook was replaced); hook = false: always draws
// itself from the world draw (under the HUD)
void Install(IDirect3DDevice9* dev, bool hook);
// preferred: from the game's own overlay point (after its HUD, before EndScene), into whatever target is bound;
// then Install is not called at all
void DrawOverlay(IDirect3DDevice9* dev);
// show a line (replaces the one shown); Hide fades it out
void Show(const std::string& speaker, const std::string& text);
void Hide();
// for a game that draws them itself (Game::NativeSubtitle): advances the fade once per frame and returns the line
void Step(std::string& speaker, std::string& text, float& alpha, float& scale);
void SetScale(float s);  // text size, 1 = 3.2% of the screen height
// fonts folder (every .ttf / .otf in it is added for this process) and the face to use if present
void SetFont(const std::string& dir, const std::string& face);

}  // namespace subtitles

}  // namespace render
