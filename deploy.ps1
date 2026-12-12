# Copies dist\NFSUma.asi, the shipped package files and the locally built outfits of each Uma slot into the UG2
# Scripts folder. Game must be closed.
# Layout: Scripts\NFSUma.asi, NFSUma.ini, UnlimiterData\<SLOT>.ini, NFSUmaData\UmaUG2_FE.BIN, NFSUmaData\sound\,
#         NFSUmaData\<SLOT>\UG2\ (DBM.bin, GEOMETRY.BIN), NFSUmaData\<SLOT>\outfits\<chara_<id>_<sub>>\
# -Game: the UG2 folder. Auto-test copy (annihilator-ug2 MCP): 'K:\Need for Speed Underground 2 [1.2] Map Testing';
# -FastTest also installs tools\FRSFastTest (dev boot as the slot -FastTestCar) there and turns off FRSFastBoot.asi.
param([string]$Game = 'K:\Need for Speed Underground 2 Online', [switch]$FastTest, [string]$FastTestCar = 'UWEEK')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
# only the game in this folder blocks (the test copy deploys while the play copy runs). Another user's process has no
# readable Path (e.g. a friend's UG2 from another folder on the Vasya1 seat), so for those we ask the file itself: a
# running exe cannot be opened for writing.
$full = [IO.Path]::GetFullPath($Game).TrimEnd('\')
function Test-ExeInUse([string]$exe) {
    if (-not [IO.File]::Exists($exe)) { return $false }
    try { $f = [IO.File]::Open($exe, 'Open', 'ReadWrite', 'None'); $f.Close(); return $false } catch { return $true }
}
$procs = @(Get-Process SPEED2 -ErrorAction SilentlyContinue)
if (($procs | Where-Object { $_.Path -and $_.Path.StartsWith("$full\", 'OrdinalIgnoreCase') }) -or
    (($procs | Where-Object { -not $_.Path }) -and (Test-ExeInUse (Join-Path $full 'SPEED2.EXE')))) {
    throw "UG2 is running from $Game - close it first"
}
# every game path goes through -LiteralPath / .NET: '[1.2]' in a folder name is a wildcard otherwise
$scripts = Join-Path $Game 'Scripts'
$data = Join-Path $scripts 'NFSUmaData'
$ini = Join-Path $scripts 'NFSUma.ini'
# Uma slots deployed: those in config\slots.json (tools\extractor\make_slot.py; session 16, was [CarSlots] in the ini),
# slot -> outfit folders
$slots = @{}
foreach ($s in (Get-Content -Raw -Encoding UTF8 "$root\config\slots.json" | ConvertFrom-Json).slots) {
    $slots[$s.name] = @($s.outfits | ForEach-Object { $_.folder } | Where-Object { $_ })
}
$fullIni = $FastTest   # the test copy is disposable: its ini follows config\ (new slots); a player's ini is never touched

# one-time migration from the old Scripts\UmaNFS\ folder (ini + log + data inside it)
$old = Join-Path $scripts 'UmaNFS'
if (Test-Path -LiteralPath $old -PathType Container) {
    if ((Test-Path -LiteralPath "$old\NFSUma.ini") -and -not (Test-Path -LiteralPath $ini)) { Copy-Item -LiteralPath "$old\NFSUma.ini" $ini }
    Remove-Item -LiteralPath $old -Recurse -Force
    Write-Host "migrated old Scripts\UmaNFS\ folder"
}
# the layout before slot folders (2026-11-10): NFSUmaData\cars\, NFSUmaData\chara_*\, NFSUmaData\UMA_FE.BIN
if (Test-Path -LiteralPath $data) {
    foreach ($o in @(Get-ChildItem -LiteralPath $data -Directory | Where-Object { $_.Name -eq 'cars' -or $_.Name -like 'chara_*' })) {
        Remove-Item -LiteralPath $o.FullName -Recurse -Force
    }
    Remove-Item -LiteralPath (Join-Path $data 'UMA_FE.BIN') -ErrorAction SilentlyContinue
}

Copy-Item "$root\dist\NFSUma.asi", "$root\dist\NFSUma.pdb" $scripts -Force
# pre-made files shipped with the mod, same layout as the game folder
Copy-Item "$root\package\Scripts\*" $scripts -Recurse -Force
# No copies in CARS\<SLOT>\ (2026-11-17): Ug2Online now reads car files through the game's own CreateFileA /
# FindFirstFileA imports, which our redirect hooks (L:\IDAAI\Ug2Online\UMA-GHOST-NAMES.md, change 3). Old copies from
# 2026-11-16 deploys are harmless and can be deleted.
# Outfit files, each identical file once, in the most shared place the runtime looks (outfit folder -> <SLOT>\shared
# -> GENERIC, CharacterRenderer::Find): clips (UANM v2, bones by name), textures (tex\<name>) and the face
# (<outfit>.umaface, shared as face.umaface). Per key the most common content is shared when 2+ outfits have it;
# outfits with other content keep their own copy. Shared content found in 2+ slots goes to GENERIC.
# The model, springs and clips.txt always stay in the outfit. Slot folders are rebuilt (nothing stale stays behind).
# MD5s are cached by path + size + write time (assets\port\deploy_hashes.json): only changed files are read again
$hashFile = "$root\assets\port\deploy_hashes.json"
$hashCache = @{}
if (Test-Path $hashFile) { (Get-Content $hashFile -Raw | ConvertFrom-Json).PSObject.Properties | ForEach-Object { $hashCache[$_.Name] = $_.Value } }
function Get-CachedHash($path) {
    $i = [IO.FileInfo]::new($path)
    $stamp = "$($i.Length)|$($i.LastWriteTimeUtc.Ticks)"
    $c = $hashCache[$path]
    if ($c -and $c.stamp -eq $stamp) { return $c.hash }
    $h = (Get-FileHash -Algorithm MD5 -LiteralPath $path).Hash
    $hashCache[$path] = [pscustomobject]@{ stamp = $stamp; hash = $h }
    return $h
}
$plan = @{}   # slot -> @{ outfits = @{ outfit = @(key, src)... }; shared = @{ key = src, hash } }
foreach ($slot in $slots.Keys) {
    $files = @{}   # key -> list of @{ outfit; src; hash }
    $outfits = @{}
    foreach ($c in $slots[$slot] | ForEach-Object { Get-Item "$root\assets\$_" -ErrorAction SilentlyContinue }) {
        $pack = "$($c.FullName)\pack"
        if (-not (Test-Path "$pack\$($c.Name).umamdl")) { continue }
        $own = [Collections.Generic.List[object]]::new()
        foreach ($f in @(Get-Item "$pack\*.umamdl", "$pack\*.umaspring", "$pack\*.umamat", "$pack\clips.txt" -ErrorAction SilentlyContinue)) { $own.Add(@($f.Name, $f.FullName)) }
        $outfits[$c.Name] = $own
        $cands = @(Get-ChildItem "$pack\*.umaanim" | ForEach-Object { [pscustomobject]@{ k = $_.Name; p = $_.FullName } })
        $cands += @(Get-ChildItem "$pack\*.umaface" | ForEach-Object { [pscustomobject]@{ k = 'face.umaface'; p = $_.FullName } })
        $cands += @(Get-ChildItem "$($c.FullName)\export\tex\*.png" | ForEach-Object { [pscustomobject]@{ k = "tex\$($_.Name)"; p = $_.FullName } })
        foreach ($k in $cands) {
            if (-not $files.ContainsKey($k.k)) { $files[$k.k] = [Collections.Generic.List[object]]::new() }
            $files[$k.k].Add(@{ outfit = $c.Name; src = $k.p; hash = (Get-CachedHash $k.p) })
        }
    }
    $shared = @{}
    foreach ($key in $files.Keys) {
        $best = $files[$key] | Group-Object { $_.hash } | Sort-Object Count -Descending | Select-Object -First 1
        foreach ($e in $files[$key]) {
            if ($best.Count -ge 2 -and $e.hash -eq $best.Name) { $shared[$key] = @{ src = $e.src; hash = $e.hash }; continue }
            $name = if ($key -eq 'face.umaface') { Split-Path $e.src -Leaf } else { $key }   # own face keeps <outfit>.umaface
            $outfits[$e.outfit].Add(@($name, $e.src))
        }
    }
    $plan[$slot] = @{ outfits = $outfits; shared = $shared }
}
$generic = @{}
$bySlot = $plan.Keys | ForEach-Object { $s = $_; $plan[$s].shared.Keys | ForEach-Object { @{ key = $_; hash = $plan[$s].shared[$_].hash; src = $plan[$s].shared[$_].src } } }
foreach ($g in @($bySlot | Group-Object { "$($_.key)|$($_.hash)" } | Where-Object Count -ge 2)) {
    $e = $g.Group | Sort-Object { $_.src } | Select-Object -First 1   # same source every run (else it recopies)
    $generic[$e.key] = $e.src
    foreach ($s in $plan.Keys) { if ($plan[$s].shared.ContainsKey($e.key) -and $plan[$s].shared[$e.key].hash -eq $e.hash) { $plan[$s].shared.Remove($e.key) } }
}
# Incremental (Vasya 2026-11-12: a full copy was 26 GB): a file is copied only when the installed one differs in size
# or write time (Copy-Item keeps the source's time); planned files are kept, anything else in the managed folders is
# deleted afterwards (nothing stale stays behind).
$keep = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
$copied = 0; $skipped = 0
function Copy-Planned($dst, $name, $src) {
    $to = Join-Path $dst $name
    [void]$keep.Add($to)
    $s = [IO.FileInfo]::new($src); $d = [IO.FileInfo]::new($to)
    # 2 s tolerance: FAT / exFAT drives store write times in 2 s steps
    if ($d.Exists -and $d.Length -eq $s.Length -and
        [Math]::Abs(($d.LastWriteTimeUtc - $s.LastWriteTimeUtc).TotalSeconds) -le 2) { $script:skipped++; return }
    [IO.Directory]::CreateDirectory((Split-Path $to)) | Out-Null
    # deleted first: the extractor's install may have left a hard link there (tools\extractor\install.py), and
    # Copy-Item over it would write into the extractor's build file too
    if ($d.Exists) { $d.Delete() }
    Copy-Item -LiteralPath $src $to -Force
    if ($env:UMA_DEPLOY_VERBOSE) { Write-Host "copy $src -> $to" }
    $script:copied++
}
foreach ($k in $generic.Keys) { Copy-Planned "$data\GENERIC" $k $generic[$k] }
foreach ($slot in $slots.Keys) {
    foreach ($k in $plan[$slot].shared.Keys) { Copy-Planned "$data\$slot\shared" $k $plan[$slot].shared[$k].src }
    foreach ($o in $plan[$slot].outfits.Keys) { foreach ($f in $plan[$slot].outfits[$o]) { Copy-Planned "$data\$slot\outfits\$o" $f[0] $f[1] } }
    Write-Host ("{0}: {1} outfits, {2} shared files" -f $slot, $plan[$slot].outfits.Count, $plan[$slot].shared.Count)
}
Write-Host "GENERIC: $($generic.Count) files"
$managed = @("$data\GENERIC") + @($slots.Keys | ForEach-Object { "$data\$_\outfits"; "$data\$_\shared" })
$removed = 0
foreach ($m in $managed) {
    if (-not (Test-Path -LiteralPath $m)) { continue }
    foreach ($f in [IO.Directory]::EnumerateFiles($m, '*', 'AllDirectories')) {
        if (-not $keep.Contains($f)) { Remove-Item -LiteralPath $f -Force; $removed++ }
    }
    # empty folders left by removed outfits, deepest first
    Get-ChildItem -LiteralPath $m -Directory -Recurse | Sort-Object { $_.FullName.Length } -Descending |
        Where-Object { -not (Get-ChildItem -LiteralPath $_.FullName -Force) } | Remove-Item -Force
}
Write-Host "outfit files: $copied copied, $skipped unchanged, $removed stale removed"
$hashCache | ConvertTo-Json -Compress | Set-Content $hashFile -Encoding UTF8
foreach ($slot in $slots.Keys) {
    # voice lines (make_voice.py): assets\chara_<id>_voice, the id from the slot's outfit folders
    $id = @($slots[$slot] | ForEach-Object { if ($_ -match '^chara_(\d+)_') { $Matches[1] } }) | Select-Object -First 1
    if ($id -and (Test-Path "$root\assets\chara_${id}_voice\voice.txt")) {
        foreach ($f in Get-ChildItem "$root\assets\chara_${id}_voice" -File) { Copy-Planned "$data\$slot\voice" $f.Name $f.FullName }
    }
    # training data (make_training.py): start stats, growth, gains per facility level
    if ($id -and (Test-Path "$root\assets\training\$id.ini")) {
        Copy-Planned "$data\$slot" 'training.ini' "$root\assets\training\$id.ini"
    }
}
if (Test-Path "$root\assets\sound\foot\*.wav") {   # footsteps, decoded locally (re/uma/SOUND.md)
    foreach ($f in Get-ChildItem "$root\assets\sound\foot\*.wav") { Copy-Planned "$data\sound" $f.Name $f.FullName }
}
if (Test-Path "$root\assets\fx_emo\*.png") {   # studio comic eyes (3d/effect/charaemotion, shared.py fx)
    foreach ($f in Get-ChildItem "$root\assets\fx_emo\tex_eff_chr_emo_eye_00?.png", "$root\assets\fx_emo\mtl_eff_chr_emo_eye_00?.png") {
        Copy-Planned "$data\fx" $f.Name $f.FullName
    }
}
# the mod's data, replaced every time: NFSUma.data.ini (models, tuning curves) and slots.json (the Umas)
Copy-Item "$root\config\NFSUma.data.ini" (Join-Path $data 'NFSUma.data.ini') -Force
Copy-Item "$root\config\slots.json" (Join-Path $data 'slots.json') -Force
if ($fullIni -or -not (Test-Path -LiteralPath $ini)) { Copy-Item "$root\config\NFSUma.ini" $ini }   # never overwrite the user's settings
elseif (-not ([IO.File]::ReadAllText($ini)).StartsWith('// NFSUma settings')) {
    # an ini from before session 16 (";" comments, Key=value, every internal key and the [CarSlots] wall): once, the
    # new layout with the player's values for the keys it has; internal keys now come from NFSUma.data.ini.
    # The old file stays as NFSUma.ini.old.
    $oldVals = @{}
    $sec = ''
    foreach ($l in [IO.File]::ReadAllLines($ini)) {
        if ($l -match '^\s*\[(.+)\]') { $sec = $Matches[1]; continue }
        if ($l -match '^\s*([^;/=][^=]*?)\s*=\s*(.*?)\s*$') { $oldVals["$sec|$($Matches[1])"] = $Matches[2] }
    }
    $out = [Collections.Generic.List[string]]::new()
    $sec = ''
    $kept = 0
    foreach ($l in [IO.File]::ReadAllLines("$root\config\NFSUma.ini")) {
        if ($l -match '^\s*\[(.+)\]') { $sec = $Matches[1] }
        elseif ($l -match '^(\w+) = ' -and $oldVals.ContainsKey("$sec|$($Matches[1])")) {
            $l = "$($Matches[1]) = $($oldVals["$sec|$($Matches[1])"])"; $kept++
        }
        $out.Add($l)
    }
    Copy-Item -LiteralPath $ini "$ini.old" -Force
    [IO.File]::WriteAllLines($ini, $out)
    Write-Host "NFSUma.ini: new layout, $kept of your values kept (old file: NFSUma.ini.old)"
}
Write-Host "slots.json: $($slots.Count) slots"
# the input test is superseded by UmaNFS
Remove-Item -LiteralPath (Join-Path $scripts 'UmaInputTest.asi') -ErrorAction SilentlyContinue

if ($FastTest) {
    # the annihilator test harness's EndScene hook and the subtitles' one crash the game together
    $t = [IO.File]::ReadAllText($ini) -replace '(?m)^SubtitleHook\s*=.*$', 'SubtitleHook = 0'
    [IO.File]::WriteAllText($ini, $t)
    Copy-Item "$root\tools\FRSFastTest\build\nfsu2\FRSFastTest.asi" $scripts -Force
    $ftIni = Join-Path $scripts 'FRSFastTest.ini'
    $text = Get-Content "$root\tools\FRSFastTest\games\nfsu2\FRSFastTest.ini" -Raw
    $text = $text -replace '(?m)^Mode=.*$', 'Mode=dev' -replace '(?m)^DevTrack=.*$', 'DevTrack=4000' -replace '(?m)^Car=.*$', "Car=$FastTestCar"
    [IO.File]::WriteAllText($ftIni, $text)
    $fb = Join-Path $scripts 'FRSFastBoot.asi'   # the older build boots too: only one may run
    if (Test-Path -LiteralPath $fb) { Move-Item -LiteralPath $fb "$fb.off" -Force }
    Remove-Item -LiteralPath (Join-Path $scripts 'FRSFastTest.log') -ErrorAction SilentlyContinue
}
Write-Host "deployed to $scripts"
