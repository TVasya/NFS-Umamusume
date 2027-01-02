# Copies the public part of this (private) repo into the public repo's folder (docs/RELEASE_PLAN.md "GitHub",
# DECISIONS 2026-12-09): only the paths in $allow, never this repo's working files (session logs, CLAUDE.md,
# DECISIONS / CHANGELOG / HANDOFF, .mcp.json) or anything made from the Uma game. The public folder is a mirror: files
# there that the list no longer gives are deleted (its .git is left alone). A guard fails the sync if anything that
# looks like Uma game content got in. Nothing is committed or pushed here: review, then commit in the public folder.
#
#   powershell -File tools\release\sync_public.ps1 [-Dest <public folder>] [-Codecs <SSTK folder>]
param(
    [string]$Dest = '',
    [string]$Codecs = 'L:\IDAAI\Ug2 New Ctk\NFSUG2ModdingTools'
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..").Path
if (-not $Dest) { $Dest = Join-Path (Split-Path $root -Parent) 'NFS-Umamusume' }

# --- what is public: these paths of this repo (files git knows: tracked or new, not ignored) ---------------------
$allow = @(
    'UmaNFS/',
    'tools/extractor/', 'tools/hud/', 'tools/fng/', 'tools/blender/', 'tools/release/make_release.ps1',
    'tools/release/make_icon.py', 'tools/release/sync_public.ps1', 'tools/README.md',
    'config/NFSUma.ini', 'config/NFSUma.data.ini',
    'package/Scripts/NFSUmaData/fng/', 'package/Scripts/NFSUmaData/fonts/', 'package/Scripts/NFSUmaData/UmaUG2_FE.BIN',
    'docs/ARCHITECTURE.md', 'docs/EXTRACTOR.md', 'docs/FORMAT.md', 'docs/STUDIO_CONTROLS.md', 'docs/STUDIO_README.md',
    'docs/release/',
    're/',
    'build.ps1', 'deploy.ps1', 'deploy_asi.ps1'
)
# never, even under an allowed path
$deny = @('/__pycache__/', 'tools/extractor/keys/', 'tools/extractor/work/', '/Extracted Umas/')
# files made here for the public repo only (root of the public folder)
$extra = @{
    'README.md' = 'tools\release\public\README.md'
    'LICENSE' = 'tools\release\public\LICENSE'
    '.gitignore' = 'tools\release\public\.gitignore'
    'THIRD_PARTY_NOTICES.txt' = 'docs\release\THIRD_PARTY_NOTICES.txt'
}
# SSTK's codec modules the extractor needs (as make_release.ps1 ships them), vendored as tools/extractor/codecs/
$codecMods = @('nfsu2_cv', 'nfsu2_geom', 'nfsu2_huff', 'nfsu2_jdlz', 'nfsu2_texcodec', 'nfsu2_tpkwrite', 'nfsu2_writer')

# --- the plan: public path -> source file -----------------------------------------------------------------------
$plan = [ordered]@{}
Push-Location $root
try { $files = git -c core.quotepath=off ls-files --cached --others --exclude-standard } finally { Pop-Location }
foreach ($f in $files) {
    if (-not ($allow | Where-Object { $f -eq $_ -or ($_.EndsWith('/') -and $f.StartsWith($_)) })) { continue }
    if ($deny | Where-Object { ('/' + $f).Contains($_) -or $f.StartsWith($_) }) { continue }
    if (-not (Test-Path -LiteralPath (Join-Path $root $f))) { continue }  # deleted, not yet committed
    $plan[$f] = Join-Path $root $f
}
foreach ($k in $extra.Keys) { $plan[$k] = Join-Path $root $extra[$k] }
# the README's screenshots
foreach ($i in Get-ChildItem "$root\tools\release\public\images\*.jpg") { $plan["docs/images/$($i.Name)"] = $i.FullName }
foreach ($m in $codecMods) {
    $src = Join-Path $Codecs "$m.py"
    if (-not (Test-Path -LiteralPath $src)) { throw "codec $m.py not found in $Codecs" }
    $plan["tools/extractor/codecs/$m.py"] = $src
}

# --- guard: nothing from the Uma game, no per-Uma build output, no private working files ---------------------------
$bad = @()
foreach ($k in $plan.Keys) {
    $n = Split-Path $k -Leaf
    if ($n -match '\.(umamdl|umaanim|umaface|umaspring|umamat|wav|awb|acb|unity3d|mdb|pdb|dds)$' -or
        $n -in @('Config.cs', 'TEXTURES.BIN', 'DBM.bin', 'GEOMETRY.BIN', 'slots.json', 'training.ini') -or
        $k -match '(^|/)(assets|keys|logs|chara_\d+[^/]*)/' -or
        $k -cmatch '^package/Scripts/(UnlimiterData|NFSUmaData/[A-Z0-9_]+/)' -or  # slot folders are upper case (UWEEK/)
        $n -in @('CLAUDE.md', 'PRINCIPLES.md', 'HANDOFF.md', 'DECISIONS.md', 'CHANGELOG.md', 'ASSUMPTIONS.md',
                 'RECOVERY.md', '.mcp.json')) { $bad += $k }
}
if ($bad) { throw "sync_public: not public, check `$allow:`n  " + ($bad -join "`n  ") }

# --- mirror into $Dest ------------------------------------------------------------------------------------------
New-Item -ItemType Directory -Force $Dest | Out-Null
$copied = 0; $same = 0
foreach ($k in $plan.Keys) {
    $dst = Join-Path $Dest ($k -replace '/', '\')
    $src = $plan[$k]
    if ((Test-Path -LiteralPath $dst) -and (Get-FileHash -LiteralPath $dst).Hash -eq (Get-FileHash -LiteralPath $src).Hash) { $same++; continue }
    New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
    Copy-Item -LiteralPath $src -Destination $dst -Force
    $copied++
}
$keep = @{}
foreach ($k in $plan.Keys) { $keep[(Join-Path $Dest ($k -replace '/', '\')).ToLowerInvariant()] = $true }
$removed = 0
Get-ChildItem -LiteralPath $Dest -Recurse -File -Force | Where-Object { $_.FullName -notmatch '\\\.git(\\|$)' } | ForEach-Object {
    if (-not $keep.ContainsKey($_.FullName.ToLowerInvariant())) { Remove-Item -LiteralPath $_.FullName -Force; $removed++ }
}
Get-ChildItem -LiteralPath $Dest -Recurse -Directory -Force | Where-Object { $_.FullName -notmatch '\\\.git(\\|$)' } |
    Sort-Object { $_.FullName.Length } -Descending | Where-Object { -not (Get-ChildItem -LiteralPath $_.FullName -Force) } |
    ForEach-Object { Remove-Item -LiteralPath $_.FullName -Force }
$size = (Get-ChildItem -LiteralPath $Dest -Recurse -File -Force | Where-Object { $_.FullName -notmatch '\\\.git(\\|$)' } | Measure-Object Length -Sum).Sum
"public: $($plan.Count) files ($([math]::Round($size / 1MB, 1)) MB) in $Dest - $copied copied, $same unchanged, $removed removed"
