# got-coop — Ghost of Tsushima DIRECTOR'S CUT Seamless Co-op (2 Players)

Projeto experimental de co-op seamless para **2 jogadores** na campanha de *Ghost of Tsushima DIRECTOR'S CUT* (PC / Steam AppID `2215430`), compilado 100% em C++20/MSVC x64 estático (`/MT`) com **MinHook v1.3.4** e **LZ4 v1.10.0** vendorizados em `third_party/` e ferramentas de engenharia reversa estática em Python.

## Recursos do Marco Final

- **Native Singleplayer + Replicação Híbrida (`src/coop/`)**: ambos rodam a campanha nativa; `got_coop.dll` coordena autoridade híbrida **Favor-the-Player**, sem fogo amigo, **revive estilo Legends** (30s / 3m + reload em team wipe), **duelos 2v1**, **Standoffs** (espectador protegido -> unlock no clash), **cutscenes sincronizadas** e **fast travel / `F5` Warp-to-Host**.
- **Progressão Sincronizada + Loadout Sidecar (`src/story/`)**:
  - **Host Save-Snapshot on Join**: compactação LZ4 + CRC32 + envio em chunks via lane bulk com backup automático em `_backup_pre_join/` e swap atômico.
  - **Live `StoryProgressDelta`**: sincroniza Ato, ilha, missão/estágio, acampamentos liberados e POIs de forma idempotente.
  - **Guest Personal Loadout Sidecar (`guest_loadout_sidecar.json`)**: mantém armadura, tinturas, amuletos e upgrades pessoais do Guest enquanto `ApplyActFloor` garante no mínimo as posturas/ferramentas do Ato do Host.
- **Adaptive Sync Netcode Engine v2 (`src/net/`)**:
  - Filas lock-free `SpscRingBuffer` + timer de alta resolução (`CreateWaitableTimerExW`).
  - Protocolo `GOTC v2` com **4 lanes QoS**, compressão delta bit-packed, **`smallest-three` quaternions (32 bits)** e **posição fixa em 1 mm**.
  - **RUDP + XOR FEC** (selective-ACK, SRTT/RTTVAR/Loss RFC 6298, fila bulk cadenciada e recuperação de pacote perdido em 0 RTT extra).
  - **Steam SDR P2P** (`ConfigureConnectionLanes`, `GetConnectionRealTimeStatus`, `NoNagle | NoDelay`).
  - **NTP Clock Sync**, taxa dinâmica (**60 / 30 / 12 Hz** + backoff de congestionamento) e **interpolação Hermite cúbica** com spring error blending.
- **Overlay Transparente Out-of-Process Direct2D (`src/launcher/overlay_window.*`)**:
  - Renderizado pelo `got_coop_launcher.exe` via `ID2D1DCRenderTarget` + `UpdateLayeredWindow(ULW_ALPHA)` alimentado por memória compartilhada seqlock — **0% conflito com DX12 / DLSS-G / FSR3 / Reflex**.
- **RE Estático Profundo (`tools/re/`)**: **58/58 âncoras** de `GhostOfTsushima.exe` (`v1053.9.1110.1020`), **30 `.text` LEA xrefs**, **19 data VA refs** e AOBs wildcard em [RE_BINARY_MAP.md](docs/RE_BINARY_MAP.md).
- **Segurança**: injeção `CREATE_SUSPENDED` sem alterar a pasta Steam, isolamento total de saves em `got-coop-saves/`, ponte PSN-less local e hooks x64 protegidos por AOB + gate fail-safe.

## Atalhos In-Game

| Tecla | Função |
| :--- | :--- |
| `F5` | Warp manual para o Host |
| `F6` (segurar) / `F7` (toggle) | Fast-forward de cutscenes sincronizado |
| `F8` | Mostrar/ocultar telemetria Adaptive Sync no overlay |
| `F9` | Sonda de calibração ao vivo e saúde dos hooks |

## Como compilar e testar

Requisitos: Visual Studio BuildTools / Community (MSVC x64) + Windows SDK.

```powershell
.\build.ps1 -Test
```

Gera o pacote autocontido em `dist/` (`got_coop_launcher.exe`, `got_coop.dll`, `got_coop.ini`, `got_coop.ini.default`, `SETUP_2_PCS.md`) e executa `test_core.exe` e `test_final_milestone.exe`.

Para regenerar o mapa binário (somente leitura):

```powershell
python tools\re\analyze_got_exe.py
```

## Documentação

- [ARCHITECTURE.md](docs/ARCHITECTURE.md)
- [ROADMAP.md](docs/ROADMAP.md)
- [RE_BINARY_MAP.md](docs/RE_BINARY_MAP.md)
- [SETUP_2_PCS.md](docs/SETUP_2_PCS.md)
