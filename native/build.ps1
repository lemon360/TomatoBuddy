param([string]$Output = "$PSScriptRoot/../release/native", [switch]$Test)
$ErrorActionPreference = 'Stop'
$vswhere = "${env:ProgramFiles(x86)}/Microsoft Visual Studio/Installer/vswhere.exe"
$installation = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $installation) { throw 'Install Visual Studio C++ Build Tools with Windows SDK.' }
$outPath = [IO.Path]::GetFullPath($Output)
New-Item -ItemType Directory -Force -Path $outPath | Out-Null
$buildScript = @"
@call "$installation\VC\Auxiliary\Build\vcvars64.bat" >nul
@if errorlevel 1 exit /b 1
@cd /d "$PSScriptRoot"
@rc /nologo /fo "$outPath\app.res" app.rc
@if errorlevel 1 exit /b 1
@cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /W4 /DUNICODE /D_UNICODE /DNOMINMAX /Fo"$outPath\app.obj" /Fe"$outPath\TomatoBuddy.exe" app.cpp "$outPath\app.res" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib gdiplus.lib shell32.lib shlwapi.lib ole32.lib comctl32.lib comdlg32.lib advapi32.lib
@if errorlevel 1 exit /b 1
@cl /nologo /std:c++17 /utf-8 /O2 /MT /EHsc /W4 /DUNICODE /D_UNICODE /DNOMINMAX /Fo"$outPath\tests.obj" /Fe"$outPath\native-tests.exe" tests.cpp
@exit /b %errorlevel%
"@
$buildScript | Set-Content -LiteralPath "$outPath/build.cmd" -Encoding utf8
& cmd.exe /d /c "$outPath/build.cmd"
if ($LASTEXITCODE -ne 0) { throw 'Native build failed.' }
if ($Test) { & "$outPath/native-tests.exe"; if ($LASTEXITCODE -ne 0) { throw 'Native tests failed.' } }
