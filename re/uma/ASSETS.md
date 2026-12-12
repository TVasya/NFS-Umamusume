# Uma asset storage (Steam build)

Status of the Phase 0 spike (2026-11-09): **BLOCKED at meta decryption**. Key from the public tools does not open this Steam build's `meta`.
Legend: [V] verified on this machine, [W] read online / in public source, not yet confirmed on this build.

| Item | Fact | Evidence |
|---|---|---|
| Engine | Unity, IL2CPP | [V] `GameAssembly.dll`, `il2cpp_data/Metadata/global-metadata.dat` (plain, magic `AF 1B B1 FA`, 37 959 string literals) |
| Asset cache | `Persistent/dat/<2 chars>/<NAME>`, 169 684 files, 15.7 GB; names are base32-like hashes (e.g. `22/22CNAPG3CBZHH4IT4MT5VFJKWXKXYB6`), folder = first 2 chars | [V] |
| Bundle headers | Most sampled files start with plain `UnityFS` (1127 of ~1200 in 40 folders); others are CRI (`@UTF`, `AFS2`, `CRID`) media | [V] header sample. NOTE: header being plain does NOT mean the body is not encrypted, see below |
| Index | `Persistent/meta`, 81.9 MB. Bytes 0-15 high entropy (salt), byte 16-17 = `10 00` (page 4096), byte 20 = `0x20` (reserve 32 = SQLite3MultipleCiphers chacha20 page layout) | [V] header hex `76b670b7cc7324f8f2155c2d0cad0fc6 1000 0101 20 40 20 20` |
| Game data | `Persistent/master/master.mdb`, plain SQLite | [V] |

## Method known from public tools [W]
Source: https://github.com/kairusds/umamusu-utils (`scripts/utils.py`, `decrypt_meta.py`, `decrypt_assets.py`, cloned and read 2026-11-09, last commit 2026-04-06).
- meta = SQLite3MultipleCiphers, `PRAGMA cipher=chacha20`, `PRAGMA hexkey=<32-byte key>`, python package `apsw-sqlite3mc`.
  Key = `DB_KEY` (32 ASCII bytes) XOR `DB_BASE_KEY` (13 bytes, cycled). Constants `DB_KEY`, `DB_BASE_KEY`, `AB_KEY` are defined in `scripts/utils.py` there (not copied here).
- meta table `a` has columns `n` (asset name/path, e.g. `3d/chara/...`), `h` (hash = file name in dat), `e` (int64 per-asset key; 0 = not encrypted). Other columns not confirmed.
- Bundle decrypt: for `e != 0`, bytes from offset 256 onward XOR'd with a key of `len(AB_KEY)*8` bytes built as `AB_KEY[i] ^ le64(e)[j]`, indexed `[(pos) % len]`.
  Our implementation: `tools/extractor/uma_meta.py` (`asset_key`, `read_bundle`).
- Other tools to check for Steam specifics (not reached): UmaViewer (https://github.com/katboi01/UmaViewer), Hachimi-Edge (https://hachimi.noccu.art), CarrotJuicer (https://github.com/CNA-Bld/CarrotJuicer, hooks `libnative.dll`).

## What was verified on the Steam build
- [V] The old key (from umamusu-utils) does NOT open this `meta` ("file is not a database"); tried `legacy` 0/1, `kdf_iter`, raw vs XOR'd key. The Steam build (June 2025+, files dated 2026-11-09) uses a different `DB_KEY`.
- [V] `UmamusumePrettyDerby_Data/Plugins/x86_64/libnative.dll` (3.2 MB, contains sqlite3mc, 22 `sqlite3mc` strings) still contains `DB_BASE_KEY` at file offset 0x299cc8 (RVA 0x29b6c8). It is used by a function at VA 0x18010c900 (`dst[i] = src[i] ^ base[i % 13]`) which is called from the sqlite3 key wrapper at VA 0x18010c600 / 0x18010bfd0. So the XOR base is unchanged; the obfuscated key bytes are supplied by the caller (C#, `GameAssembly.dll`), not stored in libnative.
- [V] The old `DB_KEY`, its XOR'd form, `AB_KEY` do not occur in `GameAssembly.dll`, `libnative.dll`, `UnityPlayer.dll`, the exe or in `global-metadata.dat`.
- [V] No 32-char string literal in `global-metadata.dat` works as the key (tried XOR'd hexkey and raw hexkey). A passphrase-mode scan over all 8-64 byte literals was run (result at bottom if finished).

## Next steps to unblock (pick one)
1. Locate the key in `GameAssembly.dll` with IDA (MCP is available): find callers of libnative's sqlite key wrapper via the P/Invoke in the IL2CPP dump (Il2CppDumper with `global-metadata.dat`), read the byte array / literal passed in. Static only, no game launch.
2. Dynamic: Frida hook of `sqlite3_key` in libnative while the game starts (launch-only, short). Needs the owner's OK (running the game).
3. Ask the owner/community for the current Steam `DB_KEY` (Hachimi-Edge / umamusu-utils issues) — the key may have rotated for the Global build.
4. Fallback without meta: none good; bundle names are hashes and `e` keys live only in meta.

## Not done yet
Items 3-4 of the task (Special Week bundles, UnityPy dump, GLB) depend on meta and were not started. Planned naming (from community knowledge, [W], unverified): `3d/chara/body/bdy####_##_##`, `3d/chara/head/chr####_##`, tail `3d/chara/tail/...`, motions under `3d/motion/...`, character 1001 = Special Week (master.mdb `text_data` category 6).

## 2026-11-09 (main session) — key check and packing
- `GameAssembly.dll` is packed: `.text` 5.3 MB / `il2cpp` 90 MB virtual but 4 KB raw each, `.rdata` all zero on disk, `.pdata` truncated
  (IDA: ~16 functions). Il2CppDumper v6.7.46 (metadata v31) cannot find CodeRegistration. Static key recovery from the file is impossible;
  code exists only in memory after the game starts.
- UmaViewer (github.com/katboi01/UmaViewer, HEAD 07f82e9, 2026-07-18) has a separate `GlobalDBKey` in `Assets/Scripts/Config.cs`
  (last changed c559c01, 2026-07-01 "Updated Global DB Key"; first added ffb9973, 2025-11-12 "Added support for Global's encrypted DB").
  **Tested: GlobalDBKey and DBKey, raw and XOR'd with DBBaseKey, chacha20 -> "file is not a database"** on our `meta`.
  Open issue #191 reports the same on Steam. The key rotates (at least once since Nov 2025); our GameAssembly.dll is dated 2026-11-09 10:28.
- Bundles: every sampled `dat` UnityFS file (39/39) fails to parse without its key. Header v8, Unity 2022.3.62f2, flags 0x243,
  block info LZ4 at 64..~150 (plain), data from ~129, encrypted from byte 256. UmaViewer bundle key = ABKey[i] ^ le64(meta.e)[j]
  at i*8+j (period len(ABKey)*8), so bundles also need `meta`.
- No pre-encryption build helps: assets and `meta` come from the server and an old client cannot log in.

## 2026-11-09 — SOLVED: meta + bundles decrypt (verified)
- **Correction:** the "key rotated" conclusion above was wrong. The earlier tests passed raw key bytes via `PRAGMA key="x'..'"`
  (treated as a text passphrase) or used the JP `DBKey`. With **`PRAGMA cipher='chacha20'` + `PRAGMA hexkey`** and
  UmaViewer's `GlobalDBKey ^ DBBaseKey[i % 13]`, our Steam `meta` opens: tables `a`, `r`, `c`, `i`, `sqlite_stat1`; `a` = 191 061 rows.
- Table `a`: i, n (asset path), d, g, l, c, h (dat file name), m (manifest group), k, s, p, e (bundle key, 0 = plain).
- Bundle decrypt: XOR from byte 256 with key[i % len], key = ABKey[i // 8] ^ le64(e)[i % 8]. Verified: `pfb_bdy1001_00`
  (Special Week body: 1 SkinnedMeshRenderer, 129 transforms, Avatar) and `pfb_chr1001_00` (head: 7 meshes) load in UnityPy.
- Paths: `3d/chara/body/bdy1001_00/pfb_bdy1001_00`, `.../clothes/...`, `3d/chara/head/chr1001_00/pfb_chr1001_00`.
- Keys are read from UmaViewer's Config.cs at run time (`tools/extractor/uma_meta.py <Config.cs>`), not stored in the repo.

## 2026-11-09 — Special Week in Blender (verified visually)
- `tools/extractor/dump_set.py` decrypts a bundle + its `d` dependencies (skips files not downloaded yet).
- `tools/extractor/export_chara.py` -> `chara.json` (transforms, meshes, weights, bindposes, materials) + `tex/*.png` (_MainTex etc.).
- `tools/blender/import_chara.py` builds armature (258 bones) + 6 meshes (Body, Face, Hair, Cheek, Mayu, Tail).
  Head and tail meshes are in their own space: placed with T = bodyBind(sharedBone) @ bindpose(sharedBone). Skinning verified (leg bend).
- Missing: tail textures (not downloaded), `anm_rac_type01_run02_stride` (not downloaded); eyes use the face material's 2nd slot.
- Race run clips are layered: `anm_rac_typeNN_runMM_base` / `_pitch` / `_stride` (+ sweat variants); `type` = running style.

## 2026-11-09 — Animation decoded, Phase 0 check passed (verified in Blender)
- Race run clip `anm_rac_type01_run02_base`: non-legacy generic clip, 20 frames @ 30 fps, curves = 0 streamed + 159 dense
  + 271 constant; 121 generic bindings (11 position, 67 rotation quat, 43 scale). Binding.path = CRC32 of the transform
  path relative to the animator root; 115 matched against the prefab hierarchy (6 unmatched, not yet identified).
- `tools/extractor/export_anim.py` -> per-bone TRS tracks JSON; `tools/blender/import_anim.py` keys pose basis
  = restLocal^-1 @ animLocal (Unity space, same X mirror as the mesh importer).
- Result: Special Week runs in place, loop looks continuous. Streamed curves (other clips) not decoded yet.
- Run layers `base` / `pitch` / `stride` are additive-style layers the game blends by speed (to study before Phase 2).
- Skirt/hair/ear/tail-tip bones are not in the run clip: the game drives them with Cyspring physics at runtime
  (`3d/chara/body/bdyXXXX_XX/clothes/pfb_*_cloth0N` hold the spring setup). Without it the legs clip through the skirt.
  We need our own spring solver (Blender preview + ASI). Reference: UmaViewer commit 07f82e9 "Cyspring physics".

## 2026-11-09 — Facial base pose (verified in Blender)
- Head bundle MonoBehaviours (type trees present): `ast_chr1001_00_facial_target` (`_eyeTarget` 29 morphs,
  `_eyebrowTarget`, `_mouthTarget`; each morph = `_faceGroupInfo[side]._trsArray[{_path, _position, _scale, _rotation}]`)
  and `ast_chr1001_00_ear_target` (`_targetFaces`, 17).
- Morph 0 of each group = base face, absolute local pose (UmaViewer FaceDrivenKeyTarget.FacialResetAll); rotation =
  Maya euler, q = qZ * qY * qX in degrees (Gallop.Math.FromMayaEuler). Other morphs add weight * delta.
- export_chara.py writes the base face into the rest pose (115 bones). This removes the stacked eye/eyelid/mouth
  layers that z-fought in game. Expressions/blink = later (weighted deltas on top; facial clips drive the weights).
