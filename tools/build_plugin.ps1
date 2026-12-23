# Compile the plug-in, dinput.dll, and its offline test (x86, MSVC Build Tools).
param([string]$Out = "build/bin")
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$output = [IO.Path]::GetFullPath((Join-Path $root $Out))
New-Item -ItemType Directory -Force -Path $output | Out-Null
if (-not (Test-Path "$root\build\font_table.h")) { throw "run tools/build_font.py first" }
if (-not (Test-Path "$root\build\subtitle_table.h")) { throw "run tools/build_subtitles.py first" }
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { throw "MSVC x86 build tools not found" }
$env:PATH = "$(Split-Path $vswhere);$env:PATH"
$cmd = Join-Path $output "build.cmd"
@"
@echo off
call "$vs\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
cd /d "$output"
cl /nologo /std:c++17 /W4 /WX /O2 /MT /EHsc /LD /utf-8 /Brepro /I"$root\build" "$root\src\plugin.cpp" /link /OUT:dinput.dll /DEF:"$root\src\dinput.def" /INCREMENTAL:NO /Brepro user32.lib || exit /b 1
cl /nologo /std:c++17 /W4 /WX /O2 /MT /EHsc /utf-8 /Brepro "$root\tests\engine_host.cpp" /link /OUT:engine_host.exe /BASE:0x30000000 /FIXED /DYNAMICBASE:NO /SAFESEH:NO /INCREMENTAL:NO /Brepro user32.lib || exit /b 1
"@ | Set-Content -Encoding Default $cmd
& cmd.exe /c $cmd
if ($LASTEXITCODE) { throw "build failed" }
