# UG2 notes (SPEED2.EXE, image base 0x400000)

Before adding anything, copy over verified addresses from:
- `L:\IDAAI\NFSMWBlenderRenderer` (UG2 model draw, Shaded shader, reflections, player car)
- `L:\IDAAI\Ug2Online\UG2-FINAL-FRAME-PIPELINE.md` (frame order, back buffer, HUD)
Every address here needs its evidence (function, bytes, or in-game test).

## Open: menus blocked without a player controller (UG2 only)
Vasya: when the player controller is taken away from the player's car, UG2 refuses to open any menus. MW does not behave
like this (SlayerMW only had the separate `EnableInput` 0x920DE0 issue). 
### Finding (IDA, 2026-11-09, static only, not yet tested in game)
IDB: `SPEED2.EXE` md5 6445adbf4e8d64be51e96a69bba168a4 (has symbols). Verify it matches the Ug2Online exe
(SHA-256 db8f7b6f... in Ug2Online/UG2-FINAL-FRAME-PIPELINE.md) before using addresses. md5 differs from the installed `K:/Need for Speed Underground 2 Online/SPEED2.EXE` (md5 59b7d600736b09c86760a2c4696e46bd). The only difference is the 4GB (Large Address Aware) patch (Vasya, confirmed in other projects), so IDB addresses apply as-is; still check hook bytes at runtime (other ASIs).

Every in-game menu key is handled inside **`Player::RacingJoyHandler(Player*, JoystickPort, JoyEvent, value)` 0x602BD0**
(fastcall, ecx = Player). Event -> action:

| JoyEvent | Action | Call |
|---|---|---|
| 189 | Pause menu | `PlayerCareerState::SetEngagingDialog(1)`, stop nitrous, `RaceCoordinator::RCPostMessage(7, port)` 0x5F41E0 (call at 0x602C62) |
| 191 | Engage mechanic / random encounter | `RCPostMessage(17, port)` |
| 192 | (free roam menu) | `RCPostMessage(18, port)` |
| 193 | (free roam menu, likely world map) | `RCPostMessage(19, port)` |
| 194 | SMS viewer | `SMSMessageQueue::SummonMessageViewer(port)` |
| 161 | Reset car | `Player::HandleReset` |
| 162 / 163-164 | Horn / nitrous | |
| 125-129 | Camera / zone | |

Gates on pause (189): not engaging a dialog already, not showcase preview mode, `sub_5F00F0(&dword_89CF48)` / `sub_5F9790`.
So pause and all free-roam menus are **not global**: they exist only while the Player object routes its joystick port
to its racing handler. Taking the controller away from the player car cuts that route, which explains Vasya's report.
Shop / tuning screens use `RaceCoordinator::RequestPause(Player::pPlayersByNumber[n]->+8)` 0x5F4230 (also Player-based).

Plan: keep the Player and its car attached (car = hidden proxy), and feed our runner movement into the car instead of
detaching input. If we must detach, forward events 189-194 ourselves: call `RCPostMessage(7, port)` etc. with the same gates.

### Dispatch (IDA, traced 2026-11-09)
There's no static table: handlers are registered per joystick port at runtime by
**`Player::SetInputMode(Player*, PlayerInputModes)` 0x605C70** (fastcall), via `AddJoyHandler(port, event, fn, ctx)` /
`RemoveJoyHandler(port, event)` / `IsJoyHandlerAdded`. The only caller of `RacingJoyHandler` is `RacingJoyHandlerBridge` 0x605C50.

Player fields: `+0x04` car, `+0x08` joystick port, `+0x10` (nonzero = no debug-cam handler), `+0x22C` (a1[139]) input mode.
Car `+0x30` (car+48) = the car's input/controller object; vtable +16 = attach(port), +20 = enable, +24 = disable.

Mode enum (matches the PLAYER_MODE_* string order and the code): 0 NONE, 1 PAUSEMENU, 2 CAR_RACING, 3 DRAG_RACING,
4 AUTO_PILOT, 5 TURRET_SELECTOR, 6 FROZEN_ZONE, 7 AI_DEMO, 8 PRERACE, 9 FINISH_RACE, 10 = (unnamed; registers 189/190/194).

| New mode | Handlers registered |
|---|---|
| 2-5 (driving) | **only if `*pRaceCoordinator == 4`**: 189 pause, 125, 188, 194 SMS, 191 engage, and 192/193 if `dword_8500D0 < 2`. Always: 181, 126, 162 horn, 161 reset, 163/164 nitrous, 127-130. Then car+48 ->attach(port) ->enable (mode 3 only if car+36 == 2; mode 4 AutoPilotOn; mode 5 adds 178/179/180, turret). |
| 6 | 189 only (pause) |
| 8 / 9 | 189/190/191 -> `sub_5FA880` / `sub_5FA900` (pre/post race) |
| 10 | 189, 190, 194 -> RacingJoyHandlerBridge |
| others | nothing (no pause) |

Leaving modes 2-5 removes all of these and calls car+48 ->disable (or AutoPilotOff for 4/5).

**What this means for us:** "taking the controller away" by changing the input mode (or anything that ends up in
SetInputMode to a mode without handlers) is what kills menus. Safe way: keep the Player in mode 2 (all menu handlers stay
registered) and disable only the car's driving input: call car+48 vtable +24 (the same "disable" SetInputMode uses), then
read our own input and drive the hidden car ourselves. Untested: the next SetInputMode(2) (after a menu, reset or race start)
re-enables car+48, so re-disable after each mode change (hook SetInputMode or check every tick).


### Main loop hook point
`0x5812ED`: E8 call in MainLoop to `sub_57EAD0` = **`int __cdecl (float realDt)`** (real time -> world ticks `dword_865140`,
`RealTimeElapsed`). Wrappers must pass realDt through: a no-arg wrapper fed garbage dt -> FPS drops and black pause
background (seen 2026-11-09). BBFM hooks the same call; chain via the E8 target read at install time.
UmaNFS (2026-11-28, studio Render > Run the world): hooks it the same way (Underground2.cpp Hook_TimeStep, only
while rendering): ticks 0x865140 / RealTimeElapsed 0x865198 set to the queued render time (<= 30 ticks a loop), World::DoTimestep
skipped when none is left; game speed 0x7A5730 set to 1 meanwhile (the studio freeze is 0).

### Input test (UmaInputTest.asi), first run 2026-11-09
Log: free roam = mode 2 with all menu handlers (189/191/192/193/194) on port 0; pause = mode 1 (handlers removed by
SetInputMode, as expected). Vasya: F9 (variant A, car input disable) works and the pause menu opens.
Second run (fixed hook): FPS and pause background normal. Variant A: car input off, menus all work, but a moving car keeps
rolling (physics still run with no throttle/brake). Variant B (SetControlMode 0): car stops, menus die (log not read: it was
opened without share mode — use _fsopen(..., _SH_DENYNO) next time).
**Decision for Phase 2b:** variant A + we write the car's velocity / heading every sim tick from the runner model
(fields: BBFM GameProfile UG2 car offsets: vel +0x70, fwd/side/up +0x90/+0xA0/+0xB0, angVel +0x110, heading +0x40C).

### Fog (from L:\IDAAI\NFSMW MapEditor\NFS_SDK\docs\UG2_PC_RETAIL_FOG_CONTRACT_20260906.md)
WORLD effect params FOGCOLOR / FOGON / FOGVALUE, value slots +0x45C / +0x484 / +0x4AC (base: eEffect or its param
table; UmaNFS picks the one with FogValue.x == 250 and logs it). FogValue = (250, 1/(250-start), min(1-f0, 0.6)).
factor = min(max((250 - viewDepth) * y, z), 1); colour = lerp(fogColor, colour, factor). FogOn = g_FogEnable 0x870CD8.
Horizon fog is a separate late screen-grid pass (0x5C7470), not per object.
- Horizon fog grid (2026-11-28, IDA): 10 x 10 vertices at FIXED depth values, row z = c - row * k
  (0x5C7651 `fmul [0x7843EC]` k = 1e-4, shared constant with 21 users; 0x5C7657 `fsubr [0x7A3C5C]` c = 0.9995, only
  here), depth tested against the world. Camera near is +188 (game 0.5), far +192. A smaller near moves the world's
  depth values toward 1, so the fog came closer: UmaNFS points both operands at its own floats and remaps them
  (z1 = A1 (1 - r) + (A1 r / A0) z, A = f / (f - n), r = n1 / n0; Underground2.cpp UpdateHorizonFog).

### World step and car controllers (IDA, 2026-11-09, static)
- MainLoop `0x581407`: E8 -> `World::DoTimestep` 0x609CE0 (thiscall World*, float dt = World::GetTimestep). Once per
  frame, skipped while paused / in replays. BBFM hooks the same call (chain via the E8 target).
- DoTimestep order: per car `car+0x2C` controller vtable+12 (AI / player controller think) -> per car `car+0x30`
  input vtable+4 -> `Car::BeginMovement` 0x5FBBE0 (saves pos +0x60 / vel +0x70 / angVel +0x110 as previous at
  +0x510/+0x520/+0x530) -> `World::DoTimestepMove` 0x5F0F00 (each active CollisionBodyList body vtable+44) ->
  `DoTimestepCollisions` -> `Car::FinishMovement` 0x604740 (accel +0x80 = (vel - prevVel)/dt, angular accel +0x120).
- `Car::SetControlMode` 0x5EBA30: car+0x24 = mode, car+0x2C = new controller (0 CarController, 1 RealController
  0x4266D0 (0x820 bytes, its +8 = RealDriver 0x320 bytes), 2 Drag, 3 RaceCar (AI), 4 Traffic, 5 Online);
  car+0x30 = controller+8 (the driver/input object), and car+0x34 (physics?) +4 = the same driver.
- Runner (UmaNFS, first test): before DoTimestep, write the forward/side rows, the in-plane velocity and remove the
  yaw angular velocity; the car's own physics keeps gravity, ground and collisions. Not yet known whether the mover keeps
  its own orientation copy (test: log desired vs actual yaw after a step).
- **Test 2026-11-09 (Vasya): writing CarState alone does nothing** (log: car speed 0, yaw fixed). CarState rows are the
  physics output. Real state: `car+0x28` movement mode (1 = PhysicsMover), `car+0x34` mover, PhysicsMover+0x20 =
  RigidBody (pos +0x20, bMatrix4 +0x30, momentum +0x70 = mass*vel, angular momentum +0xA0).
  `PhysicsMover::InitializeStateFromCar` 0x5A48A0 calls `RigidBody::SetState` 0x59B9B0 (thiscall pos, matrix =
  car+0x90, vel, angVel, out 0) then resets wheels/engine; UmaNFS now calls SetState after its writes.

### Player engine sound (IDA, 2026-11-09, static)
`CARSFX_PlayerEngine` (vtable 0x78AF30, player-only class; AI uses CARSFX_AIEngine 0x78AEE0).
`SetEngineParams` 0x474310 scales all engine-synth volumes (synth = this+176: +20/+24 attenuation -32767..0, +60, +104)
by vtable+56 = `SFX_Base::GetQ15Output(int channel)` 0x45E390 (thiscall, retn 4). UmaNFS swaps that one vtable slot
for a hook returning 0 = engine silent. Turbo (0x78AC10) / Shift (0x78ABA0) have the same slot but are shared with AI.

### Race stage / NIS (IDA, 2026-11-09, static)
`pCurrentRace` 0x890118 (Race*), first field = stage: 0 NONE, 1 FLYBY, 2 PRERACE, 3 COUNTDOWN, 4 RACING
(names: string table 0x802264 RACE_STAGE_*; Car::BeginMovement checks >= 3, FinishMovement counts distance at 4).
Intros run the car on movement mode 5 (NISMover). UmaNFS gives the runner control only at mode 1 and stage not 1-3.

### Depth of field (NIS) and our draws (IDA + OverGround UG2-FINAL-FRAME-PIPELINE.md, 2026-11-09)
DOF 0x5CCCD0 blends sharp/blurred by back-buffer alpha = sat(viewZ * FocalRange). The flush `sub_5CF420` runs all
passes of effects 0/1/4/5 only when DOF is on (`byte_8707CD`) in the main view (`*(int*)currentRenderTarget == 0`),
else pass 0 only; pass 1 writes that alpha. UmaNFS now runs the WORLD effect pass 1 over her opaque batches after
drawing her (any mode) when DOF is on. Vasya: world / toon looked blurred in NIS before, worldbone fine.

### NIS character ground shadow (IDA, 2026-11-09, static)
`CBasicCharacterAnimEntity::RenderEffects` 0x433220: ePoly quad between two character points (bone table
0x7EA1E0/E4), pushed 0.25 m along and 0.35 m sideways (flt_785C2C 0.5 / flt_785C28 0.7, x flt_784260 0.5), corners
at TopologyCoordinate::GetElevation + 0.05 (flt_785C24), colour 0xFF808080, texture CHARACTERSHADOW
(dword_827B24 from InitCharacterEffects 0x4398A0: GetTextureInfo 0x4901D0(bStringHash 0x43DB50(name), 1, 0)).
`eViewPlatInterface::Render` 0x5C7E80 -> sub_5C5580 draws at once with the current effect after sub_5BCC30(texinfo)
(binds DiffuseMap, blend / z-write from texture flags; cache dword_870940). ePoly: 4 x float4 pos, 8 floats UV at
+0x40, 4 colours at +0x60. UmaNFS draws the same quad (flat at her feet + 0.05) in the WORLD effect.
Car suspension float[4] at car+0x380 (+ = wheel up) now lowers her ground offset.
- TopologyCoordinate: ctor 0x5E0B40, dtor 0x5E0BF0 (0x31C bytes), GetElevation 0x5E7E70 (thiscall pos, TerrainType*, normal*, bool*) -> float road z. UmaNFS: her feet = road height (car body clearance differs per car), shadow corners too.

## Car types at load (Phase 3, 2026-11-09, IDA; in-game test pending)
- LoadChunks 0x577AB0 -> CallChunkLoader 0x570D70 (cdecl bChunk*) from ONE site, 0x577AC7 (E8). CallChunkLoader: registered
  bChunkLoader first, else every function of LoaderTable (0x7FA898 = LoaderCarInfo slot, Unlimiter overwrites it).
- LoaderCarInfo 0x636BE0, chunk 0x34600: CarTypeInfoArray 0x8A1CCC = (chunk + 23) & ~15, 0x890 B per type; stock loop
  limit 0x636C24 (100832 = 46 types). Unlimiter LoaderCarInfo_Hook: CarCount = (chunk size - 8) / 0x890, patches all counts.
  UmaNFS hands an enlarged copy of the chunk to CallChunkLoader (16-aligned, array at +16) = upstream of Unlimiter.
- Installed GLOBALB: 47 types (0..30 player, 31..45 traffic usage 2, 46 TBLAZER mod). CTI +0x844 usage byte.
- Car loader stall with an added type (Vasya test): CarLoader::ServiceLoading 0x63B160 -> LoadAllPartsAnims 0x61C600 finds
  the type by CTI+0xD0 (loop limit 0x61C671 = Unlimiter's count) and loads CARS\<CTI name>\PARTS_ANIMATIONS.BIN; a missing
  file never completes = the previous car stays. LoadStreamingEntry 0x494740 skips missing model hashes (not a stall).
- File imports: CreateFileA 0x7831D0, FindFirstFileA 0x783128 (no GetFileAttributes). UmaNFS redirects CARS\<slot>\ there.
- Part DB clone for a slot: 270 COROLLA parts, new type table entry 77 (stock + mods = 77 entries before).
- Customization categories (quick race / main menu customize; Unlimiter says career is not affected): Unlimiter's
  ChooseCustomizeCategory_Setup adds Body Shop / Performance / Paint / Specialties from CarConfigs, read from
  Scripts\UnlimiterData\<type>.ini in LoadCarConfigs on the car type chunk (our slots included; missing keys fall back
  to _General.ini). The mod ships package/Scripts/UnlimiterData/<slot>.ini: Body Shop = Outfit, Performance =
  Training (names via SearchForString hook, UMA_CUST_*). Icons still stock (Icons.BodyShop / Icons.Performance).
  Checked in game by Vasya 2026-11-10 (renames shown).
- Outfit list (checked in game 2026-11-10): Outfit = Unlimiter attachment 0 = slot DAMAGE_FRONT 47 (part id 32 via
  CarPartSlotMap 0x802960), listed by Unlimiter's GetPartsList (replaces 0x5449C0). PartSelectionScreen::AddCategory
  0x545700 locks a category with <= 1 part. Unlock: UnlockSystem 0x52A010 -> QuickRaceUnlocker 0x529D60, level
  (CarPart+5 >> 5) 0 = unlocked. Names: PartSelectionScreen::GetPartName 0x50E530 (attr 0x4732DA07 -> string, else
  debug name), hooked. No stock part has an empty attribute list; outfit parts use list 2 (one attribute
  F7933C86 = 1). Menu car's fitted part: FE car +0x10 RideInfo, parts at +0x590 (dword 356 + slot).
- Car names: menus use FEngSetLanguageHash(hash("CAR_NAME_<type name>")); SearchForString 0x4FF9D0 (hash in edx,
  binary search, returns char*) answers every language string; GetLocalizedString 0x4FFA80 wraps it. UmaNFS jumps in at
  its start (prologue push ebx; mov ebx,[imm32] = 7 bytes). CONFIRMED in game (results screen).
- Quick race unlock lists: start/end pointer immediates 0x529D22/0x529D2E (NA), 0x529D3B/0x529D48 (rest of world),
  rebuilt by Unlimiter (add-on car only with InitiallyUnlocked=1). AI random cars: byte lists, pointers 0x4FEBA2 (NA),
  0x4FEBA9 (ROW), 0x4FEBE0 (SUV), counts 0x4FEB9D / 0x4FEBDB (Unlimiter adds every racer with CanBeDrivenByAI).
- CTI path fields are char[32]: "CARS\<name>\GEOMETRY.BIN" leaves 13 chars for the name (15 truncated the path and the
  type vanished from car select). TEXTURES / VINYLS / PARTS_ANIMATIONS are asked for by the type's NAME folder.
- SetStockParts 0x637040: per slot FindPartWithLevel 0x61BC80 = first part with level (CarPart+5 >> 5) == 0. A slot
  needs only those (38 for COROLLA); a type whose models exist in no geometry loads fine (LoadStreamingEntry skips).
- Empty slot geometry (tools/extractor/make_slot_geometry.py): donor minus every object, 0 objects, collision pack kept
  under the donor's names: loads, races and collides (Vasya test, 14 KB file).

## Car with no models of its own = huge fps drop near it (2026-11-14, CONFIRMED in game, test copy)
Applies to any car type whose geometry gives its parts no models (our slots; also a car compiled with part names
that do not match its model names - e.g. COROLLA_* objects in a file whose parts ask for UWEEK_*).
- CarRenderInfo ctor 0x638190 (called from Car::InitRenderInfo at 0x63A5DE, thiscall cri, RideInfo*, Car*) starts a
  car-space box at CRI+0x10 (min) / +0x20 (max) = +-FLT_MAX and grows it from the bounds of the car's part models
  loaded AT THAT MOMENT. Nothing writes it later (hardware write watch). Shared models (customized rims) count when
  already streamed in, so a model-less car gets a rim-sized box or none, at random per car.
- CarRenderInfo::Render builds the car shadow's 4x4 grid from that box (0x6222CD..): empty box -> step = -inf,
  points = inf - inf = NaN. Each grid point asks GetElevation 0x5E7E70 (call 0x622587) -> NewGetElevation ->
  TopologyCoordinate::SetSectionPosition -> VisibleSectionCoordinate::FullUpdate 0x5DFEB0: a NaN point is in no
  section, so sub_5DB770 measures it against EVERY section polygon (sub_5D70D0), 16 times per car per frame.
  Profile with 3 such cars at a race start: ~85% of the game thread in 0x5D6E00..0x5D7240 + 0x43D410.
- Fix used (UmaNFS, Hook_CriCtor): after the ctor, an empty box of a slot car is set to her size. A data fix would be
  one real (tiny) model under a name the slot's parts ask for, so the box always has something to grow from.
- Not the collision: the CV / W01..W04 volumes (W = widebody hulls, not wheels) were ruled out; earlier tests that
  seemed to point there were this randomness.

## Front end (Phase 3, CONFIRMED in game unless marked)
- RenderFrontEndCars 0x630DE0 (eDisplayFrame 0x5CB36B; reflection pass (view, 1) at 0x5CABAE), returns when
  TheGameFlowManager 0x8654A4 == 6 (racing). FrontEndRenderingCarList 0x8A30F0 (bList). FrontEndRenderingCar:
  +0x08 CarRenderInfo*, +0xB64 (must be set to draw), +0x10 RideInfo copy (+0 type), +0x910 position, +0x920 body
  bMatrix4 (rows forward/side/up). 0x8A44F8 only spins the 4 wheel matrices (FERC+0x980..). Created by GarageMainScreen.
- Flush after the FE cars: 0x5CB3F8 (E8 -> 0x5CF420), main view bound: UmaNFS draws there. FE floor reflection is
  flushed by 0x5CAC2E (same as the road reflection).
- Our drawing must restore the game's vertex input (stream 0, indices, declaration): FE BACKDROP draws after our hook
  from the stream it bound before (DrawPrimitiveUP of the shadow unbinds stream 0). Shader constants alone were not it.

## Session 8 (2026-11-12): car count, frame overlay, world vertex colours (IDA + in-game checks)
- **Car type limit is 127 with Unlimiter v4**, not 255: Unlimiter writes the type count into imm8 operands
  (NFSU2Unlimiter Game.h): `cmp edi,imm8; jbe` 0x5596C9 (IceSelectionScreen::Setup), `cmp eax,imm8; jl` 0x61014E
  (GetCarTypeInfoFromHash 0x610130), 0x61C66F (LoadAllPartsAnims), `cmp ecx` 0x6372B2 (RideInfo::FillWithPreset),
  `cmp esi` 0x513D1B (BuildUnlockedCareerCarList), `push imm8` 0x5EFC59 (sub_5EFAC0). Sign-extended: 131 types ->
  -125, every lookup but the first fails -> Unlimiter+0x22083 reads [null+0x840] after profile select (CONFIRMED,
  play copy crash 2026-11-11 18:46). UmaNFS rewrites the 6 sites to jumps into imm32 caves after Unlimiter's loader
  ran (WidenCarCountCompares): 84 slots = 130 types load (CONFIRMED test + play copy). Bytes are checked first.
  QuantCarType 0x89D2DC/E0 are bytes (count, count + 1): UmaNFS caps at 254 types.
- **Frame** (sub_5D2850; OverGround UG2-FINAL-FRAME-PIPELINE.md): BeginScene 0x5D2B10, sub_5CBF40(1) FE background
  0x5D2B18, eDisplayFrame 0x5D2B55 (world, post, DOF into the back buffer), sub_5BC180 0x5D2B5A (CPU only),
  **sub_5CBF40(0) HUD / menus (cFEng) at E8 0x5D2B60**, EndScene 0x5D2B70, Present 0x5D2BE0. UmaNFS draws subtitles
  after the 0x5D2B60 call: over the HUD and DOF (CONFIRMED by Vasya). The EndScene vtable hook was dropped: in the play
  copy all 489 EndScene calls in 10 s had a non-back-buffer target, and the annihilator harness re-hooks EndScene
  every 250 ms -> our re-hook + theirs crashed the game seconds after spawn (silent, ntdll+0x57A49).
- **World vertex colours at runtime** (render-list flush 0x5CF420): lists at 0x870D30..0x8718B0 = 16 buckets x 23
  effects x 8-byte circular heads (effect i = 0x86EB28[i]); emptied while drawing. Item +0x18: list of draws. Draw:
  +0x08 strip (+0x0C index count, +0x34 u16 index pointer, CPU), +0x10 -> mesh pointer, +0x24 object matrix (to
  SetObjectParams 0x5BDDE0). Mesh: +0x18 index base, +0x28 vertices (CPU copy, uploaded to the VB on first use),
  +0x34 vertex count, +0x2C VB. Stride = eEffect +8; world = 24 bytes, float3 pos, BGRA colour at +0x0C, colour =
  2 * tex * vc (NFSMW MapEditor docs/ug2-shaders). Read before the flush runs: 353 world draws, ground found exactly at
  her feet (CONFIRMED, test copy). Mode 4 uses it.
- Secondary logos: Unlimiter asks for `SECONDARY_LOGO_<car type name>` (full name, Game.h:349); stock ones are in
  FRONTEND\FrontB.lzc (vanilla FRONTB.LZC.bacc, JDLZ): 46, all 256x64 DXT3 one level, white, ink median 160x46,
  centred (dump_secondary_logos.py).

## Performance shop (Phase 4 Training; RE 2026-11-12, Sonnet agent from IDA decompilation, not run in game)
Verified by us in IDA: BuyPerfPackage 0x54FE50 (below). Everything else from the agent's decompilation reading.
- Screens (registry near 0x7F8680: flags, name, ctor, hash):
  - "UI_ChoosePerformanceCategory.fng" 0x790478: ChoosePerfCategory (IconScrollerMenu), ctor 0x556C80, Setup
    0x5304F0 (type order 3,7,1,5,2,8,6,0,4; name/desc hashes literal), AddCategory 0x530400 (this, ePerfPackageType,
    nameHash, descHash; 0x4C-byte row: +0x0C icon hash, +0x2C text hash, +0x22 locked, +0x48 type), NotificationMessage
    0x55C520.
  - "UI_ChoosePerformancePackage.fng" 0x799CF4: ChoosePerformancePackages (0x250 bytes), factory 0x55C8D0, ctor
    0x559C90, Setup 0x556E60 (levels 1..3 from GetPerformancePackage; 0x50-byte PPPackage rows, text hash
    "PERFORMANCE_PACKAGE_%d", icon "PERFORMANCE_ICON_PACKAGE_%d", + Customize and Return-to-stock rows),
    NotificationMessage 0x561D10, DoInstallPackageThing 0x5501E0, UpdateSliders 0x54FF90. Cash shown by
    FEPrintf(.., 0xEB3A688A, PlayerCash).
  - UI_BuyPerformanceParts.fng 0x799CD8 (single parts overlay), UI_PerformanceBrandSelect.fng 0x799CB8 (brand pick).
  - Flow: CustomizationScreenManager::CalcNextScreen 0x520920, ChangeToNextScreen 0x55BD60, BeginCarCustomize 0x552CC0.
- Buying: PPPackage::React 0x559F80 (accept): installed -> "already installed"; not career (FEDatabase 0x850078 != 1) or
  already purchased -> confirm, free; career -> PlayerCareerState::GetPerfPackageCost 0x5415E0, PlayerCash >= cost ->
  confirm else "not enough money". Confirm -> DoInstallPackageThing(1) -> **BuyPerfPackage 0x54FE50** (PlayerCash -=
  cost, clamp 0, no check inside; per not-purchased part OwnedPartInventory::BuyPerfPart 0x503E10, career car +0x434
  +0x3BC += part price) -> InstallPerfPackage 0x521340 -> physics rebuild. **PlayerCash = int 0x861E74.**
- Price: PerformancePackage::GetPackagePriceOfNotOwned 0x540FE0 = sum of not-owned part prices (part+8), 90% if > 1.
- Package table: PerformancePackageList 0x8383F8, count 0x8383FC (CreatePerfPackageList 0x50002B);
  GetPerformancePackage(type, level) 0x500100, stride 0x17C: +0 type, +4 level, +8 numParts, +0xC parts (0x5C each:
  +0 part id, +8 price, +0x40.. sub-part ids, +0x54/+0x58 prerequisites).
  PerfPackagePart names from the MW headers (L:\IDAAI\nfsmw decomp PS2_types.nothpp; offsets match UG2 code):
  +0 UID, +4 LanguageHash, +8 Price, +0xC NumBrands, +0x10 Brands[8], +0x30 PhysicsWeight[4], +0x40 ReplacesUIDs[5],
  +0x54 DependencyUIDs[2]. sub_500160 sums NumBrands: 0 -> bought at once, else the brand screen (MW-derived).
- Storage: purchased bits at career car +0x590 (IsPerfPartPurchased 0x530350); installed = PhysicsUpgradeSpecification
  (0x94 bytes) at RideInfo +0x2F0, byte per part id at spec +0x50 (InstallPerfPart 0x5A6320); saved by
  PresetCarSlot::FillWithRide 0x503950 (to slot +0x2B4).
- Physics: RideInfo::RebuildPhysicsInfo 0x639CE0 -> RidePhysicsInfo::RebuildPhysicsInfo 0x5B4FC0 / 0x5B4DC0: base
  CompleatCarPhysicsInfo at CarTypeInfo +0x110 (type stride 0x890, car chunk 0x34600), BuildCarPhysicsInfo 0x5AC4F0
  applies 10 float levels at spec +0..+0x24 (WeightReduction, DriveTrain, Engine, Turbo, Suspension, Brakes, ECU,
  Tires, Aero...), MakeAccelerationTable 0x5B5AB0, performance rating / class, TuneFor* 0x5A7750..0x5A7830.
- Quick race vs career: GetPartUnlockFilter 0x50F0D0; quick race is free, gated only by unlocks.
- **Levels -> physics** (RE 2026-11-12, Sonnet agent; ComputeUpgradeLevel verified by us in IDA):
  - The 10 spec floats are an output cache: BuildCarPhysicsInfo 0x5AC4F0 memsets them and each Build* recomputes its
    level from the part flags with **PhysicsUpgradeSpecification::ComputeUpgradeLevel 0x5A6580** (this=spec, path,
    nslots, out[]): out[k] = sum of PhysicsWeight (part +0x30 + 4k, -1.0 = none) over installed parts of levels 1..3
    of that path (sub_5A61A0), clamped 0..1; returns the mean fraction; stores spec[path] = clamp01 * 3.0.
    Writing the floats directly does nothing. (a4 == 0 rebuilds flags from round(spec[i]); callers pass 1.)
  - Path = float index = package type: 0 WeightReduction, 1 DriveTrain (3 slots), 2 Nitrous, 3 Engine, 4 Turbo,
    5 Suspension (3 slots), 6 Brakes, 7 ECU, 8 Tires, 9 Aero (2 slots).
  - Builders (WeightReduction 0x5A6B50, DriveTrain 0x5A6BD0, Engine 0x5A6D00, Turbo 0x5A6E30, Suspension 0x5A6FA0,
    Brakes 0x5A7140, ECU 0x5A71C0, Tires 0x5A7360, Aero 0x5A74A0, NOS inline 0x5AC56B) mostly lerp/add linearly toward
    the car type's full-upgrade values (CompleatCarPhysicsInfo): fraction 1 = fully upgraded car, so fractional values
    interpolate. Stepped: ECU table (round level), gearbox table (DriveTrain slot 2, rounded), Aero (from the mean
    of weight/suspension/tires when visual aero is not hooked to physics, 0x5AC5E6).
  - Junkman flags spec +0x28..+0x48 (ApplyJunkmanUpgrades 0x5997E0) are separate.
  - Hook for Training: detour ComputeUpgradeLevel and, for an Uma slot's ride, return our fraction t (0..1) per
    path and fill out[] with t. Quantized alternative: InstallAllPerfParts 0x5A64A0 (spec, level 0..3, path) before
    RideInfo::RebuildPhysicsInfo(ri,1,1,1,1). Open: tell an Uma ride's spec apart inside the detour (spec address
    -> RideInfo -> car type), NOS decompile may lack a *frac (check disassembly at 0x5AC56B).
- **Profile save** (RE 2026-11-12, Sonnet agent; fixed size verified by us: GetUserProfileSaveSize 0x5B9680 = 1086,
  sub_52A440 = +53844 = 54930):
  - File <Game>\SAVEGAMES\NFS Underground 2\<name>\<name>, 54966 bytes = 36-byte header (magic 0x4D433032, size,
    3 CRC32s, MSB-first poly 0x04C11DB7, table 0x8145E0; version 269) + 54930 data. Agent reproduced the CRCs in Python.
  - Save: FEPkgMemcardScreen::DoSaveFlow 0x4E8D30 -> sub_4D9B80 (SaveUserProfileToBuffer 0x52A280, writer sub_6FCE82).
    Load: MemoryCard::Load 0x4C5F20 -> reader sub_6FD2F6 (exact length, magic, CRCs) -> completion sub_4A9850
    (version 269 AND size == 54930, else "corrupt save") -> deserializer 0x5344D0 (PlayerCareerState::LoadFromBuffer
    0x529230). Delete 0x4C5FD0 (thiscall card, name; retn 4; hooked s21: our training file goes too), List 0x4EB840. Dirty check IsDirty 0x52A4C0.
  - Active profile name: string at 0x83A9E0 (FEDatabase 0x83A9D0 + 0x10, 32 bytes).
  - Data is a hand-packed stream: 48 FECarRecords, 20 tuned PresetCarSlots (0x434 each, car type as name hash at
    +8), 5 career cars, career state, fixed blocks, 51-byte tail, six 181-byte records.
  - No room: a bigger file is rejected (exact size); spare bytes are 8 in the tail or a few per tuned-car slot (20
    max, tied to tuned cars, not to Umas). **Decision (Vasya's rule): training goes in our own file per profile.**
    Not under SAVEGAMES\NFS Underground 2\ (the profile list may take a folder there for a profile; unchecked).
- **Category screen (verified by us in IDA 2026-11-12)**: ChoosePerfCategory::Setup 0x5304F0 = 9 fixed
  AddCategory(this, type, iconHash, textHash) calls (then "start tuning" row in career); AddCategory 0x530400 makes a
  0x4C-byte PerfCategoryThing (vtable 0x79B5AC, +0x0C icon hash, +0x2C text hash, +0x22 locked from perf unlocks,
  +0x48 type). PerfCategoryThing::React 0x53B770 (vtable slot 1): on accept 0x0C407210 sets global `type` and plays
  the FEng script to the packages screen.
- **Custom screen recipe from UG2 Online** (Vasya's L:\IDAAI\Ug2Online, client\src\browser.cpp; agent summary):
  replace a stock .fng by name in the FEng chunk loader (fn pointers 0x7FA8BC loader / 0x7FA94C unloader, chunk
  0x30203, package name at data +40), repurpose a stock ScreenFactoryData entry (7 dwords: name, create fn, ?, flags
  incl. help-bar bits) with own create fn (game malloc 0x575620, MenuScreen ctor 0x551DE0, copied vtable: slot 0
  dtor, slot 2 React), enter with FEngSwitchPackages 0x537980 (cdecl from, to, 0). React messages: tick 0xC98356BA,
  accept 0x0C407210 / 0x406415E3, back 0x911AB364, up 0x72619778 / down 0x911C0A4B (each arrives twice, drop within
  60 ms). Text FEPrintf 0x537B80 (pkg, FEHashUpper(obj), fmt...), FEngSetTextureHash 0x495430, FEngSetVisible
  0x495520 / Invisible 0x4954E0, sounds MakeFrontendSound 0x50D180 (0 up 1 down 4 accept 5 back 7 locked).
  .fng authoring: tools\fng_extract.py + FEngCli decompile/compile JSON (FEngLib-master), clone objects with new
  NameHash = FEHashUpper(name), unique Guid, "$id" stripped; draw order is Z, not file order. No GenericDialog use
  there (the perf shop's PPPackage::React 0x559F80 shows the game's ShowOk / ShowTwoButtons dialogs).
- **Per-car storage** (RE 2026-11-12, Sonnet agent, IDA + GLOBALB.BUN parse; not run in game):
  - Free bytes in PhysicsUpgradeSpecification: junkman dwords 15 (+0x3C) and 19 (+0x4C) are never read by
    Apply/RemoveJunkmanUpgrades 0x5997E0 / 0x599D90 (writers not fully enumerated); part flags +0x71, +0x72
    (UIDs 33, 34 are in no package, ReplacesUIDs, DependencyUIDs or tuning table). ~10 bytes, not contiguous. Floats
    +0..+0x27 are wiped and rebuilt; other junkman dwords are live booleans. Network / replay pack these as 1 bit.
  - Spec copied verbatim: FillWithRide 0x503950 (ride +752 -> slot +0x2B4), FillRideWith 0x503880 back; the 20
    tuned slots (0x41C copy) and 5 career cars (0x418 copy) carry it in the profile save; no validation on load.
    Stock FECarRecords (48) have no spec.
  - No "save as new tuned car?" prompt: BeginCarCustomize 0x552CC0 makes the tuned slot up front from the stock car
    (AddNewTunedCar 0x52A710, flag gCarCustomizeManager +0x1242); leaving, MaybeCommitChangesToCarStable 0x521100
    compares stock vs slot with AreRideInfosDifferent 0x50E900 (register args ebx / edi; compares computed
    CarPhysicsInfo + 170 part pointers, NOT the spec) and wipes the new slot if equal -> spec-only data is lost.
    IsDirty 0x52A4C0 does see spec bytes (they are in the serialized slots).
  - Pointers: gCarCustomizeManager 0x838980; working ride gTheRideInfo 0x8392C0 (= manager +0x940, spec 0x8395B0);
    slot *(0x8389AC) (spec slot +0x2CC). Race: ride = *(Car +0x10), spec ride +0x2F0; PlayerCarUpgradeSpecs 0x8900E8
    (set by Car::ChangeCarType 0x601110, = ride +752); the race ride is a copy (changes there are not written back).
- **Stat bars / packages for the Training UI** (RE 2026-11-12, Sonnet agent, IDA + FrontB.lzc scan; not run):
  - All packages in FRONTEND\FrontB.lzc (installed copy decompressed; vanilla .bacc is JDLZ): UI_QRCarSelect @7435520,
    UI_ChoosePerformanceCategory @7872736, UI_ChoosePerformancePackage @7901440 (ordinary 0x30203 chunks: the
    Ug2Online by-name loader swap 0x7FA8BC should work; not traced).
  - Category screen: no stat widget (title 0x42B0 + icon scroller), drawn over GarageMain.
  - Screens with the ACCELERATION / TOP SPEED / HANDLING bars: UI_QRCarSelect + UI_OLCarSelect (create 0x4FC190,
    UIQRCarSelect, cSliders at +0xD8/+0x11C/+0x160, UpdateSliders 0x497CD0 at the RefreshHeader tail 0x4B2855),
    UI_CareerCarLot (0x4FC0B0), UI_CareerCarSelect (0x4FC110), GarageMain (StatisticsBar, UpdateCarStatisticsBars
    0x4C1BA0), UI_ChoosePerformancePackage (PerfSlider vtable 0x79AE30 at +356/+432/+508, InitSliders 0x547A00,
    UpdateSliders 0x54FF90; *_preview / *_end_cap delta with TOGREATER / TOLESSER scripts, Draw 0x527170).
  - cSlider (ctor 0x4FF430, vtable 0x78F544, 0x44 bytes; Init 0x540C10 by FEHashUpper of names accel_backing /
    _handle / _cur, top_speed_*, handling_*): +8 pkg, +12 backing, +16 handle, +20 FEString, +24 cur, +36 max, +40
    min, +48 value, +60 width; SetCurValue 0x4FF550 (thiscall, float 0..1, clamped), draw = vtable slot 6.
  - Ratings: RidePhysicsInfo::GetAccelRating 0x5B53A0 / GetTopSpeedRating 0x5B6A20 / GetHandlingRating 0x5B5490
    (thiscall this = ride +0x10, float 0..1 in ST0) - one detour covers every screen.
  - Labels are static .fng text (change by .fng edit or FEPrintf / FEngSetLanguageHash at runtime).
  - Unlimiter: FNGFix off (and only UI_GenericParts_Browser); PresetCars (off) hooks 0x4EED10 and 0x4B2855 and uses
    objects OL_CarMode_Group, carselect_category_label, racemode, racemodevalue: keep them in an edited QRCarSelect.
- Training hook ideas: reuse ChoosePerformancePackages for an Uma slot with our own rows (5 stats instead of
  categories), charge via PlayerCash 0x861E74, apply stats by writing the spec's float levels (+0..+0x24) before
  RebuildPhysicsInfo. Open: where the current category is set (PerfCategoryThing::React), sub_500160 (brand screen
  count), dword_83898C values, float level ranges.
- **Stat bars, verified in game 2026-11-13** (session 10): FEng package loader 0x51BD30 / unloader 0x5425A0 (cdecl
  chunk; both start 56 8B 74 24 08 8B 06), detoured at entry. FEngSetVisible 0x495520 / FEngSetInvisible 0x4954E0 are
  cdecl (package name, object hash). Group visibility does not reach children. UIQRCarSelect::UpdateSliders 0x497CD0
  (this +4 pkg, +0x58 SelectableCar; QR + online). UICareerCarLot::RefreshHeader 0x4AFE00 (car +0x58),
  UICareerCribCarSelect::RefreshHeader 0x4B0140 (car +0x54). cSlider margin = 46/256 of the backing width.
  ChoosePerfCategory: AddCategory locks a row via UnlockSystem::IsPerfPackageUnlocked (call 0x530457, cdecl filter,
  type, level, car); dword_83898C = BeginCarCustomize entry point (career: 1 -> unlock filter 2). DialogInterface::
  ShowOk 0x558390 sends 0x34DC1BEC (OK) / 0xB4EDEB6D (cancel); the category screen reads 0x34DC1BEC as "to dyno".

## In-game HUD packages (RE 2026-11-13, Sonnet agent)
IDA only, nothing run in game. "unverified" = read from decompile, not tested. Names are IDB symbols.

### 1. How HUD_SingleRace.fng is pushed / popped
- `Player::Player` 0x5F1670 (thiscall; this, joyport, playerNo) picks the package name (HUD_SingleRace.fng 0x799EDC, HUD_Drag.fng, HUD_Drift.fng,
  HUD_Short_Track.fng, 2-player "2PHUDTop_*"/"2PHUDBot_*") and does `new FEngHud(name, playerNo)` (malloc 0x88, stored at Player dword 617).
  One FEngHud per Player, created when the Player is created (race/world start).
- `FEngHud::FEngHud` 0x4F8BF0 (thiscall): first `FEngShowPackage(name, 0, 0, 0)` 0x555F10 (cdecl: pkg, afterPkg, ctrlMask, int)
  -> `cFEng::Pusher(pInstance, flags 0, ...)` 0x555D00 -> `FEngine::PushPackage` 0x555860. Then it news every element (Tachometer ctor 0x4F5100,
  NitrousGauge 0x4F6A90, LapCounter, RacePosition, Countdown, minimap ...); each finds its objects by `FEHashUpper(name)` with
  FEngFindImage/FEngFindString(pkg, hash) and keeps the FEObject* in its own fields.
- Per frame: `Player::UpdateHud` 0x600590 -> `DetermineHudFeatures` 0x600090 (64-bit mask in edx:eax, call at 0x600595) -> if changed
  `FEngHud::SetHudFeatures` 0x4CA090 (mask delta -> `HudElement::Toggle` 0x4C6690 per element) -> `FEngHud::Update` 0x4EC5A0
  (calls element Updates, e.g. `Tachometer::Update` 0x4C68D0, `NitrousGauge::Update` 0x4C7B20).
  Tachometer element mask = 0x10000060 (bit 6 = 0x40): clearing bit 6 hides it and Tachometer::Update's mask test skips its writes.
- Pop of the HUD: not traced (FEngHud dtor / world unload; unverified). Pop API: `FEngPopPackage` 0x5379A0 (cdecl, name) -> `cFEng::QueuePopPackage`
  0x51CC00 (sends msg 0x90CA113D to the package, then FEngine::QueuePackagePop).
- Query: `FEngIsPackagePushed` 0x52CF60 (cdecl, name); `FEngFindPackage` 0x52CEF0 (name -> FEPackage*); `FEngFindScreen` 0x51BD10 (name -> MenuScreen* =
  FEPackageData+20, 0 if none); `cFEng::IsPackageLoaded` 0x519E50.

- NitrousGauge (session 12, used): ctor 0x4F6A90 called from the FEngHud ctor at 0x4F8E6C (thiscall: pkg name, int).
  +0x20 NOS_LINE, +0x24 NOS_GAMEBREAKER (the bar shown), +0x28 NOS_MASK (rotated to the level); colours ARGB +0x2C / +0x30
  applied each frame by FEngSetColor in NitrousGauge::Update; GetNosPercentageLeft call 0x4C7B45.
  Textures: NOS_FILL = TACH_NOS_BACKING, NOS_LINE = TACH_NOS_ALPHA (FrontB.lzc, additive), NOS_GAMEBREAKER = TACH_NOS
  (GLOBAL/InGameRace.bun, DXT1, alpha_blend 6, rendering_order 1, apply_alpha_sort 1, record 0x08..0x14 =
  010000000500000006000000). Blend 6 is what the mask cuts: a replacement without it never drains.
  FEImage: texture hash +0x24; image data obj+0x2C (centre +0x1C/+0x20, size +0x38/+0x3C). FEngFindImage also at 0x537A60.

### 2. Making our package resident
- Packages are chunk type 0x30203 (header magic dword at data+0 = -412203706, version at +16 >= 0x20000, name at data+40) or 0x30210 (hash at +8).
  Loader `LoaderFEngPackage` 0x51BD30 (cdecl, bChunk*; returns 1) -> `sub_51BCA0` -> `sub_51B8E0` builds an FEPackageData (vtbl 0x79B15C;
  +16 chunk, +12 data, +32 ScreenCreateData via FindScreenCreateData(hash)) and links it into `gFEPackageManager`.
  `FEPackageManager::FindFEPackageData` 0x51BB70 (thiscall; name, strips path, FEHashUpper compare) is the by-name lookup.
  Nothing ties packages to FrontB.lzc: ANY chunk handed to the loader becomes known by its name.
- `FEngine::PushPackage` 0x555860 first looks the name up among loaded packages (path-stripped); only if absent it calls a resource provider
  (FEngine+268 vtable slot 0, "name -> buffer") and `FEngine::LoadPackage`. So a not-resident name MAY load from disk (provider unverified).
- Recommended: build a bChunk (id 0x30203, size, UMA_HUD.fng body) in permanent memory (FEPackageData keeps +16/+12 pointers) and call the ORIGINAL
  loader 0x51BD30 on it (we already detour it). Redo after every world/chunk unload (unloader 0x5425A0 frees what it owned).

### 3. Primitives that drive a package (cdecl)
- Find: `FEngFindImage(pkg, hash)` 0x4953E0, `FEngFindString` 0x4953C0, `FEngFindObject` 0x4953A0 (name variants; hash variants nearby); hash =
  `FEHashUpper(const char*)` 0x505450. Cache the FEObject*. Object type at +24 (2 = FEString).
- Text: `FEngPrintf(FEString*, fmt, ...)` 0x537BE0 (speed "%3d", gear "%c", units via GetLocalizedString); by name `FEPrintf(pkg, objHash, fmt, ...)` 0x537B80;
  localised: `FEngSetLanguageHash` 0x495460 / 0x495490 / 0x50C900 (FEString*, hash).
- Rotation: `FEngSetRotationZ(FEObject*, float)` 0x51CED0 (Tachometer passes the CalcAngleForRPM 0x4AA0E0 result).
- Visibility: `FEngSetVisible(FEObject*)` 0x50CA50, `FEngSetInvisible(FEObject*)` 0x50CA00, `FEngIsVisible` 0x50C9E0; by (pkg, hash) 0x495520 / 0x4954E0.
- Colour: `FEngSetColor(FEObject*, u32 ARGB)` 0x51D7F0 (RPM lamps, gear colour); `FEngGetObjectColor` 0x50CCC0.
- Geometry / fill: `FEngSetSize(obj,w,h)` 0x50CB00, `FEngGetSize` 0x51D730, `FEngSetTopLeft` 0x51D380, `FEngSetCenter` 0x51D4D0,
  `HudElement::SetHorizontalBarValue` 0x4C67E0 / `SetVerticalBarValue` 0x4C66F0 (FEImage*, 4 floats, bool: meaning unverified). TACH_FILL / NOS_FILL
  are FEImages. Tachometer fields: +48 needle, +52.. RPM lamps, +80 dial image, +88 speed string, +92 units, +100 gear string, +120 shift light.
- Texture: `FEngSetTextureHash(FEImage*, hash)` 0x50C990. Script: `FEngSetScript(pkg, objHash, "name", restart)` 0x537C00 and
  `FEngSetScript(FEObject*, name, restart)` 0x51CF70 (finds script by FEHashUpper(name) in the object's list at +76).
- Text storage: sub_537B30 formats into a shared 1024-byte buffer at 0x864218 (FormatMessage) and COPIES into the FEString (sets flag +28 |= 2),
  so nothing needs to stay alive; cap about 1023 chars (exact limit unverified).

### 4. Draw order
- `cFEng::Pusher` 0x555D00 (thiscall this = cFEng::pInstance; stack: flags, pkg, refPkg, ctrlMask, int) keeps a level-sorted list (cFEng+16 head / +20 tail;
  `ResyncSortingLevels` after each push). flags: bit0 queued push, bit4 modal; (flags&6): 0 append, 2 / 4 place next to refPkg found by
  `FindInLevelSortingList` 0x51CCD0 (4 falls back to tail if absent), 6 = after the last node with flag 8.
  `FEngShowPackage(name, refPkg, ...)` uses flag 4 when refPkg != 0, so `FEngShowPackage("UMA_HUD.fng", "HUD_SingleRace.fng", 0, 0)` sits next to the stock HUD.
  Over or under the HUD is UNVERIFIED: test in game; fallback is push order. All pushed packages draw over the 3D world (HUD pass at 0x5D2B60).

### 5. "EA TRAX" song popup = Chyron (closest model)
- Packages "Chyron_IG.fng" (0x790B28, gameplay) / "Chyron_FE.fng" (0x790014, frontend). EA_Trax_Jukebox*.fng are only the options-menu jukebox screens.
- `SummonChyron(artist, title, album)` 0x4AC950 (cdecl, 3 char*): name = TheGameFlowManager==3 ? FE : IG; if not `FEngIsPackagePushed(name)` ->
  `FEngPushPackageSpecial(0xE, name, 0, 0, 0)` 0x555F50 (cdecl, = Pusher flags 0xE: immediate push, sorted after the flag-8 package); then
  `FEngFindScreen(name)` -> `Chyron::Start(screen, a, b, c)` 0x4AC880 (thiscall): `Chyron::findScript`, `FEPrintf(pkg, 0xF5387816 / 0x11DB9E17 / 0x48097852, text)`
  for artist / title / album objects, `FEngSetScript(pkg, 0x47FF4E7C, script string @screen+88, 1)` = show animation, screen+84 = 1,
  screen+76 = RealTimer, global dword_8364E0 = active chyron.
- Time-out: `sub_4CB1D0` 0x4CB1D0 (thiscall, per frame): if started and (RealTimer - start)*k > flt_78E09C + flt_78E0A0 then +84 = 0, `FEngPopPackage`;
  before that it first plays the hide script (screen+92) once (+85 flag). A new song pops the old one first (`sub_4AC9F0` 0x4AC9F0). Driven by the jukebox
  `sub_47B080` / `sub_47AF90` (Songs table 0x7ECD80, 16-byte rows artist,title,album,?).
- Template for us: push when needed, FEPrintf text by object hash, FEngSetScript on a group object for fade in/out (scripts authored in the .fng), pop after a timer.

### 6. Answers for UMA_HUD + subtitles
(a) Several packages coexist on the stack (HUD_SingleRace + Chyron_IG already do; every Pusher call appends a sorted entry), so two own packages are
possible. One package UMA_HUD.fng with HUD objects plus a subtitle group is simpler (one load, one sort slot); fade the subtitle group with a script
(group visibility alone does not reach children, session 10 note).
(b) Long text: FEngPrintf / FEPrintf copy into the string (buffer ~1024, no lifetime issue). Wrap / max-width fields of FEString not located: either author a fixed-width
wrapped text object (unverified it wraps) or split into 2-3 string objects ourselves (safe). Fade: FADEIN / FADEOUT scripts on the group, trigger with
`FEngSetScript(pkg, hash, "FADEOUT", 1)` like Chyron.
(c) Recommended push: make resident (sec. 2) -> `FEngShowPackage("UMA_HUD.fng","HUD_SingleRace.fng",0,0)` (or `FEngPushPackageSpecial(0xE,...)`) once the Player's FEngHud
exists (check `FEngIsPackagePushed` in a hook on UpdateHud 0x600590 / after FEngHud ctor 0x4F8BF0) -> cache FEObject* by FEHashUpper -> drive from our tick ->
`FEngPopPackage` on race end / world unload. Disable stock tach via DetermineHudFeatures bit 6 as planned.

## Native subtitles: UMA_HUD.fng (session 13, checked in game in free roam)
- Package from tools/hud/make_subtitle_fng.py (Chyron_IG.fng as template), loaded by our Hook_FEngLoad right after the
  stock Chyron_IG / Chyron_FE chunk (same loader 0x51BD30) and unloaded with it. Pushed with FEngPushPackageSpecial
  (0xE, name, 0, 0, 0) 0x555F50 only while !FEngIsPackagePushed (Pusher allocates a sort node per call). No
  ScreenFactoryData entry is needed (ScreenFactory 0x50B790 just returns; no MenuScreen).
- Every object MUST have an INIT script (id 0x1744B3): FEPackageReader::ReadObjectChunk 0x555671 picks it as the
  current script with no null check (fault at 0x55568D). Its colour track base key is re-applied by the engine each
  frame (FEngSetColor still wins when called every frame), but a base alpha of 0 left the package invisible: keep 255.
- FEObject: +0x0C guid, +0x10 name hash, +0x18 type (1 image, 2 string), +0x1C flags (bit 0 hidden, 0x400000 changed),
  +0x24 texture / font hash, +0x2C data: +0 colour 4 x u32 (b, g, r, a), +0x10 pivot, +0x1C position xyz, +0x28
  rotation quat, +0x38 size xyz (string: scale); image UV at +0x44..+0x50. FE space 640 x 480, origin at the centre.
- FEString: +0x64 wchar_t* text, +0x68 BufferLength, +0x6C Formatting (0 left), +0x70 Leading, +0x74 MaxWidth (game
  wraps at spaces when != 0). FEngPrintf truncates to BufferLength-1 when it is < 1024.
- Fonts: FindFont(hash) 0x51BD70 (hash = FEString +0x24); FEngFont::GetLineWidth 0x50BCE0 (thiscall: wchar_t*, flags =
  FEString +0x1C, maxWidth 0, bool* wrapped; st0, one line), GetTextWidth 0x50BEC0, GetTextHeight 0x50BF40; font +0x24
  line height (ConduitMdITC_TT21i: 32).
- Render gates (FEngine::Render 0x536520, cFEng::BeginPackageRendering 0x51C690, sub_51A970): package data +0x1E word
  != 0, object alpha != 0, pivot z + position z > 0, flags bit 0 clear.
- Texture of our images set at runtime (FEngSetTextureHash 0x50C990, bStringHash("UMA_SUBBOX")): the package's
  resource request ID hash is not reproduced by FEngCli.

## Voice events (session 13, checked in game by Vasya)
- Races only: dword_89E7B0 = race type, 0 = free roam (free roam also runs SetRaceStage 3 -> 4).
- NIS start 0x43B8E0 (stdcall, 4 args, returns scene or 0); return address 0x43B998 = race intro (sub_43B930 from
  RCStatePreRace), 0x43BB08 = ending NIS (CAnimManager::EndNIS_SafeUpdate). A restarted race skips the intro NIS.
- GO: Race::SetRaceStage 0x5FC900 (thiscall Race*, stage), stage 4 once per race.
- Finish: Race::FinishCar 0x606CB0 (thiscall Race*, idx, place override, bool, reason; retn 0x10), once per racer;
  racer r = Race+0xBD0[idx], after the call: place byte r+12, reason word r+16 (0 = refused), player when
  [[[r]+20]+4] == 1.
- New SMS: SMSMessageManager::Update 0x4DB8C0 calls EventIndicator::AddEvent 0x4C9170 (thiscall, type 0x13, count)
  at 0x4DB8F6 only when the mailbox unread count (0x860A60 +0x1404) rises: the HUD notice, fires for every kind.
  SMSMessageQueue::AddMessage 0x5295F0 (thiscall, SMSMessageData*; scripted / story mails) and sub_529670 (generic)
  miss Ug2Online's later SMS: hooked for the log only.

## Drag (session 15, IDA + test copy)
- Drag = `Player::DragPilotOn` 0x5F3010 -> `Car::SetControlMode(car, 2)` (car+0x24 = 2): DragController 0x4299C0 with a
  `DragDriver` (ctor 0x427F20, vtable DragDriver::vtbl) built on `PsychoDriver` (the AI driver) + a RealDriver part at
  +1136 (0x470). `DragDriver::Drive` 0x4220A0: sub_421030(dt) (Psycho steering along the lane, unverified), the
  RealDriver's Drive (+0x470 vtable+4), then SetBrake / SetEBrake / SetThrottle from floats at +0x684 / +0x680 / +0x67C.
- UmaNFS (session 15): PlayerMotion.laneSteered = control mode 2; the runner then follows the car's yaw, keeps the
  car's input on (lane changes) and DrivePlayer keeps the yaw rate. Result (dev drag 4201, autorun W): she runs
  straight in her lane at ~142 km/h, but a 0.4 s steer left through the game's input changed nothing (heading and
  line exactly the same; answered below: lane changes are separate drag joy events, not steering). Was open: does the drag driver change lanes at all with our input (JoyHandler / lane target),
  what turns the car (steering -> wheel angle -> physics, which our velocity write may cancel), and where its lane
  target / offset lives (to move her ourselves if needed).
- Lane changes (session 16, IDA + auto-test): the drag joy handler is `0x4102B0` (cdecl: port, event, pressed, ctx =
  DragDriver; no static callers, registered at runtime). Events 184 / 186 = left (digital / analog), 185 / 187 = right;
  DragDriver +0x790 / +0x791 = held flags. It writes the DragController (`car+0x2C`, ctor 0x4299C0, vtable off_785518):
  +0x7B4 request (0 left, 1 right while held; 2 = none, ctor default, set on release with byte +0x774 = 1), +0x7B8 /
  +0x7BC lane range (255 = none), +0x7C0 "changing". `DragController::Think` 0x42DF10 turns a request into a range
  (sub_40F4A0 = current lane; left -> [cur..5] after sub_41D720(-4), right -> [2..cur] after sub_41D720(4)), clears it
  once FuturePoints::GetDL is near 0. The DragDriver then steers to that lane (car yaw), which our runner follows.
  UmaNFS writes the same fields from her A / D (Game::SetLaneChange). Auto-test: left gave yaw 2.51 -> 2.54 -> 2.52,
  right 2.51 -> 2.40 -> 2.61 -> ~2.5 (a few seconds of wobble, speed dipped to 125-133 km/h), race finished.
  The replay snapshot of the controller (0x42BFE0) stores these fields, so replays should keep her lane changes.
  Vasya (in game): changes worked but were slow, overshot and could scrape the wall; the cars slide over quickly.
  Cause: DrivePlayer replaced the whole horizontal velocity by heading x speed, killing the tyres' sideways slide, so
  the driver had to turn her nose to move across. Keeping the tyres' sideways velocity was still slow (Vasya; log:
  only 0.1-0.9 m/s sideways while the driver steered -650..+340), and the car's nose swung 2.51 -> 2.39 -> 2.52,
  which alone pushed her ~8 m sideways and back (the "keeps going and climbs the wall" on curves).
  Now (auto-test, 4201): heading = the lane rail = direction of the road node the DragController holds (+0xC; int16
  x / y at +24 / +26, position floats at +0 / +4, ~50 m apart; same as the lane finder sub_40F4A0), smoothed, flipped
  if against the race; no spin; sideways speed = DragDriver steering (int16 +0x1E0, + = left) x 0.008 m/s, cap 5,
  blend 0.2 per step. A change (~4.2 m lane) takes ~1.25 s and settles with no swing back. Curves not tested yet.
  Other fields seen: lane target = lane index from sub_40F4A0 (lateral offset vs lane offsets sub_401C40(n), lanes
  2..5, +4 in drag); DragDriver +0x264 / +0x26C points (+0x7C, +0x5C, +0x30) are small normalised errors, not metres.
- Drag failures (session 16, IDA): `Race::Update` 0x6079E2 (drag only, loop over racers at Race+0xBD0) finishes a
  racer via 0x606CB0 with reason 9 = RACING_CAR_DRAG_TOTALLED when car+0x964 != 0 (read 0x607A0A), and reason
  8 = RACING_CAR_DRAG_BLOWNENGINE when car+0x28 == 1 and sub_5942C0(engine) (engine = mover car+0x34 -> +0x48) says
  heat +0x8C == 2.0 (flt_7A1910). Heat: Car::GetEngineHeat 0x5ECCD0 (clamped 0..1 for the gauge);
  PhysicsMover::TuneBoostAndDampers 0x5A49A0 parks it at -1 outside drag, keeps it >= 0 in drag. Totalled:
  Collision::CheckForWildCollision 0x59FB70 sets car+0x964 = 1 (0x59FC61) in drag when the hit speed >= 30
  (flt_7A186C) or the car is flipped (orientation +0x38 < -0.5). Strings: finish reasons table 0x80222C.
  UmaNFS (Game::SetPlayerRunnerRules): heat = -1 and car+0x964 = 0 every runner step, plus a jump at 0x59FC53 that
  skips the flag for the player's car (AI keeps it). Not yet checked in game.
- Holding throttle through the countdown gave HEAD START; the drag tach still shows the car's gears and RPM.
- Auto-test input: Scripts\NFSUma.autorun (W S A D F) holds her keys while the file exists.

## UnloadMemoryFile crash with the 4GB patch (session 16, crash dumps + IDA)
- Symptom: rare crash going into a race (seen loading drag, 2026-11-10 twice and 2026-11-15): Ug2Online CrashDumps log
  "Breakpoint exception at 0x004405A9", backtrace 0x488D91 (sub_488D60) <- 0x48D35F (eStreamPackLoader::UnloadStreamingEntry).
- 0x4405A9 is the `int 3` in `UnloadMemoryFile` 0x440540 when a block's header byte [hdr+9] != 0x22.
- Before that it looks the block up in `MemoryPoolOverrideInfos` 0x82802C (8 slots; set by sub_43CB00) with SIGNED
  compares: `cmp edi, ecx / jl` 0x44055E (start), `cmp edi, esi / jl` 0x440567 (end).
- The only override pool is the track streaming pool: `TrackStreamer::InitMemoryPool` 0x5E4E70 (from
  RegionLoader::FinishedLoading) bMallocs ~117 MB (TheTrackStreamer 0x88EB00: +1692 start, +1696 size 0x7530000) and
  sub_5E4B70 registers it. All three dumps: pool 0x7FFFE080..0x8752E080 (across 2 GB, LAA exe), freed block 0x87518A00:
  inside the pool, but negative as int, so it was treated as a main-heap block -> garbage header -> int 3.
- Fix (UmaNFS FixPoolRangeCompares, at Install): both jl (7C) -> jb (72), bytes checked first. Our models raise memory
  use, which makes the straddling pool more likely; stock UG2 + 4GB patch can hit it too.

## Other crashes seen 2026-11-15 (test copy CrashDumps; not explained yet)
- 0x5E69AA (sub_5E6980, called on a track section load: 0x5E78A0 <- chunk loader): AV reading [entry+0x14]+8. The
  list at 0x88F748 / 0x88F74C holds every TopologyCoordinate (ctor 0x5E0B40 links it; sub_5DC9C0 relinks); +0x14 points
  at section data. One entry pointed at released memory: an owner freed without unlinking, or a pointer into an
  unloaded section. Also on the main install 2026-11-11 and 11-12 (before AI Umas / drag work), and 17:50 today.
  UmaNFS's chunk loader hook (Hook_CallChunkLoader) is on that stack only because every chunk passes through it.
- 0x5F46FD (Car::SetMovementMode 0x5F46A0, at race start, 17:19 today): car+0x34 (mover) = 0x1D6C6F6F ("ool" text),
  so the car's memory was overwritten or reused. Hardening: SetPlayerRunnerRules now writes into the car only in a
  drag race (control mode 2), not every step, since PlayerCar() can be stale while a race unloads. Cause not proven.
- 0x50388F (PresetCarSlot::FillRideWith, 13:03 today, at boot): null CarTypeInfo (+0x840) = the known FastTest dev
  boot quirk for car types >= 63 (session 15).

## Drag HUD (session 16, IDA + auto-test)
- HUD bits: DetermineHudFeatures 0x600090 -> sub_5F32A0: tach bit 6 (sub_5EA930) + bit 29 (0x20000000) in drag
  (byte_89E7D8 || g_tweakIsDragRace 0x890108). FEngHud ctor 0x4F8BF0: drag -> DragTachometer (ctor 0x4F6500, Update
  0x4C7090; else Tachometer). NitrousGauge (Update 0x4C7B20) and EngineTempGauge (Update 0x4C7AA0) are shared; in drag
  NitrousGauge draws its +0x20 image as a vertical-bar arc (HudElement::SetVerticalBarValue 0x4C66F0, thiscall, 6 stack
  args, ret 0x18) and never colours it.
- Drag textures (GLOBAL/InGameDrag.bun, exported by tools/hud/export_drag_stock.py): ChooseLoadableTextures 0x5ED9B0
  (drag + analog style) -> DRAG_RPM_<L>_LINES (L 10000/9000/8000/7000 by GetTachStyle 0..7) and
  DRAG_RPM_REDLINES_<r>; DRAG_RPM_BACKING / NEEDLE, DRAG_NOS_BACKING / FILL ("N2O"), DRAG_HEAT_FILL. All lines
  textures (256x512) share one arc: centre (358.9, 213.5), ticks r ~258, numbers r ~244, 0 at +45.8 deg, L at -45.5
  (from the left, + = down). DragTachometer: +0x20 needle, +0x28 RPM_REDLINE, +0x2C lines, +0x30 shift light,
  +0x70 gear string, +0x74 shift message; needle sub_4AB210 (stdcall rpm, EngineInfo, angle table [3]/[4] analog,
  ecx = tach) = start + clamp(rpm / EngineInfo+8) x span.
- UmaNFS: UMA_DRAG_LINES / UMA_DRAG_LINES_<10..39> (stride dial 0..4 with her red arc baked in) and
  UMA_DRAG_NOS_FILL / BACKING ("HP"), tools/hud/make_drag_hud.py, in UmaUG2_FE.BIN (2 -> 6.2 MB). Hooks: 0x4F68DF
  (dial texture, stock L remembered), 0x4C7216 (needle = start + needle x span x L / F, red arc variant, stock red arc
  hidden), gear 0x4C737E, blink 0x4C72FF, needle colours 0x4C789A / 0x4C78F8 / 0x4C7A57, shift light 0x4C7A63, heat bar
  0x4C7AE7 / 0x4C7B15; NOS textures mapped by their stock DRAG_NOS_* hash, bar tinted stamina red. Auto-test 4201:
  dial, arc from 1.5, needle at her cadence, red HP gauge, no gear / shift light / heat. Vasya in game: works;
  "SHORT SHIFT" / "OVER REV" showed (shift message +0x74, FEngSetVisible at 0x4C7486 / 0x4C74D7 / 0x4C764B /
  0x4C7695: now hidden for her) and the red arc's edges looked torn (DXT3 4-bit alpha + black around the shapes:
  now DXT5 with flat colour, white and a red band wider than the arc). Not checked: LED tach style
  (dword_89E7C0 != 1), other tach styles' L.
- Red arc, second version (Vasya: not on the line; wants the adjuster): her arc is its own texture again,
  UMA_DRAG_REDLINE_<nn> / _REF (full dial) in the dial's 256x512 frame, on the tach's RPM_REDLINE image (+0x28) laid
  over the dial box. The images have different parents: dial 256x512 at 40, 23, stock red 128x128 at -135, -136
  (FEObject+0x2C data: +0x1C/+0x20 centre, +0x24 z, +0x38/+0x3C size). The stock red arc is concentric with the dial
  (circle fit on DRAG_RPM_REDLINES_*: centre 257.4, 201.4 of 128x128, r ~227, band 223..231), which gives the frame
  offset (log: 212.5, -20.9) and the arc's radius (= the dial's grey line; the ticks are at ~258). Tuning: [Hud]
  DragRedArcScaleX/Y, DragRedArcOffsetX/Y (scale about the dial pivot, then move), the race tach's numpad keys while
  she runs a drag; any tuning key shows the full arc until numpad 0 saves. Auto-test: the arc sits on the grey line.
- Vasya fitted the drag arc in game: DragRedArc 1.32 x 1.22, offset 70, 18 (now the shipped default: config ini and the
  code's fallback). First save went to the race keys: "drag" was taken from her control mode, which is not 2 in the
  countdown / after the finish; now Game::RaceIsDrag (g_tweakIsDragRace || byte_89E7D8). The play ini's race keys were
  put back to 1, 1, 0, 0 (backup Scripts\NFSUma.ini.bak-s16).

## Training screen on stock cars (session 16)
- Vasya: stock cars got her training screen (labels, icons). Log: "training rows: slot 79 (menu car -1, listed 79 of
  1 cars, last 79, ride type 10)": the car in the shop was type 10, but an Uma was still in the front-end car list and
  TrainingSlot's "any listed Uma" lookup won. Now gTheRideInfo (0x8392C0, +0 car type = the car the customize screens
  work on) decides first (stock type -> no training); the menu car lookups only when it has no valid type. Not yet
  checked in game.

## AI opponents rework + drag AI Umas (session 16)
- [AI] Opponents = match (default) | mixed | cars | umas, whatever the player drives; match = Umas against an Uma, cars
  against a car. The picker hooks (0x5261C2 / 0x53EF39 / 0x53F081) are always installed. Cars against an Uma: perf
  limit lifted (PickRandomCarsOfSomeSort takes cars rated <= the player's; a slot is a Corolla copy -> all Corollas).
- Play ini had no Opponents key (deploy syncs only SlotN lines) -> default cars -> Corollas in Vasya's drag.
- Drag AI Uma was not drawn: it was her twin (same slot as the player: the aiuma test switch, or allowPlayers);
  DrawOtherUmas skipped the player's model. The twin now wears her next outfit. Checked by Vasya (screenshot).
  Not checked: match / mixed in quick race drag and normal races through the menus.


## Session 19 (IDA, 2026-11-18)
### Player driving input = joy events
`RealDriver::AddJoyHandlers` 0x41E060 (port = driver +684): 143/144 steer (byte, 0x80 centre, steer = (v - 128) *
-1/128, 0xFF = -1; JoyHandler_Steer 0x407750), 145-147 throttle, 148-150 brake, 151/152 reverse (bytes / 255),
153/154 e-brake, 155-160 shifts / clutch. Nitrous 163/164 in `Player::RacingJoyHandler` 0x602BD0 (any non-zero =
pressed). Lists: head 0x8655A0 + 456 * port, node +0 next, +4 prev, +8 event, +0x10 fn, +0x14 ctx; `AddJoyHandler`
0x579410 appends, `RemoveJoyHandler` 0x57C330 frees the FIRST node of the event (keep foreign nodes behind the game's).
### Collisions
- `Contact::Resolve` 0x5B2610 -> `Contact::CollisionImpulse` 0x5AF0E0: bodies are collision bodies (car:
  CarCollisionBody vtable 0x7A2470, +104 = rigid body; barrel kind 1 vtable 0x7A2698), vt+92 inverse mass, vt+96
  inverse inertia, vt+80 apply impulse, vt+56 `DynamicCollisionBody::RecomputeAuxilliaries` 0x593700.
- `CarCollisionBody::GetMassInverse` 0x593A00 = rigid +0x168, capped at 1 / 1.85 t (flt_7A1884). RigidBody (vtable
  0x7A20C4) vt+56 is an empty return.
- Sparks: `Collision::AddImpulse` 0x5A9620 -> `TerrainEffectEmitters::TriggerEffect` 0x5DC4C0 (stdcall, ret 14h:
  effect, terrain, intensity, pos*, vel*): 6 scrape (call 0x5A97F6), 5 impact (0x5A989A). Scrape / collision sounds
  in the same function (EAXSound).
### Car sounds
CARSFX factories in the table at 0x7ED3C0 (20-byte entries: name, ?, factory, ...). Vtables: Skids 0x78AE48,
RoadNoise 0x78ACF8, BottomOut 0x78B4E8, SparkChatter 0x78ACB0; all have SFX_Base::GetQ15Output 0x45E390 at +56.
Each CARSFX has its sound state at +156 holding its Car* (offset found at runtime per class).

## AI tactic (session 20, IDA + runtime log of a 3-lap circuit, Vasya's race)
- AI driver input: car +0x30 = driver; CarDriver throttle +0x20C, brake +0x214 (SetThrottle 0x5EB910 /
  SetBrake 0x5EB8F0). Race-car AI (control mode 3) seen lifting to 0.3-0.7 in corners; thr 1 + brk 1 on the grid.
- Racer record = car +0x1C (racer +0 = car; Race +0xBD0[] list, count Race +0x24). racer +0x14 = laps done as a float
  (0 -> 3.00 at the finish of a 3-lap race), +0x1C = % of the current lap, +0x20 = race-order key (copy of +0x14 while
  racing), +0x2C = lap % again. Sort compare 0x5EEC00 (place byte +12 first, then +0x20).
- Total laps = Race +0xBE8 (pCurrentRace dword 762; LapCounter::Update 0x4AA1B0 prints "/%2d").
  TheRaceParameters 0x89E7A0; its +0x14 (0x89E7B4) set = the HUD shows % (sprint): racer +0x14 is then 0..1 (unverified
  in game).
- FRSFastTest dev races (DevTrack 1001 / 1102) hang on a black screen at load, even without UmaNFS (2026-11-18);
  free roam (4000) boots. Cause unknown.
- Movement modes (Car::SetMovementMode 0x5F46A0, car +0x28): 0 Null, 1 PhysicsMover, 2 Traffic, 3 Mellow, 4 Belt,
  5 NIS. Away from the player the race AI drops a race car off physics (RaceCarController::Think 0x42C2DE,
  AICarController::Think 0x42AC3A / 0x42B280 / 0x42B2A2, GetDefaultMovementMode). Car::ResetCore 0x5F52C0 (thiscall car,
  bVector3* pos, float speed, u16 heading) goes through mode 0 and back.
- Race AI route: controller car +0x2C -> +0x8 object, +0x20: up to 15 points x, y, z, w every 16 bytes, ~8-12 m apart,
  starting at the car, updated as she moves (memory search in a race, session 20). The same list again at controller
  +0x6F8 -> +0x30. Controller +0x6E4 (FuturePoints in AICarController::Think) holds no positions.
- `near` is a Windows macro (empty): never a variable name in this code.
- **Reset blink / cameras (RE 2026-11-19, session 21)**: Car::ResetToPosition / sub_5FBED0 set Car +0x974 = WorldTimer
  (0x86518C) and +0x978 = blink seconds (flt 0x7A55C4, else 0x7A55C0); ShouldCarBeRendered 0x60D4F0 -> IsBlinkingInView
  0x5EBFF0: while (WorldTimer - start) x flt 0x784268 < length and |WorldTimeElapsed 0x865154| > flt 0x78435C, drawn only
  on odd eFrameCounter 0x870818. CubicCameraMover::Update 0x453570: mover +0x2C car, +0x4C view index, Car::GetPov
  0x5ECCA0 (thiscall car, idx) -> first short = view type (2 bumper, 4 hood, 3 in-car near clip; cycle 3,2,4,1,0,5);
  look back = +0x30 zero and byte +0x51 set; eCreateLookAtMatrix 0x5BA9A0 (cdecl out, eye, target, up); ends with
  Camera::SetCameraMatrix 0x447280 called at 0x453BF3 (esi = mover) - hooked for first person.

## Headlights (2026-11-20)
- RenderTextureHeadlights 0x60D5D0 called at 0x615616 (edi = car): textured patch, rare on AI cars.
- UpdateCarDynamicLights 0x60F550: 0x60F59F cmp byte [ebp+93Dh] (Car+0x93D = headlights on); 0x60F5A7 zeroes light 0.
- RenderFlaresOnCar 0x615630 (thiscall render info, 6 args, retn 18h; ri+0 = car). 0x615950 = 1.0 clamp float
  (ExtraOptions headlight modes write 0 / 0.75 / 1 there).
- Road patch in front of the player: road shader setup 0x5BC890 / 0x5BC6F0 projects texture "HEADLIGHTS" (string
  0x7A3658); ExtraOptions' headlights off (key G) blanks its first byte. Global, follows the player only.

## World segment test (2026-11-20, wall sweep)
- TopologyCoordinate::SegmentIntersectsPossiblyLong 0x5E7ED0: thiscall(tc, p0, p1, normal out, hit point out, both
  sides), retn 14h, first hit. Wraps sub_5D3920 (radius 0.5; normal = poly +0x70). Scratch TC: ctor 0x5E0B40,
  sub_401680(tc, car+0x5C4) copies the car's topology groups (+0x2F0 count), dtor 0x5E0BF0 (Player::HandleReset).
- Walls ARE in it (hits at 26-76 m/s). Physics walls: World::DoTimestepCollisions 0x5FFA50 via witnesses of track
  polygon collision bodies; her 1.2 m box at ~105 m/s (1.75 m/step) got past them.

## Studio (session 22, 2026-11-21, IDA + CameraToolkit source)
- MainLoop 0x5811C0: paused branch = World::IsWorldPaused 0x5EA320 (TweakerPauseWorld 0x890084, world +0xFC / +0x100)
  or *pRaceCoordinator == 1 (pause menu). Game speed float 0x7A5730 (CameraToolkit's "pause" = 0.01; 0 works).
- Camera::SetCameraMatrix 0x447280 (thiscall camera, const bMatrix4*, float dt; retn 8; entry 55 8B EC 83 E4 F0):
  velocity = position delta / dt (+0x1E0 used by motion blur 0x5CC460). Player camera = 0x8760E0. Chase mover calls
  it at 0x453BF3 with WorldTimeElapsed; DebugWorldCameraMover::Update 0x44D420 with RealTimeElapsed 0x865198.
  Player::ChangeCameraMover 0x5F1FD0: mode 2 = DebugWorldCameraMover.
- HUD / FE draw flag: dword 0x7F91C4, read at 0x5378C0 (mov eax, [..]); CameraToolkit rewrites the operand at
  0x5378C1 to its own bool. Never skip the whole HUD call 0x5CBF40(0): previous frames stay on screen (trails).
- Motion blur 0x5CC460 called at 0x5CB31F (no args).
- Input (session 24): GenerateJoyEvents 0x5809C0 gathers the frame's joy events into 0x865984 (12 bytes each, count
  0x865980), then dispatches them in one loop from 0x580D20 (`mov eax, [0x865980]`, A1 80 59 86 00); the studio
  patches that into a call returning 0 events. Synthetic keybd_event keys never reach the game's DirectInput.
- Sound (session 24): sub_481210 0x481210 (thiscall g_pEAXSound 0x82B884, one arg, retn 4) = sound state switch
  (RCStatePauseCallback): 3 pauses music (sub_739030(*(dword_82B974 + 0x17C), 1)) and speech, -1 resumes.
  EAXSound +0x13 byte set = its sound managers update with dt 0 (EAXSound::Update 0x483B40).

## Track streaming position (session 26, studio scenes far from the car)
- UpdateCameraMovers 0x44EFE0: for player views 1..2, TrackStreamer::ClearStreamingPositions, then entry i of
  TheTrackStreamer 0x88EB00 (+176 + 92 * i): mover has a target -> sub_5D6020(this, i, car) (follow the car, +0 =
  car index from target +8, +20 flag); else sub_5D6040(this, i, xy, vxy) (+0 = -1, +4 x, +8 y, +12 vx, +16 vy).
  Both thiscall. UmaNFS redirects the calls at 0x44F168 / 0x44F17B while the studio free camera is on
  (Underground2::SetStreamingPoint): the map streams around the studio camera.

- Camera +0xC4 (196): field of view, uint16 angle (65536 = 360 deg); +0xB0..0xC0 floats (target / focal distance,
  DOF). UmaNFS writes it in the SetCameraMatrix entry hook while looking through a studio render camera.

## Second world view (camera preview, session 26)
- View matrices: *(view+0) = block 0x873380 + 288*i (+0 view, +64 proj, +128 viewproj, +192 planes), built by sub_5C7EC0
  (thiscall ecx = block; view, 0f, 0f, 0) from view+64 Camera (+0 matrix, +188 near, +192 far, +196 FOV u16) and the RT at view+88.
- RT records 0x86E768 (28 bytes: type, view id, colour, depth, on, w, h); the flush picks matrices by current RT (0x870848) [1].
  Type 0 = main shaders; others get the alternate family (0x5C5A2A). sub_5BA3C0(rt, 1) sets + clears.
- View 2 (player 2, Camera 0x872F20) is idle in single player: UmaNFS draws it into its own RT before eDisplayFrame (call 0x5D2B55).

## Studio in the front end (session 32, IDA + in-game checks by Vasya)
- TheGameFlowManager 0x8654A4: 3 = front end, 6 = racing / free roam. View 1's camera is the player camera 0x8760E0
  in the menus too (sub_5C2F90): SelectCarCameraMover / OrbitCarCameraMover / IceCameraMover all call SetCameraMatrix.
- Menus' own mouse: sub_5BF860 (thiscall mouse, DirectInput GetDeviceState, called once a frame at 0x5D2C97): +0x14 /
  +0x18 deltas (sub_5BF750 via GetCursorPos), +0x1C wheel, +0x21..+0x29 buttons. Not part of GenerateJoyEvents.
- Real clock: sub_57EAD0 (cdecl float, call 0x5812ED in MainLoop) sets RealTimeElapsed 0x865198 at the frame's start;
  the menus copy it to WorldTimeElapsed (0x58145F); AdvanceRealTime 0x57A050 (call 0x5814E5) ends the frame.
- eDisplayFrame order: world flush 0x5CB2A0 (runs in the menus too), RenderClans, flush 0x5CB30A, motion blur
  0x5CB31F, RenderCars 0x5CB32A, car effect 0x86EB28 block 0x5CB33B..0x5CB3F2 with RenderFrontEndCars(view, 0)
  0x5CB36B (draws at once, glass included), flush 0x5CB3F8 (also runs in free roam). UG2 D3DX effect Begin = vtable
  +0x104, End = +0x114.
- Garage: GarageMainScreen::HandleRender 0x4A7330 (thiscall screen, msg, reflection; retn 8) queues BACKDROP 0x4A741A,
  floor 0x4A7489, discs for eGetView(screen +136) (reflection: view 4); called on FEng message 0x32C72D8F at 0x4D8DFA
  (reflection 0xFC946BFA at 0x4D8E86). Turntable positions DISC01..03 at 0x7F45AC.. (FE Expander source).

## Studio cars by model (session 34, IDA + Ug2Online + in-game checks by Vasya)
- Cars are made only at race setup (InitCars 0x6065B0 -> CreateRaceCar 0x606480). World cars: World* at 0x890080,
  +0x10 count, +0x1C Car*[] INLINE. Car +0x14 DriverInfo (+4 type: 1 human, 2 AI, 3 traffic; +1 id: traffic 50+,
  encounters 100+), +0x10 RideInfo*, +0x554 CarRenderInfo*. RenderCars 0x6316D0 (calls 0x5CAE6E / 0x5CB32A) draws
  type 3 with RenderFast (traffic LOD), others with Render 0x620AE0 (view, &ShaperLightsCarsInGame 0x7F3F00, pos,
  body, wheel[4], brake[4], spinner[4], 0, 0, 0, *0x8A1C14, *0x8A1C10).
- Runtime model: RidePhysicsInfo ctor 0x40C910, RideInfo::Init 0x610270 (type, -1 = no paint slot at +0x580, 0, 0),
  SetStockParts 0x637040 (0), SetCompositeNameHash 0x61C280 (slot), CarLoader 0x8A3288: Load 0x63BC70 (ride, 0, 0),
  Begin 0x63BCD0, IsLoaded 0x61CA10, busy +0x14, Unload 0x63AE00 (never while busy). RideInfo+0x8E8 / DI+0x8F8 =
  handle. Car::ChangeCarType 0x601110 (car, ride). RideInfo::operator= 0x413440. Shared packs sub_57F030 (1,4 / 3,2).
- CarState::CalculateWheelMatrices 0x5923E0 (all) / 0x5921B0 (one): state +0 -> CTI+0x110 (centre of mass; wheels
  +16 stride 48), +948+w on, +768 roll rad, +974 steer BAM, +832 height -> +240 / +496 + 64 w.
- Unlimiter hooks the CarRenderInfo ctor calls 0x63A5DE / 0x63A6BC and dtor calls 0x63A62C / 0x63A672 / 0x638114
  (CarRenderInfoExtra); call through those targets, never 0x638190 / 0x634630 directly.
- Traffic: TrafficTeleporter call 0x42FA8D -> CanWeTeleportThisCar 0x417BB0. AddTrafficCars 0x4FE9F0 (count by
  QRSelectedTrafficDensity 0x89E7A8; 0 = none), called from 11 sites (0x526956 ... 0x540975, list in Underground2.cpp).
- Menus: FrontEndRenderingCar ctor 0x63B850 (this, ride, index) links itself into the list 0x8A30F0; dtor 0x6380E0
  (no free); +8 CRI, +0x10 RideInfo, +0x900 index, +0x904 shaper rig, +0x910 pos, +0x920 body, +0x960 wheel[4],
  +0xA60 brake[4], +0xB64 drawn. RenderFrontEndCars 0x630DE0 -> Render at 0x631229 (a7 = spun wheels; reflection
  a10: z column negated, z = 2 CarElevationFE - z). Game malloc 0x575620 / free 0x575630.

## Saved cars and car type numbers (session 38, IDA + memory read + in-game check by Vasya)
- Record classes in FEPlayerCarDB (91 slots): FEStockCar vtable 0x79AADC (48 in the profile save), GetCarType
  0x503A30 = raw type INDEX at +0x18; FECarConfig 0x79B12C (tuned / online, 31), GetCarType 0x503AE0 = by name hash
  (+0x20) through GetCarTypeInfoFromHash, -1 if unknown; SponsorCarInfo 0x79AD18 (preset, 12), 0x503460 by preset.
- A profile saved with more Uma slots installed keeps stock records past the table: UIQRCarSelect::BuildCarList
  0x4E2368 reads CarTypeInfoArray + 0x890 * type + 0x840 (crash), RideInfo::Init 0x6102DE -> RidePhysicsInfo::Init ->
  file open 0x6F7A49 (crash). Fix: Underground2::DropStaleSavedCars every frame (type -1, +0x10 = 0). Vasya's NAME
  profile: 14 dropped (types 49..62 of the 84-slot install, 49 types now).
- Within range a stale index can name another Uma when the installed set changes order (a subset); only stock
  entries are affected (tuned cars and training go by name).

## Studio car sources, room, fixes (session 35, IDA + Ug2Online + in-game checks by Vasya)
- Player car records: FEPlayerCarDB in ThePlayerCareer 0x83AD90, FECarRecord*[91] at +39896 (GetCarRecordByHandle
  0x503510, GetCarFiltered 0x5162D0). Record +8 handle, +12 key, +0x10 in use, +0x14 filter bits (1 stock, 2
  customized, 4 career, 8 preset, 16 online; UIQRCarSelect::ScrollCarLists 0x4EED10), vtable[1] car type, vtable[3]
  (rec, player, ride, 0) fits a career car's parts, +2037 career slot owned. Ride: SelectableCar ctor 0x511DB0 (this,
  CarTypeInfo*, key, handle, player, stock 1 / career 0), GetRide 0x511E00 (UIQRCarSelect::BuildCarList 0x4E22E0,
  UICareerCribCarSelect::BuildCarList 0x4E0160).
- Loader pools (InitCarLoader 0x61C700 pushes): texture packs 0x61C709, solid packs 0x61C718 (44), skin layers
  0x61C72C (528), LoadedRideInfo 0x61C743 (22). Car memory pool KB 0x7FA9D4; CreateExpandedPool call 0x57A62C
  (0x610750); track pool KB 0x79DC54, its InitMemoryPool call 0x57A63A (0x5E4E70). CARS\TEXTURES.BIN name 0x7A0054,
  in table 0x7FA9B0 and pushed at 0x63B1A2. All as Ug2Online (main.cpp / carrename.cpp AddSkinSlots).
- Traffic: AddTrafficCars 0x4FE9F0 count = track table byte (+0xEC + 2 density), capped 16; RaceParameters::
  AddDriverInfo 0x601600 caps drivers at 22 (+0x74). GetDummyRideInfo 0x40BDE0 = manager +16.
- Crash 1 (borrowed wandering racer): RandomEncounterManager update 0x42EDF0 case 3 -> sub_42A860 steers its 3 racers
  (this +1733, 16 B each, car at +8) through AICarController (car +44) -> sub_428630 -> sub_41C100 reads +1760.
- Crash 2 (traffic car given back): Car::SetControlMode 0x5EBA30 deletes and remakes the controller (case 4
  TrafficController ctor 0x426580: no goal, +0x6FC = 0); the traffic reset sub_42CDC0 -> sub_413590 -> vtable +112
  (sub_41E790) calls the goal. Goal: sub_42AA20(controller, 11).
- Wheels: render info slots 29 / 30 (CRI +0x17A8 + slot 32 + geometry 16 + LOD 4); models from CARS\WHEELS\
  GEOMETRY_<brand>.BIN, resolved only while that pack's header is open. Free roam: none of the 25 open. Per name
  (sub_57F030): open HandleCarStreamingSolidHeader 0x4941C0 (path, 0, 0, 0), wait 0x48D9D0 (0), restore 0x48DC60;
  stash 0x48DAE0, delete 0x4941F0 (path, 0, 0). CarState::CalculateWheelMatrices 0x5921B0 builds wheel w only with
  state +948 + w set.
- Menu car lights / neon: RenderFEFlares 0x61ACE0 -> RenderFlaresOnCar from node +0x910 / +0x920 (not the draw args).
- The game's crash reports: <game>\CrashDumps\SPEED2.EXE.<time>.log / .dmp.

## Device reset crash and the NaN car (session 39, 2026-12-07)
- sub_5BA610 frees the render surfaces on a device reset (Alt+Tab / background). All are null-checked except
  dword_87097C at 0x5BA6C2 (`mov eax,[87097C]; mov edx,[eax]; push eax; call [edx+8]`, 11 bytes): null after a long
  time in the background -> access violation at 0x5BA6C7 (CrashDumps 2026-12-07 18:01). NFSUma jumps from 0x5BA6C2
  to a guarded release and back to 0x5BA6CD (Underground2.cpp InstallResetCrashGuard). Not yet seen firing.
- RenderCars 0x6316D0 draws a car with Render 0x620AE0 (call 0x631881) or, for DriverInfo type 3 (AI / traffic),
  RenderFast 0x6162E0 (call 0x6318E5). RenderFast's parts culling (CullParts 0x60C2A0 area) asks
  TopologyCoordinate::SetSectionPosition 0x5E6870: a car at NaN is in no section and is measured against every section
  polygon (sub_5D70D0), ~185 ms per car per frame (studio at 4 fps). NFSUma skips both renders for a car at NaN and
  for its Uma slot cars (Scripts\NFSUma.cardebug logs renders over 2 ms). What put a traffic car at NaN: not found.

## Replays and the training title (session 41)
- pReplayManager [0x8650B8]: +0 playing back, +4 recording, +8 ended, +0x8C stream. Stream (sub_575270 reads): +0x10 bit
  position, +0x20 items in all, +0x24 items read so far (goes back when a replay is restarted from its menu, which stays
  in playback). A replay opened mid-race may start partway (seen once: read 3185, 12-17) or at the race's start (read 2, opened ~7 s
  in, 12-20); after the finish it starts at read 2. GetData 0x5790E0 sets +8 when the stream's +40 error flag is set.
- WorldTimer 0x86518C is the key we keep our race state by while recording (put back by the game for a
  replay from the start: seen in the log 12-20; partway start not seen yet). It starts again with each race load.
- Boot stop seen twice (2026-12-13, Map Testing, passed later): UnloadMemoryFile 0x440540 breakpoint at 0x4405A9 (block
  header byte +9 != 34), called from 0x45A516 after the sound library's open 0x722B6A failed (-10 not set up / -9 no slot).
- IconScrollerMenu::RefreshHeader 0x50DA50: FEngSetLanguageHash(screen[77], option +44), (screen[78], option +48).
  FEngSetLanguageHash 0x50C900 marks the FEString dirty (+28 |= 0x400000) only when the hash differs from +96.
- Crash leaving a mid-race replay back to the race (2026-12-20 15:18, WER: c0000005 at 0x60BCF8, no NFSUma dump): the
  replay itself had played (started at read 9323, our state put back at world clock 148670). 0x60BCF0 (thiscall, 4 args,
  ret 0x10) writes [ecx+0x0C..0x18]; called at 0x5FBA3E in 0x5FB5F0 (a Car's snapshot save / load, stream edi, load when
  stream +0x41; called from 0x5FF9C6) with ecx = car+0x914. 0x60BD10 (stream, &car+0x914) stores the object's byte
  +8 and on load sets car+0x914 = table 0x89E970[byte]: the game's handle table (127 slots, lowest free taken by
  ctor 0x63B590, objects of 0x2C bytes, list 0x8A2CA4; ~40 users). Car+0x914's object is made in 0x604260 (Car ctor,
  0x575620 alloc 0x2C). The slot read back was empty: an object that held that slot when the snapshot was taken was
  gone at restore. Not yet known what freed it (IDA was not answering; dtor probably 0x63B610).

