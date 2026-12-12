# CySpring (Umamusume cloth / hair / tail / skirt spring-bone physics) - implementable spec

Source: UmaViewer-restored C# sources (unpacked into a temp folder `%TEMP%\cys\` for reading).
Many files are *reconstructions* from IDA of the game (comments say "Official ..." / "reconstructed"), not original sources.
Tags: `[inferred]` = my deduction, not read in code. `[UV]` = UmaViewer-invented, NOT game behaviour.

## 0. Source key (all prefixed `Assets_Scripts_umamusume_Gallop_`, suffix `.cs`)

| Tag | File |
|---|---|
| CA | `ClothAsset` |
| DC-UV | `CySpringDataContainer` (top-level, UmaViewer DynamicBone bridge) |
| DC | `Cyspring_CySpringDataContainer` |
| PDE / PCE / PDA | `Cyspring_CySpringParamDataElement` / `..ChildElement` / `..ParamDataAsset` |
| CD / CRD / COL | `Cyspring_CySpringCollisionData` / `..CollisionRuntimeData` / `..CySpringCollision` |
| NAT | `Cyspring_CySpringNative` |
| NCW / NCC / NSA / NSW / NRP | `Cyspring_NativeClothworking` / `NativeClothCollision` / `NativeSkirtArg` / `NativeSkirtWorking` / `NativerootParentwork` |
| BB / RB | `Cyspring_CySpringBonebase` / `Cyspring_CyspringRootbone` |
| CS | `Cyspring_Cyspring` (class CySpring) |
| CTL / UPD | `Cyspring_CySpringController` / `Cyspring_CySpringUpdater` |
| SK | `Cyspring_SkirtController` (+ `SkirtParamDataAsset/Element/OverrideCollision`) |
| WP / DR | `Cyspring_CySpringWindParam` / `Cyspring_CySpringDynamicsRatioTailSetter` |
| D-* | `DereScript_StageScript_CySpring_*` = OLDER sibling game (CGSS-style stage); D-NAT has a complete managed solver |

Cite format: `TAG:line`.

## 1. KEY FINDINGS (read first)

1. The Uma solver is **native**: `CySpringPlugin.dll`, 3 cdecl exports `NativeClothUpdate`, `NativeClothSkirtUpdate`,
   `NativeSkirtUpdate` (NAT:42, 63, 85). No managed fallback exists in the Uma sources (`isNative` just early-returns, NAT:15, `UpdateNativeCloth` returns if !isNative).
2. A **complete managed solver of the older sibling** exists: `D-NAT:65-212` (`UpdateNativeClothInternalMono`). Its `NativeClothWorking` layout
   is byte-identical to Uma's up to offset 0xD4 (D-NCW:7-56 vs NCW:9-27): initLocalRot@0, oldRot(=Uma ParentRotation)@0x10, finalRot@0x20, boneAxis@0x30,
   currentPos(=TargetPosition)@0x40, prevPos(=PrevTargetPosition)@0x50, force@0x60, aimVector@0x70, diff@0x80, oldPos(=SelfPosition)@0x90, ...
   initBoneDistance@0xC0, stiffness@0xC4, drag@0xC8, collisionRadius@0xCC, gravity@0xD0. [inferred: same lineage -> Uma core math = Dere math + extras].
3. Uma additions beyond Dere visible only as struct fields (math NOT visible): angle limits, per-bone wind rates (slow/fast), `DynamicRatio`,
   `AnimationRotation`, `MoveSpringApplyRate`, `ConnectedForce`, skirt knee plane (`SkirtKneeNormal/SkirtNormalPos/IsCheckSkirtKnee`), `IsAddSpring`, 16 collider slots, `timescale/is60FPS/moveRate/addMoveRate/springRate` call args.
4. **BLOCKER-1 (units):** Dere defaults are `stiffness=0.0001, drag=0.05` (D-NCW consts in D-RB:116-123) i.e. per-step world-unit forces, but UmaViewer's tuned
   conversions treat Uma data as large numbers (`Clamp01(20/stiffnessForce)`, `Clamp01(30/dragForce)`, `-30/gravity`, DC-UV:107-126 [UV]). The native normalization constant
   is unknown. Definitive fix: decompile `CySpringPlugin.dll!NativeClothUpdate` (IDA/REA). Interim: calibrate (section 6.4).
5. **BLOCKER-2:** `NativeSkirtUpdate` math (skirt leg-push angle) is only visible as struct I/O; reconstruction in section 4 is [inferred].
6. No `deltaTime` is passed to the native solver (NAT:42-60): the sim is a **fixed per-call step**, flagged `is60FPS=true` (CTL:14, 898). Port: run a fixed 60 Hz accumulator.

## 2. Data: assets and serialized fields

### 2.1 Where the setup lives
- Prefabs `3d/chara/body/bdyXXXX_XX/clothes/pfb_*_cloth0N` (ASSETS.md:77-78) carry a **`CySpringDataContainer` MonoBehaviour** on the prefab root (DC:8; DC-UV:7).
  Its lists are the whole setup: `collisionParam`, `springParam`, `ConnectedBoneList` + wind/hip-move scalars (DC:12-38).
- Runtime wraps it: `ToSpringAsset(container)` builds a `CySpringParamDataAsset` ScriptableObject from container fields (CTL:1808-1823) and
  `ToCollisionAsset` a `CySpringCollisionDataAsset{_dataList}` (CTL:1797-1806; class COL-asset file:6-9). PDA/DC hold the same data in two shapes (PDA:13-37).
- Skirt data is a **separate** ScriptableObject `SkirtParamDataAsset` consumed by `SkirtController.Create(asset)` (SK:139). Where its file lives in the bundle: not in sources (unknown).
- Prefab role is detected in UV code by prefab *name*: contains `tail` -> tail cloth; contains `chr` (and not tail) -> head/hair cloth; else body cloth (DC-UV:95-97) [UV; suggests names `pfb_chr####_clothNN`, `pfb_bdy####_clothNN`, tail variant; exact tail prefab name [inferred]].

### 2.2 Which cloth0N variant
- `ClothAsset`: 4 parts `Head, Body, Tail, Bust` (CA:102-108) x 5 categories (CA:14, DC:10); `ClothCategory` enum `Invalid=-1, Live=0, Race=1, Story=2, Home=3, Training=4` (DC:122-130).
  Getters index `[part][_clothCategory]` (CA:31-61); **default category = 2 (Story)** (CA:65). The owner (`CySpringOwner`) exposes Head/Bust/Body/Tail prefabs (CySpringOwner:9-39).
- So `cloth00..04` = category index 0..4 = Live/Race/Story/Home/Training [inferred from count match + enum order; the file-name<->index mapping is not in sources].
  Pick the variant by scene: static viewer / training UI -> Story(02) default or Training(04) if present [inferred].
- Head cloth = `_headDataContainer`; **bust container is the "add" data of the HEAD spring** (CTL:381-389, 402-409): its springs are appended to Head's roots if
  the root bone name isn't already in the main list (CS:418-447), same for collision (COL:86-115). Body spring = body container alone (CTL:436-448); Tail = tail container (CTL:475-487).
  So there are **3 independent CySpring instances: Head(0), Body(1), Tail(2)** (CTL:17-27, 13).
- Collider list rules (CTL:534-549): Body's list = body colliders MINUS names used by tail springs; Tail's list = body colliders FILTERED to names used by tail springs.

### 2.3 CySpringDataContainer (DC:12-38)
| field | type | meaning |
|---|---|---|
| collisionParam | List<CySpringCollisionData> | colliders (2.6) |
| springParam | List<CySpringParamDataElement> | one entry per spring ROOT bone (2.4) |
| ConnectedBoneList | List<ConnectedBoneData> | pairs `{Bone1, Bone2 (names), Intensity}` (use: CS:1113-1130); class body not in sources |
| enableVerticalWind / enableHorizontalWind | bool | wind enabled (CS:744-747) |
| centerWindAngleSlow/Fast | float | centre pitch of wind sweep; runtime uses `lerp(slow,fast,clamp01(windPowerRate))` (CTL:1412) |
| verticalCycleSlow/Fast, horizontalCycleSlow/Fast | float (def 1) | wind period (s); the *WindParam* cycle is what's divided by (CS:854-855) |
| vertical/horizontalAngleWidthSlow/Fast | float | sweep width deg |
| IsEnableHipMoveParam, HipMoveInfluenceDistance, HipMoveInfluenceMaxDistance | bool,float,float | hip-motion damping (3.7) |
| UseCorrectScaleCalc | bool | selects Total vs Body scale for the head/bust "add" scale (CTL:356-357, 384-387, 636) |

### 2.4 CySpringParamDataElement (root spring bone) (PDE:10-34; defaults PDE:151-178)
| field | type / default | meaning |
|---|---|---|
| _boneName | string | root bone transform name; found by exact-name DFS from the model root (CS:1068-1096) |
| _stiffnessForce | float 0 | pull toward animated pose (3.4) |
| _dragForce | float 0 | velocity damping |
| _gravity | float 0 | downward force; native `Gravity` (BB:643) |
| _collisionRadius | float 0 | bone sphere radius; native = `(r / legacyScale) * transform.lossyScale.y` (RB:577-581; BB:646) |
| _needEnvCollision | bool | also collide vs env colliders (ground/props); appended after chara colliders (RB:248-261) |
| _collisionNameList | List<string> | chara collider names this chain collides with (2.6) |
| _isLimit | bool | clamp rotation vs rest by euler limits |
| _limitAngleMin / Max | Vector3 (180,180,180) | per-axis degrees; clamp range `[-Min, +Max]` (BB:545-547) |
| MoveSpringApplyRate | float 1 | per-bone weight of root-motion influence (native `+0x13C`, RB:322-324) |
| _needSimulateEndBone | bool true | if false last bone is not simulated/written (RB:538-548; BB:495) |
| _verticalWindRateSlow/Fast, _horizontalWindRateSlow/Fast | float 1 | per-bone wind gain (BB:648-651) |
| _childElements | List<PCE> | per-bone parameters for descendants |

PCE (PCE:12-32; defaults PCE:132-155) = same fields minus `_needSimulateEndBone`/`_childElements`; `_boneName` is the child bone transform name; limit default 180 (`InitialLimitAngle`, PCE:10).
Dere-only fields `_springForce` (Vector3 const force), `_capability`, `_capsGroupIndex` (D-PDE) are NOT in Uma data.

### 2.5 Chain construction (RB:63-127, 129-163; BB:185-221)
- Root bone: `Create` finds the GameObject; if missing the root is dropped (CS:482-486).
- Children: DFS over transform children; a child becomes a chain bone iff its **name is in `_childElements`** and it is not a collider name (RB:143-162; BB:201-220).
  Result is a **flat DFS list** `ChildBoneList`; native array `NativeArray[0]=root, [1..n]=children in DFS order` (RB:99-116).
  The solver links node i to node i-1 by *array order* (D-NAT:53-57) => data must be linear chains (one child element per bone) [inferred]. Don't support branching.
- `Initialize` (BB:223-268, 270-314): `InitRotationInv = inverse(world rot)` of the bone; per child: parent's `InitBoneDistance = |child.pos - parent.pos|`,
  parent's `BoneAxis = normalize(InitRotationInv_parent * (child.pos - parent.pos))` (**axis in parent's own bind-rotation frame**), if distance<0.0001 bone is disabled (BB:294-298).
  Leaf copies parent's axis and distance (BB:307-313). Root without parent: axis=up, distance=1. Bind is done with the model root temporarily at origin/identity (RB:82-85).
  Semantic: node i = bone i; its **tip** (child's head) is `TargetPosition`, `InitBoneDistance` = length of bone i to its child (BB:292, 575-580: reset writes the tip position `matrix*FirstLocalPosition`, FirstLocalPosition=child localPosition).
- Defaults for children before Initialize: stiffness 0.0001, drag 0.05, radius 0.01, gravity 0, wind rates 1, limits 180, MoveSpringApplyRate 1 (RB:180-204).
  `ChangeValue` then writes the child element values (BB:633-661; `CheckCharaCollision=1`, `IsAddSpring`).
- Wind phase shift per root: `i/count * pi/2` (CS:414, 445).
- Roots whose name has an `_ignoredSpringRootBoneArray` prefix get `ShouldReflectCalcResult=false` (simulated but not written back) (CS:466-478).

### 2.6 Collision data (CD:20-29, enum CD:195-201)
`CySpringCollisionData` (serialized): `_collisionName, _targetObjectName (bone it is parented under), _isOtherTarget (bone looked up on another character), _offset (Vector3), _offset2 (Vector3, capsule end), _radius, _distance (plane), _normal (plane), _type, _isInner`.
`CollisionType`: **Sphere=0, None=1, Capsule=2, Plane=3** (matches D-NAT switch cases 0 and 2). Creation skipped if name/target is empty or "None", or `_radius==0` (CD:101-108).
- Attach: a new child GameObject named `_collisionName` under the target bone (`SetParent(target,false)`). Sphere: moved by `+_offset` (CD:130-134). Capsule: placed at localPosition=`_offset`, axis `_offset2-_offset` (CRD:335, 348-362). Plane: transform set to position `normal*distance`, rotation `FromToRotation(up, normal)` (CD:135-138; CRD:102-114).
- Radius/offset scaling by scale `s = lossyScale.y / legacyScale`: `radius=defaultRadius*s`, `offset=defaultOffset*s`, `offset2=defaultOffset2*s` (CRD:310-336). Sphere also `localPosition = defaultOffset/legacyScale` (CRD:321). Plane/None: no scaling (CRD:305-308).
- Env colliders: up to 3 (CS:20); `IsWorld` ones are placed relative to character: pos = `inverse(parentWorldRot)*(-charaPos)` (CRD:195-220). Per-bone include/exclude filter `FilterSpringNode/Exclusive/HashSet` (CRD:78-88). Env indices follow chara ones in the native collision array (CS:493-527).
- Collision array order: main colliders in list order, then "add" (bust) colliders not already named in main (COL:51-115). A bone's slot ids = index of each name in that table (CS:138-144; BB:387-395); **max 16 slots** (BB:405-415; 16 `CIndex`).
  (`CHARA_COLLISION_MAX_NUM=10` is only a list capacity, CS:19, 122.)
- UV override hacks (radius *0.96/1.14/0.8/0.3/0.9 by collider name, DC-UV:22-49) are [UV] approximations for DynamicBone. Do not copy. UV also skips inner colliders (DC-UV:36).

## 3. Per-frame algorithm

### 3.1 Frame order (UPD:195-296, CTL:563-662, 890-1003, CS:593-623)
```
BeginSimulation(dt):                      // UPD:195; skipped on alternate frames in mode 2/3 (UPD:204,279-288)
  TryUpdateWarmUp()                       // CTL:1129
  if dt > 1e-6:                           // UPD:218
    owner pos/rot/scale saved             // CTL:579-581
    SetupWind (only parts with wind)      // CTL:599
    UpdatePrevousPosture():               // CTL:1173-1210
        previousPos = owner.pos; owner.pos = 0; previousRot=owner.rot -> identity; owner localScale /= lossyScale.x
        (=> whole sim runs in character space at origin, unit scale)
    OnReset()                             // CTL:1050 (ResetNativeCloth if flagged)
    hipMoveDistance = |hip.pos - hipPrevPos|          // CTL:608-611
    RootParentWork.GatherPosture()        // each parent Transform -> NativeRootParentWork{WorldPosition,WorldRotation}  (CS:247-263)
    for part in Head,Body,Tail:
        spring.CurrentCharaPosition = previousPos
        spring.GatherSpring(dt, scale, legacyScale, windTimeScale, isUpdateScale)    // 3.2
    skirt.UpdateSkirtArgForCySpring()     // CTL:646-649
    UpdateSpringThread()                  // sync or 1 worker thread (CTL:650-661, 664-735); 3.3
  else: UpdatePrevousPosture()            // zero-dt/teleport frame (UPD:228)
EndSimulation(): wait worker; PostSpring for Head,Body,(Tail if IsApplyTailTransform) (CTL:963-979);
                 hipPrevPos = hip.pos; restore owner pos/rot/scale unless IsAffectOwner* (CTL:981-997)
AfterEndSimulation(): if skirt present: skirt.UpdateSkirt()    // UPD:290-297  -> AFTER cyspring
```
`PostSpring` does nothing when dt==0 (`IsDeltaTimeZero`, BB:495). `ShouldReflectCalcResult=false` roots are skipped (BB:495).

### 3.2 GatherSpring (CS:593-623; RB:362-372, 415-441)
```
IsDeltaTimeZero = |dt| <= 1e-5
for each root:
   parentWork = NativeParentWork[ native[0].ParentWorkIndex ]          // root's TRANSFORM PARENT
   native[0].ParentRotation = parentWork.WorldRotation
   native[0].SelfPosition   = parentWork.WorldPosition + (parentWork.WorldRotation * root.localPosition) * bodyScale   // head of root, animated
   if suppression flag: if |SelfPosition - transform.position|^2 > 1 -> SelfPosition = transform.position + dir*0.01 ; flag=false      // RB:433-437, 443-459
   for each bone in chain: native[i].AnimationRotation = transform.localRotation        // BB:477-491 (the ANIMATED local rotation this frame)
UpdateConnectedBone()                  // 3.6
windTime += dt * windTimeScale
```
(children's `ParentRotation/SelfPosition` are computed inside the native pass, cf. D-NAT:53-57.)

### 3.3 Native call (CS:650-735; NAT:42-60)
Per root, per part, in root order:
```
NativeClothUpdate(cond=NativeArray, nCond=root.TrueNativesCount, collisions=nativeCollisionArray, parentWork,
    stiffnessForceRate(per-CySpring, default 1, CS:25,133), dragForceRate(=1 static, CS:22), gravityRate(=1 static, CS:23),
    windX,windY,windZ (0 if no wind), windStrength (0 or clamp01(windPowerRate)),
    bCollisionSwitch=true, timescale (CTL:114, def 1), is60FPS=true, moveRate=mainHipMoveRate, addMoveRate=addHipMoveRate, springRate=partSpringRate (CTL:78-79,143))
// if root.LinkSkirtIndex>=0 && skirt.IsEnableSkirt -> NativeClothSkirtUpdate(same + &skirtWorking[idx], &skirtArg)   (NAT:124-157)
```
`TrueNativesCount` = n+1, minus 1 if last bone has `_needSimulateEndBone==false` (RB:530-549). `moveRate` of Add (bust) roots uses `addMoveRate` (CS:683-684 passes both; which one a given root uses is native) .
Collision update: chara colliders refreshed by `UpdateNativeCollision` (CRD:123-177), env by `UpdateNativeCollisionForEnv` (CRD:275-281; only when `isUpdateScale`, CS:601-605).

### 3.4 Solver math: Dere managed reference (D-NAT:53-211) = best available spec of the core
Per frame setup (D-NAT:53-57), for i=1..n-1:
```
old[i]    = cur[i-1]                                   // head of bone i = tip of bone i-1 (previous-step value as written in Dere)
oldRot[i] = initLocalRot[i] * final[i-1]               // Dere order as written. Geometrically should be final[i-1]*initLocalRot[i]; Uma uses parent*local elsewhere (BB:567) -> USE parent*local
old[0]    = rootWorldPos ; oldRot[0] = parentWorldRot * initLocalRot[0]  (D-RB:212-253; Uma: native[0].SelfPosition / ParentRotation (RB:431-439) ; Uma may use AnimationRotation instead of initLocalRot [inferred])
```
Per node i (D-NAT:65-118), all vectors world space:
```
diff    = prev - cur                    // = -velocity
prev    = cur
aim     = oldRot * boneAxis             // rest direction of the bone in the animated pose
force   = aim  * stiffness * stiffnessRate
force  += diff * drag      * dragRate           // damping: keeps (1-drag) of velocity
force  += springForce                           // Dere only; Uma: none
force.y -= gravity * gravityRate                // world -Y   (Dere capability path D-NAT:73-106 is Dere-only)
[wind:  force = Scale(force, forceScale); force += windPower]    // Dere. Uma passes wind as call args (3.5)
cur     = cur - diff + force            // Verlet: cur + (cur-prev_old) + force
diff    = normalize(cur - old)
cur     = diff * initBoneDistance + old // length constraint (bone i rigid from its head)
for each active collider c (up to ActiveCollision, only if bone has collision && switch): see 3.8   // D-NAT:119-210
final   = FromToRotation(aim, diff) * oldRot   // D-NAT:211 : rotate rest orientation so axis points at the new tip
```
Dere order note: loop 1 (old/oldRot for all i) runs before loop 2 (simulate), so old[i] is the previous step's cur[i-1] (1-step lag). I recommend **sequential**: do both inside the per-node loop using fresh cur[i-1], final[i-1] [inferred that Uma native does this; unverifiable].
Write-back (BB:493-531): for each bone with `ShouldReflectCalcResult`: `finalRot = native.FinalRotation`; if `BlendRate<1` { `finalRot = Lerp(PrevFinalRotation[i], finalRot, BlendRate)`; if IsLimit -> `ApplyLimit` }; `PrevFinalRotation[i]=finalRot`; **`transform.rotation = finalRot` (world)**. Roots then children, order irrelevant because rotation is absolute; child world positions follow from fixed local offsets.
`ApplyLimit` (BB:533-551): `base = ParentRotation*InitLocalRotation; rel = final*inverse(base); e = RoundAngle(rel.eulerAngles)` (RoundAngle wraps to [-180,180], NAT:535-545); clamp `e.x in [-Min.x,+Max.x]` etc; `final = ParentRotation*(InitLocalRotation*Euler(e))`.
In the managed code the limit only runs inside the `BlendRate<1` branch (BB:507-519, as reconstructed); since the native struct carries `IsLimit/LimitRotationMin/Max`, the native solver most likely applies it itself every step [inferred] -> apply the limit always.
Reset / init pose (BB:554-582): `local=bindLocalRot; parentRot = transform.parent.rotation; final = parentRot*local; transform.localRotation=local; SelfPosition=Target=PrevTarget=tipWorldPos(bind); ParentRotation=parentRot; FinalRotation=final; AimVector=final*BoneAxis` (=> zero velocity). Dere reset uses `prev = cur - aim` (D-BB:307-321) i.e. a unit initial velocity; Uma sets prev==cur.
Warm-up: `ReserveWarmingUpCySpring` -> `ceil(1.0*60)=60` steps of dt=1/60 (CTL:1121-1157, DEFAULT_WARMUPTIME 1s, CTL:11). Do this after load/pose change.

### 3.5 Wind (CS:737-875; CTL:1330-1413) - only when a part has `_hasWindArray` (race/live)
```
windTime += dt*windTimeScale
vPhase = windTime*2pi / VerticalCycle ; hPhase = windTime*2pi / HorizontalCycle         (CS:854-855)
dir,right = windParam direction/right (rotated by root localRotation if IsLocalDirection) (WP:162-175)
Upper = AngleAxis(-center + vHalf, right)*dir ; Downer = AngleAxis(-center - vHalf, right)*dir
Right = AngleAxis(+hHalf, up)*dir ; Left = AngleAxis(-hHalf, up)*dir ;   vHalf=VerticalAngleWidth/2 ...   (CS:836-850)
raw  = 0
if vertEnabled:  t = clamp01(sin(vPhase + root.WindPhaseShift)*0.5+0.5); raw += lerp(Upper, Downer, t)
if horizEnabled: t = clamp01(sin(hPhase + root.WindPhaseShift)*0.5+0.5); raw += lerp(Right, Left, t)
n = normalize(raw); h = normalize((n.x,0,n.z))
wind = ( h.x*P*0.005 , n.y*P*0.015 , h.z*P*0.005 )   // P = PowerScaleArray[part] (Head0/Body1/Tail2)   consts CS:16-17
```
Native receives `wind` + `windStrength=clamp01(windPowerRate*scale)` (CTL:1739-1746). The per-bone `Vertical/HorizontalWindRateSlow/Fast` are consumed natively; likely `rate=lerp(Slow,Fast,windStrength)` multiplying the vertical/horizontal wind components [inferred]. **Skip wind for a viewer.**

### 3.6 Connected bones (CS:1099-1131, 1147-1203; BB:694-726)
At bind: `DefaultDistance = FirstDistance = |bone1.pos - bone2.pos|`. Each Gather: clear `ConnectedForce` of both, then for both bones `B` with partner `P`: `native[B.Index-1].ConnectedForce += normalize(P.pos - B.pos) * ((|P.pos-B.pos| - DefaultDistance) * Intensity)` (note: written to slot **Index-1**, BB:696-725). Used by native as an extra force [inferred]. Skip in MVP (cosmetic, keeps adjacent strands/skirt panels together).

### 3.7 Hip-move rate (CS:787-808)
`rate = -1` if disabled; `1` if `hipMove <= InfluenceDistance`; `1 - (Max-hip)/(Max-Influence)` if `<= Max`; else `0` (the denominator uses `_springData` values even for add data - quirk, CS:804). Passed as `moveRate`; with `MoveSpringApplyRate` it scales how much root/hip translation is injected into the chain [inferred]. MVP: ignore (rate=1).

### 3.8 Collision (D-NAT:119-210; Uma struct NCC:7-24)
`NativeClothCollision` (0x4C): `Position@0 (Vec3), Position2@0x10, Normal@0x20, Type@0x30, IsInner@0x34, Radius@0x38, Distance@0x3C, ParentWorkIndex@0x40, IsEnable@0x44, IsCharaCollision@0x48`.
Collider local data is relative to its parent transform P (`ParentWorkIndex` -> `NativeRootParentWork` of P, refreshed each frame, CS:176-217). Radius sum `R = bone.collisionRadius + collider.radius`.
Dere implementation (apply per collider in order, after the length constraint; `v` = cur - parentWorldPos, `o` = old - parentWorldPos):
```
Sphere (type 0):  c = parentRot*pos
   if |v - c| <= R:  v = c + normalize(v-c)*R ;  v = normalize(v - o)*initBoneDistance + o       // push out, re-impose length
Capsule (type 2): a = parentRot*pos ; b = parentRot*pos2 ; L=|b-a| ; u=(b-a)/L ; w=v-a ; t=dot(w,u)
   if 0<=t<L: radial = w - u*t ; d=|radial| ; if d < R: v = a + u*t + radial*(R/d); re-impose length; done
   else: if |v-a|<=R: v = a + normalize(v-a)*R ; re-impose  elif |v-b|<=R: v = b + normalize(v-b)*R ; re-impose
world cur = v + parentWorldPos
```
Uma extras [inferred from fields]: `IsInner` = keep tip INSIDE the shape (`dist <= r - boneR`); Plane (type 3): `Normal`=world forward of collider transform, `Distance=dot(parentWorldPos - charaPos, forward)` (CRD:154-168), push out if `dot(p,n) - Distance < R`; `IsEnable`/`IsCharaCollision` gate. Per-bone `CheckCharaCollision`.
Re-imposing the length after each push keeps the chain rigid, so collision rotates the bone rather than stretching it.

## 4. Skirt (SK; NSA:6-20; NSW:6-21)
Two distinct mechanisms:

A. **Normal skirt chains** = ordinary CySpring roots in the BODY spring (hip skirt bones, collisions `Col_B_Hip_Skirt*` etc.); simulated by the cloth solver like hair.

B. **SkirtController "leg-push"** - extra pass that opens the skirt when legs push into it:
- Data (`SkirtParamDataAsset`, SKA:8-27): `_isLongSkirt, _centerBoneName, _kneeL/R_BoneName, _ankleL/R_BoneName, _kneeColliderRadius, _ankleColliderRadius, _influenceAngle (def 30), _influenceMaxAngle (def 90), IsOffsetAngleTargetEndNode, IsScaleCollision, OverrideCollisionList[{CharaId, KneeCollisionSize, AnkleCollisionSize}], _skirtBone[{_rootBoneName, _childBoneName, _isCheckRightLeg, _isCheckLeftLeg, IsIgnoreRaceRun}]`.
  Per-character override: if an override row with `CharaId` exists, radii are replaced (SK:811-820). Collision radii scaled `floor(r*ModelScale*1000)/1000` unless `IsScaleCollision` false (SK:175-187).
- Link (SK:189-299, CTL:1093-1119): only Body spring. Skirt entry s links to CySpring root `R` iff `R.BoneName == SkirtRoot.name` AND `R.ChildBoneList[0].BoneName == SkirtChild.name`; sets `R.LinkSkirtIndex=s` and `OffsetAngle`:
  `OffsetAngle = deg(asin(clamp(boneRadius/dist,-1,1)))` with (default `IsOffsetAngleTargetEndNode`) `boneRadius = prev-to-last child's CollisionRadius`, `dist = |lastChild.pos - root.pos|` (using first child/`root.CollisionRadius` if only 1 child); else max over all i>=1 of `asin(child[i-1].radius/|child[i]-root|)` (SK:301-363).
- Init (SK:677-740): per entry `RootInitRotation=root.localRotation; ChildInitLocalPosition=child.localPosition; IsCheckRight/LeftKnee = flag; IsCheckRight/LeftAnkle = ankle exists && flag; Evaluation=0`.
- Per-frame inputs `_UpdateSkirtArg` (SK:396-457): `NativeArg{ RootPos=skirt obj pos, CenterPos, KneeL/R, AnkleL/R world pos, KneeColliderRadius, AnkleColliderRadius, InfluenceAngle, InfluenceMaxAngle }` and per entry `work{ SkirtRootPos=root.pos, SkirtInitChildPos = root.pos + (parentRot*RootInitRotation)*ChildInitLocalPosition, SkirtInitNormal = initWorldRot*up, RotationAxis = initWorldRot*left (-X), OffsetAngle }`.
- `UpdateSkirt` (SK:460-574), after CySpring: for each entry that is "self-updated" (`IsUpdateSelf`, SK:595-615: no linked CySpring root, OR CySpring not playing) : `root.localRotation = RootInitRotation; work.Evaluation=-1`; refresh args; `NativeSkirtUpdate(&work[i], &arg)` -> out `Evaluation` (degrees); `if Evaluation>0: root.Rotate(left axis, Evaluation, Space.Self)`.
  `SetSkirtExpressionBoneForRaceRun(enable)` (SK:576-593): entries with `IsIgnoreRaceRun` follow `enable`, others always update.
- If linked and enabled, the cloth root goes through `NativeClothSkirtUpdate` and the skirt arg/working is applied inside the chain solve (NAT:124-157); chain nodes carry `SkirtKneeNormal/SkirtNormalPos/IsCheckSkirtKnee` (NCW:0x118/0x128/0x138) -> a knee half-plane clamp per skirt bone [inferred].
- **NativeSkirtUpdate reconstruction [inferred]:** for each checked leg joint J (knee, and ankle if checked) with sphere radius rJ: take skirt direction `d0 = normalize(SkirtInitChildPos - SkirtRootPos)`, `l=|...|`; axis=`RotationAxis`. Find the smallest swing angle `a` about `RotationAxis` (skirt opening outward/up) such that distance from J to the rotated segment `>= rJ`; `Evaluation = clamp(a + OffsetAngle, 0, InfluenceMaxAngle)` max over joints, 0 when the leg is farther than `InfluenceAngle` worth of influence (soft ramp 0..`InfluenceAngle`). Use as geometric fit; tune by eye (defaults 30/90).

## 5. Collision/data usage summary for the port
- A collider = `{name, targetBone, type, offset, offset2, radius, isInner, (distance,normal)}`; each frame recompute `pos = bone.worldMatrix * offset` (scaled by parent lossyScale, CRD:179-193) and capsule end `pos + (offset2-offset)*parentLossyScale` (CRD:348-362).
- Bone->collider binding by **name list** (`_collisionNameList` on root and each child element); child elements without a list get nothing (no inheritance in normal path, BB:439-441; RB:223-262 root uses its own list).

## 6. Minimal viable port

### 6.1 Smallest believable subset (hair / ears / tail / skirt sway)
1. Chains: build from `springParam` (root + `_childElements` bones, linear, DFS order). Need bind-pose world pos/rot per bone, bone length, axis in parent frame (2.5).
2. Fixed 60 Hz step loop; run in model space.
3. Core step 3.4 (stiffness toward animated aim, drag, gravity, Verlet, length constraint, `FromToRotation` write-back), **sequential** over nodes, with `old[0]/oldRot[0]` from the animated parent each frame.
4. Sphere + capsule collision vs `_collisionNameList` colliders (3.8), applied with re-imposed length. This is what keeps skirt/hair out of legs/body/chest.
5. Warm-up 60 steps after load; reset (zero velocity, `prev=cur`) on pose/teleport change.
6. Rotation limits (`_isLimit`, `_limitAngleMin/Max`) - cheap, avoids flips.
Skip first: wind, connected bones, hip-move rate, DynamicRatio, BlendRate (=1), suppression, env colliders, planes, skirt leg-push (add last), `IsAddSpring` nuance.

### 6.2 Inputs per frame
- Animated world transform (pos+rot) of every chain root's PARENT and of every collider's PARENT bone (CPU skinning skeleton before spring write-back).
- Animated *local* rotation of each chain bone (aim target uses animated rotation; keep `initLocalRot` = bind local rot as fallback).
- Optional: hip bone position (for hip-move rate).
### 6.3 Output
- For each simulated bone: `world rotation = FinalRotation` (3.4); then re-derive child world matrices from local offsets, **then** skin. Do spring bones parent->child so each child uses the already-updated parent rotation as `ParentRotation` for the next frame's aim.
### 6.4 Units calibration (BLOCKER-1)
- Implement step with params as `stiffness' = stiffnessForce * Ks`, `drag' = clamp(dragForce * Kd, 0, 0.95)`, `gravity' = gravity * Kg` and expose `Ks,Kd,Kg`. Start from the only hard anchors: Dere defaults (0.0001 / 0.05 / 0) apply to raw floats in ~metre units per step; UmaViewer's tuned map suggests Uma raw values are O(10..10^3): hair `stiffness 15/x`, others `20/x`, `drag` `20..30/x` (DC-UV:107-126, 160-183) [UV, empirical]. Extract real numbers from our own bundles first (log min/max per body part), then choose `K*` so a free-hanging 5-bone hair chain settles in ~0.3-0.5 s with 1-3 visible overshoots at 60 Hz. Gravity sign: Dere `force.y -= g` (positive g pulls down); UV's `-30/gravity` implies Uma gravity values are negative or scaled; check data sign before choosing Kg [inferred].
- Best fix: decompile `CySpringPlugin.dll` `NativeClothUpdate` (cdecl, 17 args; struct NCW 0x168 bytes, NCC 0x4C, NRP 0x20 - layouts in section 0 files) and read the constants.
### 6.5 Fallback if solver fidelity is not worth it
Use UmaViewer's approximation: map each root to a Verlet "DynamicBone" with `damping 0.05-0.1`, `stiffness=clamp01(15|20 / stiffnessForce)`, `elasticity=clamp01(20|30 / dragForce)`, `inert = MoveSpringApplyRate/(2.5|3|4)`, `radius = r*0.8-0.9`, `gravity y = clamp01(-30/gravity)`, limit angles passed through, hair/tail/clothes distinguished by prefab name (DC-UV:95-203) [UV]. Believable but not faithful.

## 7. Open questions (not answerable from these files)
1. Exact native normalization of stiffness/drag/gravity; exact use of `timescale`, `springRate`, `is60FPS` (30fps mode probably scales rates; Dere has `HALF_FPS_RATE=1.5f`, D-CS:36 [inferred]).
2. How `moveRate/addMoveRate/MoveSpringApplyRate` modify forces.
3. Native limit/DynamicRatio (likely `final = slerp(AnimationRotation-based rest, simulated, ratio)`; tail ratio tweened by DOTween for bones whose name contains `Sp_Hi_Tail0_B_`, DR:35-41, 150-253) / AnimationRotation semantics.
4. `NativeSkirtUpdate` and skirt-knee plane exact math; plane collider math.
5. Mapping filename `cloth0N` -> category (inferred 00=Live..04=Training), and bundle path of `SkirtParamDataAsset`.
6. Class `ConnectedBoneData` definition; CySpringCollisionDataAsset serialization (list of `CySpringCollisionData` per container).

## 8. NATIVE SOLVER DECOMPILED (2026-11-10, main session) - supersedes the [inferred] / BLOCKER parts above
Source: the game's own `UmamusumePrettyDerby_Data/Plugins/x86_64/CySpringPlugin.dll` (723 968 B, sha256 3db16696...; copy in
re/uma/bin, gitignored), IDA 9.0 headless (re/uma/bin/decomp.py, decomp2.py -> cyspring_decomp*.c).
`NativeClothUpdate_0` (0x180009100): rotates the root's ParentRotation by parentWork, then calls the per-bone solver
`sub_180009760` for node 0, and for i>=1 copies node i-1's result into node i (+0x90 head pos = tip of i-1, +0x10 parent
rot = final rot of i-1) and calls it again. All call rates = 1, timescale = 1, is60FPS = 1 (CTL).
Per node (NCW offsets: 0 initLocalRot, 0x10 parentRot, 0x20 finalRot, 0x30 boneAxis, 0x40 cur, 0x50 prev, 0x70 aim,
0x80 dir, 0x90 head, 0xC0 length, 0xC4 stiffness, 0xC8 drag, 0xCC collisionRadius, 0xD0 gravity, 0xE8 isLimit? (0xEC),
0xF0 collider count, 0x104 dynamicRatio, 0x108 animationRotation, 0x13C moveSpringApplyRate, 0x144.. wind adds):
```
diff  = prev - cur ; prev = cur                        (30 fps mode: diff *= 0.5)
aim   = (parentRot * initLocalRot) * boneAxis          (rest direction, NOT normalised: boneAxis is unit)
F     = aim * (stiffness*stiffRate/1000/30) + diff * (drag*dragRate/100/30) + windTerms + extraForce/30
F.y  -= gravity*gravityRate/10000/30
new   = cur - diff*ts + F*1.5*ts                       (60 fps; 30 fps: cur - 2*diff*ts + F*3*ts)
k     = moveRate>=0 ? ((1-applyRate)*moveRate + applyRate)*springRate : springRate ; 60 fps: k = sqrt(k)
if k<1: new = lerp(head + aim*length, new, k)          (MoveSpringApplyRate pulls toward the animated pose)
new   = head + normalize(new-head)*length
collide(new) (below) ; skirt-knee plane (0x118..0x130) when enabled
dir   = normalize(new-head) ; final = FromTo(aim, dir) * (parentRot*initLocalRot)
if isLimit: local = inv(parentRot)*final -> euler, clamp to [-min,+max] per x/y, back; new = head + final*boneAxis*length
if dynamicRatio<1: final = nlerp(animationRotation, final, dynamicRatio)
cur = new
```
Collision (`sub_1800072F0`), per collider index in the node's list (<=16), skipped if disabled; positions = targetBone
pos + targetBone rot * offset; particle radius r = collisionRadius:
- type 0 sphere, R = radius: normal -> if |p-c| <= R+r push to c + n*(R+r); inner -> if |p-c| >= R-r pull to c + n*(R-r).
- type 2 capsule a=offset, b=offset2, R: project on segment; if inside (0<t<|ab|) and dist < R+r push out radially;
  otherwise sphere test against the nearer end. 
- type 3 plane: d = dot(p, normal) - distance; if d <= r push p += normal*(r-d).
After every push: p = head + normalize(p-head)*length.

## 9. Skirt leg push and wind as ported (2026-11-10)
- `NativeClothSkirtUpdate_0` (0x180008740): Evaluation = -360, `NativeSkirtUpdate` (0x18000B190) per leg point
  (knee R/L, ankle R/L by flags) -> `sub_18000B670`; if Evaluation > -360 every node of the chain gets the plane
  (point SkirtRootPos - RootPos at +0x128, normal = AngleAxis(Evaluation, RotationAxis) * SkirtInitNormal at +0x118,
  flag +0x138) that the per-bone solver enforces with the node's collision radius.
- `sub_18000B670(work, leg, radius, influence, maxInfluence, center, root)`: s = dot(leg - child, N) + radius; tangent
  point from the root to the leg sphere; angle = acos between the panel direction u and (dot(tangent,u)*u + s*N);
  s < 0 -> candidate -angle; else rotate the child by the angle and fade by the angle around the center between
  it and the leg (1 below influence, linear to 0 at maxInfluence, beyond: max(ev, 0)). Max over legs. acos via the
  CRT dispatcher sub_180021160. Init frame (SkirtController): normal = rot * up, axis = rot * left,
  rot = parentRotation * RootInitRotation; data = clothes/ast_<body>_skirtNN (SkirtParamDataAsset).
- Wind in the per-bone force: F += (lerp(hSlow,hFast,s)*wind.x, lerp(vSlow,vFast,s)*wind.y, lerp(hSlow,hFast,s)*wind.z),
  s = windStrength (NCW 0xD4 vSlow, 0xD8 vFast, 0xDC hSlow, 0xE0 hFast). Ours: wind toward her back, force also scaled
  by s = speed / WindFullSpeed (the game has wind only in races / live, so menus stay calm).
