# Arquitetura — `got-coop`

## Visão Geral

```
[PC 1 - Host]                                              [PC 2 - Guest]
got_coop_launcher.exe <--Named Pipe IPC--> got_coop.dll <===> got_coop.dll <--Named Pipe IPC--> got_coop_launcher.exe
                                               |                      |
                              +----------------+--------+             |
                              | PsPcSdk stub + WINHTTP  |             |
                              | PSN-less Session Bridge |             |
                              +-------------------------+             |
                              | HybridTransport:        |  UDP /      |
                              |  - Winsock2 UDP IP:Port |<===========>|
                              |  - SteamNetworking012   |  Steam SDR  |
                              +-------------------------+             |
                              | SaveRedirect IAT hooks  |             |
                              | -> got-coop-saves/      |             |
                              +-------------------------+             |
```

## Descobertas Binárias (`GhostOfTsushima.exe` v1053.9.1110.1020)

- Sem Denuvo, EAC, BattlEye ou VMProtect.
- **Sinalização PSN:** carregada dinamicamente de `PsPcSdk.dll` (`scePsPcInitialize`, `scePsPcIsSupportedPlatform`, `scePsPcInitializeInternal`, `scePsPcTerminate`, `scePsPcSetDeviceDataCollectionSetting`, `scePsPcHookApiCall`) + REST/WebSocket via `WINHTTP.dll` (`CNpwebRequest::SPage`, `psn:sessionManager:*`).
- **Transporte P2P nativo:** o executável já importa `steam_api64.dll` (incluindo `SteamNetworkingSockets012`, `SteamNetworkingUtils004`, `SteamUser023`, `SteamFriends017`) e `WS2_32.dll`.
- **Arquivos `.psarc` no PC:** encapsulados no formato **Nixxes `DSAR` v3.1** (DirectStorage Archive).

## Estratégia de Injeção Segura (Sem Loader Lock)

1. `got_coop_launcher.exe` cria o processo `GhostOfTsushima.exe` com `CREATE_SUSPENDED` e define `SteamAppId=2215430` / `SteamGameId=2215430`.
2. Injeta `got_coop.dll` com `VirtualAllocEx` + `WriteProcessMemory` + `CreateRemoteThread(LoadLibraryW)`.
3. Em `DllMain(DLL_PROCESS_ATTACH)`, a DLL faz **apenas** um patch leve na IAT de `KERNEL32!GetStartupInfoW` (evitando deadlocks no loader lock do Windows).
4. Assim que o CRT chama `GetStartupInfoW` (fora do loader lock, antes de `WinMain`), `got_coop.dll` restaura o slot original, instala os hooks de `SaveRedirect` e `PsnBridge`, carrega `got_coop.ini` e inicia a thread de rede/IPC.

## Isolamento de Saves

Todos os caminhos que contêm `\Ghost of Tsushima DIRECTOR'S CUT\` (fora de `\steamapps\common\`) são redirecionados para `\Ghost of Tsushima DIRECTOR'S CUT\got-coop-saves\...`, com proteção contra duplo redirecionamento. O diretório original da Steam permanece intacto.

## Ponte PSN-less Local

- `LoadLibraryW` / `LoadLibraryExW` interceptam `PsPcSdk.dll` e retornam um handle sentinela local.
- `GetProcAddress` devolve stubs C compatíveis (`scePsPcIsSupportedPlatform -> 1`, `scePsPcInitialize -> 0 / SCE_OK`, etc.).
- `WINHTTP.dll` intercepta conexões/requests para domínios PlayStation/Sony (`playstation.net`, `sonyentertainmentnetwork.com`, `sessionManager`, `matchmaking`), bloqueia o tráfego de saída e sintetiza respostas HTTP 200 JSON locais enquanto encaminha eventos de sinalização (`PsnSessionSignal`) diretamente para o par via `HybridTransport`.

## Transporte Híbrido (IP + Steam AppID `2215430`)

- **`UdpTransport` (Winsock2 IPv4 não-bloqueante):** handshake `Hello`/`HelloAck`, sincronização de regras `GameplayConfigSync`, relay `PsnSessionSignal` e `Ping`/`Pong` para medir RTT.
- **`SteamTransport` (Zero-SDK):** resolve dinamicamente exports C flat de `steam_api64.dll` (`SteamAPI_SteamNetworkingSockets_SteamAPI_v012`, `SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P`, `ConnectP2P`, `AcceptConnection`, `SendMessageToConnection`, `ReceiveMessagesOnConnection`, `RunCallbacks`, etc.) utilizando structs opacos de tamanho exato manipulados exclusivamente pelos helpers da própria DLL da Steam.
