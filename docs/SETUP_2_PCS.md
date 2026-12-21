# Guia de Configuração para 2 PCs (`dist/`)

## Requisitos
- Os **2 PCs** precisam ter o jogo original *Ghost of Tsushima DIRECTOR'S CUT* na Steam (AppID `2215430`).
- **Não** precisa copiar nada para a pasta do jogo na Steam!
- **Não** precisa de conta PSN!

## 1. Preparar a pasta nos 2 PCs
1. Compacte a pasta `dist/` em um `.zip` e envie para o PC 2.
2. Extraia em qualquer pasta comum (ex.: `C:\got-coop\`) nos dois PCs.
3. Abra `got_coop_launcher.exe` (verifique se o caminho do `GhostOfTsushima.exe` está correto; se estiver em outro disco, use **Procurar...**).

## 2. Opção A — Jogar por IP Direto (LAN / ZeroTier / Radmin VPN)
Recomendado para os primeiros testes de conectividade:
- **PC 1 (Host):**
  - Função: **Host (Criar Sessão)**
  - Rede: **Híbrido (Steam + IP)** ou **IP Direto (UDP)**
  - Porta Host: `27060` (libere UDP `27060` no Firewall do Windows se necessário)
  - Clique em **Salvar Config** e depois **Iniciar Ghost of Tsushima Co-op**.
- **PC 2 (Convidado):**
  - Função: **Convidado (Entrar)**
  - Rede: **IP Direto (UDP)**
  - IP do Host: IP local/VPN do PC 1 (ex.: `192.168.1.50` ou IP do Radmin/ZeroTier)
  - Porta: `27060`
  - Clique em **Salvar Config** e depois **Iniciar Ghost of Tsushima Co-op**.

## 3. Opção B — Jogar por Steam P2P (AppID `2215430`)
Ambos devem estar com a Steam aberta:
- **PC 1 (Host):**
  - Função: **Host (Criar Sessão)**
  - Rede: **Híbrido (Steam + IP)** ou **Steam P2P (AppID 2215430)**
  - Ao iniciar o jogo, o console IPC mostrará o `Local SteamID64=...` do Host (também aparece na barra de status). Envie esse número para o PC 2.
- **PC 2 (Convidado):**
  - Função: **Convidado (Entrar)**
  - Rede: **Steam P2P (AppID 2215430)**
  - SteamID64: cole o SteamID64 do Host
  - Clique em **Salvar Config** e **Iniciar Ghost of Tsushima Co-op**.

## 4. Diagnóstico (Marco 1)
Com o jogo aberto pelo Launcher:
- Clique em **Ping Peer** para testar a latência entre os 2 PCs.
- Clique em **Escanear EXE (RE)** para listar os endereços em memória (`NetworkManager`, `LEGENDS_ARENA`, `IzuharaIsland`, etc.).
- Todos os logs ficam salvos em `got_coop_mod.log` ao lado do Launcher.

## 5. Proteção do Save Original
Com a opção **Isolar Saves (got-coop-saves)** marcada (padrão), seus saves do co-op ficam separados em:
`Documentos\Ghost of Tsushima DIRECTOR'S CUT\got-coop-saves\`
Seu save original da campanha nunca é tocado.

## 6. Testar 2 Instâncias no Mesmo PC (Localhost)
O `GhostOfTsushima.exe` não possui trava de instância única (sem `CreateMutexW`), então você pode rodar Host e Convidado juntos no mesmo PC:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\run_dual_local.ps1
```

Isso abre duas janelas independentes do Launcher (`HOST` e `GUEST`), cada uma com:
- Pipe IPC exclusivo por PID
- Config separada (`dist\host_local.ini` e `dist\guest_local.ini`)
- Log separado (`dist\host_local_mod.log` e `dist\guest_local_mod.log`)
- Pasta de save isolada (`got-coop-saves-host` e `got-coop-saves-guest`)
- Conexão por **IP Direto (`127.0.0.1:27060`)** (no mesmo PC, não use Steam P2P pois os dois clientes têm o mesmo `SteamID64`).

**Dica:** para 2 instâncias no mesmo PC, configure o jogo em **Modo Janela 720p**, gráfico **Baixo** e **FPS limitado a 30**.
