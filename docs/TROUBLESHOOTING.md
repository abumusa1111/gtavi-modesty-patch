# Troubleshooting

## ModestDresser says "ready" but never attaches to GTA VI
- Verify **`ps5debug-NG`** is running on port `744`. The daemon uses `ps5debug-NG` to allocate RWX memory inside `eboot.bin`.
- Wait until story mode finishes loading — by design, ModestDresser waits until both the local player pointer and ped pool are non-NULL before injecting.
- Confirm your GTA VI build is **`PPSA38500` version `01.002.001`**. Different game patches require updated offsets in `include/gtavi_offsets.h`.

## Already running notification
- ModestDresser binds `127.0.0.1:7449` as a singleton lock so duplicate instances cannot double-inject. If you want to restart the daemon with a newer build, stop the existing `ModestDresser.elf` process first.

## Screen stays dark after manually hiding a scene
- Press **`R3 + D-pad Left`** at any time to immediately restore both video and audio.
- Blackout also auto-clears when a loading screen begins or ~5 ticks after the tracked scene ends.

## Shorts and skirts are still visible
- By default (`strict = 1`), ModestDresser replaces swimwear, lingerie, underwear, bodices, tank tops, cropped tops, and mini dresses/skirts while leaving ordinary shorts and midi/long skirts alone.
- To also replace all shorts and skirts, set strictness to `3`:
  ```bash
  PS5_HOST=<your-ps5-ip> python3 tools/modest_ctl.py strict 3
  ```

## Checking kernel logs
Connect to your PS5 `klogsrv` port (`3232`) and filter for `[ModestDresser]` to view detection, injection, detach, and hotkey events.
