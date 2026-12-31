# Uma Studio — controls (audit, session 26, 2026-11-23)

The rule (docs/STUDIO_PLAN.md "Interaction model"): panels follow CharaStudio; viewport keys, gizmo and camera follow
Blender = NFSMW MapEditor. A new control goes into this table with its reference, and is checked against the rest.

## Global
| Input | Action | Reference |
|---|---|---|
| F3 | studio open / close (world frozen) | ours ([Studio] Key) |
| H | panel on / off | ours ([Studio] PanelKey) |
| P | screenshot | ours ([Studio] ShotKey) |
| C | our camera on / off (the game's / another mod's) | ours ([Studio] CameraKey) |
| ` / ~ (Ё) | camera Orbit <-> Fly ([Studio] FlyKey, 0 = none) | Blender (Shift+` fly) |
| Ctrl+Z | undo (poses; adding / deleting Umas, cameras, lights; camera / light moves; outfits; keys, markers, timeline settings) | Blender |
| Del | delete the selection: added Umas, render cameras, lights (several at once; your own Uma stays) | Blender (X / Del) |
| Ctrl+Shift+Z, Ctrl+Y | redo | Blender / Windows |

## Camera
| Input | Orbit | Fly (default) |
|---|---|---|
| MMB drag | orbit about the selection | — |
| Shift + MMB drag | pan (moves the pivot too) | — |
| Wheel | zoom | fly speed |
| F | focus the selection (pivot back on it) | focus |
| RMB held | — | look |
| RMB held + W A S D, Q / E | — | move, down / up (Shift fast, Ctrl slow) |
References: Orbit = Blender; Fly = Unity's scene view (keys only while RMB is held, so they stay free for G / R / S).

## Looking through a render camera (session 30; Blender's camera view)
| Control | Action | Reference |
|---|---|---|
| Camera panel: Frame size | the shot's frame as a share of the screen (the view widens round it); 1 = whole screen | Blender camera view zoom |
| Camera panel: Passepartout | darkness outside the frame (0.5; 1 = black bars), per camera | Blender Camera > Passepartout |
| Camera panel: Video overlay | a file from UmaStudio\video (Add new video... copies one in), Show, Opacity, Stretch / Fit / Crop | Blender camera Background Images (Front) |
| Drag a panel's left / right / bottom edge | its size (Scene, the options panels, the pinned camera and the timeline: width; the timeline's height is its top grip); System > Reset panel places undoes it (session 41) | ours |
| V or Numpad 0, Look through (top right) | through the camera looked through / selected last (else the first) and back; none needs to be selected (session 41) | Blender (Numpad 0) |
| O, Overlay (top right) | that camera's video overlay on / off (session 41) | ours |
| By time / By frame | own speed / one video frame per timeline frame | Vasya (Blender only has by frame) |
| starts at frame, At playhead | where the video's beginning sits | Blender frame_start |
| video slider + < > + Match to playhead | find a moment in the video alone, then pin it to the playhead | ours (Blender has only the frame field) |
| timeline video strip drag | moves the start (like the audio row) | ours |
Renders (MP4 / PNG) and the preview never show the frame, passepartout or video in the output.

## Selection
| Input | Action | Reference |
|---|---|---|
| LMB on a tree row | select it | Blender outliner / CharaStudio workspace |
| LMB on the tree's empty part | deselect | Blender outliner |
| LMB on her body | select her | Blender |
| LMB on a bone dot (FK panel) / a target cross | select it | CharaStudio |
| LMB on empty viewport | deselect | Blender |
| Shift + LMB (any of the above) | add it / make it the active one / on the active one: drop it (session 31) | Blender |
| Shift + LMB on nothing | keeps the selection | Blender |
| Ctrl + LMB on a tree row | add it / take it out (as Shift) | Blender outliner |
| LMB drag on empty viewport | box select: bones / finger masters (when shown) else Umas (whole body), targets, cameras, lights | Blender Select Box |
| Shift / Ctrl + box | add to / take out of the selection | Blender |
| A / Alt + A | select all (bones with a bone active, else her, her targets, cameras, lights) / none | Blender |
| . or the toolbar's pivot button | Transform Pivot Point: Bounding Box Center, 3D Cursor, Individual Origins, Median Point, Active Element; Only Locations; Cursor to Selected (saved with the panel places) | Blender |
| G, then G again | G: free move in the view plane (Blender); G G: slide along the ground, Umas dropped onto the road; G again: free (session 31, replaces Stay on ground) | Blender |
| Shift + RMB click | put the 3D cursor on what is under the mouse: a bone joint, a target, an Uma's body, else the ground at her feet | Blender |

Several selected: the active one (last picked) is drawn lime, the others darker green. Bones mix only with bones;
her, targets, cameras and lights with each other. Move moves all by one offset (gizmo on the pivot); R / S turn /
size the places about the pivot and turn the items' own turns (not with Only Locations). Bones always turn each
about its own joint by the same turn (a selected chain curls). Finger masters selected together curl together.
Her targets with her selected ride with her (she becomes the active one). Shift + click another Uma adds her. I keys every selected bone / target's channels.

## Animation mode (Video): timeline and dope sheet
| Input | Action | Reference |
|---|---|---|
| Space | play / stop | Blender |
| Left / Right | a frame back / on | Blender |
| Shift + Left | to the start | Blender |
| LMB / drag on the frame ruler | scrub | Blender |
| Wheel / Ctrl + wheel / MMB drag over the timeline | zoom / pan / pan | Blender |
| Home | view the whole range | Blender |
| I | key: the hovered field's channel, else the selection's channels, else every channel | Blender |
| Auto-key button | each finished edit keys the channels it changed | Blender |
| LMB on a key / Shift + LMB / Ctrl + LMB | pick / toggle / pick the range from the last clicked | Blender dope sheet |
| drag keys | move them on frames | Blender |
| RMB on a key | interpolation (smooth / linear / constant), delete | Blender |
| Delete / X | delete the picked keys (on a sub-row: only its channels) | Blender |
| Ctrl + C / Ctrl + V | copy / paste keys at the playhead (with their channels) | Blender |
| M | add a marker at the playhead; drag moves; RMB: name, camera switch, delete | Blender |
| RMB on a camera marker | switch the looked-through camera there | Blender (bind camera to markers) |
| RMB on a marker > Uma switch (showcase build only, `build.ps1 -Showcase`; also Beats..., Ripple, Orbit) | the active added Uma becomes the picked Uma from this marker on (pink markers); before her first one she wears her own outfit | ours (session 41) |
| Beats... (Video panel) | Uma switch markers on the music's beats for the active added Uma: BPM, first beat, every N beats, count, random, A to Z or game order; Remove hers | ours (session 41) |
| Insert (Video panel) | an Uma switch marker of the active added Uma at the playhead; the other markers keep their times, the Umas after it move one marker on (the last takes the next unused Uma in game order) | ours (session 41) |
| Ripple (Video panel; Alt flips it for one drag) | dragging a marker moves every later marker by the same amount | ours (session 41) |
| Camera panel > Orbit | on the timeline the camera circles the active Uma from where it is, evenly, at Speed deg/s (+ counter-clockwise from above); Start here re-takes the camera's place; keys keep only the FOV | ours (session 41) |
| Loop / end / fps fields | loop playback, range, frame rate (on Enter; keys keep their time) | Blender |
| Only Show Selected | Summary + the selection's rows (on by default) | Blender |
| audio row drag / Volume | move the audio's start / its loudness | ours |
| Export clip | save the animation as a clip (UmaStudio\clips, "[mine]" in Motion clips) | ours |
| Render | MP4 / PNG frames through the looked-through camera; Run the world | ours |

## Gizmo and modal keys (on the selection)
| Input | Uma | Target (look / IK / elbow-knee) | Bone |
|---|---|---|---|
| LMB drag on a handle | move / rotate / scale by mode | move | rotate (rings) |
| G | grab in the view plane (mode -> Move); G again: slide along the ground | grab in the view plane | — |
| R | rotate about the view (mode -> Rotate); again: trackball | — | rotate about the view; again: trackball |
| S | scale all (mode -> Scale) | several selected: size their places about the pivot | finger master: curl (all selected masters) |
| X / Y / Z during G / R / S | lock to the world axis (S: her axis); again frees (G on her: Z = height) | lock to world axis | lock to the bone's axis |
| Ctrl during a drag | snap (0.1 m, 15 deg, x0.1) | snap 0.1 m | snap |
| LMB / Enter | apply a modal action | apply | apply |
| Esc / RMB | cancel a modal action | cancel | Esc cancels |
Reference: NFSMW MapEditor EditorGizmo + MainWindow.Gizmo (= Blender's G / R / S / X / Y / Z / second R).

## Clashes found and fixed (session 26)
- Fly's W A S D were always live: S started a scale while flying. Now they move only while RMB is held (Unity), and
  G / R / S do not start while RMB is held.
- G on the Uma had only Z (height); X / Y now lock too, as G on a target and R / S.
- Axis-lock keys fired with Ctrl (Ctrl+Z / Ctrl+Y = undo / redo during a modal action): they now ignore Ctrl.
- RMB cancels the Uma's G grab too (as R / S and the target G).

## Open
- Bone R: RMB does not cancel yet (Esc does).
- Bone G / S: nothing yet (bones are FK rotations; finger masters will scale).
- C (camera on / off) and P / H are single letters outside Blender's map; fine while nothing else uses them.

## The car (session 33)
Your own car, when it is a stock car (an Uma car has no model): "Car (MODEL)" in the scene tree, its controllers under it.
Research and design: docs/navyki/car_rig.md.
| Input | Action |
|---|---|
| LMB on its wire box / its tree row | select it (the game draws its outline) |
| G / R on the car | move / turn it |
| a wheel's ring, G / R | G: that wheel's height (up / down only, as Rigacar's damper); R: roll |
| orange diamond ahead of it, G | steer (only the sideways move counts) |
| pink circle over the roof, G | body: forward / side = pitch / roll, up = lift; the wheels stay down |
| Car panel | the same as numbers; Wheels roll as it moves; Wheels back in place; Back to the game's place |
| I | keys the picked part's groups: car = Place, wheel ring = Heights + Slides + Roll, diamond = Steer, circle = Body; one dope sheet row per group |
Closing the studio gives the car back to the game where it was taken. Scenes save the car and which player they were
saved with; loading with another player shows a warning (an Uma player keeps the scene's car hidden but saved).
