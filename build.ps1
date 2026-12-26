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
New-Item -ItemType Directory -Force -Path `
    $BuildDir, "$BuildDir\third_party", "$BuildDir\mod", "$BuildDir\launcher", `
    "$BuildDir\test", "$BuildDir\test_final", "$BuildDir\dual", $DistDir | Out-Null

$ThirdPartyCSrc = @(
    "$Root\third_party\minhook\src\buffer.c",
    "$Root\third_party\minhook\src\hook.c",
    "$Root\third_party\minhook\src\trampoline.c",
    "$Root\third_party\minhook\src\hde\hde64.c",
    "$Root\third_party\lz4\lz4.c"
)
$ThirdPartyObjs = @(
    "$BuildDir\third_party\buffer.obj",
    "$BuildDir\third_party\hook.obj",
    "$BuildDir\third_party\trampoline.obj",
    "$BuildDir\third_party\hde64.obj",
    "$BuildDir\third_party\lz4.obj"
)

$CommonSrc = @(
    "$Root\src\common\config.cpp",
    "$Root\src\common\logger.cpp",
    "$Root\src\common\ipc.cpp"
)
$NetSrc = @(
    "$Root\src\net\rudp_reliability.cpp",
    "$Root\src\net\adaptive_sync.cpp",
    "$Root\src\net\udp_transport.cpp",
    "$Root\src\net\steam_transport.cpp",
    "$Root\src\net\hybrid_transport.cpp"
)
$StorySrc = @(
    "$Root\src\story\save_snapshot_sync.cpp",
    "$Root\src\story\guest_loadout_sidecar.cpp",
    "$Root\src\story\story_progress_replicator.cpp"
)
$CoopSrc = @(
    "$Root\src\coop\combat_authority.cpp",
    "$Root\src\coop\encounter_director.cpp",
    "$Root\src\coop\got_engine_hooks.cpp",
    "$Root\src\coop\coop_coordinator.cpp"
)
$ModSrc = @(
    "$Root\src\mod\iat_hook.cpp",
    "$Root\src\mod\inline_hook.cpp",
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
    "$Root\src\launcher\overlay_window.cpp",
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
$TestFinalSrc = @(
    "$Root\tests\test_final_milestone.cpp",
    "$Root\src\mod\iat_hook.cpp",
    "$Root\src\mod\inline_hook.cpp",
    "$Root\src\coop\combat_authority.cpp",
    "$Root\src\coop\encounter_director.cpp"
)
$LiveDualSrc = @(
    "$Root\tests\live_dual_test.cpp",
    "$Root\src\launcher\injector.cpp"
)

function Join-Quoted([string[]]$Items) {
    return ($Items | ForEach-Object { "`"$_`"" }) -join " "
}

$BatPath = Join-Path $BuildDir "run_build.bat"
$CFlags = "/nologo /W3 /O2 /MT /c /I`"$Root\third_party\minhook\include`" /I`"$Root\third_party\lz4`""
$CxxFlags = "/nologo /std:c++20 /EHsc /W4 /O2 /MT /utf-8 /DUNICODE /D_UNICODE /DNOMINMAX /I`"$Root\src`" /I`"$Root\third_party\minhook\include`" /I`"$Root\third_party\lz4`""

$Bat = @"
@echo off
call "$Vcvars" >nul
if errorlevel 1 exit /b 1

echo [build] Compiling vendored C libraries (MinHook v1.3.4 + LZ4 v1.10.0)...
cl.exe $CFlags /Fo"$BuildDir\third_party\\" $(Join-Quoted $ThirdPartyCSrc)
if errorlevel 1 exit /b 1

echo [build] Compiling got_coop.dll...
cl.exe $CxxFlags /LD /Fo"$BuildDir\mod\\" $(Join-Quoted ($CommonSrc + $NetSrc + $StorySrc + $CoopSrc + $ModSrc)) $(Join-Quoted $ThirdPartyObjs) /Fe:"$DistDir\got_coop.dll" /link ws2_32.lib winhttp.lib user32.lib winmm.lib
if errorlevel 1 exit /b 1

echo [build] Compiling got_coop_launcher.exe...
cl.exe $CxxFlags /Fo"$BuildDir\launcher\\" $(Join-Quoted ($CommonSrc + $LauncherSrc)) /Fe:"$DistDir\got_coop_launcher.exe" /link /SUBSYSTEM:WINDOWS user32.lib gdi32.lib comdlg32.lib shell32.lib d2d1.lib dwrite.lib
if errorlevel 1 exit /b 1

echo [build] Compiling test_core.exe...
cl.exe $CxxFlags /Fo"$BuildDir\test\\" $(Join-Quoted ($CommonSrc + $NetSrc + $TestSrc)) /Fe:"$DistDir\test_core.exe" /link ws2_32.lib user32.lib
if errorlevel 1 exit /b 1

echo [build] Compiling test_final_milestone.exe...
cl.exe $CxxFlags /Fo"$BuildDir\test_final\\" $(Join-Quoted ($CommonSrc + $NetSrc + $StorySrc + $TestFinalSrc)) $(Join-Quoted $ThirdPartyObjs) /Fe:"$DistDir\test_final_milestone.exe" /link ws2_32.lib user32.lib winmm.lib
if errorlevel 1 exit /b 1

echo [build] Compiling live_dual_test.exe...
cl.exe $CxxFlags /Fo"$BuildDir\dual\\" $(Join-Quoted ($CommonSrc + $LiveDualSrc)) /Fe:"$DistDir\live_dual_test.exe" /link user32.lib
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
    & (Join-Path $DistDir "test_core.exe")
    if ($LASTEXITCODE -ne 0) {
        throw "test_core.exe failed with exit code $LASTEXITCODE"
    }
    Write-Host "[test] Running test_final_milestone.exe..." -ForegroundColor Cyan
    & (Join-Path $DistDir "test_final_milestone.exe")
    if ($LASTEXITCODE -ne 0) {
        throw "test_final_milestone.exe failed with exit code $LASTEXITCODE"
    }
}
