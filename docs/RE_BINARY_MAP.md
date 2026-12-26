# Ghost of Tsushima DIRECTOR'S CUT — Binary RE Map (`v1053.9.1110.1020`)

- **Arquivo analisado:** `d:\SteamLibrary\steamapps\common\Ghost of Tsushima DIRECTOR'S CUT\GhostOfTsushima.exe` (29,413,840 bytes)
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

| Chave | String | String RVA(s) | `.text` LEA | Data VA Refs | Primeira Função (RVA) |
| :--- | :--- | :--- | ---: | ---: | :--- |
| `pspc_sdk_dll` | `PsPcSdk.dll` | `0x012B7E18` | 0 | 0 | — |
| `sce_pspc_init` | `scePsPcInitialize` | `0x01132218`, `0x012B8D20` | 2 | 1 | `0x005444CA` |
| `sce_pspc_init_internal` | `scePsPcInitializeInternal` | `0x012B8D20` | 1 | 1 | — |
| `sce_pspc_supported` | `scePsPcIsSupportedPlatform` | `0x012B7E38` | 0 | 0 | — |
| `sce_pspc_terminate` | `scePsPcTerminate` | `0x012BA1D0` | 0 | 1 | — |
| `sce_pspc_collection` | `scePsPcSetDeviceDataCollectionSetting` | `0x012BA1E8` | 1 | 1 | — |
| `sce_pspc_hook` | `scePsPcHookApiCall` | `0x012BAF50` | 0 | 0 | — |
| `psn_session_created` | `psn:sessionManager:playerSession:created` | `0x01131844` | 0 | 0 | — |
| `psn_leader_updated` | `psn:sessionManager:ps:leader:updated` | `0x011318A4` | 0 | 0 | — |
| `psn_non_psn_leader` | `psn:sessionManager:ps:nonPsnLeader:updated` | `0x011318D4` | 0 | 0 | — |
| `psn_players_created` | `psn:sessionManager:ps:m:players:created` | `0x01131934` | 0 | 0 | — |
| `psn_players_deleted` | `psn:sessionManager:ps:m:players:deleted` | `0x01131904` | 0 | 0 | — |
| `psn_session_message` | `psn:sessionManager:ps:sessionMessage:created` | `0x01131964` | 0 | 0 | — |
| `psn_invitations` | `psn:sessionManager:ps:invitations:created` | `0x0113199C` | 0 | 0 | — |
| `npweb_spage` | `CNpwebRequest::SPage` | `0x011319C8` | 1 | 0 | `0x0002F260` |
| `usermgr_cpp` | `d:\g1\code\ne\usermgr.cpp` | `0x011314CC` | 0 | 0 | — |
| `network_manager` | `NetworkManager` | `0x01125BD8` | 0 | 1 | — |
| `network_snapshots` | `NetworkSnapshots` | `0x01125BF8` | 0 | 1 | — |
| `network_dyn_dirty` | `NetworkDynDirty` | `0x01125C10` | 0 | 1 | — |
| `prediction_manager` | `PredictionManager` | `0x01125E38` | 0 | 1 | — |
| `np_signaling` | `NpSignaling` | `0x01125E70` | 0 | 1 | — |
| `ps_net` | `PSNet` | `0x01125734` | 0 | 1 | — |
| `legends_manager` | `LEGENDS_MANAGER` | `0x01169B10` | 0 | 1 | — |
| `legends_arena` | `LEGENDS_ARENA` | `0x012826E0` | 5 | 0 | `0x000E7070` |
| `legends_wormhole` | `LEGENDS_WORMHOLE` | `0x01165D20` | 0 | 1 | — |
| `coop_boundary_volume` | `COOP_BOUNDARY_VOLUME` | `0x01166638` | 0 | 1 | — |
| `island_izuhara` | `IzuharaIsland` | `0x01198E38` | 1 | 0 | — |
| `island_toyotama` | `ToyotamaIsland` | `0x01198E48` | 1 | 0 | — |
| `island_kamiagata` | `KamiagataIsland` | `0x01198E58` | 1 | 0 | — |
| `island_iki` | `IkiIsland` | `0x01198E68` | 1 | 0 | — |
| `steam_net_sockets_012` | `SteamNetworkingSockets012` | `0x01103590` | 1 | 0 | `0x00407ED0` |
| `steam_net_utils_004` | `SteamNetworkingUtils004` | `0x011035B0` | 1 | 0 | `0x00407F00` |
| `steam_user_023` | `SteamUser023` | `0x01103460` | 1 | 0 | `0x00407FC0` |
| `steam_friends_017` | `SteamFriends017` | `0x01103470` | 1 | 0 | `0x00407E70` |
| `savegames_root` | `savegames:` | `0x01117DC8` | 1 | 0 | `0x00472A90` |
| `skip_cutscene` | `SkipCutscene` | `0x01171C68` | 1 | 1 | — |
| `warp_checkpoint` | `WARP_TO_CHECKPOINT` | `0x01287678` | 1 | 0 | `0x000E7070` |
| `try_fast_travel` | `TRY_FAST_TRAVEL` | `0x01282F08` | 1 | 0 | `0x000E7070` |
| `enable_revive` | `EnableRevive` | `0x011982B0` | 1 | 0 | — |
| `hero_need_revive` | `HeroNeedRevive` | `0x01162978` | 1 | 1 | — |
| `is_being_revived` | `IS_BEING_REVIVED` | `0x01281CA8` | 1 | 0 | `0x000E7070` |
| `max_revive_time` | `MAX_REVIVE_TIME` | `0x01281C58` | 1 | 0 | `0x000E7070` |
| `closest_remote_hero_dist` | `CLOSEST_REMOTE_HERO_DISTANCE` | `0x01295840` | 1 | 0 | `0x000E7070` |
| `duel_arena` | `CDuelArena` | `0x011737D0` | 0 | 1 | — |
| `duel_npc_comp` | `CDuelNpcComponent` | `0x011736A0` | 0 | 1 | — |
| `complete_duel` | `CompleteDuel` | `0x0115EDD8` | 0 | 1 | — |
| `standoff_comp` | `CStandoffComponent` | `0x011737A0`, `0x01213EDC` | 0 | 1 | — |
| `standoff_helper` | `CStandoffHelper` | `0x01147DA0` | 3 | 0 | `0x00735C70` |
| `hero_cpp` | `d:\g1\code\ne\hero.cpp:6495` | `0x0121564C` | 0 | 0 | — |
| `hero_cpp_2` | `d:\g1\code\ne\hero.cpp:12577` | `0x0121585C` | 0 | 0 | — |
| `storycomp_cpp` | `d:\g1\code\ne\storycomp.cpp:2102` | `0x01213CAC` | 0 | 0 | — |
| `standoff_cpp` | `d:\g1\code\ne\standoff.cpp:5538` | `0x01147D54` | 0 | 0 | — |
| `squad_cpp` | `d:\g1\code\ne\squad.cpp:14479` | `0x0122B94C` | 0 | 0 | — |
| `polycut_cpp` | `d:\g1\code\ne\polycut.cpp:2083` | `0x01147624` | 0 | 0 | — |
| `converse_cpp` | `d:\g1\code\ne\converse.cpp:4653` | `0x0126FF9C` | 0 | 0 | — |
| `vehicle_cpp` | `d:\g1\code\ne\vehicle.cpp:264` | `0x0127268C` | 0 | 0 | — |
| `itemcontainer_cpp` | `d:\g1\code\ne\itemcontainer.cpp:1831` | `0x0122F67C` | 0 | 0 | — |
| `wave_cpp` | `d:\g1\code\ne\wave.cpp:3536` | `0x012A853C` | 0 | 0 | — |

## Detalhes de Prólogos e AOBs Wildcard

### `sce_pspc_init` (`scePsPcInitialize`)
- String RVA: `0x01132218`
- Xref RVA: `0x005445A5` (`4C 8D 05 6C DC BE 00 48 8D 15 A1 DB BE 00 48 8B`)
- Xref AOB: `4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8B C8 4C 8B 10`
- Function RVA: `0x005444CA`
- Prologue AOB: `48 89 BC 24 C8 00 00 00 48 89 44 24 50 33 FF 48 8D 05 ?? ?? ?? ?? 48 89`
- Data VA Table Ref: `.rdata` @ `0x012B7E60` -> `0x012B8D20`

### `sce_pspc_init_internal` (`scePsPcInitializeInternal`)
- String RVA: `0x012B8D20`
- Xref RVA: `0x00D1D360` (`4C 8D 05 B9 B9 59 00 66 0F 1F 84 00 00 00 00 00`)
- Xref AOB: `4C 8D 05 ?? ?? ?? ?? 66 0F 1F 84 00 00 00 00 00 48 8B 48 08`
- Data VA Table Ref: `.rdata` @ `0x012B7E60` -> `0x012B8D20`

### `sce_pspc_terminate` (`scePsPcTerminate`)
- Data VA Table Ref: `.rdata` @ `0x012B8710` -> `0x012BA1D0`

### `sce_pspc_collection` (`scePsPcSetDeviceDataCollectionSetting`)
- String RVA: `0x012BA1E8`
- Xref RVA: `0x00D289D3` (`48 8D 0D 0E 18 59 00 FF D0 48 83 3D 34 01 7E 02`)
- Xref AOB: `48 8D 0D ?? ?? ?? ?? FF D0 48 83 3D 34 01 7E 02 00 75 07 BF`
- Data VA Table Ref: `.rdata` @ `0x012B8720` -> `0x012BA1E8`

### `npweb_spage` (`CNpwebRequest::SPage`)
- String RVA: `0x011319C8`
- Xref RVA: `0x0002F26D` (`48 8D 05 54 27 10 01 48 C7 44 24 38 08 00 00 00`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 C7 44 24 38 08 00 00 00 48 8D 0D AC`
- Function RVA: `0x0002F260`
- Prologue AOB: `48 83 EC 58 48 C7 44 24 40 08 02 00 00 48 8D 05 ?? ?? ?? ?? 48 C7 44 24`

### `network_manager` (`NetworkManager`)
- Data VA Table Ref: `.rdata` @ `0x01125370` -> `0x01125BD8`

### `network_snapshots` (`NetworkSnapshots`)
- Data VA Table Ref: `.rdata` @ `0x01125380` -> `0x01125BF8`

### `network_dyn_dirty` (`NetworkDynDirty`)
- Data VA Table Ref: `.rdata` @ `0x01125388` -> `0x01125C10`

### `prediction_manager` (`PredictionManager`)
- Data VA Table Ref: `.rdata` @ `0x011254C0` -> `0x01125E38`

### `np_signaling` (`NpSignaling`)
- Data VA Table Ref: `.rdata` @ `0x011254E0` -> `0x01125E70`

### `ps_net` (`PSNet`)
- Data VA Table Ref: `.rdata` @ `0x011250B0` -> `0x01125734`

### `legends_manager` (`LEGENDS_MANAGER`)
- Data VA Table Ref: `.data` @ `0x017B8EE8` -> `0x01169B10`

### `legends_arena` (`LEGENDS_ARENA`)
- String RVA: `0x012826E0`
- Xref RVA: `0x0018FAF7` (`48 8D 05 E2 2B 0F 01 48 89 05 63 14 6D 01 48 C7`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 C7 05 60 14 6D`
- Function RVA: `0x000E7070`
- Prologue AOB: `40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8`

### `legends_wormhole` (`LEGENDS_WORMHOLE`)
- Data VA Table Ref: `.data` @ `0x017B8580` -> `0x01165D20`

### `coop_boundary_volume` (`COOP_BOUNDARY_VOLUME`)
- Data VA Table Ref: `.data` @ `0x017B86B8` -> `0x01166638`

### `island_izuhara` (`IzuharaIsland`)
- String RVA: `0x01198E38`
- Xref RVA: `0x0082F998` (`48 8D 05 99 94 96 00 C3 48 8D 05 2D B4 95 00 C3`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 48 8D 05 ?? ?? ?? ?? C3 48 8D 05 A9`

### `island_toyotama` (`ToyotamaIsland`)
- String RVA: `0x01198E48`
- Xref RVA: `0x0082F9C8` (`48 8D 05 79 94 96 00 C3 48 8D 05 31 B4 95 00 C3`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 48 8D 05 ?? ?? ?? ?? C3 48 8D 05 49`

### `island_kamiagata` (`KamiagataIsland`)
- String RVA: `0x01198E58`
- Xref RVA: `0x0082F9A8` (`48 8D 05 A9 94 96 00 C3 48 8D 05 41 B4 95 00 C3`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 48 8D 05 ?? ?? ?? ?? C3 81 F9 00 80`

### `island_iki` (`IkiIsland`)
- String RVA: `0x01198E68`
- Xref RVA: `0x0082FA28` (`48 8D 05 39 94 96 00 C3 48 8D 05 09 B4 95 00 C3`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 48 8D 05 ?? ?? ?? ?? C3 F0 F8 82 00`

### `steam_net_sockets_012` (`SteamNetworkingSockets012`)
- String RVA: `0x01103590`
- Xref RVA: `0x00407EE1` (`48 8D 15 A8 B6 CF 00 FF 15 72 5A CF 00 48 89 03`)
- Xref AOB: `48 8D 15 ?? ?? ?? ?? FF 15 72 5A CF 00 48 89 03 48 83 C4 20`
- Function RVA: `0x00407ED0`
- Prologue AOB: `40 53 48 83 EC 20 48 8B D9 FF 15 91 5A CF 00 8B C8 48 8D 15 ?? ?? ?? ??`

### `steam_net_utils_004` (`SteamNetworkingUtils004`)
- String RVA: `0x011035B0`
- Xref RVA: `0x00407F11` (`48 8D 15 98 B6 CF 00 FF 15 42 5A CF 00 48 89 03`)
- Xref AOB: `48 8D 15 ?? ?? ?? ?? FF 15 42 5A CF 00 48 89 03 48 83 C4 20`
- Function RVA: `0x00407F00`
- Prologue AOB: `40 53 48 83 EC 20 48 8B D9 FF 15 61 5A CF 00 8B C8 48 8D 15 ?? ?? ?? ??`

### `steam_user_023` (`SteamUser023`)
- String RVA: `0x01103460`
- Xref RVA: `0x00407FD1` (`48 8D 15 88 B4 CF 00 FF 15 82 59 CF 00 48 89 03`)
- Xref AOB: `48 8D 15 ?? ?? ?? ?? FF 15 82 59 CF 00 48 89 03 48 83 C4 20`
- Function RVA: `0x00407FC0`
- Prologue AOB: `40 53 48 83 EC 20 48 8B D9 FF 15 A1 59 CF 00 8B C8 48 8D 15 ?? ?? ?? ??`

### `steam_friends_017` (`SteamFriends017`)
- String RVA: `0x01103470`
- Xref RVA: `0x00407E81` (`48 8D 15 E8 B5 CF 00 FF 15 D2 5A CF 00 48 89 03`)
- Xref AOB: `48 8D 15 ?? ?? ?? ?? FF 15 D2 5A CF 00 48 89 03 48 83 C4 20`
- Function RVA: `0x00407E70`
- Prologue AOB: `40 53 48 83 EC 20 48 8B D9 FF 15 F1 5A CF 00 8B C8 48 8D 15 ?? ?? ?? ??`

### `savegames_root` (`savegames:`)
- String RVA: `0x01117DC8`
- Xref RVA: `0x00472D03` (`4C 8D 05 BE 50 CA 00 48 8D 15 3F 51 CA 00 48 8B`)
- Xref AOB: `4C 8D 05 ?? ?? ?? ?? 48 8D 15 ?? ?? ?? ?? 48 8B CB 41 FF 52`
- Function RVA: `0x00472A90`
- Prologue AOB: `48 89 5C 24 10 48 89 74 24 18 55 57 41 56 48 8D AC 24 70 FE FF FF 48 81`

### `skip_cutscene` (`SkipCutscene`)
- String RVA: `0x01171C68`
- Xref RVA: `0x0083211C` (`48 8D 05 45 FB 93 00 C3 81 F9 00 20 00 00 7F 4A`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 81 F9 00 20 00 00 7F 4A 74 40 81 F9`
- Data VA Table Ref: `.data` @ `0x017BBA88` -> `0x01171C68`

### `warp_checkpoint` (`WARP_TO_CHECKPOINT`)
- String RVA: `0x01287678`
- Xref RVA: `0x001EE30C` (`48 8D 05 65 93 09 01 48 89 05 D6 4C 69 01 B8 10`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? B8 10 00 00 00 48`
- Function RVA: `0x000E7070`
- Prologue AOB: `40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8`

### `try_fast_travel` (`TRY_FAST_TRAVEL`)
- String RVA: `0x01282F08`
- Xref RVA: `0x00197753` (`48 8D 05 AE B7 0E 01 48 89 05 2F C5 6C 01 B8 10`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? B8 10 00 00 00 48`
- Function RVA: `0x000E7070`
- Prologue AOB: `40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8`

### `enable_revive` (`EnableRevive`)
- String RVA: `0x011982B0`
- Xref RVA: `0x00830C55` (`48 8D 05 54 76 96 00 C3 48 8D 05 5C 76 96 00 C3`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 48 8D 05 ?? ?? ?? ?? C3 48 8D 05 AC`

### `hero_need_revive` (`HeroNeedRevive`)
- String RVA: `0x01162978`
- Xref RVA: `0x0082D395` (`48 8D 05 DC 55 93 00 C3 48 8D 05 40 C0 8F 00 C3`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? C3 48 8D 05 ?? ?? ?? ?? C3 83 F9 40 7F`
- Data VA Table Ref: `.data` @ `0x017B77B8` -> `0x01162978`

### `is_being_revived` (`IS_BEING_REVIVED`)
- String RVA: `0x01281CA8`
- Xref RVA: `0x00183A81` (`48 8D 05 20 E2 0F 01 48 89 05 B9 8E 6D 01 48 C7`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 C7 05 B6 8E 6D`
- Function RVA: `0x000E7070`
- Prologue AOB: `40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8`

### `max_revive_time` (`MAX_REVIVE_TIME`)
- String RVA: `0x01281C58`
- Xref RVA: `0x00183639` (`48 8D 05 18 E6 0F 01 48 89 05 69 91 6D 01 48 C7`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 C7 05 66 91 6D`
- Function RVA: `0x000E7070`
- Prologue AOB: `40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8`

### `closest_remote_hero_dist` (`CLOSEST_REMOTE_HERO_DISTANCE`)
- String RVA: `0x01295840`
- Xref RVA: `0x00325E4B` (`48 8D 05 EE F9 F6 00 48 89 05 07 D2 5C 01 48 C7`)
- Xref AOB: `48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 C7 05 04 D2 5C`
- Function RVA: `0x000E7070`
- Prologue AOB: `40 56 57 B8 A8 E8 ?? ?? ?? ?? 34 C3 00 48 2B E0 BA 40 00 00 00 33 C9 E8`

### `duel_arena` (`CDuelArena`)
- Data VA Table Ref: `.data` @ `0x017BD900` -> `0x011737D0`

### `duel_npc_comp` (`CDuelNpcComponent`)
- Data VA Table Ref: `.data` @ `0x017BD8A0` -> `0x011736A0`

### `complete_duel` (`CompleteDuel`)
- Data VA Table Ref: `.data` @ `0x017B6148` -> `0x0115EDD8`

### `standoff_comp` (`CStandoffComponent`)
- Data VA Table Ref: `.data` @ `0x017BD8F0` -> `0x011737A0`

### `standoff_helper` (`CStandoffHelper`)
- String RVA: `0x01147DA0`
- Xref RVA: `0x00735CA5` (`4C 8D 05 F4 20 A1 00 45 33 C9 84 C9 74 3A C7 44`)
- Xref AOB: `4C 8D 05 ?? ?? ?? ?? 45 33 C9 84 C9 74 3A C7 44 24 48 FF 00`
- Function RVA: `0x00735C70`
- Prologue AOB: `40 57 48 83 EC 30 8B 81 A0 00 00 00 48 8B F9 3B C2 0F 84 AF 01 00 00 83`
