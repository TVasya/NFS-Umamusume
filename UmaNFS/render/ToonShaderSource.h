#pragma once
// HLSL of the Uma toon shader. Compiled when the mod is built (UmaNFS/tools/shadergen -> _build/shadergen/
// ToonShaderCode.h), not on the player's PC: Wine's own d3dx9 / d3dcompiler makes a main pass that draws nothing, so she
// was a flat brown silhouette, the outline alone (Wine 10.0, 2027-01-01).
namespace render {

// c0-c3 VP, c4-c7 World, c8.x outline width (0 = main pass, metres at 1 m distance), c9 camPos
const char* kVS = R"(
float4x4 VP : register(c0);
float4x4 World : register(c4);
float4 Outline : register(c8);
float4 Cam : register(c9);
struct VSIn { float4 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; float mask : TEXCOORD1; };
struct VSOut { float4 pos : POSITION; float2 uv : TEXCOORD0; float3 nrm : TEXCOORD1; float3 wpos : TEXCOORD2;
               float depth : TEXCOORD3; };
VSOut main(VSIn i) {
    VSOut o;
    o.wpos = mul(i.pos, World).xyz;
    o.nrm = normalize(mul(i.nrm, (float3x3)World));
    // inverted hull: push out along the normal by Uma's per-vertex mask (vertex colour r, NarsShader), a little
    // wider with distance so it doesn't vanish far away
    float dist = clamp(distance(o.wpos, Cam.xyz), 1.0, 4.0);
    o.wpos += o.nrm * Outline.x * i.mask * dist;
    // and pushed away from the camera (Outline.y metres per metre of distance, Uma's outline Z offset idea): the hull
    // of thin cloth otherwise pokes through its front at the skirt hem (Vasya 2026-11-10); 0 in the main pass
    o.wpos += normalize(o.wpos - Cam.xyz) * Outline.y * dist;
    o.pos = mul(float4(o.wpos, 1), VP);
    o.depth = o.pos.w;  // view depth for fog
    o.uv = i.uv;
    return o;
}
)";

// c0-c9 SH (game light), c10 camPos, c11 flags (x flat, y multiply overlay, z face), c12 world up,
// c13 fog colour (a = on), c14 fog value, c15 specular colour (rgb) and exponent (a)
const char* kPS = R"(
float4 SH[10] : register(c0);
float4 CamPos : register(c10);
float4 Flags : register(c11);
float4 Up : register(c12);
float4 FogColor : register(c13);
float4 FogValue : register(c14);
float4 Spec : register(c15);
float4 KeyDir : register(c16);    // studio key light: toward it (w = on)
float4 KeyColor : register(c17);
float4 RimDir : register(c18);    // studio rim light: toward it (w = on)
float4 RimColor : register(c19);
float4 Amb : register(c20);       // x: the game light's share (studio)
float3 fog(float3 c, float depth) {
    float f = min(max((FogValue.x - depth) * FogValue.y, FogValue.z), 1);
    return FogColor.a > 0.5 ? lerp(FogColor.rgb, c, f) : c;
}
sampler Diff : register(s0); sampler Shad : register(s1); sampler Base : register(s2); sampler Ctrl : register(s3);
float lum(float3 c) { return dot(c, float3(0.299, 0.587, 0.114)); }
float3 shEval(float3 n) { return SH[0].rgb + n.x * SH[7].rgb + n.y * SH[8].rgb + n.z * SH[9].rgb; }
float4 shade(float2 uv, float3 nrm, float3 wpos);
float4 main(float2 uv : TEXCOORD0, float3 nrm : TEXCOORD1, float3 wpos : TEXCOORD2, float depth : TEXCOORD3) : COLOR {
    float4 c = shade(uv, nrm, wpos);
    if (Flags.y > 0.5) return c;  // multiplied overlay: fogging it would tint the face
    return float4(fog(c.rgb, depth), c.a);
}
float4 shade(float2 uv, float3 nrm, float3 wpos) {
    float4 diff = tex2D(Diff, uv);
    float3 n = normalize(nrm);
    // dominant light direction from the linear terms; colour of the lit and the shadow side from the SH
    float3 shDir = float3(lum(SH[7].rgb), lum(SH[8].rgb), lum(SH[9].rgb));
    shDir = dot(shDir, shDir) > 1e-6 ? normalize(shDir) : float3(0, 0, 0);
    // Uma lights characters like a studio: keep a floor so the toon contrast survives UG2's night, the game light
    // tints and modulates on top
    // clamped keeping the hue: per-channel saturate turned a strongly tinted light white (Vasya 2026-11-13)
    float3 lightColor = max(0.35 + 0.8 * Amb.x * shEval(shDir), 0);
    lightColor /= max(1, max(lightColor.r, max(lightColor.g, lightColor.b)));
    if (KeyDir.w > 0.5) lightColor *= KeyColor.rgb;  // the studio key's colour and strength
    if (Flags.y > 0.5) return diff;  // multiplied overlay (blush): raw, white = no change
    if (Flags.w > 0.5) {  // eye (UmaViewer Uma/Eye): step 0.35
        // vertex uv here = (u * 0.25, 1 - v) after the atlas scale and the D3D flip. Mesh eye uv: u spans the whole
        // width, v = one eye per half (chara.json, M_Face sub 1), so a highlight texture covers (u, 2v): undo the
        // 0.25 atlas scale only (x16 tiled the highlight 4 times across the eye, Vasya 2026-11-09).
        float2 hiUv = float2(uv.x * 4, 2 * uv.y - 1);
        // Spec.xy on eyes = the big / small highlight on (face info values: PupilA turns both off)
        float3 hi = step(0.35, tex2D(Shad, hiUv).rgb) * Spec.x + step(0.35, tex2D(Ctrl, hiUv).rgb) * Spec.y;
        return float4((diff.rgb + hi) * lightColor, diff.a);
    }
    if (Flags.x > 0.5) return float4(diff.rgb * lightColor, diff.a);
    // steady key light: above, in front, a bit to the side of the camera (Uma's character lighting)
    float3 v0 = normalize(CamPos.xyz - wpos);
    float3 side = normalize(cross(Up.xyz, v0) + 1e-5);
    float3 ldir = normalize(0.35 * v0 + 0.8 * Up.xyz + 0.8 * side);  // upper side-front, as in the game's menus
    if (KeyDir.w > 0.5) ldir = normalize(KeyDir.xyz);  // the studio's key light
    float4 shad = tex2D(Shad, uv);
    float4 base = tex2D(Base, uv);
    float4 ctrl = tex2D(Ctrl, uv);
    bool face = Flags.z > 0.5;
    // base.b is a cutout mask only for Uma/Base; on the face it is black over the eye-white/eyelash/mouth atlas
    // corners, and UmaViewer's Uma/Face does not clip (clipping it showed the iris quad's black border instead)
    if (!face) clip(base.b - 0.5);
    float facing = dot(n, v0);
    float halfLambert = 0.5 * dot(n, ldir) + 0.5;
    // UmaViewer Uma/Face: softer, later step, no specular
    // Uma materials: _ToonStep 0.4, _ToonFeather 0.1 (mtl dumps); base.r scales the lit side per texel (0.5 = neutral).
    // UmaViewer's step (threshold 0.2) only shadows surfaces facing away from the light: far too little shadow.
    float t = base.r * 2 * halfLambert;
    float shadowLerp = face ? smoothstep(0.25, 0.35, t) : smoothstep(0.45, 0.55, t);
    float4 c = lerp(shad, diff, shadowLerp) * float4(lightColor, 1);
    // Uma's ToonHair / Toon (session 15, from the game's own pixel shader): added on top, light colour x
    // _SpecularColor x mask.g x min(pow(N.V, 1 + 10 * _SpecularPower), 1). The old x2 doubled every masked texel
    // facing the camera: light hair turned white (Vasya: too bright on every Uma).
    float3 spec = face ? 0 : lightColor * Spec.rgb * base.g * min(pow(max(facing, 0), Spec.a), 1);
    float rim = (1 - saturate(facing * 8)) * ctrl.b;
    c.rgb += spec;
    c.rgb = lerp(c.rgb, c.rgb * 1.6, rim * 0.5);  // UmaViewer's x10 rim glows white in UG2's dark scenes
    if (RimDir.w > 0.5) {  // studio rim light: the silhouette edge on the side it comes from (behind her)
        float edge = pow(saturate(1 - facing), 3) * saturate(dot(n, normalize(RimDir.xyz)) + 0.3);
        c.rgb += RimColor.rgb * diff.rgb * edge * 1.5;
    }
    return float4(c.rgb, diff.a);
}
)";

// Uma/Base outline: lerp(OutlineColor, diff, 0.2) * lightColor (UmaViewer); c0 = light colour, c1 = outline colour
const char* kOutlinePS = R"(
float4 Light : register(c0);
float4 Color : register(c1);
float4 FogColor : register(c13);
float4 FogValue : register(c14);
sampler Diff : register(s0);
float4 main(float2 uv : TEXCOORD0, float depth : TEXCOORD3) : COLOR {
    float4 diff = tex2D(Diff, uv);
    float3 c = lerp(Color.rgb, diff.rgb, 0.2) * Light.rgb;
    float f = min(max((FogValue.x - depth) * FogValue.y, FogValue.z), 1);
    return float4(FogColor.a > 0.5 ? lerp(FogColor.rgb, c, f) : c, 1);
}
)";

}  // namespace render
