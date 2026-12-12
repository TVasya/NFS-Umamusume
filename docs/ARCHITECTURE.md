# Architecture

```
Uma install (user's) --tools/extractor--> assets/ (local, never shipped)
                                              |  our formats: mesh, skeleton, clips, textures (DDS)
                                              v
UG2  <--  NFSUma.asi  (render hook, skinning, animation, car-slot glue, training FE)
```

| Module | Folder | Role |
|---|---|---|
| Extractor | `tools/extractor/` (Python) | decrypt meta, read bundles, convert to our formats |
| Core | `UmaNFS/core/` (planned) | asset loading, skeleton, clip sampling, skinning: no game code |
| UG2 layer | `UmaNFS/ug2/` (planned) | hooks, drawing through UG2 shaders, car state, FrontEnd |
| RE notes | `re/` | addresses and formats with evidence |

Core stays game-agnostic so the MW / Carbon / ProStreet layers reuse it (principle: core separate from interface).
Reuse candidates: BBFM (UG2 model draw, lighting, reflections), SlayerMW (viewmodel skinning + DOOM clips),
Ug2Online (Unlimiter source, FEngLib, AnimationController, device-reset handling).

## Rule: universal structure (Vasya, 2026-11-09)
One ASI (`NFSUma.asi`) for every game, laid out like ArchieGoldmill/NFSC_CustomHud: one abstract game interface,
one class per game, picked in `dllmain` by the exe's entry point. Shared code never contains a game address.

```
UmaNFS/
  dllmain.cpp            detect game, load character, draw callback
  core/                  uma_core: formats, clip sampling, CPU skinning (no game, no D3D)
  render/                CharacterRenderer: D3D9 buffers/textures/batches (all target games are D3D9)
  game/Game.h            interface: Install(draw hook), Device, CharacterToWorld, DrawBatches(mode), SetPlayerDrivingInput
  game/Underground2.*    UG2 addresses + engine draw path (from BBFM)
  game/<MostWanted|Carbon|ProStreet>.*   later
  tests/                 coretest (offline OBJ), inputtest (UG2 input experiment)
```
Render modes (DECISIONS.md): 1 GameLit (worldbone), 2 GameUnlit (world), 3 Custom toon. Skinning is CPU for all.
