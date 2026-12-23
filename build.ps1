param(
    [switch]$Test,
    [string]$Vcvars = ""
)

$ErrorActionPreference = "Stop"

$Root = $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($Vcvars)) {
    $Vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $Vswhere) {
        $InstallPath = & $Vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1
        if (-not [string]::IsNullOrWhiteSpace($InstallPath)) {
            $Candidate = Join-Path $InstallPath "VC\Auxiliary\Build\vcvars64.bat"
            if (Test-Path $Candidate) {
                $Vcvars = $Candidate
            }
        }
    }
}

if ([string]::IsNullOrWhiteSpace($Vcvars)) {
    $Roots = @("C:\Program Files (x86)\Microsoft Visual Studio", "C:\Program Files\Microsoft Visual Studio")
    $Versions = @("18", "2022", "2019")
    $Editions = @("BuildTools", "Community", "Professional", "Enterprise")
    :search foreach ($VsRoot in $Roots) {
        foreach ($Ver in $Versions) {
            foreach ($Ed in $Editions) {
                $Candidate = Join-Path $VsRoot "$Ver\$Ed\VC\Auxiliary\Build\vcvars64.bat"
                if (Test-Path $Candidate) {
                    $Vcvars = $Candidate
                    break search
                }
            }
        }
    }
}

if ([string]::IsNullOrWhiteSpace($Vcvars) -or -not (Test-Path $Vcvars)) {
    throw "vcvars64.bat not found. Pass -Vcvars <path> or install Visual Studio Build Tools / Community with C++ x64 tools."
}
Write-Host "[build] Using vcvars64.bat: $Vcvars" -ForegroundColor Cyan

$BuildDir = Join-Path $Root "build"
$DistDir = Join-Path $Root "dist"
New-Item -ItemType Directory -Force -Path $BuildDir, "$BuildDir\mod", "$BuildDir\launcher", "$BuildDir\test", "$BuildDir\dual", $DistDir | Out-Null

$CommonSrc = @(
    "$Root\src\common\config.cpp",
    "$Root\src\common\logger.cpp",
    "$Root\src\common\ipc.cpp"
)
$NetSrc = @(
    "$Root\src\net\udp_transport.cpp",
    "$Root\src\net\steam_transport.cpp",
    "$Root\src\net\hybrid_transport.cpp"
)
$ModSrc = @(
    "$Root\src\mod\iat_hook.cpp",
    "$Root\src\mod\save_redirect.cpp",
    "$Root\src\mod\psn_session_store.cpp",
    "$Root\src\mod\psn_bridge.cpp",
    "$Root\src\mod\steam_ticket_fix.cpp",
    "$Root\src\mod\cutscene_skip.cpp",
    "$Root\src\mod\legends_probe.cpp",
    "$Root\src\mod\session_manager.cpp",
    "$Root\src\mod\dllmain.cpp"
)
$LauncherSrc = @(
    "$Root\src\launcher\injector.cpp",
    "$Root\src\launcher\main.cpp"
)
$TestSrc = @(
    "$Root\tests\test_core.cpp",
    "$Root\src\mod\iat_hook.cpp",
    "$Root\src\mod\save_redirect.cpp",
    "$Root\src\mod\psn_session_store.cpp",
    "$Root\src\mod\steam_ticket_fix.cpp",
    "$Root\src\mod\cutscene_skip.cpp"
)
$LiveDualSrc = @(
    "$Root\tests\live_dual_test.cpp",
    "$Root\src\launcher\injector.cpp"
)

function Join-Quoted([string[]]$Items) {
    return ($Items | ForEach-Object { "`"$_`"" }) -join " "
}

$BatPath = Join-Path $BuildDir "run_build.bat"
$CxxFlags = "/nologo /std:c++20 /EHsc /W4 /O2 /MT /utf-8 /DUNICODE /D_UNICODE /I`"$Root\src`""

$Bat = @"
@echo off
call "$Vcvars" >nul
if errorlevel 1 exit /b 1

echo [build] Compiling got_coop.dll...
cl.exe $CxxFlags /LD /Fo"$BuildDir\mod\\" $(Join-Quoted ($CommonSrc + $NetSrc + $ModSrc)) /Fe:"$DistDir\got_coop.dll" /link ws2_32.lib winhttp.lib user32.lib
if errorlevel 1 exit /b 1

echo [build] Compiling got_coop_launcher.exe...
cl.exe $CxxFlags /Fo"$BuildDir\launcher\\" $(Join-Quoted ($CommonSrc + $LauncherSrc)) /Fe:"$DistDir\got_coop_launcher.exe" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib comdlg32.lib shell32.lib
if errorlevel 1 exit /b 1

echo [build] Compiling test_core.exe...
cl.exe $CxxFlags /Fo"$BuildDir\test\\" $(Join-Quoted ($CommonSrc + $NetSrc + $TestSrc)) /Fe:"$BuildDir\test_core.exe" /link ws2_32.lib user32.lib
if errorlevel 1 exit /b 1

echo [build] Compiling live_dual_test.exe...
cl.exe $CxxFlags /Fo"$BuildDir\dual\\" $(Join-Quoted ($CommonSrc + $LiveDualSrc)) /Fe:"$BuildDir\live_dual_test.exe" /link user32.lib
if errorlevel 1 exit /b 1

echo [build] All targets built successfully.
"@

Set-Content -Path $BatPath -Value $Bat -Encoding ASCII
cmd.exe /c "`"$BatPath`""
if ($LASTEXITCODE -ne 0) {
    throw "Build failed with exit code $LASTEXITCODE"
}

# Copy default template without overwriting an existing dist\got_coop.ini
$DefaultIniSrc = Join-Path $Root "got_coop.ini.default"
Copy-Item -Force $DefaultIniSrc (Join-Path $DistDir "got_coop.ini.default")
$DistIni = Join-Path $DistDir "got_coop.ini"
if (-not (Test-Path $DistIni)) {
    Copy-Item -Force $DefaultIniSrc $DistIni
}
if (Test-Path (Join-Path $Root "docs\SETUP_2_PCS.md")) {
    Copy-Item -Force (Join-Path $Root "docs\SETUP_2_PCS.md") (Join-Path $DistDir "SETUP_2_PCS.md")
}

Write-Host "[dist] Self-contained package ready at: $DistDir" -ForegroundColor Green
Get-ChildItem $DistDir | Format-Table Name, Length -AutoSize

if ($Test) {
    Write-Host "[test] Running test_core.exe..." -ForegroundColor Cyan
    & (Join-Path $BuildDir "test_core.exe")
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed with exit code $LASTEXITCODE"
    }
}
