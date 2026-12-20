# Ghost of Tsushima DIRECTOR'S CUT — Binary RE Map (`v1053.9.1110.1020`)

- **Arquivo analisado:** `C:\Program Files (x86)\Steam\steamapps\common\Ghost of Tsushima DIRECTOR'S CUT\GhostOfTsushima.exe` (29,413,840 bytes)
- **ImageBase (PE):** `0x0000000140000000`
- **EntryPoint RVA:** `0x004088F0`
- **SizeOfImage:** `0x037A8000`

## Seções PE

| Seção | VA | VirtualSize | RawPtr | RawSize |
| :--- | :--- | :--- | :--- | :--- |
| `.text` | `0x00001000` | `0x010FAE43` | `0x00000400` | `0x010FB000` |
| `.rdata` | `0x010FC000` | `0x0039C92E` | `0x010FB400` | `0x0039CA00` |
| `.data` | `0x01499000` | `0x020AEE70` | `0x01497E00` | `0x00514000` |
| `.pdata` | `0x03548000` | `0x000AEDE0` | `0x019ABE00` | `0x000AEE00` |
| `_RDATA` | `0x035F7000` | `0x00022AE0` | `0x01A5AC00` | `0x00022C00` |
| `.rsrc` | `0x0361A000` | `0x00143978` | `0x01A7D800` | `0x00143A00` |
| `.reloc` | `0x0375E000` | `0x00049610` | `0x01BC1200` | `0x00049800` |

## Imports Críticos (Hook Surface)

- **WINHTTP.dll** (15 funções): `WinHttpQueryHeaders`, `WinHttpWebSocketQueryCloseStatus`, `WinHttpOpen`, `WinHttpWebSocketReceive`, `WinHttpReceiveResponse`, `WinHttpSendRequest`, `WinHttpAddRequestHeaders`, `WinHttpOpenRequest`, `WinHttpWebSocketCompleteUpgrade`, `WinHttpSetOption`, `WinHttpReadData`, `WinHttpConnect`, `WinHttpCloseHandle`, `WinHttpWebSocketClose`, `WinHttpSetTimeouts`
- **steam_api64.dll** (12 funções): `SteamAPI_RestartAppIfNecessary`, `SteamAPI_Shutdown`, `SteamAPI_Init`, `SteamAPI_UnregisterCallResult`, `SteamAPI_IsSteamRunning`, `SteamAPI_RunCallbacks`, `SteamAPI_RegisterCallResult`, `SteamAPI_UnregisterCallback`, `SteamAPI_RegisterCallback`, `SteamInternal_FindOrCreateUserInterface`, `SteamInternal_ContextInit`, `SteamAPI_GetHSteamUser`
- **WS2_32.dll** (20 funções): `ORD#23`, `ORD#10`, `ORD#4`, `ORD#19`, `ORD#151`, `ORD#111`, `ORD#115`, `ORD#9`, `ORD#18`, `ORD#15`, `ORD#3`, `ORD#16`, `ORD#57`, `ORD#112`, `WSAPoll`, `GetAddrInfoExW`, `FreeAddrInfoExW`, `inet_ntop`, `inet_pton`, `ORD#7`

## Âncoras de Rede, PSN e Legends (Strings + Xrefs RIP-relativos)

| Chave | String | String RVA(s) | Xrefs `.text` | Primeiro Função (RVA) |
| :--- | :--- | :--- | ---: | :--- |
| `pspc_sdk_dll` | `PsPcSdk.dll` | `0x012B7E18` | 0 | — |
| `sce_pspc_init` | `scePsPcInitialize` | `0x01132218`, `0x012B8D20` | 2 | `0x005444CA` |
| `sce_pspc_init_internal` | `scePsPcInitializeInternal` | `0x012B8D20` | 1 | — |
| `sce_pspc_supported` | `scePsPcIsSupportedPlatform` | `0x012B7E38` | 0 | — |
| `sce_pspc_terminate` | `scePsPcTerminate` | `0x012BA1D0` | 0 | — |
| `sce_pspc_collection` | `scePsPcSetDeviceDataCollectionSetting` | `0x012BA1E8` | 1 | — |
| `sce_pspc_hook` | `scePsPcHookApiCall` | `0x012BAF50` | 0 | — |
| `psn_session_created` | `psn:sessionManager:playerSession:created` | `0x01131844` | 0 | — |
| `psn_leader_updated` | `psn:sessionManager:ps:leader:updated` | `0x011318A4` | 0 | — |
| `psn_non_psn_leader` | `psn:sessionManager:ps:nonPsnLeader:updated` | `0x011318D4` | 0 | — |
| `psn_players_created` | `psn:sessionManager:ps:m:players:created` | `0x01131934` | 0 | — |
| `psn_players_deleted` | `psn:sessionManager:ps:m:players:deleted` | `0x01131904` | 0 | — |
| `psn_session_message` | `psn:sessionManager:ps:sessionMessage:created` | `0x01131964` | 0 | — |
| `psn_invitations` | `psn:sessionManager:ps:invitations:created` | `0x0113199C` | 0 | — |
| `npweb_spage` | `CNpwebRequest::SPage` | `0x011319C8` | 1 | `0x0002F260` |
| `usermgr_cpp` | `d:\g1\code\ne\usermgr.cpp` | `0x011314CC` | 0 | — |
| `network_manager` | `NetworkManager` | `0x01125BD8` | 0 | — |
| `network_snapshots` | `NetworkSnapshots` | `0x01125BF8` | 0 | — |
| `network_dyn_dirty` | `NetworkDynDirty` | `0x01125C10` | 0 | — |
| `prediction_manager` | `PredictionManager` | `0x01125E38` | 0 | — |
| `np_signaling` | `NpSignaling` | `0x01125E70` | 0 | — |
| `ps_net` | `PSNet` | `0x01125734` | 0 | — |
| `legends_manager` | `LEGENDS_MANAGER` | `0x01169B10` | 0 | — |
| `legends_arena` | `LEGENDS_ARENA` | `0x012826E0` | 5 | `0x000E7070` |
| `legends_wormhole` | `LEGENDS_WORMHOLE` | `0x01165D20` | 0 | — |
| `coop_boundary_volume` | `COOP_BOUNDARY_VOLUME` | `0x01166638` | 0 | — |
| `island_izuhara` | `IzuharaIsland` | `0x01198E38` | 1 | — |
| `island_toyotama` | `ToyotamaIsland` | `0x01198E48` | 1 | — |
| `island_kamiagata` | `KamiagataIsland` | `0x01198E58` | 1 | — |
| `island_iki` | `IkiIsland` | `0x01198E68` | 1 | — |
| `steam_net_sockets_012` | `SteamNetworkingSockets012` | `0x01103590` | 1 | `0x00407ED0` |
| `steam_net_utils_004` | `SteamNetworkingUtils004` | `0x011035B0` | 1 | `0x00407F00` |
| `steam_user_023` | `SteamUser023` | `0x01103460` | 1 | `0x00407FC0` |
| `steam_friends_017` | `SteamFriends017` | `0x01103470` | 1 | `0x00407E70` |

## Detalhes de Prólogos para Assinaturas (AOB)

### `sce_pspc_init` (`scePsPcInitialize`)
- String RVA: `0x01132218`
- Xref RVA: `0x005445A5` (`4C 8D 05 6C DC BE 00 48 8D 15 A1 DB BE 00 48 8B`)
- Function RVA: `0x005444CA`
- Prologue: `48 89 BC 24 C8 00 00 00 48 89 44 24 50 33 FF 48 8D 05 F4 DC`

### `sce_pspc_init_internal` (`scePsPcInitializeInternal`)
- String RVA: `0x012B8D20`
- Xref RVA: `0x00D1D360` (`4C 8D 05 B9 B9 59 00 66 0F 1F 84 00 00 00 00 00`)

### `sce_pspc_collection` (`scePsPcSetDeviceDataCollectionSetting`)
- String RVA: `0x012BA1E8`
- Xref RVA: `0x00D289D3` (`48 8D 0D 0E 18 59 00 FF D0 48 83 3D 34 01 7E 02`)

### `npweb_spage` (`CNpwebRequest::SPage`)
- String RVA: `0x011319C8`
- Xref RVA: `0x0002F26D` (`48 8D 05 54 27 10 01 48 C7 44 24 38 08 00 00 00`)
- Function RVA: `0x0002F260`
- Prologue: `48 83 EC 58 48 C7 44 24 40 08 02 00 00 48 8D 05 54 27 10 01`

### `legends_arena` (`LEGENDS_ARENA`)
- String RVA: `0x012826E0`
- Xref RVA: `0x0018FAF7` (`48 8D 05 E2 2B 0F 01 48 89 05 63 14 6D 01 48 C7`)
- Function RVA: `0x000E7070`
- Prologue: `40 56 57 B8 A8 E8 06 00 E8 13 34 C3 00 48 2B E0 BA 40 00 00`

### `island_izuhara` (`IzuharaIsland`)
- String RVA: `0x01198E38`
- Xref RVA: `0x0082F998` (`48 8D 05 99 94 96 00 C3 48 8D 05 2D B4 95 00 C3`)

### `island_toyotama` (`ToyotamaIsland`)
- String RVA: `0x01198E48`
- Xref RVA: `0x0082F9C8` (`48 8D 05 79 94 96 00 C3 48 8D 05 31 B4 95 00 C3`)

### `island_kamiagata` (`KamiagataIsland`)
- String RVA: `0x01198E58`
- Xref RVA: `0x0082F9A8` (`48 8D 05 A9 94 96 00 C3 48 8D 05 41 B4 95 00 C3`)

### `island_iki` (`IkiIsland`)
- String RVA: `0x01198E68`
- Xref RVA: `0x0082FA28` (`48 8D 05 39 94 96 00 C3 48 8D 05 09 B4 95 00 C3`)

### `steam_net_sockets_012` (`SteamNetworkingSockets012`)
- String RVA: `0x01103590`
- Xref RVA: `0x00407EE1` (`48 8D 15 A8 B6 CF 00 FF 15 72 5A CF 00 48 89 03`)
- Function RVA: `0x00407ED0`
- Prologue: `40 53 48 83 EC 20 48 8B D9 FF 15 91 5A CF 00 8B C8 48 8D 15`

### `steam_net_utils_004` (`SteamNetworkingUtils004`)
- String RVA: `0x011035B0`
- Xref RVA: `0x00407F11` (`48 8D 15 98 B6 CF 00 FF 15 42 5A CF 00 48 89 03`)
- Function RVA: `0x00407F00`
- Prologue: `40 53 48 83 EC 20 48 8B D9 FF 15 61 5A CF 00 8B C8 48 8D 15`

### `steam_user_023` (`SteamUser023`)
- String RVA: `0x01103460`
- Xref RVA: `0x00407FD1` (`48 8D 15 88 B4 CF 00 FF 15 82 59 CF 00 48 89 03`)
- Function RVA: `0x00407FC0`
- Prologue: `40 53 48 83 EC 20 48 8B D9 FF 15 A1 59 CF 00 8B C8 48 8D 15`

### `steam_friends_017` (`SteamFriends017`)
- String RVA: `0x01103470`
- Xref RVA: `0x00407E81` (`48 8D 15 E8 B5 CF 00 FF 15 D2 5A CF 00 48 89 03`)
- Function RVA: `0x00407E70`
- Prologue: `40 53 48 83 EC 20 48 8B D9 FF 15 F1 5A CF 00 8B C8 48 8D 15`
