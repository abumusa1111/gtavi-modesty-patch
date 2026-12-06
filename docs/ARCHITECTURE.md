# Architecture & Safety Design

ModestDresser is split into two runtime components plus a shared, pure C11 policy library.

## Components

```text
include/
  gtavi_offsets.h    Version-specific addresses, native handlers, and hashes (PPSA38500 01.002.001)
  modest_abi.h       Shared ModestCtrl ABI struct (_Static_assert verified), enums, error codes
  mature_hashes.h    Sorted, deduplicated JOAAT-32 hash tables for binary search
  modest_policy.h    Pure freestanding policy interfaces

src/hook/
  modest_policy.c    Classification, outfit decision engine, snapshot diff/merge, cache, pad edges
  modest_hook.c      Freestanding x86-64 PIC hook injected into GTA VI's PLAYER_ID native

src/daemon/
  modest_daemon.c    PS5 userland daemon (ModestDresser.elf) managing injection and OS toasts

tools/
  gen_hook_blob.py   Converts relocatable hook .o into a base-independent PC32 C byte array
  ps5dbg.py          Minimal ps5debug-NG TCP client
  modest_ctl.py      Optional LAN CLI for telemetry and runtime configuration
```

## Injection & Hook Chaining

1. The daemon polls for `eboot.bin` (`PPSA38500`) and verifies the `PLAYER_ID` prologue signature (`0x0707c550`) before waiting for both `GAME_LOCAL_PED_POINTER` and `GAME_PED_POOL` to initialize (story loaded).
2. It allocates an RWX region inside GTA VI via `ps5debug-NG`, writes the pre-relocated PIC hook blob (`kHookBlob`) with a 24-byte trampoline at offset `0x00`, and patches the 5-byte `call 0x00401050` instruction inside `PLAYER_ID` (`0x0707c56a`).
3. If another payload has already patched `0x0707c56a`:
   - If the target has `MODEST_MAGIC` (`0x4D4F4456`) at `+HOOK_CTRL_OFF`, the daemon re-attaches without re-allocating.
   - Otherwise, the trampoline chains directly to the existing hook target after `modest_tick()` returns.
4. `modest_tick()` uses an atomic re-entrancy guard (`__atomic_exchange_n`) and an `rdtsc` throttle (~30 Hz) to keep CPU overhead negligible.

## Concurrency & Stability Invariants

- **Mission-Entity Isolation**: Ambient NPC dressing checks `(ped+0xb4 & 0x3e) == 0x0a` (`POPTYPE_MISSION`) and `ped+0xb0 & 1` (pending delete). Story/mission actors are never modified, while ambient venue/pool/club NPCs (`POPTYPE_RANDOM_AMBIENT`) remain covered even when participating in ambient scenarios.
- **Engine Lock Hierarchy**:
  - `CAnimSceneManager` is scanned in two phases: hold `GAME_ANIMSCENE_MGR_LOCK` (read) only to copy scene handles, release it, then look up each handle and acquire its striped `GAME_ANIMSCENE_LOCKS[idx]` (read).
  - Appearance validation and stream start acquire `GAME_SCRIPT_LOCK_OBJ` followed by `GAME_WARDROBE_LOCK` (matching the game's native lock order) and verify `GAME_APPEARANCE_START` returns non-NULL.
  - Appearance release uses the game's locked `NATIVE_RELEASE_APPEARANCE` (`0x06fad040`) native prior to `NATIVE_FREE_APPEARANCE`.
  - Entity handle lookups acquire `GAME_SCRIPT_LOCK_OBJ` and pass `mode = 1` (engine safety checks) or `mode = 0` (lookup-only without allocation).
- **Selective Dialogue-Only Audio Isolation**: During screen hide (`R3 + D-pad Left`), the hook walks GTA VI's `audCategoryManager` tree (`GAME_AUDIO_CAT_MGR_TABLE`) and attenuates non-dialogue subtrees (`MUSIC_SLIDER`, `CUTSCENES`, all non-`SPEECH` children of `GAME_WORLD`, plus `SPEECH_PAIN`, `SPEECH_BREATHING`, and `SPEECH_VOCALIZATIONS`) to `-100 dB` via `audCategory + 0x70` while leaving `SPEECH_SCRIPTED` (and by default `SPEECH_AMBIENT`) untouched. Original per-category dB values are saved prior to muting and restored unconditionally on reveal, scene end, loading transitions, or toggling Modest Mode OFF (with automatic fallback to `AUDIO_MIXER_MUTE_FRAMES` if category table lookup fails or `audio_mute_mode == 2`).
- **Transition Guard**: Appearance jobs are aborted and deferred with a settle cooldown during loading screens, faded black screens, character switches, and active cutscene skips (`CAnimScene` state `8`).
- **Crash-Resilient Daemon**: The daemon checks process liveness via `sysctl` (`KERN_PROC_PID` with `KERN_PROC_PROC` fallback) and polls the live control block over timeout-bounded loopback `ps5debug-NG` reads instead of issuing raw `mdbg_copyout` calls against potentially exiting processes.

## Porting to Future GTA VI Updates

All title-update-specific addresses live in `include/gtavi_offsets.h`. Updating to a new patch only requires refreshing those offsets and the `PLAYER_ID` prologue signature in `src/daemon/modest_daemon.c`, then running `make test` and `make elf`.
