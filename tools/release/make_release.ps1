# Builds the player's release (docs/RELEASE_PLAN.md, DECISIONS 2026-12-09):
#   _build\release\NFSUmamusume_<Version>\  Mod Files\Scripts\, Extractor\, README.txt, Studio Guide.txt
#   _build\release\NFSUmamusume_<Version>.zip
# No Uma asset ever goes in: Uma models / clips / voices / textures are made on the player's PC by the extractor. A
# guard at the end fails the build if anything that looks like one is in the folder.
#
#   powershell -File tools\release\make_release.ps1 -Version 1.0.0 [-NoBuild]
#
# Needs _build\release_cache (downloaded once; see docs/RELEASE_PLAN.md "Cache"):
#   python-3.11.9-embed-amd64.zip, wheels\*.whl (pip wheel -w wheels UnityPy==1.25.4 numpy==2.4.6 Pillow==12.1.0
#   apsw-sqlite3mc==3.54.0.0 lz4==4.4.5)
# and NFSUG2ModdingTools (Vasya's, its codecs ship in Extractor\extractor\codecs) at $Codecs.
param(
    [Parameter(Mandatory)][string]$Version,
    [switch]$NoBuild,
    [string]$Codecs = 'L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools'
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
$cache = "$root\_build\release_cache"
$name = "NFSUmamusume_$Version"
# the version NFSUma.asi writes into its log (UmaNFS\Version.h) must be this one (an -rcN suffix is allowed)
$vh = (Select-String "$root\UmaNFS\Version.h" -Pattern '#define NFSUMA_VERSION "([^"]+)"').Matches[0].Groups[1].Value
if ($vh -ne $Version.Split('-')[0]) { throw "-Version $Version does not match UmaNFS\Version.h ($vh): change one of them" }
$out = "$root\_build\release\$name"
$zip = "$root\_build\release\$name.zip"

# --- what ships -----------------------------------------------------------------------------------------------------
# extractor scripts the player's run uses (import closure of extract.py + the scripts its steps run by name; session 40).
# Developer tools (port_all, check_slot_files, dump_*, make_slot, make_tail, ...) stay out.
$scripts = @('bake_zekken.py', 'catalog.py', 'dbm.py', 'dbm_keys.py', 'dump_set.py', 'export_anim.py', 'export_chara.py',
    'export_cloth.py', 'export_face.py', 'extract.py', 'geom_layout.py', 'install.py', 'make_all_outfits.py',
    'make_fe_textures.py', 'make_generic_outfits.py', 'make_idles.py', 'make_logos.py', 'make_outfit.py',
    'make_slot_geometry.py', 'make_slot_textures.py', 'make_training.py', 'make_umamat.py', 'make_voice.py',
    'pack_uma.py', 'paths.py', 'shared.py', 'slots_json.py', 'step_cache.py', 'steps.py', 'uma_meta.py', 'wine_fix.py')
# NFSUG2ModdingTools modules the run imports (paths.py UMA_CODECS)
$codecMods = @('nfsu2_cv.py', 'nfsu2_geom.py', 'nfsu2_huff.py', 'nfsu2_jdlz.py', 'nfsu2_texcodec.py', 'nfsu2_tpkwrite.py',
    'nfsu2_writer.py')

# --- build ----------------------------------------------------------------------------------------------------------
if (-not $NoBuild) {
    & "$root\build.ps1"
    & "$root\tools\extractor\window\build.ps1"
}
if (Test-Path -LiteralPath "$root\dist\SHOWCASE_BUILD") { throw "dist\NFSUma.asi is a -Showcase build (video tools): run build.ps1 without -Showcase" }
foreach ($f in "$root\dist\NFSUma.asi", "$root\_build\extractor_window\UmaExtractor.exe",
               "$cache\python-3.11.9-embed-amd64.zip") {
    if (-not (Test-Path -LiteralPath $f)) { throw "missing: $f" }
}
$wheels = @(Get-ChildItem "$cache\wheels\*.whl")
if ($wheels.Count -eq 0) { throw "no wheels in $cache\wheels" }

if (Test-Path -LiteralPath $out) { Remove-Item -LiteralPath $out -Recurse -Force }
if (Test-Path -LiteralPath $zip) { Remove-Item -LiteralPath $zip -Force }
function New-Dir($p) { [IO.Directory]::CreateDirectory($p) | Out-Null; $p }
function Copy-To($files, $dst) { New-Dir $dst | Out-Null; foreach ($f in $files) { Copy-Item -LiteralPath $f $dst -Force } }

# --- Mod Files\Scripts: what the player copies into the UG2 folder ---------------------------------------------------
# Only the mod: the ASI, the player's ini, the mod's data ini, the edited front-end screens, the game-font bitmap and
# the front-end pack base. Per-Uma folders, UnlimiterData inis, slots.json, sounds are written by the extractor's
# install (a car slot without its Uma would be broken).
$mod = New-Dir "$out\Mod Files\Scripts"
$md = New-Dir "$mod\NFSUmaData"
Copy-Item "$root\dist\NFSUma.asi" $mod
Copy-Item "$root\config\NFSUma.ini" $mod
Copy-Item "$root\config\NFSUma.data.ini" $md
Copy-Item "$root\package\Scripts\NFSUmaData\UmaUG2_FE.BIN" $md
Copy-To (Get-ChildItem "$root\package\Scripts\NFSUmaData\fng\*.fng").FullName "$md\fng"
Copy-To (Get-ChildItem "$root\package\Scripts\NFSUmaData\fonts\*").FullName "$md\fonts"

# --- Extractor\ -----------------------------------------------------------------------------------------------------
$ex = New-Dir "$out\Extractor"
Copy-Item "$root\_build\extractor_window\UmaExtractor.exe" $ex
Copy-To (Get-ChildItem "$root\_build\extractor_window\fonts\*").FullName "$ex\fonts"

# python\: embedded 3.11.9 + the wheels unpacked into Lib\site-packages. The embedded build reads python311._pth and
# then puts nothing else on sys.path (not even the script's folder), so the extractor's folder is listed there. No
# "import site": it would add the player's own %APPDATA%\Python\Python311\site-packages (other versions of numpy /
# UnityPy); none of the wheels has a .pth file that needs it.
$py = New-Dir "$ex\python"
[IO.Compression.ZipFile]::ExtractToDirectory("$cache\python-3.11.9-embed-amd64.zip", $py)
$site = New-Dir "$py\Lib\site-packages"
foreach ($w in $wheels) { [IO.Compression.ZipFile]::ExtractToDirectory($w.FullName, $site) }
# fmod_toolkit (a UnityPy dependency) carries fmod.dll, FMOD's own non-free engine. Only UnityPy's AudioClip export
# uses it, and the extractor never does (voices go through vgmstream), so it does not ship. UnityPy.export imports
# fmod_toolkit (which loads the DLL at import) whenever a texture is exported, so a stand-in package takes its place:
# importing works, audio export says why it cannot.
Remove-Item -LiteralPath "$site\fmod_toolkit", "$site\pyfmodex" -Recurse -Force
New-Dir "$site\fmod_toolkit" | Out-Null
[IO.File]::WriteAllText("$site\fmod_toolkit\__init__.py", @'
"""Stand-in for fmod_toolkit in NFSUma's extractor: FMOD (non-free) is not shipped and audio clips are never exported
through UnityPy (voices go through vgmstream)."""


def _no_fmod(*args, **kwargs):
    raise RuntimeError("FMOD is not included with the NFSUma extractor (UnityPy audio export is not used)")


raw_to_wav = sound_to_wav = subsound_to_wav = get_pyfmodex_system_instance = _no_fmod
'@)
$pth = Get-ChildItem "$py\python3*._pth" | Select-Object -First 1
[IO.File]::WriteAllLines($pth.FullName, @(
    '..\extractor', ($pth.BaseName + '.zip'), '.', 'Lib\site-packages'))  # extractor first: stdlib's dbm package hid our dbm.py (session 40)

# extractor\: scripts, data (slot names, Unlimiter ini template, logo font + its licence), codecs, vgmstream, package
$xe = New-Dir "$ex\extractor"
foreach ($s in $scripts) { Copy-Item "$root\tools\extractor\$s" $xe }
Copy-Item "$root\tools\extractor\data" $xe -Recurse
Copy-To ($codecMods | ForEach-Object { Join-Path $Codecs $_ }) "$xe\codecs"
Copy-To (Get-ChildItem "$root\tools\vgmstream\*" -Include *.exe, *.dll, COPYING).FullName "$xe\vgmstream"
Copy-To "$root\package\Scripts\NFSUmaData\UmaUG2_FE.BIN" "$xe\package\NFSUmaData"

# --- readmes and notices --------------------------------------------------------------------------------------------
foreach ($r in 'README.txt', 'Studio Guide.txt') {
    $src = "$root\docs\release\$r"
    if (Test-Path -LiteralPath $src) { Copy-Item -LiteralPath $src $out } else { Write-Warning "no $src yet" }
}
$notices = "$root\docs\release\THIRD_PARTY_NOTICES.txt"
if (Test-Path -LiteralPath $notices) { Copy-Item -LiteralPath $notices $ex } else { Write-Warning "no $notices yet" }

# --- guard: nothing of Uma's, nothing private -----------------------------------------------------------------------
$bad = @(Get-ChildItem -LiteralPath $out -Recurse -File | Where-Object {
    $_.Extension -in '.umamdl', '.umaanim', '.umaface', '.umaspring', '.umamat', '.wav', '.awb', '.acb', '.pdb',
                     '.unity3d', '.mdb' -or
    $_.Name -in 'Config.cs', 'TEXTURES.BIN', 'DBM.bin', 'GEOMETRY.BIN', 'slots.json', 'training.ini' -or
    $_.FullName -match '\\(assets|keys|work|chara_\d+[^\\]*)\\' })
if ($bad) { $bad.FullName | Write-Host; throw "release guard: $($bad.Count) file(s) that must not ship" }
$slotDirs = @(Get-ChildItem -LiteralPath $md -Directory | Where-Object { $_.Name -notin 'fng', 'fonts' })
if ($slotDirs) { throw "release guard: per-Uma folders in Mod Files: $($slotDirs.Name -join ', ')" }

# --- zip ------------------------------------------------------------------------------------------------------------
[IO.Compression.ZipFile]::CreateFromDirectory($out, $zip, [IO.Compression.CompressionLevel]::Optimal, $false)
$mb = { param($p) '{0:N1} MB' -f ((Get-ChildItem -LiteralPath $p -Recurse -File | Measure-Object Length -Sum).Sum / 1MB) }
Write-Host "Mod Files: $(& $mb "$out\Mod Files")   Extractor: $(& $mb $ex)"
Write-Host ("{0}: {1:N1} MB" -f $zip, ((Get-Item -LiteralPath $zip).Length / 1MB))
