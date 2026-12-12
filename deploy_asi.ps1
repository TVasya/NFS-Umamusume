# Quick deploy after a code change: only dist\NFSUma.asi / .pdb and config\NFSUma.data.ini (always replaced), and
# config\NFSUma.ini only if the game has none (the player's settings are never overwritten). Nothing else is
# scanned: models, outfits, sounds, FE textures and slots.json need the full deploy.ps1.
# -Game: the UG2 folder (default the play copy). Test copy: 'K:\Need for Speed Underground 2 [1.2] Map Testing'.
param([string]$Game = 'K:\Need for Speed Underground 2 Online')
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$full = [IO.Path]::GetFullPath($Game).TrimEnd('\')
$scripts = Join-Path $full 'Scripts'
$data = Join-Path $scripts 'NFSUmaData'
if (-not [IO.Directory]::Exists($data)) { throw "$data missing - run the full deploy.ps1 once first" }
# a running exe cannot be opened for writing (works for another user's process too)
$exe = Join-Path $full 'SPEED2.EXE'
if ([IO.File]::Exists($exe)) {
    try { $f = [IO.File]::Open($exe, 'Open', 'ReadWrite', 'None'); $f.Close() } catch { throw "UG2 is running from $Game - close it first" }
}
Copy-Item -LiteralPath "$root\dist\NFSUma.asi", "$root\dist\NFSUma.pdb" -Destination $scripts -Force
Copy-Item -LiteralPath "$root\config\NFSUma.data.ini" -Destination (Join-Path $data 'NFSUma.data.ini') -Force
$ini = Join-Path $scripts 'NFSUma.ini'
if (-not [IO.File]::Exists($ini)) { Copy-Item -LiteralPath "$root\config\NFSUma.ini" -Destination $ini; Write-Host "NFSUma.ini installed (none there)" }
Write-Host "asi + data ini deployed to $scripts"
