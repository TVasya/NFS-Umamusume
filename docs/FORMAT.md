# Converted asset formats (our own, game-agnostic)

Produced locally by `tools/extractor/pack_uma.py` from the export JSON. Never shipped; every user builds them.
All little-endian. Space: **Unity space mirrored on X** (right-handed, Y up, metres), the same as the Blender importer
before its +90 deg X object rotation. The per-game layer converts to its own axes.

## `<chara>.umamdl` — skeleton + skinned meshes + materials
```
char[4] "UMDL"; u32 version = 3
u32 boneCount
  per bone: char[64] name; i32 parent (-1 = root); f32[16] bindWorld (row-major, bone -> model at bind);
            f32[3] restPos; f32[4] restRot (x,y,z,w); f32[3] restScale   // local rest (prefab) TRS
u32 materialCount
  per material: char[64] name; char[64] mainTex (file in tex/, "" = none); f32[4] mainTexST (scale.xy, offset.xy);
                u32 flags (1 = cutout, 2 = blend over (cheek), 4 = eye, 8 = face: Uma face toon variant)
                v2: char[64] shadTex (_ToonMap, shadow colour); char[64] baseTex (_TripleMaskMap: r shadow bias,
                g specular, b cutout); char[64] ctrlTex (_OptionMaskMap: b rim)
                eye materials (flag 4): shadTex = _High0Tex, ctrlTex = _High1Tex (eye highlights), baseTex = ""
u32 meshCount
  per mesh: char[64] name; u32 vertexCount; u32 subMeshCount
            vertices: f32[3] pos; f32[3] normal; f32[2] uv; u16[4] bone (global bone index); f32[4] weight;
                      v3: u8[4] color (Uma vertex colour, r = outline width mask: ~0 on mouth/inner face)
            per submesh: u32 materialIndex; u32 indexCount; u16/u32 indices (u32 if vertexCount > 65535), CW after mirror
```
Skinning: `v' = sum_i w_i * (boneWorld_i @ inverse(bindWorld_i)) @ v`.

## `<clip>.umaanim` — sampled clip
```
char[4] "UANM"; u32 version = 1; char[64] name; f32 sampleRate; u32 frameCount; u32 trackCount
  per track: u16 bone (index into the .umamdl skeleton); u16 mask (1 pos, 2 rot, 4 scale);
             frameCount * (pos f32[3] if mask&1, rot f32[4] if mask&2, scale f32[3] if mask&4)
```
Tracks are local TRS in the same mirrored space; bones without a track keep their rest TRS.
Version 2 (pack_uma.py since 2026-11-11, clips_v2.py converts v1): per track `char[64] boneName; u16 mask; u16 0`
instead of `u16 bone; u16 mask`. The runtime binds names to the model it plays on (tracks of missing bones dropped),
so one file serves every outfit of an Uma, and identical clips are shared across Umas.

## Deployed layout and lookup
`NFSUmaData\<SLOT>\outfits\<outfit>\` (model, springs, clips.txt, files that differ), `<SLOT>\shared\` (clips, `tex\`,
`face.umaface` shared by her outfits), `GENERIC\` (the same, shared by several Umas). The runtime looks for clips,
`tex\<texture>` and the face in that order (CharacterRenderer::Find); deploy.ps1 puts each identical file once.
