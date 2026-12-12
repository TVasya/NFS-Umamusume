#pragma once
// Blender-style selection outline around pre-skinned batches (the studio's selected Uma). The technique is the
// Ug2 New Ctk live link's (livelink_stream/asi/ll_select.h): own D24S8 depth-stencil, the mesh into the stencil only,
// then 8 copies shifted by a few pixels in clip space drawn where the stencil is empty = a ring around the silhouette.
// Drawn over everything (x-ray), after the scene. Shared render code: D3D9, no game addresses.
#include "../game/Game.h"
#include <d3d9.h>
#include <d3dx9.h>

namespace render {

// batches: positions at offset 0 (FLOAT3), drawn with world (her translation matrix); vp = world -> clip (D3DX row
// vectors). colour ARGB, px = outline width in pixels. Saves and restores the device state.
void DrawSelectionOutline(IDirect3DDevice9* dev, const game::DrawBatch* batches, int count, const D3DXMATRIX& world,
                          const float vp[16], D3DCOLOR colour = 0xFFFFAA40, float px = 2.0f);
// the same with a world matrix per batch (session 33: the studio car's parts, each at its own place)
void DrawSelectionOutline(IDirect3DDevice9* dev, const game::DrawBatch* batches, int count, const D3DXMATRIX* worlds,
                          const float vp[16], D3DCOLOR colour = 0xFFFFAA40, float px = 2.0f);
// before the device resets (the depth-stencil is in the default pool)
void ReleaseSelectionOutline();

}  // namespace render
