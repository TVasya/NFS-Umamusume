# The player's extractor (design, session 36)

Decision (DECISIONS.md 2026-12-04): the Python engine in `tools/extractor` (steps in one process, `steps.py`),
an embedded Python, a C++ ImGui window in the studio's UG2 look. Uma assets never ship: the player's own PC builds them.

## What a player's run has to produce (inventory)

| Output in `Scripts\NFSUmaData` | Built today by | On the player's PC |
|---|---|---|
| `<SLOT>\outfits\<outfit>\`, `<SLOT>\shared\`, `GENERIC\` (models, springs, materials, clips, textures, face) | make_all_outfits / make_generic_outfits / make_idles / export_face / make_umamat, then deploy.ps1 dedupes | yes (all Uma-derived) |
| `<SLOT>\voice\` (wav, lip sync, voice.txt) | make_voice.py (vgmstream-cli) | yes |
| `<SLOT>\training.ini` | make_training.py (master.mdb) | yes |
| `<SLOT>\UG2\TEXTURES.BIN` (her icon on the car) | make_slot_textures.py (NFSUG2ModdingTools codecs), gitignored | yes |
| `sound\` footsteps | by hand (re/uma/SOUND.md: vgmstream on snd_sfx_race_000) | yes: needs a script |
| `fx\` comic eyes | by hand (dump_set.py on 3d/effect/charaemotion) | yes: needs a script |
| base clips `chara_1001\anim\*.json` (run cycles, homestand ...), packed into every outfit | by hand in sessions 1-4 (export_anim.py) | yes: needs a script (list from the clips the ini / outfits use) |
| `<SLOT>\UG2\DBM.bin`, `GEOMETRY.BIN`, `UnlimiterData\<SLOT>.ini`, `fng\`, `fonts\`, `UmaUG2_FE.BIN`, `NFSUma.data.ini` | make_slot.py / make_slot_geometry.py / tools | shipped (UG2-derived) - but see open question 3 |
| `slots.json` | make_slot.py / slots_json.py | written by the installer: only the Umas the player built (a slot without outfits would be a broken car) |

Sizes (Gold Ship's outfit): bundles 2.7 MB, export 4.6 MB, pack 3.5 MB. Bundles and exports are only needed while
building; the installed copy is the pack + textures, deduped.

## Hard-coded today (must go)

- Uma install `K:\Steam\...\UmamusumePrettyDerby_Data\Persistent`: uma_meta.GAME, MASTER in make_all_outfits,
  make_slot, port_all, slots_json. Player: gives the path (no search of the PC, Vasya session 37); the game root
  or its Persistent folder, checked for meta + master\master.mdb.
- UG2 folder `K:\Need for Speed Underground 2 Online`: make_slot, make_slot_textures, make_ui_font,
  dump_secondary_logos. Player: gives the path (checked for SPEED2.EXE).
- `L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools` (texture codec, tpk writer, jdlz, cv): make_slot_textures and the
  logo / FE tools. Player: vendored next to the engine (only make_slot_textures needs it on the player's side).
- `L:\IDAAI\Ug2Online\tools` (make_slot_geometry): developer only (GEOMETRY.BIN ships).
- `tools\vgmstream\vgmstream-cli.exe`: vendored (MIT-style licence, official release).
- Keys `tools\extractor\keys\Config.cs`: downloaded from UmaViewer's repo at each run.

## Driver (to build)

`extract.py` (library + command line, used by the window):
`extract.py --uma <Persistent> --ug2 <game folder> [--umas 1001,1002|all] [--jobs N] [--json]`
0. Paths: both given by the player, checked first (no auto-search).
1. Keys: fetch Config.cs, open meta, read master.mdb (fail early with a clear message).
2. Shared once: base clips, footsteps, comic eyes.
3. Per Uma, N at once (one worker process each, all its steps in that process): own outfits, shared outfits,
   idles, face, voice, materials, training, car icon. A finished Uma (all outputs present) is skipped.
4. Install (deploy.ps1's logic in Python): dedupe into outfit / shared / GENERIC, incremental copy, voice, training,
   slots.json of the built Umas, their UnlimiterData inis. Never touches the player's NFSUma.ini.
`--json`: one JSON line per event (`{"uma":1002,"step":"voice","state":"done","s":4.4}`) for the window's progress.

### Built (session 37)

- `tools/extractor/paths.py`: every outside folder (UMA_PERSISTENT, UMA_UG2, UMA_ASSETS, UMA_KEYS, UMA_CODECS,
  UMA_SLOTS, UMA_VGMSTREAM), this PC's folders as the developer fallback. Every script uses it (only the
  developer-only make_slot_geometry.py still names Ug2Online's tools).
- `shared.py`: base clips (13, list BASE_CLIPS = what NFSUma.data.ini names, re-exported from meta byte-identical
  to the hand-made JSONs) + tail, footsteps (fixed cue table), comic eyes. `pack_base()` replaces the glob of the
  developer-only `assets\chara_1001\pack` in make_outfit / make_generic_outfits.
- `install.py`: built Umas (every catalog outfit packed) into Scripts\: dedupe (ties: smaller hash), voice,
  training, icon, the shipped DBM / GEOMETRY / Unlimiter ini (UMA_PACKAGE), sound, fx, slots.json of built slots.
  A catalog slot that is not built loses its Unlimiter ini and folder: the release must not drop all 84 inis into
  Scripts\UnlimiterData (Unlimiter would add a car per slot, Uma or not).
- `extract.py`: as above; work folder default `work\` next to it, state per Uma in `<work>\state\<chara>.json`.

### Session 37, after Vasya's in-game check

- Install: one build folder for any number of game copies; hard links when on the same NTFS drive, else copies
  (UMA_INSTALL_COPY=1 forces copies). Shipped files are always copied. deploy.ps1 deletes before copying over a file
  (Copy-Item over a hard link would write into the extractor's build).
- Not downloaded: before building, an Uma's bundles (body, head, icon / chara art, her motions, lip sync, the voice
  banks of the lines make_voice uses) are checked; any missing = she is skipped with a "download all data" message.
  Old event voice banks (snd_voi_event_09xxxx) are never downloaded and never read, so they are not checked.

## Built (session 38): the slot files made at extraction

- `catalog.py`: Umas = master dress_data (own outfits, id < 9000); slot names from `data/slot_names.json` (the 84,
  Global order), else the U + last-name rule run over the whole master in chara-id order (never the selection).
  Names: master text when it has no CJK characters (Global, accents included); else hachimi-tl-en
  `text_data_dict.json` (the file UmaViewer downloads; categories 6 and 14 present: 175 / 423 entries; cached in
  `<work>\names`), else `U<id>` / `Outfit <dress id>`. Outfits expected = all own + `make_generic_outfits.plan()`
  (the generic bodies her shape has, chosen from meta whether downloaded or not); not-downloaded generic bundles
  skip the Uma like her own ones.
- Worker step `slot` -> `<work>\slots\<SLOT>\`: slot.json, DBM.bin (dbm.make), GEOMETRY.BIN
  (`make_slot_geometry.make`, Ug2Online's carrename helpers copied into `geom_layout.py`), SECONDARY_LOGO_<SLOT>.dds
  (`make_logos.logo_dds`, font `paths.FONT` / UMA_FONT).
- install.py: slots.json from the slot.json files (catalog.order), slot files from the work folder, every ini a copy
  of `data/unlimiter_slot.ini`, UmaUG2_FE.BIN = shipped pack minus all SECONDARY_LOGO_* + the built logos (written
  only when its bytes change). Unbuilt slots removed: any name of the game's slots.json, the table, the work folder.
- Guard: `check_slot_files.py [--names]` (all 84 byte-identical; known: UDICTUS's shipped DBM is stale, 20 of 34
  outfit parts). `--names` forces the JP path: Uma names 84/84 as Global, outfit names 299/2890 (fan translations).
- Vendor for packaging: codecs nfsu2_texcodec, tpkwrite, huff, jdlz, geom, cv, writer; the font (gitignored now);
  data\; the FE pack base (strip its 84 logos in the release).

## Next: the slot files made at extraction (Vasya's decision 2, plan; built above)

Why: the Japanese version has ~130 Umas (Global 84); a premade list would leave the new ones out.
Per built Uma, on the player's PC (all from her master.mdb + the player's UG2):
1. Catalog entry (slot name, display name, outfits in order: own by dress id, shared by dress id; height): today
   make_slot.py + port_all.slot_names. Slot names must be the same on every PC (saves and Ug2Online name cars by
   them): ship the 84 current names as a table, the U + last-name rule only for Umas not in it.
2. DBM.bin: dbm.py make (pure Python, in the repo).
3. GEOMETRY.BIN: make_slot_geometry.py (donor COROLLA from the player's UG2, her height). Needs Ug2Online's
   carrename.py and NFSUG2ModdingTools' nfsu2_geom / nfsu2_cv: vendor them with the codecs.
4. UnlimiterData\<SLOT>.ini: the template (UWEEK's: nothing slot-specific) copied.
5. Secondary logo (her name under the car name) into NFSUmaData\UmaUG2_FE.BIN: make_logos.py + make_fe_textures.py
   --base (ship the FE BIN without the 84 logos, add the built Umas' at install).
6. TEXTURES.BIN: already per player (icon step).

Answered (Vasya, session 37):
- Japanese client: no JP install to test on. Names of JP-only Umas (and their outfits) come from UmaViewer (where
  in its repo: to research); the 84 Global ones from Global's master. JP keys / DMM layout stay untested.
- The logo font ships with the extractor: Russo One (OFL, data\fonts with its licence), drawn with a 12 deg slant,
  112 % wide and a little bolder to look like Nissan Opti Italic, which is not ours to share (Vasya 2026-12-09).
- Ug2Online: another player without that Uma sees the box fallback; fine (private online mod, about one player uses
  the Uma mod), so differing Uma sets / car type numbers between players are not handled.

### Full run (session 38)

All 84 Global Umas from scratch, 6 at once: download check 3 min, build 23 min (60-210 s per Uma), first install
24 min when the game is on another drive (35k copies; links on the same NTFS drive), later installs ~40 s. An Uma
whose any step failed is not installed (install.built reads <work>\state).

## Window (session 39; look chosen by Vasya: DECISIONS 2026-12-05)

`tools/extractor/window` (ExtractorWindow.cpp, Runner.*, Json.h; `build.ps1` -> `_build\extractor_window\UmaExtractor.exe`
+ `fonts\conduit21i.*`). C++ ImGui on D3D9, the studio's UG2 style cleaned up, the game's menu font (GameFont.cpp),
Bahnschrift for what it lacks.

- Folders: Umamusume, UG2, Extracted Umas (= extract.py's --work; default `Extracted Umas\` next to UmaExtractor.exe,
  with a Default button; a dim line under it says what it is for and that it serves other UG2 copies without
  extracting again: "build folder" was unclear to Vasya), with Browse and the same checks as extract.py (red text says
  what is wrong). Remembered in `UmaExtractor.ini` next to the exe, with the picks and At once.
- Umas: `extract.py --list --json --uma <> --work <>` (master.mdb only, ~3 s) -> name, built / not; read again after
  every run and when the Uma or build folder changes. All / None / Not built.
- Run: `extract.py --json --uma --ug2 --work --jobs [--umas]` (no --umas when all are picked). Events -> overall
  progress (Umas done / picked, time left from the rate so far), a slider per Uma being built (steps done / 9 and the
  step's name), shared pieces, install; the log shows every event's text, non-JSON lines dimmed.
- Python: `<exe>\python\python.exe` (the embedded one, packaging), else python.exe on PATH; extract.py:
  `<exe>\extractor\extract.py`, else `tools\extractor\extract.py` above the exe. Both can be set in the ini
  (`Python=`, `Script=`).
- The run is in a job object with one hidden console: Stop and closing (asks first) end every worker; workers open no
  console windows. A stopped run goes on from the build folder next time.
- Test switches: `--shot <png> [--shot-after s] [--shot-at-end]`, `--pick <ids>`, `--go`.

## Answered (Vasya, session 36)

1. Work files: only the packs are kept; an Uma's bundles / exports are deleted once she is built (a rebuild extracts
   again, seconds per outfit now).
2. NFSUG2ModdingTools (Vasya's own): its codec modules (texcodec, tpkwrite, jdlz) ship inside the extractor.
3. `UmaUG2_FE.BIN` keeps shipping. Checked all 170 textures: 84 secondary logos = her name in a font (make_logos.py),
   the UMAMUSUME manufacturer lettering, stat letter circles, training / stat silhouettes (Vasya's and ours), HUD
   parts (HP arc, red arcs, stride dial, drag HUD, shadow, boxes). No game art (portraits, sprites).
