# Builds dist\*.asi (Win32 DLL, static CRT). Does not touch the game folder; deploy.ps1 copies.
# -Showcase: with the tools made for the showcase video (Uma switch markers, Beats..., camera Orbit, marker Ripple;
# session 41). Never for a release: make_release.ps1 builds without it.
param([switch]$Showcase)
$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
$vsw = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vc = & $vsw -all -products * -find 'VC\Auxiliary\Build\vcvars32.bat' | Select-Object -First 1
if (-not $vc) { throw 'vcvars32.bat not found' }
New-Item -ItemType Directory -Force "$root\dist", "$root\_build" | Out-Null
$flags = '/nologo /MT /O2 /W3 /EHsc /std:c++17 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS'

function Invoke-Cl([string]$name, [string]$cmd) {
    $dir = "$root\_build\$name"; New-Item -ItemType Directory -Force $dir | Out-Null
    $bat = "$dir\build.bat"
    "@echo off`r`ncall `"$vc`" >nul`r`ncd /d `"$dir`"`r`n$cmd" | Set-Content -Encoding ASCII $bat
    cmd /c "`"$bat`""
    if ($LASTEXITCODE -ne 0) { throw "$name build failed" }
}

Invoke-Cl 'inputtest' "cl $flags /Zi /LD `"$root\UmaNFS\tests\inputtest\inputtest.cpp`" /Fe`"$root\dist\UmaInputTest.asi`" /link /DLL /DEBUG /PDB:`"$root\dist\UmaInputTest.pdb`" user32.lib"
Invoke-Cl 'coretest' "cl $flags `"$root\UmaNFS\core\uma_core.cpp`" `"$root\UmaNFS\core\uma_spring.cpp`" `"$root\UmaNFS\tests\coretest\coretest.cpp`" /Fe`"$root\_build\coretest\coretest.exe`""
Invoke-Cl 'animtest' "cl $flags `"$root\UmaNFS\studio\Anim.cpp`" `"$root\UmaNFS\core\uma_core.cpp`" `"$root\UmaNFS\tests\animtest\animtest.cpp`" /Fe`"$root\_build\animtest\animtest.exe`""
& "$root\_build\animtest\animtest.exe"; if ($LASTEXITCODE -ne 0) { throw 'animtest failed' }
Invoke-Cl 'iktest' "cl $flags `"$root\UmaNFS\studio\Ik.cpp`" `"$root\UmaNFS\studio\Fk.cpp`" `"$root\UmaNFS\core\uma_core.cpp`" `"$root\UmaNFS\tests\iktest\iktest.cpp`" /Fe`"$root\_build\iktest\iktest.exe`""
& "$root\_build\iktest\iktest.exe"; if ($LASTEXITCODE -ne 0) { throw 'iktest failed' }
$dx = $env:DXSDK_DIR; if (-not $dx) { $dx = 'C:\Program Files (x86)\Microsoft DirectX SDK (June 2010)\' }
# the toon shader's bytecode (Wine's compiler breaks it at run time: render\ToonShaderSource.h)
Invoke-Cl 'shadergen' "cl $flags /I`"$($dx)Include`" `"$root\UmaNFS\tools\shadergen\shadergen.cpp`" /Fe`"$root\_build\shadergen\shadergen.exe`" /link /LIBPATH:`"$($dx)Lib\x86`" d3dx9.lib"
& "$root\_build\shadergen\shadergen.exe" "$root\_build\shadergen\ToonShaderCode.h"; if ($LASTEXITCODE -ne 0) { throw 'shadergen failed' }
$src = @('UmaNFS\dllmain.cpp', 'UmaNFS\core\uma_core.cpp', 'UmaNFS\core\uma_spring.cpp', 'UmaNFS\core\uma_face.cpp', 'UmaNFS\game\Game.cpp', 'UmaNFS\game\Underground2.cpp', 'UmaNFS\game\Underground2Dbm.cpp', 'UmaNFS\game\Underground2Skins.cpp',
         'UmaNFS\gameplay\Runner.cpp', 'UmaNFS\audio\Footsteps.cpp', 'UmaNFS\audio\Device.cpp', 'UmaNFS\audio\VoicePlayer.cpp', 'UmaNFS\gameplay\VoiceLines.cpp', 'UmaNFS\gameplay\Training.cpp',
'UmaNFS\render\CharacterRenderer.cpp', 'UmaNFS\render\ToonShader.cpp', 'UmaNFS\render\Subtitles.cpp', 'UmaNFS\render\SelectionOutline.cpp', 'UmaNFS\studio\Studio.cpp', 'UmaNFS\studio\StudioUi.cpp', 'UmaNFS\studio\GameFont.cpp', 'UmaNFS\studio\Fk.cpp', 'UmaNFS\studio\Ik.cpp', 'UmaNFS\studio\SceneFile.cpp', 'UmaNFS\studio\Anim.cpp', 'UmaNFS\audio\Track.cpp', 'UmaNFS\audio\VideoClip.cpp','UmaNFS\studio\Recorder.cpp',
'UmaNFS\third_party\imgui\imgui.cpp', 'UmaNFS\third_party\imgui\imgui_draw.cpp', 'UmaNFS\third_party\imgui\imgui_tables.cpp', 'UmaNFS\third_party\imgui\imgui_widgets.cpp', 'UmaNFS\third_party\imgui\imgui_impl_dx9.cpp') | ForEach-Object { "`"$root\$_`"" }
$umaFlags = if ($Showcase) { "$flags /DNFSUMA_SHOWCASE" } else { $flags }
Invoke-Cl 'umanfs' "cl $umaFlags /Zi /LD /I`"$($dx)Include`" /I`"$root\_build\shadergen`" $($src -join ' ') /Fe`"$root\dist\NFSUma.asi`" /link /DLL /DEBUG /OPT:REF /PDB:`"$root\dist\NFSUma.pdb`" /LIBPATH:`"$($dx)Lib\x86`" d3d9.lib d3dx9.lib user32.lib gdi32.lib dsound.lib dxguid.lib delayimp.lib /DELAYLOAD:MFPlat.dll /DELAYLOAD:MFReadWrite.dll"
# dist\SHOWCASE_BUILD marks an ASI with the showcase tools: make_release.ps1 refuses it
$mark = "$root\dist\SHOWCASE_BUILD"
if ($Showcase) { Set-Content -LiteralPath $mark -Value "NFSUma.asi built with -Showcase" } elseif (Test-Path -LiteralPath $mark) { Remove-Item -LiteralPath $mark }
