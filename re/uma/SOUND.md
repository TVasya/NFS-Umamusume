# Uma race sounds (footsteps) - local extraction

## Method (verified 2026-11-09)
1. meta (tools/extractor/uma_meta.py) lists sound as `sound/{s,b,j,v,c,l}/*.acb|.awb`, column e=0. Only ~half are present in dat/ (9523 of 19218).
2. dat files are NOT encrypted: first bytes `@UTF` (ACB) / `AFS2` (AWB). Copy `<name>.acb` + `<name>.awb` side by side (same base name), no key work.
3. Decode with vgmstream-cli (official win64 release, github.com/vgmstream/vgmstream/releases, unpacked to tools/vgmstream/):
   `vgmstream-cli -S 0 -o "out/?n.wav" snd_sfx_race_000.acb` (-S 0 = all subsongs; `?n` = cue name).
4. HCA key: NOT needed for this bank (decodes clean at 48 kHz mono, sane peaks). No key source was required. Other banks may need one (UmaViewer, katboi01/UmaViewer, not checked).

## Source bank
`sound/s/snd_sfx_race_000` (.acb 4.9 MB + .awb 1.0 MB): 84 cues, race UI/SE and footsteps. Raw dump: assets/sound/race_000/ (long cue-list names).
Not decodable (ACB "no subsongs", cue-only banks, awb streams not mapped): atmos_run_ground_turf, story_cheer_racefoot_sound*, story_foot_tunnel*, story_footsand, story_dosudosu_footsteps, story_footstep_gymnasium (tried, left alone).

## Footstep files (assets/sound/foot/), all 48000 Hz mono
| file | dur s | peak | cues it covers |
|---|---|---|---|
| dirt_L_x2.wav | 0.336 | 0.58 | foot_dirt_L, foot_gaze_dirt_L |
| dirt_R_x2.wav | 0.302 | 0.47 | foot_dirt_R, foot_gaze_dirt_R |
| dirt_L_x4.wav | 0.467 | 0.37 | dirt_L + turf_L (+gaze) |
| gaze_turf_L_x2.wav | 0.467 | 0.45 | foot_turf_L, gaze_turf_L |
| gaze_turf_R_x2.wav | 0.482 | 0.48 | foot_turf_R, gaze_turf_R |
| dirt_snow_L_x4 / _R_x4 | 0.467 | 0.52 / 0.50 | dirt snow/wet L/R |
| gaze_turf_snow_L_x4 / _R_x4 | 0.467 | 0.36 / 0.24 | turf snow/wet L/R |
| gaze_turf_w_R_x2.wav | 0.467 | 0.39 | turf wet R |
| cloth_x2.wav | 0.288 | 0.07 | race_cloth, cloth_overrun (clothing rustle, quiet) |

All are one-shots (< 0.5 s); no loops among them. "gaze" = presumably the close/camera-view variant (guess). L/R = left/right foot; play alternately.

## Best picks for footsteps on asphalt
Hard, dry, short: `dirt_L_x2.wav` (0.336 s) + `dirt_R_x2.wav` (0.302 s), alternate L/R; both are the dry dirt hoof hit. Layer `cloth_x2.wav` very quietly if wanted. Turf files are softer/longer (grass), not suited to asphalt. Tune pitch/gain per runner speed in the mod.
