// RenderMode::Custom: Uma-style toon shading (recipe from UmaViewer's Uma/Base recreation), game-agnostic.
// The game supplies its view-projection, camera and lighting as 10 SH-like vectors in UG2 worldbone layout
// (c0 = ambient + sun/2, c7..c9 = per-axis linear terms). Only the colour/brightness comes from them: the toon key
// direction is a steady Uma-style light (above-front-side of the camera), because the game's nearest point lights
// switch as she moves and the toon step turns every switch into a popping highlight (Vasya, 2026-11-09).
#pragma once
#include "../game/Game.h"

namespace render {

struct ToonLight {
    D3DXVECTOR4 sh[10] = {};  // D3DXVECTOR4 has no constructor that zeroes: an unset light was stack garbage
};

// Game fog, UG2 WORLD effect contract (NFSMW MapEditor NFS_SDK UG2_PC_RETAIL_FOG_CONTRACT):
// factor = min(max((value.x - viewDepth) * value.y, value.z), 1); colour = lerp(fogColor, colour, factor)
struct ToonFog {
    bool on = false;
    D3DXVECTOR4 color{0, 0, 0, 0};
    D3DXVECTOR4 value{250, 0, 1, 0};
};

// Uma Studio lights (phase 5 M5): while the studio has them, the key light's direction / colour replace the steady
// camera-relative key, a rim light adds a back edge, and the game's light (SH) is scaled by ambient. Directions are
// toward the light, in the world. Null = the normal look.
struct StudioLighting {
    bool key = false; float keyDir[3] = {0, 0, 1}; float keyColor[3] = {1, 1, 1};  // colour x strength
    bool rim = false; float rimDir[3] = {0, 0, 1}; float rimColor[3] = {1, 1, 1};
    float ambient = 1;
};
void SetStudioLighting(const StudioLighting* l);

class ToonShader {
public:
    bool Init(IDirect3DDevice9* dev);
    void Draw(IDirect3DDevice9* dev, const game::DrawBatch* batches, int count, const D3DXMATRIX& toWorld,
              const D3DXMATRIX& viewProj, const D3DXVECTOR3& camPos, const D3DXVECTOR3& up, const ToonLight& light,
              float outlineWidth, DWORD outlineCull, const ToonFog& fog);  // outlineCull: D3DCULL_CW/CCW = the hull's front faces
    bool Ready() const { return vs_ && ps_ && outlinePs_; }

private:
    IDirect3DVertexShader9* vs_ = nullptr;
    IDirect3DPixelShader9* ps_ = nullptr;
    IDirect3DPixelShader9* outlinePs_ = nullptr;
    IDirect3DVertexDeclaration9* decl_ = nullptr;
    IDirect3DTexture9 *defBase_ = nullptr, *defCtrl_ = nullptr;
};

}  // namespace render
