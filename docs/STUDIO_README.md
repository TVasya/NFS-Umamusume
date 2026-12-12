# Uma Studio — photo and animation mode (test build)

Uma Studio freezes the game world and lets you pose Umas, place cameras and lights, take screenshots, animate and
render videos. Panels follow Koikatsu's CharaStudio. Keys, gizmo, camera and timeline follow Blender.

## Open / close
- **F3**: studio on / off, in free roam and in the menus (garage, car select). The game gets no input while it is
  open; **System > Pause world** (on by default) also stops the world / the menus. With unsaved changes it asks to
  Save / Discard / Cancel. Going between the menus and free roam starts a new scene.
- **H**: hide / show the panels
- **P**: screenshot (saved to `<game folder>\Screenshots`)
- **C**: studio camera on / off

## Screen layout
- **Left column**: Image / Video mode, Add (Uma, camera, key / rim light), Scene (save / load scenes with
  thumbnails), System (camera mode and speed, render mode, face key names, Move Controller box, undo / redo,
  reset panel places), Screenshot, Close.
- **Left edge**: the toolbar: Move / Rotate / Scale and the pivot point (see "Several at once").
- **Top right**: Global / Local (gizmo axes), then the scene tree (every Uma, her bones and targets, cameras, lights).
- **Right, under the tree (the inspector)**: the selected Uma's panels (Outfit, Motion clips, Face, FK, IK, Hands,
  Pose), or the selected camera / light. It shows while something is selected.
- **Bottom left**: Place (her position, turn, size, gizmo mode).
- **Bottom**: camera bookmarks (press Save, then a number to store the view; a number goes back to it), or the
  timeline in Video mode.
- Every panel can be dragged; places are remembered (System > Reset panel places).

## Camera
| Input | Orbit | Fly (default) |
|---|---|---|
| Middle mouse drag | orbit round the selection | — |
| Shift + middle mouse | pan | — |
| Wheel | zoom | fly speed |
| F | focus on the selection | focus |
| Right mouse held | — | look around |
| Right mouse + W A S D, Q / E | — | move, down / up (Shift fast, Ctrl slow) |

` (the key left of 1) switches Orbit / Fly.

## Selecting
- Click her body, a row in the tree, a bone circle (FK) or a target (IK) to select it. Click empty space to deselect.
- **Shift + click** adds to the selection. The last one picked is the **active** one (bright green); the others are
  darker green. Shift + click the active one to drop it.
- **A** selects all, **Alt + A** none. Bones go with bones; Umas, targets, cameras and lights go with each other.
- Shift + click another Uma to select several Umas. A plain click on another Uma makes her the one the panels edit.
- **Delete** removes everything selected that can go: added Umas, cameras, lights.

## Moving, turning, sizing
- Drag the gizmo handles, or use the Blender keys: **G** move, **R** rotate (twice: free trackball), **S** scale.
  During G / R / S: **X / Y / Z** lock to an axis, **Ctrl** snaps, **left click / Enter** applies, **Esc / right
  click** cancels.
- **G** moves freely (in the view's plane). Press **G again** to slide along the ground: Umas follow the road under
  them and pass through walls. G a third time: free again.
- Hold **Shift** while dragging (handles, G / R / S) for fine moves: the mouse counts a tenth.
- **Snap to ground** (Place) drops her onto the road (in the menus: onto the floor or the turntable).
- **Reset place** (Place) puts her back where she started: your Uma at her spot, an added one where she was added.
- **Ctrl+Z** undo, **Ctrl+Shift+Z** or **Ctrl+Y** redo: poses, adding / deleting Umas, cameras and lights, their
  moves, outfits, keys and markers.

## Several at once
- Move moves everything selected by the same amount. Rotate and Scale work round the **pivot point**: the toolbar
  button under Move / Rotate / Scale, or the **.** key:
  - **Median Point** (default): the middle of the selection. **Bounding Box Center**: the middle of the box round it.
  - **Active Element**: the active one. **Individual Origins**: each one turns / sizes in place.
  - **3D Cursor**: **Shift + right click** puts the red and white cursor on a joint, a target, an Uma or the ground.
    "Cursor to Selected" in the same menu.
  - **Only Locations**: things move round the pivot but keep their own turn and size.
- FK bones only turn, each about its own joint: select a chain (a finger, the spine, the tail) and rotate to curl it.
  Several finger masters selected curl together with S.
- Her IK targets move with her. The Place panel changes every selected Uma.

## Posing
- **Motion clips**: T-pose, or any of the game's clips (filter by name, play / pause, frame, speed), and your own
  exported clips ("[mine]").
- **Face**: expressions by part, single shape keys, eyes, blink, comic eyes, where she looks.
- **FK**: turn single bones (green circles on her).
- **IK**: hand / foot / hips targets, elbows / knees, foot roll (the yellow arc behind the heel). "Bake to FK" turns
  the IK pose into FK.
- **Hands**: finger poses; the finger masters (sticks with a square) curl a finger with S, turn it with R.
- **Pose**: save / load a pose and use it on any Uma.

## Cameras and lights
- Add > Camera puts a render camera where you are looking. Its panel has FOV, roll, **Look through** (Numpad 0) and
  **Pin preview** (its picture in a small movable panel). Turning Look through off puts your view back.
- While looking through, the shot is a frame in the middle of the screen; the rest is darkened (Frame size,
  Passepartout).
- **Video overlay** per camera: a video file (Add new video... copies one into `UmaStudio\video`) laid over the shot,
  with opacity, Stretch / Fit / Crop, its start frame, By time / By frame, and optional sound. Use it to match the
  shots of an existing video. Copy / paste it between cameras.
- Add > Key light / Rim light: a sun with an arrow. Colour, strength and how much of the game's light stays. Lights
  affect the toon render modes.

## Scenes
Scene > type a name > Save. Saves every Uma, her pose, cameras, lights, the timeline and the audio to
`<game folder>\UmaStudio\scenes` (`.umascene` + `.png` thumbnail; poses go in `UmaStudio\poses`). Load / Delete from
the same list; New scene starts empty.

## Animating (Video mode)
Switch with **Image / Video** at the top left (or **Ctrl+Tab**). The timeline sits at the bottom.
- Keys are per channel, as in Blender: a key on the face does not freeze the body. Channels: her place, motion, each
  FK bone, finger curl, each IK target / pole / hips / foot roll, face, each shape key, look, tail.
- **I** keys what the mouse is over (a field), else the selected bones / targets, else (her alone selected) everything.
  **Auto-key** keys only what each finished edit changed.
- Field colours: **yellow** = keyed on this frame, **green** = animated, **orange** = changed since the key.
- **Space** plays, **Left / Right** step a frame, **Shift+Left** goes to the start. Click or drag the ruler to scrub.
  Wheel zooms the timeline, Ctrl+wheel or middle drag pans, Home shows it all.
- Each Uma's row opens into Place / Body / IK / Face / Look / Tail / Motion rows. "Only Show Selected" shows the
  Summary and the selection's rows.
- Keys: click to pick (Shift adds, Ctrl picks a range), drag to move, right click for Smooth / Linear / Constant or
  Delete. Delete / X removes picked keys (on a sub-row: only its part). Ctrl+C / Ctrl+V copy and paste at the playhead.
- Cameras and lights have their own rows and keys.
- **M** adds a marker. Right click a marker to rename it or make it a camera switch (from there on you look through
  that camera).
- **Export clip** saves the selected Uma's animation (frame 0 to end, with her movement across the scene) to
  `<game folder>\UmaStudio\clips`. It shows up in every Uma's Motion clips list as "[mine] name".
- **Audio**: pick a file with the Audio button (Add new audio... copies one into `UmaStudio\audio`; wav, mp3, ogg,
  flac, m4a, wma). It plays with the timeline, a frame's worth plays while you scrub, its waveform shows under the
  Summary row. Drag the waveform (or set "starts at frame") to line it up; the volume is in the same menu.
- **Render** saves frame 0 to end as the view shows it (look through a camera, or use camera markers), without the
  panels, to `<game folder>\UmaStudio\renders\<name>`: an MP4 (with the audio track) and / or PNG frames.
  "Run the world" lets traffic and the environment move in the video. Click the button again to stop.
- Frame, end and fps take effect on Enter. Changing fps keeps keys at the same time.

## Known issues
- The camera preview does not show cars, particles or her shadow.
- Lights only work in the toon render modes; only the first key and first rim light count.
- Undo works per Uma, not for the whole scene (moving other selected Umas is not undone).
- The studio works in free roam only, not in the menus.
