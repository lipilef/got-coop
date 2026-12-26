# Arquitetura — `got-coop` (Marco Final)

## Visão Geral

```
[PC 1 - Host]                                                              [PC 2 - Guest]
got_coop_launcher.exe  <-- Named Pipe IPC + Shared Mem (Seqlock) -->  got_coop.dll
  └─ Direct2D Transparent Overlay (0% DX12/DLSS-G/FSR3 conflict)           │
                                                                           ├── CoopCoordinator (SPSC + High-Res Timer)
                                                                           ├── Story: LZ4 Save Snapshot + Sidecar + Deltas
                                                                           ├── Coop:  CombatAuthority + EncounterDirector
                                                                           ├── Hooks: InlineHookManager (MinHook v1.3.4)
                                                                           ├── PSN:   PsPcSdk stub + WINHTTP bridge
                                                                           ├── Save:  SaveRedirect -> got-coop-saves/
                                                                           └── Net v2: AdaptiveSync + RUDP/XOR-FEC + Steam SDR
                                                                                ↕
                                                                  UDP (4 lanes + FEC) / SteamNetworkingSockets012
```

## Módulos Principais

- **`src/common/`**: `protocol.h` (`GOTC v2`, 4 lanes QoS), `spsc_ring.h` (lock-free SPSC), `overlay_shm.h` (seqlock `Local\GotCoopOverlayShm_<pid>`), `config.*`, `logger.*`, `ipc.*`.
- **`src/net/`**: `bit_packer.h` (`smallest-three` quat 32-bit + pos mm), `rudp_reliability.*` (selective ACK, RFC 6298 SRTT/jitter/loss, paced bulk, XOR FEC N=4), `adaptive_sync.*` (NTP clock sync, dynamic 60/30/12 Hz, cubic Hermite + spring error blending), `udp_transport.*`, `steam_transport.*` (4 lanes + `GetConnectionRealTimeStatus`), `hybrid_transport.*`.
- **`src/story/`**: `save_snapshot_sync.*` (LZ4 + CRC32 + atomic swap + `_backup_pre_join/`), `guest_loadout_sidecar.*` (`guest_loadout_sidecar.json` + `ApplyActFloor`), `story_progress_replicator.*` (`StoryProgressDelta`).
- **`src/coop/`**: `engine_adapter.h` (`IGameEngineAdapter`), `got_engine_hooks.*` (fail-safe AOB-gated adapter + `F9` live probe), `combat_authority.*` (Favor-the-Player + dedup + aggro + HP scale), `encounter_director.*` (Legends revive, 2v1 duels, Standoffs, synced cutscenes/fast-travel/`F5` warp), `coop_coordinator.*`.
- **`src/mod/`**: `inline_hook.*` (MinHook wrapper), `iat_hook.*`, `save_redirect.*`, `psn_bridge.*`, `psn_session_store.*`, `cutscene_skip.*`, `legends_probe.*`, `session_manager.*`, `dllmain.cpp`.
- **`src/launcher/`**: `main.cpp` (GUI Win32 + IPC + quick actions), `injector.*` (`CREATE_SUSPENDED`), `overlay_window.*` (`ID2D1DCRenderTarget` + `UpdateLayeredWindow(ULW_ALPHA)`).
- **`third_party/`**: `minhook/` (v1.3.4, MIT) e `lz4/` (v1.10.0, BSD-2-Clause) — compilação 100% offline, estática `/MT`.

## Atalhos In-Game

| Tecla | Ação |
| :--- | :--- |
| **`F5`** | Warp manual do Guest para o Host |
| **`F6`** (segurar) | Cutscene fast-forward (sincronizado entre Host e Guest) |
| **`F7`** (alternar) | Alterna cutscene fast-forward contínuo |
| **`F8`** | Exibe/oculta HUD de telemetria Adaptive Sync no overlay |
| **`F9`** | Executa sonda de calibração ao vivo e saúde dos hooks |
