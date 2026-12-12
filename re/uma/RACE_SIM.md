# Umamusume race simulation - reusable formulas (research, 2026-11-09)

Sources (community reverse engineering; extraction via web fetch, which sometimes dropped
fraction bars/sqrt - those are reconstructed and marked "(reconstructed)"):
- [GT]  https://gametora.com/umamusume/race-mechanics
- [UG]  https://uma.guide/guides/target-speed , /race-stats , /race-mechanics , /race-phases
- [UW]  https://umamusu.wiki/Game:Mechanics
- [KAK] KuromiAK "Race Mechanics" Google Doc https://docs.google.com/document/u/0/d/15VzW9W2tXBBTibBRbZ8IVpW6HaMX8H0RP03kq6Az7Xg/mobilebasic
  (the primary source the others cite; only partially readable by our fetcher; its HP section extraction was unreliable and is NOT used)
- Not reached: Japanese wiki (wikiwiki.jp), umalator / alpha123 uma-tools source (README URL 404). Open follow-up: read umalator source for exact tick code.
Tags: [2+] verified in 2+ sources, [1] single source, [?] unknown/unverified.

## 0. Units and tick
```
tick  = 1/15 s (0.0666 s, "15 fps")            [2+] KAK, UG race-mechanics
1 horse length = 2.5 m                         [2+] GT, UG
speed in m/s, accel in m/s^2, distance in m (course 1000..3600 m typical)
race split: 24 sections of course/24 m         [UG race-phases][UW pace-down 1/24]
```
Phases (GT says sixths; UG says sections - same thing, 24 = 4x6):
```
Early  = first 1/6   (sections 1-4)            [2+]
Mid    = 1/6 .. 4/6  (sections 5-16)           [2+]
Late   = 4/6 .. 5/6  (sections 17-20)          [2+]  (UG: "accel zone")
Spurt  = 5/6 .. end  (sections 21-24)          [2+]
Position Keep active in sections 1-10          [UG]
```
Start speed 3 m/s [GT, UG]. Start delay: random up to 0.1 s per runner; "late start" at >=0.066 s (Wit does not affect it) [GT].

## 1. Speed
```
BaseSpeed = 20.0 - (CourseDistance - 2000) / 1000          [2+] UG,(KAK cited via search)
  -> 1200 m: 20.8   2000 m: 20.0   3000 m: 19.0   3600 m: 18.4   (computed)

BaseTargetSpeed = BaseSpeed * StylePhaseCoef
                  + IsLateRace * ( sqrt?(500*Speed)*DistProf*0.002 )     [1] UG (reconstructed; UG shows "500×SpeedStat×DistanceProf×0.002" - sqrt form unconfirmed, verify vs umalator)
TargetSpeed = (BaseTargetSpeed | LastSpurtSpeed) * PositionKeepCoef
              + ForceInMod + SkillMod + SlopeMod + MoveLaneMod        [1] UG
```
Style x phase coefficients [1 UG; GT consistent with 20 m/s early/mid, 25 spurt scale]:
```
Style          Early   Mid    Late/Spurt
Runaway        1.063   0.962  0.95
Front Runner   1.0     0.98   0.962
Pace Chaser    0.978   0.991  0.975
Late Surger    0.938   0.998  0.994
End Closer     0.931   1.0    1.0
```
Aptitude (distance proficiency, speed term): S1.05 A1.0 B0.9 C0.8 D0.6 E0.4 F0.2 G0.1 [1 UG]
Aptitude (surface, accel term): S1.05 ... G0.1 [1 UG race-mechanics]; distance accel mods E0.6 F0.5 G0.4 [1 UG]
Wit strategy-aptitude factor: S1.1 A1.0 B0.85 C0.75 D0.6 E0.4 F0.2 G0.1 [1 UG] (GT: S+10%, D-40%, G-90%; partial match)
Min speed (any time, incl. 0 HP) [1 UG]:
```
MinSpeed = 0.85*BaseSpeed + 200*sqrt?(Guts)*0.001    (reconstructed; UG: "200×EffectiveGuts×0.001", sqrt unconfirmed)
```
Force-in (position-keep boost) = Random(0..0.1) + {Front 0.02, Pace 0.01, Late 0.01, End 0.03} m/s [1 UG]
Skill modifiers: additive m/s (section 5).

### Stats [2+]
```
stat clamp 1..2000; raw above 1200 counts half: eff = 1200 + (raw-1200)/2   (1500 -> 1350)  [GT, UW]
career mode adds flat +400 to all stats                                     [GT, UG]
mood multiplier on stat: Great 1.04, Good 1.02, Normal 1.0, Bad 0.98, Awful 0.96  [UG; GT: +-2%/level]
Speed bonus vs course (racecourse modifier, by base stat band of 300): +5%,+10%,+15%,+20%
   (<=300:0.05, 301-600:0.1, 601-800:0.15, >=901:0.2 as printed by UG; bands odd - [1], unverified)
Ground (heavy/soft): Speed -50 (heavy only); Power -50 (turf non-firm) / -100 (dirt, except good=-50)  [2+] GT, UG
```

## 2. Acceleration / deceleration
```
Accel = BaseAccel * sqrt(500*Power) * StylePhaseCoef * SurfaceProf * DistProf + SkillMod + StartDashMod   [2+] UW, UG (sqrt per UW)
BaseAccel = 0.0006 (flat/downhill)  0.0004 (uphill)                                        [2+] UW, UG
StartDashMod = +24.0 m/s^2 until speed >= 0.85*BaseSpeed (start dash)                    [2+]
```
Accel strategy/phase coefficients [1 UW]:
```
Style         Early  Mid   Late/Spurt
Front Runner  1.0    1.0   0.996
Pace Chaser   0.985  1.0   0.996
Late Surger   0.975  1.0   1.0
End Closer    0.945  1.0   0.967
Runaway       1.17   0.94  0.956
```
Worked example [GT]: A aptitudes, 1200 Power -> ~0.46 m/s^2 base; 20->25 m/s takes ~11 s; with skill accel +0.2..+0.66 m/s^2 ~7.5 s.
(Note: the printed BaseAccel 0.0006 with the sqrt formula gives ~0.46 at 1200 Power only if units are scaled; treat UW constants as formula-internal and calibrate against GT's 0.46 example. [?] units)
Per-tick: speed += clamp(accel*dt) toward TargetSpeed.
Deceleration (applied when speed > target) [1 UG race-mechanics]:
```
early -1.2 ; mid -0.8 ; late -1.0 ; pace-down -0.5 ; out of HP -1.2   (m/s^2)
```

## 3. HP / stamina
```
MaxHP = 0.8 * StyleHPCoef * Stamina + CourseDistance[m]                  [1 UW]
StyleHPCoef: Front 0.95, Pace 0.89, Late 1.0, End 0.995, Runaway 0.86   [1 UW]  (GT: Late/End vs Pace ~11% spread - consistent)
HPdrain/s = 20.0 * (CurrentSpeed - BaseSpeed + 12.0)^2 / 144.0 * StatusMod * GroundMod   [1 UW]
StatusMod: rushed 1.6 ; pace-down 0.6 ; downhill-accel mode 0.4 (x0.4 = -60%)      [UW; GT rushed 1.6 [2]]
GutsMod (last spurt phase only) = 1.0 + 200/sqrt(600*Guts)                 [1 UW]
GroundMod: soft/heavy +2%/s extra (GT; exact formula [?])
Recovery skills: heal % of max HP (e.g. 0.055 = 5.5%)                      [1 GT]
```
Sanity: at speed = BaseSpeed drain = 20*(144)/144 = 20 HP/s; 2000 m at 20 m/s = 100 s -> 2000 HP ~ matches the "+Distance" term (computed).
0 HP: target speed collapses to MinSpeed, decel -1.2 [UG]; no other penalty stated ([?] whether also lane/pos changes).
Special drains: rushed 1.6x, Spot Struggle (front 1.4x, runaway 3.5x) [GT].

## 4. Positioning, lanes, slopes, blocking
```
UphillMod   = -(SlopePercent * 200 / Power)  m/s (target speed)         [2+] UW, UG
DownhillMod = +(0.3 + SlopePercent/10) m/s ; entry chance per s = Wit*0.04 %   [2+] UW, UG ; HP drain x0.4
MoveLaneMod = sqrt(0.0002*Power)  m/s (extra target speed while changing lane)  [1 UG]
LaneMoveTargetSpeed = 0.02*(0.3 + 0.001*Power) * firstMoveLanePointMod * orderMod  [1 UW]
Lane change accel = 0.02 * 1.5                                          [1 UW]
Block (follower behind a slower runner):
   speed cap = (0.988 + 0.012*DistGap^2) * BlockerSpeed          [1 UG]
   LaneGapThreshold = (1.0 - 0.6*DistGap^2) * 0.75 * LaneWidth   [1 UG]
Position Keep: sections 1-10; pace-up / pace-down thresholds by style [GT]; max non-normal duration 1/24 course (Runaway 3/24) [GT].
Lane width, course width, corner radius speed penalty: [?] NOT found in any readable source. (Corner effect appears to be only lane-position/distance, no explicit speed formula located.)
```
Rushing (kakari) [GT]: starts mid early..mid mid; ends max 12 s; check every 3 s with 60% end; 1.6x HP drain.
Spot struggle (front runners <3.75 m apart, runaway <5 m) [GT]; Dueling: speed diff <0.6 m/s, within 3 m >2 s, HP>15%, final straight [GT].

## 5. Last spurt and skills
```
Spurt decision at start of Late phase: if HP enough to finish at spurt speed -> spurt now [GT]; recalc chance = 15 + 0.05*Wit % [1 UG]
LastSpurtSpeedMax = (BaseTargetSpeed_Late + 0.01*BaseSpeed)*1.05
                    + sqrt?(500*Speed)*DistProf*0.002 + (450*Guts)^0.597*0.0001   m/s   [1 UG] (sqrt on speed term unconfirmed)
Stamina contest: Stamina>1200, race>2100 m, at max spurt speed -> extra spurt speed [GT, details unknown]
Power >1200 "conservation" releases accel bonus at spurt [GT, details unknown]
Skill: adds m/s to TargetSpeed (speed skill) / m/s^2 to Accel / % MaxHP heal; duration scales:
   Duration = BaseDuration * CourseDistance / 1000 ; same for cooldown            [1 UW]
Typical skill magnitudes: accel +0.2..+0.66 m/s^2 [GT]; speed-skill values +0.15/+0.25 m/s style [?] not verified here
```

## 6. Useful design notes for a controllable NFS runner (our own mapping, not from sources)
- Treat the Uma as a speed/accel/HP state machine; the player supplies lane (steering) and a "sprint" intent:
  hold = last spurt target speed (LastSpurtSpeedMax) while drain uses GutsMod; release = BaseTargetSpeed.
- HP bar is the player's stamina: drain table above makes cruising at BaseSpeed ~20 HP/s and faster costs quadratically
  ((v-base+12)^2); 0 HP -> clamp to MinSpeed (~0.85*Base) with -1.2 decel = natural "exhausted" state.
- Slopes map to NFS road grade: uphill -SlopePct*200/Power; downhill bonus with HP discount.
- Lane change costs speed (MoveLaneMod positive, accel 0.03) and blocking cap 0.988..1.0 x leader speed gives drafting-like behavior.
- Scale: Uma speed ~20 m/s (72 km/h) is slow vs NFS cars; scale factor for the mod is a design choice, keep ratios (target/base) and HP/s.
- Tick: run logic at fixed 15 Hz and interpolate, to stay faithful.

## 7. Unknowns / follow-ups
1. Exact sqrt placements (Speed term, MinSpeed) - read umalator (github.com/kachi-dev/uma-tools / alpha123) source.
2. Acceleration unit calibration (0.0006 vs 0.46 m/s^2 example).
3. Lane/course width, corner speed effects, position-keep distances per style.
4. Skill value catalogue (use GameTora skill data or master.mdb in the game client).
5. JP wiki not consulted.
