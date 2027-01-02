# NFS Umamusume

Horse girls from Umamusume Pretty Derby in Need for Speed Underground 2. You pick them like cars, and they run,
train, talk and race like Umas.

**[Download the latest version](../../releases/latest)** | [Features](#features) | [Requirements](#requirements) |
[Installation](#installation) | [Uma Studio guide](docs/release/Studio%20Guide.txt)

![Uma Studio: posing Gold Ship on the timeline](docs/images/studio_posing.jpg)

## About the mod

- Includes every Uma from your version of the game (84 in global), with their outfits. They are extracted from your own
  copy, so after a game update you can add the new ones too.
- Umas use their own movement instead of car handling, from walk to full sprint. Hair, ears, tail and skirt react to
  wind and speed.
- Umas train Speed, Stamina, Power, Guts and Wit instead of buying performance upgrades, each with her own growth
  bonuses.
- HUD, stat bars, menus and logos follow Underground 2's own style, as if they had always been part of the game.
- Uma Studio lets you pose and animate Umas and cars inside the game, and take pictures or videos of them.
- Umas are added next to the cars, no car is replaced.

## Features

### Umas as cars

| Car select with voice lines and subtitles | Outfits in the Body Shop |
| --- | --- |
| ![Agnes Tachyon in the car select](docs/images/car_select.jpg) | ![Choosing an outfit in the Body Shop](docs/images/outfits.jpg) |

- 80+ Umas (the exact count depends on your game region), with outfits as customization (Visuals > Outfit)
- Real Uma behavior: gait from walk to full sprint, idles, footsteps, last spurt
- Voice lines with lip sync and subtitles at race start, finish, wall hits, outfit changes, in menus and on new messages
- Uma stat bars and ranks on the car select screens
- Lore friendly logos, icons and UI that fit the game's original design

### Training and racing

![Training in the Performance Shop](docs/images/training.jpg)

- Training instead of the Performance shop: Speed, Stamina, Power, Guts and Wit, with every Uma's own growth bonuses
- Uma opponents with their own running and spurt tactics. Race Umas, cars or a mix of both
- Uma HUD: the tachometer shows her stride rate, the NOS gauge her last spurt HP
- Drag races as an Uma, with lane changes and her own drag HUD

### Two looks

![Umamusume shaders next to the game's own shaders](docs/images/shaders.jpg)

Umamusume's toon look, tinted by the lights around her, or the game's own lighting, the one Underground 2 uses for its
cutscene characters, so she looks as if she had always been one of them. F4 switches between them.

### Uma Studio

![A car and its controls in Uma Studio](docs/images/studio_car.jpg)

Press F3 in free roam or in the menus. The panels follow CharaStudio; the keys, gizmo, camera and timeline follow
Blender.

- Pose with FK and IK, hand poses, face expressions and where she looks, or play the Uma game's own animations
- Several Umas and up to 11 cars in one scene, including your own customized ones, with steering, wheels and body
  movement
- Timeline with keyframes for Umas, cars, cameras and lights, Blender-like curves, auto-key and an audio track
- Render cameras, key and rim lights, and a video overlay for matching the shots of an existing video
- Saves screenshots, PNG frames and MP4 video. Scenes, poses and animations can be saved and used again

### The extractor

![NFS Umamusume Extractor](docs/images/extractor.jpg)

Choose the two game folders, tick the Umas you want and press one button. It builds several at once, continues where it
stopped and later only makes what is new.

## Requirements

1. [Umamusume Pretty Derby](https://store.steampowered.com/app/3224770/Umamusume_Pretty_Derby/) with all its data
   downloaded (title screen menu > Download all data). It is only needed for extracting.
2. Need for Speed Underground 2 with an ASI loader (comes with the widescreen fix)
3. [4GB patch](https://ntcore.com/4gb-patch/)
4. [NFSU2 Unlimiter](https://github.com/nlgxzef/NFSU2Unlimiter/releases), the **latest pre-release** (v3 and older do
   not work), with `ExtendFeCarLimits = 1`
5. For all Umas, about 16 GB for the extracted data and 6 GB in the UG2 folder. Less if you pick fewer.

The Japanese version of Umamusume should work but was not tested. On Linux, the extractor and free roam were briefly
tested with Wine 10.0; MP4 render and the video overlay may not work there.

## Installation

1. Copy the `Scripts` folder from `Mod Files` into your UG2 folder.
2. Unpack the `Extractor` folder somewhere outside Program Files and run `UmaExtractor.exe`.
3. Set both game folders, pick the Umas and press Extract and install. One Uma takes a few minutes, all 84 about an hour.
4. Start the game and create a new savegame. The Umas are in the car select.

Updating, settings, controls and troubleshooting are in [README.txt](docs/release/README.txt), which is also in the zip.

**Something does not work?** [Open an issue](../../issues) with the newest folder from `Scripts\NFSUmaLogs`, or the text
of the extractor's log if it is about extracting.

## No game files included

No files from Umamusume Pretty Derby are in this repository or in the release, apart from what is visible in the
screenshots. The extractor makes them on your PC from your own copy of the game.

## What is in this repository

| Folder | What |
| --- | --- |
| `UmaNFS/` | the mod itself, `NFSUma.asi` (C++, Direct3D 9). Game-specific code lives behind `game/Game.h`, UG2's in `game/Underground2.*` |
| `tools/extractor/` | the extractor: Python scripts that turn the Uma game's files into the mod's formats, and `window/`, the extractor's window (`UmaExtractor.exe`) |
| `tools/extractor/codecs/` | NFS file codecs from SSTK (TerminatorVasya) |
| `tools/hud/`, `tools/fng/` | make the HUD textures and the menu screens (`.fng`) |
| `tools/blender/` | import a model or clip into Blender for checking |
| `tools/release/` | `make_release.ps1` builds the release zip, `make_icon.py` the extractor's icon |
| `config/` | `NFSUma.ini` (player settings) and `NFSUma.data.ini` (tuning) |
| `package/Scripts/NFSUmaData/` | the shipped data: menu screens, font, the front-end texture pack |
| `docs/` | file formats, the extractor, the studio, architecture; `release/` holds the texts that ship in the zip |
| `re/` | reverse-engineering notes on UG2 and the Uma game |

## Building

Needs Windows, Visual Studio with the C++ tools (x86), the DirectX SDK (June 2010) and Python 3.11.

- `build.ps1` builds `dist\NFSUma.asi`.
- `tools\extractor\window\build.ps1` builds `UmaExtractor.exe`.
- `tools\release\make_release.ps1 -Version X.Y.Z` builds the release zip. It needs the embedded Python and the
  wheels in `_build\release_cache` (see the script's header) and vgmstream in `tools\vgmstream`.

## Credits

katboi01 (UmaViewer: the Uma file keys, downloaded at run time, and format knowledge), kairusds (umamusu-utils),
kachi-dev (uma-tools), CNA-Bld (CarrotJuicer), nlgxzef (NFSU2 Unlimiter), ThirteenAG (Ultimate ASI Loader),
MaxHwoy (Binary, DBM format reference), Jovanny Lemonad (Russo One font). Made by TerminatorVasya and Claude.

## License

The mod's own code is MIT licensed (`LICENSE`). Third-party parts keep their licenses (`THIRD_PARTY_NOTICES.txt`).
NFS Umamusume is a free fan mod, not affiliated with or endorsed by Cygames or Electronic Arts. Umamusume Pretty
Derby belongs to Cygames, Need for Speed Underground 2 to Electronic Arts.
