# `src/coop/` — Seamless Story Gameplay & Hybrid Combat Authority

Vertical slice implementing Story Mode co-op rules on top of `IGameEngineAdapter`:

- **`engine_adapter.h`**: Clean hardware/engine abstraction allowing full deterministic simulation tests without launching the game executable.
- **`got_engine_hooks.*`**: Live `GhostOfTsushima.exe` (`v1053.9.1110.1020`) adapter using `InlineHookManager` (MinHook) and `legends_probe` anchors with strict fail-safe AOB gating and an `F9` live calibration diagnostic probe.
- **`combat_authority.*`**: Hybrid Favor-the-Player Authority — Host owns AI, aggro, spawns, true HP/death, and `enemy_hp_scale`; Guest executes 0ms local parries/dodges/hits and submits deduplicated `CombatEventRpc` messages.
- **`encounter_director.*`**: Legends-style Downed/Revive + Team-Wipe reload, 2v1 Boss Duels, Initiator Standoffs with spectator->clash unlock, synced Cutscene fast-forward (`F6/F7`), Fast-Travel auto-pull, and `F5` Warp-to-Host.
- **`coop_coordinator.*`**: Ties together Adaptive Sync v2, Save Snapshot Sync, Guest Loadout Sidecar, Story Progress Replicator, Combat Authority, Encounter Director, and Shared-Memory Overlay telemetry using lock-free `SpscRingBuffer` queues.
