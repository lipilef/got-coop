# got-coop — Ghost of Tsushima DIRECTOR'S CUT Co-op (2 Players)

Projeto experimental de co-op para **2 jogadores** na campanha de *Ghost of Tsushima DIRECTOR'S CUT* (PC / Steam AppID `2215430`), construído 100% em C++20/MSVC x64 (sem dependências externas) com ferramentas de engenharia reversa estática em Python.

## O que este projeto é (e o status real)

Diferente de *Elden Ring* (que já tinha multiplayer no mundo aberto da campanha), *Ghost of Tsushima* isola o netcode cooperativo no modo **Legends** (`NetworkManager`, `NetworkSnapshots`, `PredictionManager`, `SteamNetworkingSockets012`) enquanto a campanha solo (`Singleplayer`) foi construída para 1 jogador local.

Este repositório implementa o **Marco 1 (Fundação Completa + Ponte PSN-less)**:

- **Análise estática real (`tools/re/`)** do `GhostOfTsushima.exe` (`v1053.9.1110.1020`, sem Denuvo/EAC/BattlEye) — veja [RE_BINARY_MAP.md](docs/RE_BINARY_MAP.md) e `docs/offsets_1053.9.1110.1020.json`.
- **Launcher dedicado Win32 (`got_coop_launcher.exe`)** — inicia o jogo em `CREATE_SUSPENDED`, injeta `got_coop.dll` antes do `WinMain` (sem alterar nenhum arquivo na pasta da Steam!) e exibe console IPC em tempo real.
- **Isolamento automático de saves (`got-coop-saves`)** — redireciona gravações de `Documents\Ghost of Tsushima DIRECTOR'S CUT\` para uma pasta separada, protegendo seu save vanilla.
- **Ponte PSN-less local (`psn_bridge`)** — intercepta `PsPcSdk.dll` (`scePsPc*`) e chamadas `WINHTTP.dll` para endpoints da Sony/PSN, bloqueando tráfego externo e sintetizando respostas JSON locais de `sessionManager` / `playerSession` (repassando sinais ao PC 2 via P2P).
- **Transporte híbrido (`HybridTransport`)** — suporta **IP Direto (UDP / Winsock2)** (LAN, ZeroTier, Radmin VPN, Port Forward) e **Steam P2P (`SteamNetworkingSockets012`)** usando os exports C da própria `steam_api64.dll` do jogo (AppID `2215430`).
- **Sincronização de regras Legends + Seamless** — sem fogo amigo, revive estilo Legends, duelos 2v1, pull automático em cutscenes/fast travel e escala de HP dos inimigos configurável em `got_coop.ini`.

> **Importante:** Este Marco 1 ainda **não** é um co-op jogável da campanha inteira de ponta a ponta — ele entrega a infraestrutura completa (launcher, injeção segura, isolamento de saves, rede híbrida IP + Steam, ponte PSN-less e sonda de memória em tempo de execução) necessária para avançar aos Marcos 2–4 (redirecionamento do `NetworkManager` do Legends para carregar `IzuharaIsland`, `ToyotamaIsland`, `KamiagataIsland` e `IkiIsland` + sync de entidades/missões). Veja [ROADMAP.md](docs/ROADMAP.md).

## Estrutura do repositório

- `src/common/` — Config INI, protocolo binário `GOTC`, logger thread-safe e IPC por Named Pipe.
- `src/net/` — Transporte híbrido (`UdpTransport`, `SteamTransport` via `steam_api64.dll`, `HybridTransport`).
- `src/mod/` — `got_coop.dll` (IAT hooker, `SaveRedirect`, `PsnBridge`, `LegendsProbe`, `SessionManager`).
- `src/launcher/` — `got_coop_launcher.exe` (GUI Win32 nativa + injetor precoce `CREATE_SUSPENDED`).
- `tools/re/` — Analisadores Python read-only para `GhostOfTsushima.exe` e arquivos `.psarc`/`DSAR`.
- `tests/` — Testes unitários + teste real de sessão UDP loopback 2-peers (`test_core.exe`).
- `docs/` — Arquitetura, mapa binário, roadmap e guia de configuração para 2 PCs.

## Como compilar e testar

Requisitos: Visual Studio BuildTools (MSVC x64) + Windows SDK.

```powershell
.\build.ps1 -Test
```

Isso gera a pasta autocontida `dist/` (compilada com CRT estático `/MT`, pronta para zipar e enviar ao PC 2):
- `dist/got_coop_launcher.exe`
- `dist/got_coop.dll`
- `dist/got_coop.ini`
- `dist/SETUP_2_PCS.md`

Para rodar o mapeamento estático (somente leitura na pasta do jogo):

```powershell
python tools\re\analyze_got_exe.py
python tools\re\inspect_psarc.py
```

## Guia para 2 PCs (ou 2 instâncias no mesmo PC)

Consulte [SETUP_2_PCS.md](docs/SETUP_2_PCS.md). Para abrir 2 instâncias locais (`127.0.0.1:27060`) com saves e pipes IPC isolados no mesmo PC:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\run_dual_local.ps1
```
