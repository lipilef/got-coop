# Roadmap — `got-coop` (Seamless Story Mode Co-op — All Milestones Implemented)

## Marco 1 — Fundação, Ponte PSN-less & Transporte Híbrido *(Concluído)*
- [x] Análise estática read-only do `GhostOfTsushima.exe` (`v1053.9.1110.1020`) e inspeção `DSAR`/`.psarc`.
- [x] Repositório Git `main` + build C++20/MSVC x64 estático (`/MT`) gerando `dist/` autocontido.
- [x] Launcher Win32 (`got_coop_launcher.exe`) com injeção `CREATE_SUSPENDED` e console IPC em tempo real.
- [x] Isolamento de saves (`got-coop-saves`).
- [x] Ponte PSN-less (`PsPcSdk.dll` stub + interceptação `WINHTTP.dll` com bloqueio de tráfego Sony).
- [x] Transporte híbrido (`UdpTransport` + `SteamTransport` via `SteamNetworkingSockets012` / AppID `2215430`).

## Marco 2 — Sessões PSN-less, Steam P2P & Cutscene Fast-Forward *(Concluído)*
- [x] Máquina de estados PSPC / WebApi2 / `PushEvent` com schemas exatos de `/v1/invites` e `/v1/join`.
- [x] Correção do crash de ticket Steam duplicado e handshake `Hello`/`HelloAck` via Steam P2P.
- [x] Skip de vídeo intro (`splash_pc.webm`) e fast-forward de cutscenes (`F6` segurar / `F7` alternar).

## Marco 3 — Adaptive Sync v2, Detours x64 & RE Estático da História *(Concluído)*
- [x] **58/58 âncoras** mapeadas em `GhostOfTsushima.exe` (`v1053.9.1110.1020`), **30 `.text` LEA xrefs** e **19 data VA refs**, com geração automática de AOBs wildcard (`tools/re/analyze_got_exe.py`).
- [x] Bibliotecas leves vendorizadas em `third_party/`: **MinHook v1.3.4** (`InlineHookManager` com verificação AOB fail-safe) + **LZ4 v1.10.0**.
- [x] **Adaptive Sync Netcode Engine v2 (`src/net/`)**:
  - Filas lock-free `SpscRingBuffer` e timer de alta resolução (`CreateWaitableTimerExW`).
  - Protocolo `GOTC v2` com 4 lanes QoS (`UnreliableLatest`, `UnreliableDelta`, `ReliableOrdered`, `ReliableBulk`).
  - Compressão delta bit-packed com `smallest-three` quaternions (32 bits) e posição 1 mm fixed-point.
  - `RudpReliability`: Selective-ACK 32 bits, SRTT/RTTVAR/Loss (RFC 6298), fila bulk cadenciada e **XOR FEC** (recupera 1 pacote perdido em 0 RTT extra).
  - `SteamTransport`: `ConfigureConnectionLanes`, `GetConnectionRealTimeStatus` e flags `NoNagle | NoDelay`.
  - `ClockSynchronizer` (NTP 4-timestamp mediana-de-9), `AdaptiveRateController` (60/30/12 Hz + backoff de congestionamento) e `PoseInterpolator` (Hermite cúbico + spring error blending).

## Marco 4 — História Seamless, Loadout Sidecar, Combate Híbrido & Overlay Direct2D *(Concluído)*
- [x] **Sincronização de Progressão (`src/story/`)**: Host Save-Snapshot LZ4 + CRC32 sobre lane bulk com swap atômico e backup em `_backup_pre_join/`, deltas idempotentes `StoryProgressDelta` e sidecar pessoal do Guest (`guest_loadout_sidecar.json`) com `ApplyActFloor` (preserva cosméticos/amuletos, eleva posturas/ferramentas ao Ato do Host).
- [x] **Gameplay Seamless & Autoridade Híbrida (`src/coop/`)**:
  - Autoridade híbrida Favor-the-Player (`CombatAuthority`): Host controla IA/aggro/HP verdadeiro/`enemy_hp_scale`; Guest envia `CombatEventRpc` deduplicado.
  - Sem fogo amigo, Revive estilo Legends (30s / 3m + reload em team wipe), Duelos 2v1, Standoffs com espectador protegido -> unlock no clash, cutscenes sincronizadas (incluindo `F6/F7`), auto-pull em fast travel e **Warp manual (`F5`)**.
  - Sonda ao vivo e verificação de hooks via **`F9`**.
- [x] **Overlay Out-of-Process Direct2D (`src/launcher/overlay_window.*`)**: janela transparente `UpdateLayeredWindow(ULW_ALPHA)` alimentada por memória compartilhada seqlock — **0% conflito com DX12 / DLSS-G / FSR3 / Reflex**. HUD de parceiro + telemetria alternável com **`F8`**.
- [x] Suíte de testes `test_core.exe` + `test_final_milestone.exe` cobrindo todos os subsistemas.

> **Nota de calibração em jogo:** Os hooks nativos de `GhostOfTsushima.exe` rodam protegidos por AOB + gate fail-safe (`GotEngineAdapter`). Use **`F9`** (ou o botão *Hook Probe* no Launcher) dentro da partida para inspecionar o status dos hooks e concluir a calibração de offsets de structs de câmera/atores em runtime.
