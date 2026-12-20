# Roadmap — `got-coop` (Rumo à História Completa Co-op)

## Marco 1 — Fundação, Ponte PSN-less & Transporte Híbrido *(Concluído)*
- [x] Análise estática read-only do `GhostOfTsushima.exe` (`v1053.9.1110.1020`) e inspeção `DSAR`/`.psarc`.
- [x] Repositório Git `main` + build C++20/MSVC x64 estático (`/MT`) gerando `dist/` autocontido.
- [x] Launcher Win32 (`got_coop_launcher.exe`) com injeção `CREATE_SUSPENDED` e console IPC em tempo real.
- [x] Isolamento de saves (`got-coop-saves`).
- [x] Ponte PSN-less (`PsPcSdk.dll` stub + interceptação `WINHTTP.dll` com bloqueio de tráfego Sony).
- [x] Transporte híbrido (`UdpTransport` + `SteamTransport` via `SteamNetworkingSockets012` / AppID `2215430`).
- [x] Suíte de testes unitários + loopback UDP 2-peers (`test_core.exe`).

## Marco 2 — Captura ao Vivo & Redirecionamento de Sessão Legends
- [ ] Rodar o jogo nos 2 PCs via `got_coop_launcher.exe` e coletar todos os endpoints `psn-http` e chamadas `PsPcSdk` reais no log IPC.
- [ ] Completar os schemas JSON exatos para `CNpwebRequest::SPage` / `playerSession` / `NpSignaling`.
- [ ] Conectar `LegendsNetTunnel` ao socket interno do `NetworkManager` para abrir uma sessão Legends real entre 2 PCs sem login PSN.

## Marco 3 — Carregamento de Mapas da História no Contexto Legends
- [ ] Reverter os getters de mapa (`IzuharaIsland`, `ToyotamaIsland`, `KamiagataIsland`, `IkiIsland`) já localizados em `0x0082F998`–`0x0082FA28` e o seletor de `LEGENDS_ARENA` (`0x0018FAF7`).
- [ ] Remover/desabilitar `COOP_BOUNDARY_VOLUME` fora da arena para exploração livre na ilha.
- [ ] Confirmar renderização e sincronização de posição/animação/combate dos 2 jogadores em `IzuharaIsland`.

## Marco 4 — Regras Seamless & Progressão da História
- [ ] Aplicar em memória as flags já sincronizadas no `GameplayConfigSync`: sem fogo amigo, revive nativo, duelos 2v1, escala de HP dos inimigos (`enemy_hp_scale`).
- [ ] Pull automático do Player 2 em cutscenes e fast travel.
- [ ] Espelhamento opcional (`mirror_story_progress=1`) de flags de missões/acampamentos/santuários para o save isolado do Player 2 (`SaveProgressFlag`).
- [ ] Overlay in-game opcional (somente quando não conflitar com DLSS-G/FSR3).
