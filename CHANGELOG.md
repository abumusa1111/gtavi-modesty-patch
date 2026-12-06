# Changelog

All notable changes to ModestDresser are documented in this file.

## [1.0.2] - 2026-12-06

### Improved
- **Nearest-first NPC dressing priority**: `MODEST_MODE_AUTO` now selects the closest uncached female NPCs across the ped pool before sweeping distant background pedestrians (`50–90 m`), dramatically cutting time-to-dress for nearby crowds in gyms, pools, beaches, and clubs.

## [1.0.1] - 2026-12-06

### Fixed
- Prevent stuck black screen when fast-forwarding non-skippable looping or interactive romance `CAnimScene`s (e.g., `gameplay@loco@interaction@relationship@...`): reduced fast-forward rate from `25x` to `6x` so script exit windows are not overshot, added playback timeline wrap-around detection (`cur_time` at `CAnimScene + 0x460`) to restore `1.0x` immediately on loop, and added a hard ~6 s timeout that unconditionally restores video, audio, and `1.0x` playback rate.

## [1.0.0] - 2026-12-06

### Added
- Standalone PS5 background daemon (`ModestDresser.elf`) with automatic GTA VI (`PPSA38500` `01.002.001`) detection, story-load waiting, singleton lock, hook chaining, and PS5 OS notification relay.
- Base-independent x86-64 PIC in-process hook with shared ABI contract (`include/modest_abi.h`) and isolated build offsets (`include/gtavi_offsets.h`).
- Automatic ambient female NPC modest dressing with head/eyes/hair preservation, zero-unclothed coverage guard, and snapshot-based revert (`L3 + D-pad Down`) that verifies original wardrobe definitions are still streamed in before restoring.
- Optional Lucia modest outfit guard (`lucia_mode` 0/1/2) with two full-coverage presets.
- On-demand mature content monitor (`R3 + D-pad Left`, avoiding GTA VI's `D-pad Up` phone binding) using sorted JOAAT-32 hash tables for cutscenes, scenarios, and nearby scripted NPC animations, with ref-counted blackout fade and selective dialogue-only audio isolation via `audCategoryManager` (mutes music, radio, world SFX, cutscene foley, pain, breathing, and vocalizations while keeping spoken dialogue audible; configurable to scripted-only or full PCM silence via `audio-mute-mode`).
- Configurable Jason & Lucia romance animation skip (`R3 + D-pad Down`: Prompt / Auto-Skip / OFF).
- Production C11 policy unit test suite (ASan + UBSan), Python ELF/blob/CLI test suite, automated sanitization audit, Makefile, and GitHub Actions CI & Release workflows.

### Stability & Hardening
- Skips mission-owned NPCs (`POPTYPE_MISSION` and pending-delete flags) to prevent interfering with mission script state while keeping ambient pool/venue/club NPCs covered.
- Ambient animation clearing interrupts flagged ped tasks directly without modifying looping `CAnimScene` playback rates (fast-forward rate changes remain restricted strictly to non-skippable cutscenes under blackout, with guaranteed `1.0x` restore on exit).
- Cold-boot load gate verifies `IS_LOADING == 0` and an active Jason/Lucia player ped (plus a settle window) before allocating hook memory.
- Acquires `GAME_SCRIPT_LOCK_OBJ` and `GAME_WARDROBE_LOCK` around `GAME_REQUEST_VALID` and `GAME_APPEARANCE_START`, verifies non-NULL stream start, and uses the locked `NATIVE_RELEASE_APPEARANCE` native.
- Uses safety-checked locked `GAME_HANDLE_FROM_ENTITY` calls (`edx = 1` for dressing, `edx = 0` lookup-only for animation scanning) and pauses dressing during loading, screen fades, character switches, and active cutscene skips.
- Uses dynamic `sysctl` process-health verification (`KERN_PROC_PID` with `KERN_PROC_PROC` fallback) and timeout-bounded `ps5debug-NG` polling so the daemon cleanly detaches if the game exits or crashes.
