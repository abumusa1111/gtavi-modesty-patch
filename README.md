# GTA VI Modesty Patch (ModestDresser) — PS5

A toggleable **modesty & mature-content patch** for **Grand Theft Auto VI** on jailbroken PS5 (`PPSA38500`, v`01.002.001`).

Built for living-room play, streaming, and anyone who wants to enjoy Vice City without revealing outfits, strip-club animations, or explicit cutscenes — with transparent on-screen prompts so you always know what's filtered and stay in control.

## Preview

![Before and After — GTA VI Modesty Patch on PS5](docs/media/before_after.jpg)

<details open>
<summary><strong>Animated Before → After Comparison</strong></summary>

<p align="center">
  <img src="docs/media/before_after_wipe.gif" alt="Animated Before and After wipe showing Modest Mode ON" width="860">
</p>

</details>

---

## What It Does

### 1. Automatic Modest Clothing (NPCs + Lucia)
- **Ambient NPC replacement** — continuously scans nearby female NPCs (within 90 m) and swaps swimwear, bikinis, lingerie, underwear, bodices, tank/cropped tops, and mini dresses/skirts for everyday crewneck tees, sweatshirts, hoodies, and full-length pants.
- **Lucia modest guard** — automatically dresses Lucia in full-coverage outfits whenever she is in revealing or underlayer attire (configurable between *off*, *guard mode* [default], or *always-on preset*).
- **Optional stricter filter** — optionally replaces all shorts and skirts too (`strict = 3`).
- **Instant revert (`L3 + D-pad Down`)** — snapshots modified outfits so toggling the patch OFF cleanly restores original clothing without ever leaving an NPC unclothed.

### 2. On-Demand Prompts for Explicit Cutscenes & Animations (`R3 + D-pad Left`)
Rather than silently cutting content behind your back, the patch alerts you with an in-game HUD ticker and PS5 notification whenever flagged content appears and only acts when you press **`R3 + D-pad Left`**:
- **Skippable explicit cutscenes** → triggers the game's native skip cleanly.
- **Non-skippable explicit cutscenes** → fades the screen to black and mutes music, radio, ambient SFX, cutscene foley, and non-verbal vocalizations while **keeping spoken dialogue audible** so you can still follow the story (press `R3 + Left` again anytime to reveal early, or let it auto-restore when the scene finishes; full PCM silence is also available via `audio-mute-mode 2`).
- **Suggestive NPC animations** (stripping, club/pole/twerk choreography, etc.) → interrupts and clears the flagged NPCs' scripted animations and scenarios nearby.
- **Manual panic Hide & Dialogue-Only Mute** — press **`R3 + D-pad Left`** at any time during unflagged gameplay or cutscenes to black out the screen while keeping dialogue audible, and press again to reveal (if nearby ambient animations were just cleared, pressing `R3 + Left` a second time immediately hides the screen).

### 3. Optional Jason & Lucia Romance Animation Skip (`R3 + D-pad Down`)
- Detects intimate/romance animations and scenes between Jason and Lucia.
- Press **`R3 + D-pad Down`** anytime to cycle between:
  - **Prompt** *(default)* — alerts on-screen and skips only when you press `R3 + D-pad Left`.
  - **Auto-Skip** — skips or fast-forwards under blackout+mute automatically.
  - **OFF** — leaves romance animations untouched.

### 4. Mission-Safe & Background Autoload
- **Mission-safe by design** — skips mission-owned NPCs (`POPTYPE_MISSION` and pending-delete entities) while still dressing ambient venue/pool/club NPCs, acquires the game's native script/wardrobe/AnimScene locks, and pauses during loading screens, black fades, character switches, and active cutscene skips.
- **Set-and-forget PS5 daemon** — supports Payload Manager cold-boot autoload, waits until story mode finishes loading, chains cleanly with other hooks, and detaches/re-attaches cleanly across game restarts.
- **Recommended companion** — pairs cleanly with GTA VI's built-in **NoNudity / CERO** XML patch via LeonidaLoader (the XML patch disables bare nudity at the engine level, while ModestDresser handles revealing clothing, cutscenes, and animations dynamically at runtime).

---

## DualSense Controls

| Shortcut | Action |
|---|---|
| **`L3 + D-pad Down`** | Toggle **Modest Mode ON / OFF** (restores snapshotted outfits on OFF) |
| **`R3 + D-pad Left`** | **Content Action**: Skip flagged scene / Hide screen (dialogue-only audio) / Reveal / Clear nearby mature animations |
| **`R3 + D-pad Down`** | Cycle **Romance Skip**: `Prompt (R3 + Left)` → `Auto-Skip` → `OFF` |

---

## Requirements

- Jailbroken PS5 with a payload loader / Payload Manager (tested on FW 13.00).
- **`ps5debug-NG`** running on port `744` (used for RWX hook allocation and timeout-bounded polling).
- **Grand Theft Auto VI** (`PPSA38500`), game version **`01.002.001`**.

## Installation

1. Download `ModestDresser-v1.0.0-ps5.zip` from **Releases** (or build from source below — CI builds the `.elf` transparently on GitHub Actions).
2. Copy `ModestDresser.elf` and `meta.json` into your PS5 Payload Manager directory, e.g.:
   ```text
   /data/pldmgr/payloads/local/modestdresser/ModestDresser.elf
   /data/pldmgr/payloads/local/modestdresser/meta.json
   ```
3. Launch `ModestDresser.elf` (or enable autoload in Payload Manager).
4. Make sure `ps5debug-NG` is active, then start GTA VI. Once story mode finishes loading, a PS5 toast notification confirms the patch is active.

## Optional LAN Configuration CLI

While `ps5debug-NG` is running, you can view live stats or tweak strictness and Lucia behavior from a computer on your local network:

```bash
export PS5_HOST=<your-ps5-ip>
python3 tools/modest_ctl.py status
python3 tools/modest_ctl.py strict 3         # also replace all shorts & skirts
python3 tools/modest_ctl.py lucia-mode 2     # keep Lucia in full-coverage preset
python3 tools/modest_ctl.py romance-mode 2    # auto-skip romance animations
python3 tools/modest_ctl.py audio-mute-mode 1 # 0=dialogue-only (default), 1=scripted dialogue only, 2=full mute
```

## Building & Testing from Source

Host tests and the freestanding x86-64 hook build require only `clang`, `ld.lld`, and `python3`. Building the final PS5 `.elf` additionally requires [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk).

```bash
# Run C unit tests (AddressSanitizer + UBSan), freestanding hook build, and Python audit tests
make test

# Build the PS5 payload ELF
make elf PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk

# Package a release zip (ELF + meta.json + SHA256SUMS.txt)
make release PS5_PAYLOAD_SDK=/path/to/ps5-payload-sdk

# Run release hygiene & sanitization audit
make audit
```

## More Documentation

- [Architecture & Safety Design](docs/ARCHITECTURE.md)
- [Troubleshooting](docs/TROUBLESHOOTING.md)
- [Changelog](CHANGELOG.md)

## License

MIT — see [LICENSE](LICENSE).
