Disclaimer
Myself I'm not a fan of mashup mods (and even rather hate them). Made rather because one guy made same mod but decided not to release it and got into the news and whose video was posted EVERYWHERE which pmo.

This mod adds horse girls from Umamusume game to Need for Speed Underground 2.
They are added as cars (similar to addon car mods), with working animations, customization, training, real physics and other features, including proper ui elements that fit the game's design.

Files from Umamusume games are not included to avoid 6 gigabyte download and redistribution issues.
The mod includes an extractor so you can extract Umamusume's assets the mod requires on your own.

Currently supports only Underground 2 but it may support other NFS games in the future.

Features:
1. 80+ Umas (exact count depends on your game region, global has 84, jp has 100+), each with her own outfits (racewear, uniforms, casual and more) as customization (Visuals > Outfit)
2. Real Uma behavior (horse does not behave like a car): gait from walk to full sprint, idles, footsteps, last spurt
3. Lore friendly logos, icons, UI (ui elements that fit game's original design)
4. Supports both vanilla game's and umamusume's actual shaders (shader used for underground 2's NIS characters and shader from Umamusume game).
5. Training instead of the Performance shop: Speed, Stamina, Power, Guts, Wit
6. Uma stat bars and ranks on the car select screens
7. Voice lines with lip sync and subtitles that play at various events (race start, finish, wall hits, outfit change, menus, new messages)
8. Uma HUD: the tachometer shows her stride rate, the NOS gauge her last-spurt HP
9. Uma opponents in races, with their own running and spurt tactics
10. Drag races as an Uma (lane changes, Uma drag HUD)
11. Hair, ears, tail and skirt swing and react to wind and speed
12. Uma Studio: Blender and CharaStudio inspired photo and animation mode (F3, see "Studio Guide.txt"). Also supports cars.

Requirements:
1. Umamusume Pretty Derby (for asset extraction) - https://store.steampowered.com/app/3224770/Umamusume_Pretty_Derby/
   With all its data downloaded (in the Uma game: title screen menu > Download all data).
2. ASI loader (comes with widescreen fix)
3. 4GB patch to avoid memory issues - https://ntcore.com/4gb-patch/
4. NFSU2 Unlimiter, LATEST pre-release: https://github.com/nlgxzef/NFSU2Unlimiter/releases
   Keep "ExtendFeCarLimits = 1" in NFSU2UnlimiterSettings.ini.
   Older versions (eg. v3) will NOT work.
5. Free disk space: about 16 GB for the extracted data plus 6 GB in the UG2 folder for all umas
   (less if you pick fewer Umas).

Installation:
1. Copy the "Scripts" folder from "Mod Files" to your game directory.
2. Extract the "Extractor" (Avoid using protected folders like Program files because it might cause some issues, better extract it to a separate drive)
3. Run Extractor\UmaExtractor.exe
4. Set the Umamusume folder and the UG2 folder, pick the Umas you want, press Go.
   The Umamusume folder is usually C:\Program Files (x86)\Steam\steamapps\common\UmamusumePrettyDerby
   (in Steam: right click the game > Manage > Browse local files). (Optionally you can choose custom extraction folder if you want to store extracted assets somewhere else.) 84 Umas take about an hour; one Uma a few minutes.
5. Run the game, create new savegame (recommended: on an older save not all Umas may show up). Umas will appear in the car selector.

The extractor keeps extracted data for later use, by default it's next to UmaExtractor.exe (unless you chose custom dir).
You should keep the folder to avoid extracting again if you wish to install the mod to other game copies, update the mod or add umas you did not extract previously.

Updating to a new version:
1. Back up Scripts\NFSUma.ini if you changed anything (the new one replaces it).
2. Copy the new "Scripts" folder over the old one.
3. Run the new extractor once with the same "Extracted Umas" folder (copy it over from the old Extractor folder):
   it only remakes what changed.

Uninstallation:
1. Delete "NFSUma.asi", "NFSUma.ini", "NFSUmaData" and "NFSUmaLogs" from UG2\Scripts folder
2. Delete the Uma inis from UG2\Scripts\UnlimiterData (UWEEK.ini, UGOLDSHIP.ini...; every Uma ini starts with the
   line "; NFS Umamusume: Uma car slot", so other addon cars' inis are easy to tell apart)
3. Delete the Extractor folder


Stats (different from the Umamusume Pretty Derby):
Speed   - cruising top speed                      untrained 100: ~144 KM/H   trained 1200: ~288 KM/H (with spurt goes up to 378 KM/H)
Stamina - HP the last spurt can spend             1000 HP -> 1600 HP
Power   - acceleration                            6 -> 8.5 m/s2
Guts    - how much faster the last spurt is       +27 KM/H -> +90 KM/H
Wit     - cornering at high speed (not skills)    ~70 -> ~90 degrees per second

Training:
Training is done in the Performance shop. Like in the Umamusume game, each training raises its own stat
and one or two others (Speed training also gives Power, Wit training also gives Speed, and so on), and every
Uma has her own growth bonuses. 
In the career it costs cash (750 + 250 per level), in quick race it is free.
Progress is saved per Uma in Scripts\NFSUmaData\saves.

Opponents:
By default you race Umas when you run as an Uma and cars when you drive a car. NFSUma.ini can change it to
mixed, cars only or Umas only, and how hard the Uma opponents are.


Controls and keys:
Horsegirls use game's own controls (follows the keybindings you set in game's own options). 
Gas - run
Brake - slow down / step back
Steer - turn
Nitrous - last spurt (uses HP)
Other controls
F3      - Uma Studio on / off (free roam and menus)
F4      - switch lighting mode
F8      - next voice line in the menus
Keys F4 and F8 can be changed in NFSUma.ini.

Settings:
Scripts\NFSUma.ini - every option is explained in the file. Useful ones:
[Runner] SpeedScale        - how fast the Umas are
[AI] Opponents             - match / mixed / cars / umas
[AI] Pace                  - how fast the Uma opponents are
[AI] DrawUmas              - how many other Umas are drawn (lower it if FPS drops when you have any mods that increase amount of opponents)
[Render] Mode              - 1 game lit, 4 Uma toon
[Training] GainScale       - how fast training goes
[Voice] Enabled            - 1 play voicelines, 0 disabled
[Voice] Subtitles          - 1 show, 0 hide

Fine tuning is in Scripts\NFSUmaData\NFSUma.data.ini, which every release replaces. To change a key from there,
copy it under the same [section] into NFSUma.ini.

Notes and info:
1. Japan region Umamusume should work in theory but it was NOT tested.  
2. After an Umamusume Pretty Derby update with new Umas or outfits, run the extractor again: it only makes what is new.
3. Turbo and gear shift sounds can still play while she runs.
4. Drift races are unplayable as an Uma.

Troubleshooting:
Game crashes at startup               - old NFSU2 Unlimiter: install the latest pre-release
No Umas in the car list               - run the extractor (Installation 3-4); check that Unlimiter is installed
Extractor says "not downloaded"       - in the Uma game: title screen menu > Download all data, then run it again
Extractor cannot write its folder     - move the Extractor folder out of Program Files
Low FPS with many Umas around         - lower [AI] DrawUmas in NFSUma.ini
"d3dx9_43.dll is missing"             - install the DirectX End-User Runtime:
                                        https://www.microsoft.com/en-us/download/details.aspx?id=8109
Uma Studio: no MP4, video or music    - Windows N: install the Media Feature Pack for your Windows version.
                                        Wine: may not be available, render PNG frames instead
Your Uma is invisible                 - update the mod to 1.0.2 or later (1.0.1 needed Special Week extracted)
Umas are flat brown (Linux / Wine)    - update the mod to 1.0.2 or later
Reporting a bug: send the newest folder from Scripts\NFSUmaLogs (NFSUma.log, and NFSUma_crash.dmp after a crash)
and what you were doing when it happened.

Questions and answers:
Q: Why do I need Umamusume installed?
A: To avoid redistribution issues. The extractor makes them from your own copy.
Q: Do I need to keep Umamusume installed after extracting?
A: No. Only when you want to extract again (new Umas or outfits).
Q: Can I still drive cars?
A: Yes. The mod adds umas, it does not replace any cars.
Q: Will there be Most Wanted or Carbon versions?
A: They are planned, not promised.


Credits:
katboi01 - UmaViewer (Uma file keys and format knowledge)
kairusds - umamusu-utils
kachi-dev - uma-tools
CNA-Bld - CarrotJuicer
nlgxzef - NFSU2 Unlimiter
ThirteenAG - Ultimate ASI Loader
MaxHwoy - Binary (DBM format reference)
Jovanny Lemonad - Russo One font
TerminatorVasya (me) and Claude - making this mod

Legal:
NFS Umamusume is a free fan mod, not affiliated with or endorsed by Cygames or Electronic Arts.
Umamusume Pretty Derby belongs to Cygames, Need for Speed Underground 2 to Electronic Arts.
The mod's own code is MIT licensed.
