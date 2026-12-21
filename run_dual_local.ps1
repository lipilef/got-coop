# Opens two independent got_coop_launcher.exe windows configured for
# same-PC dual-instance testing over 127.0.0.1:27060 with isolated saves.
param(
    [string]$GameExe = "C:\Program Files (x86)\Steam\steamapps\common\Ghost of Tsushima DIRECTOR'S CUT\GhostOfTsushima.exe",
    [int]$Port = 27060
)

$ErrorActionPreference = "Stop"
$DistDir = Join-Path $PSScriptRoot "dist"
$Launcher = Join-Path $DistDir "got_coop_launcher.exe"
if (-not (Test-Path $Launcher)) {
    throw "Launcher not found at $Launcher. Run build.ps1 first."
}

$HostIni = Join-Path $DistDir "host_local.ini"
$GuestIni = Join-Path $DistDir "guest_local.ini"

@"
[Game]
game_exe_path=$GameExe
steam_app_id=2215430
isolate_saves=1
save_subdir=got-coop-saves-host

[Network]
role=host
transport_mode=ip
listen_port=$Port
host_ip=127.0.0.1
host_port=$Port
host_steam_id=0
steam_virtual_port=77
player_name=HostP1

[PSNEmulation]
psn_local_bridge=1
block_official_psn_http=1
auto_run_re_probe=1

[Gameplay]
friendly_fire=0
legends_revive=1
coop_duels=1
auto_pull_cutscenes=1
auto_pull_fast_travel=1
enemy_hp_scale=1.5
mirror_story_progress=0
"@ | Set-Content -Path $HostIni -Encoding UTF8

@"
[Game]
game_exe_path=$GameExe
steam_app_id=2215430
isolate_saves=1
save_subdir=got-coop-saves-guest

[Network]
role=guest
transport_mode=ip
listen_port=$(($Port + 1))
host_ip=127.0.0.1
host_port=$Port
host_steam_id=0
steam_virtual_port=77
player_name=GuestP2

[PSNEmulation]
psn_local_bridge=1
block_official_psn_http=1
auto_run_re_probe=1

[Gameplay]
friendly_fire=0
legends_revive=1
coop_duels=1
auto_pull_cutscenes=1
auto_pull_fast_travel=1
enemy_hp_scale=1.5
mirror_story_progress=0
"@ | Set-Content -Path $GuestIni -Encoding UTF8

Write-Host "[dual] Opening Host launcher (--config host_local.ini)..." -ForegroundColor Green
Start-Process -FilePath $Launcher -ArgumentList "--config `"$HostIni`""
Start-Sleep -Milliseconds 500
Write-Host "[dual] Opening Guest launcher (--config guest_local.ini)..." -ForegroundColor Cyan
Start-Process -FilePath $Launcher -ArgumentList "--config `"$GuestIni`""
Write-Host "[dual] Ready! Start Host first, then Guest. Tip: use Windowed 720p Low / 30 FPS cap for dual-instance on one PC." -ForegroundColor Yellow
