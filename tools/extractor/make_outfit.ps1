# One outfit of a character as its own NFSUmaData folder: dump -> export -> model pack -> clips packed for its bones.
# The clips are the base character's clip JSONs (assets\<base>\anim) packed again, because bone order differs per outfit.
# Usage: .\make_outfit.ps1 -Chara 1001 -Outfit 30 [-Head 30] [-Tail tail0001_00] [-Base chara_1001]
# Head = the head variant (dress_data.head_sub_id; differs from the body's for some dresses). Base = the folder whose
# clip JSONs are used (any character works: clips are matched to bones by name when packed).
param([string]$Chara = '1001', [string]$Outfit, [string]$Head = '', [string]$Tail = 'tail0001_00', [string]$Base = 'chara_1001')
$ErrorActionPreference = 'Stop'
$root = Resolve-Path "$PSScriptRoot\..\.."
if (-not $Head) { $Head = $Outfit }
$name = "chara_${Chara}_$Outfit"
$o = "$root\assets\$name"
$py = "$PSScriptRoot"
# the shared tail's material has no textures: per Uma tex_<tail>_<chara>_diff/shad_c + shared tex_<tail>_0000_base/ctrl
$tt = "3d/chara/tail/$Tail/textures/tex_$Tail"
python "$py\dump_set.py" "$py\keys\Config.cs" "$o\bundles" "3d/chara/body/bdy${Chara}_$Outfit/pfb_bdy${Chara}_$Outfit" `
    "3d/chara/head/chr${Chara}_$Head/pfb_chr${Chara}_$Head" "3d/chara/tail/$Tail/pfb_$Tail" "3d/chara/common/textures/tex_chr_env000" `
    "${tt}_${Chara}_diff" "${tt}_${Chara}_shad_c" "${tt}_0000_base" "${tt}_0000_ctrl"
if ($LASTEXITCODE) { throw 'dump failed' }
python "$py\export_chara.py" "$o\bundles" "$o\export" "mtl_${Tail}=tex_${Tail}_${Chara}+tex_${Tail}_0000"
if ($LASTEXITCODE) { throw 'export failed' }
New-Item -ItemType Directory -Force "$o\pack" | Out-Null
python "$py\pack_uma.py" model "$o\export\chara.json" "$o\pack\$name.umamdl"
if ($LASTEXITCODE) { throw 'model pack failed' }
# spring bones (hair, ears, tail, skirt) from the cloth prefabs
python "$py\export_cloth.py" "$o" "3d/chara/body/bdy${Chara}_$Outfit" "3d/chara/head/chr${Chara}_$Head" "3d/chara/tail/$Tail"
if ($LASTEXITCODE) { throw 'cloth export failed' }
foreach ($a in Get-ChildItem "$root\assets\$Base\pack" -Filter *.umaanim) {
    $j = "$root\assets\$Base\anim\$($a.BaseName).json"
    if (Test-Path $j) { python "$py\pack_uma.py" anim "$o\pack\$name.umamdl.bones.json" $j "$o\pack\$($a.Name)" | Out-Null }
    else { Write-Host "no clip json for $($a.Name)" }
}
Write-Host "$name ready: $((Get-ChildItem "$o\pack" -Filter *.umaanim).Count) clips"
