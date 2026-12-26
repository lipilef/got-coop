# `src/story/` — Story Progression Matching & Guest Loadout Sidecar

Vertical slice managing Host-to-Guest story progression parity in *Ghost of Tsushima DIRECTOR'S CUT*:

- **`save_snapshot_sync.*`**: Packs an isolated `got-coop-saves/` directory, compresses with vendored `LZ4`, computes `CRC32`, slices into 16 KB `SaveSnapshotChunk` packets over `ChannelLane::ReliableBulk`, backs up the Guest's prior isolated save to `_backup_pre_join/`, writes to `_staging_sync/`, and swaps atomically.
- **`guest_loadout_sidecar.*`**: Persists the Guest's personal armor, dyes, mask, helmet, sword/bow kits, charms, stances, tools, and resources to `guest_loadout_sidecar.json`. Merges with the Host's Act Floor (`ApplyActFloor`) so Guests keep their cosmetics/charms without getting soft-locked behind the Host's Act.
- **`story_progress_replicator.*`**: Tracks `StoryWorldState` (Act, island, active tale/stage, time-of-day, weather, liberated camps, discovered POIs, completed tales) and produces idempotent incremental `StoryProgressDelta` packets.
