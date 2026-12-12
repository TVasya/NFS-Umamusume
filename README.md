# NFS Umamusume

Horse girls from Umamusume Pretty Derby in Need for Speed Underground 2. They are added as cars, with working
animations, outfits as customization, training instead of the performance shop, Uma opponents, voice lines, an Uma
HUD, and Uma Studio, a photo and animation mode.

**Download:** the zip under [Releases](../../releases). Installing, playing and the requirements are in its
`README.txt`, and the studio is explained in `Studio Guide.txt`.

No files from Umamusume Pretty Derby are in this repository or in the release. The included extractor makes them on
your PC from your own copy of the game.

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
