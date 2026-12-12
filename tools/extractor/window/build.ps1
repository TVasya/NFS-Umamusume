# Builds _build\extractor_window\UmaExtractor.exe (Win32, static CRT, D3D9) and copies the game font next to it.
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$vsw = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vc = & $vsw -all -products * -find 'VC\Auxiliary\Build\vcvars32.bat' | Select-Object -First 1
if (-not $vc) { throw 'vcvars32.bat not found' }
$dx = $env:DXSDK_DIR; if (-not $dx) { $dx = 'C:\Program Files (x86)\Microsoft DirectX SDK (June 2010)\' }
$out = "$root\_build\extractor_window"; New-Item -ItemType Directory -Force "$out\fonts" | Out-Null
$flags = '/nologo /MT /O2 /W3 /EHsc /std:c++17 /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS'
$src = @('tools\extractor\window\ExtractorWindow.cpp', 'tools\extractor\window\Runner.cpp', 'UmaNFS\studio\GameFont.cpp',
         'UmaNFS\third_party\imgui\imgui.cpp', 'UmaNFS\third_party\imgui\imgui_draw.cpp', 'UmaNFS\third_party\imgui\imgui_tables.cpp',
         'UmaNFS\third_party\imgui\imgui_widgets.cpp', 'UmaNFS\third_party\imgui\imgui_impl_dx9.cpp') | ForEach-Object { "`"$root\$_`"" }
$bat = "$out\build.bat"
"@echo off`r`ncall `"$vc`" >nul`r`ncd /d `"$out`"`r`nrc /nologo /fo `"$out\UmaExtractor.res`" `"$root\tools\extractor\window\UmaExtractor.rc`" || exit /b 1`r`ncl $flags /I`"$($dx)Include`" $($src -join ' ') `"$out\UmaExtractor.res`" /Fe`"$out\UmaExtractor.exe`" /link /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup /LIBPATH:`"$($dx)Lib\x86`" d3d9.lib d3dx9.lib user32.lib gdi32.lib ole32.lib shell32.lib uuid.lib" |
    Set-Content -Encoding ASCII $bat
cmd /c "`"$bat`""
if ($LASTEXITCODE -ne 0) { throw 'extractor window build failed' }
Copy-Item "$root\package\Scripts\NFSUmaData\fonts\conduit21i.*" "$out\fonts\"
