# GTA VI Modesty Patch (ModestDresser) — PS5

A toggleable **modesty & mature-content patch** for **Grand Theft Auto VI** on jailbroken PS5 (`PPSA38500`, v`01.002.001`).

Built for living-room play, streaming, and anyone who wants to enjoy Vice City without revealing outfits, strip-club animations, or explicit cutscenes — with transparent on-screen prompts so you always know what's filtered and stay in control.

---

## What It Does

### 1. Automatic Modest Clothing (NPCs + Lucia)
- **Ambient NPC replacement** — continuously scans nearby female NPCs (within 90 m) and swaps swimwear, bikinis, lingerie, underwear, bodices, tank/cropped tops, and mini dresses/skirts for everyday crewneck tees, sweatshirts, hoodies, and full-length pants.
- **Lucia modest guard** — automatically dresses Lucia in full-coverage outfits whenever she is in revealing or underlayer attire (configurable between *off*, *guard mode* [default], or *always-on preset*).
- **Optional stricter filter** — optionally replaces all shorts and skirts too (`strict = 3`).
- **Instant revert (`L3 + D-pad Down`)** — snapshots modified outfits so toggling the patch OFF cleanly restores original clothing without ever leaving an NPC unclothed.

### 2. On-Demand Prompts for Explicit Cutscenes & Animations (`L3 + D-pad Up`)
Rather than silently cutting content behind your back, the patch alerts you with an in-game HUD ticker and PS5 notification whenever flagged content appears and only acts when you press **`L3 + D-pad Up`**:
- **Skippable explicit cutscenes** → triggers the game's native skip cleanly.
- **Non-skippable explicit cutscenes** → fades the screen to black and mutes game audio until the scene ends (press `L3 + Up` again anytime to reveal early, or let it auto-restore when the scene finishes).
- **Suggestive NPC animations** (stripping, club/pole/twerk choreography, etc.) → interrupts and clears the flagged NPCs' scripted animations nearby.
- **Manual panic Hide & Mute** — press **`L3 + D-pad Up`** at any time during unflagged gameplay or cutscenes to immediately black out & mute video/audio, and press again to reveal.

### 3. Optional Jason & Lucia Romance Animation Skip (`R3 + D-pad Down`)
- Detects intimate/romance animations and scenes between Jason and Lucia.
- Press **`R3 + D-pad Down`** anytime to cycle between:
  - **Prompt** *(default)* — alerts on-screen and skips only when you press `L3 + D-pad Up`.
  - **Auto-Skip** — skips or fast-forwards under blackout+mute automatically.
  - **OFF** — leaves romance animations untouched.

### 4. Mission-Safe & Background Autoload
- **Mission-safe by design** — skips all mission-owned and script-owned NPCs (`IS_ENTITY_A_MISSION_ENTITY` / `POPTYPE_MISSION`), acquires the game's native script/wardrobe/AnimScene locks, and pauses during loading screens, black fades, character switches, and active cutscene skips.
- **Set-and-forget PS5 daemon** — supports Payload Manager cold-boot autoload, waits until story mode finishes loading, chains cleanly with other hooks, and detaches/re-attaches cleanly across game restarts.
- **Recommended companion** — pairs cleanly with GTA VI's built-in **NoNudity / CERO** XML patch via LeonidaLoader (the XML patch disables bare nudity at the engine level, while ModestDresser handles revealing clothing, cutscenes, and animations dynamically at runtime).

---

## DualSense Controls

| Shortcut | Action |
|---|---|
| **`L3 + D-pad Down`** | Toggle **Modest Mode ON / OFF** (restores snapshotted outfits on OFF) |
| **`L3 + D-pad Up`** | **Content Action**: Skip flagged scene / Hide & Mute / Reveal / Clear nearby mature animations (also works anytime as manual Hide & Mute) |
| **`R3 + D-pad Down`** | Cycle **Romance Skip**: `Prompt (L3 + Up)` → `Auto-Skip` → `OFF` |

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
python3 tools/modest_ctl.py romance-mode 2   # auto-skip romance animations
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
