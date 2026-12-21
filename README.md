# SC2Subtitle

**A localization study using *Tom Clancy's Splinter Cell: Pandora Tomorrow* (SC2, UE2) with
Simplified Chinese as the example — the analysis, the work chain, the tools, and the
runtime subtitle/font plugin `SC2Subtitle.asi`.**

[中文说明](README.zh-CN.md) · English · **V0.1.0**

---

## What this repository is

An analysis-by-example of localizing a UE2-era game into Simplified Chinese, using
*Splinter Cell: Pandora Tomorrow* (Steam release, English executable) as the case study.
It collects:

- **the analysis** ([docs/localization-analysis.md](docs/localization-analysis.md)):
  how the game stores text, how the official Traditional Chinese build differs from
  the English one, how subtitles, sound-event IDs and fonts work, and what has to be
  replaced at runtime;
- **the work chain** ([docs/work-chain.md](docs/work-chain.md)): official
  Traditional Chinese → Simplified Chinese text rebuild, subtitle table / speech
  catalog extraction, audio re-extraction and Whisper transcription, font page
  generation, deploy / package / smoke-test;
- **the tools and runtime plugin**: the ASI plugin source (`src/`), the pipeline
  scripts (`tools/`), the config reference (`config/SC2Subtitle.yaml`), and a note on
  the widescreen-patch compatibility edit (`patches/wsf/`);
- **credits** ([docs/credits.md](docs/credits.md)): what was learned from other
  open-source projects.

Game data is **not** included: official/derived `.int` text, `.u` packages, audio,
fonts, font pages/atlases and built `.asi` binaries stay on the local workspace
(scripts generate them from your own game files).

## Why it is possible — and why it may be useful to others

Key facts found during the analysis:

1. **Text overlay instead of `.u` repacking.** The engine only recognizes five
   language directories (`English/French/German/Italian/Spanish`), but the ASI
   loader's FileLoader redirects `system/update/Localization/English/*.int` over the
   original files (`global.ini`: `[FileLoader] OverloadFromFolder=update`). The
   translation layers are plain UTF-16LE `.int` files.
2. **The official Traditional Chinese (CHT) build is the translation source.** The
   digital Simplified release has cuts/edits, so the project converts CHT with
   OpenCC `t2s` + a manual glossary. Scale: 2,681 official EN keys + 2 WSF
   compatibility keys; 2,636 translated, 45 fall back to English; 22 `.int` files.
3. **Talk vs Speech.** EN and CHT `EchelonPattern.u` scripts differ: the CHT build
   converted many `AEPattern::Talk(Sound)` calls into
   `Speech(Localize(section, key, package), Sound)`. 673 of 674 EN Talk
   `(class, sound)` groups have a CHT Speech counterpart (`Subtitle_speech.txt`,
   689 candidate keys); the remaining NPC dialogue text lives in level `.int` files
   and is fetched at runtime via `Core.dll Localize()`.
4. **Subtitles.** The official CHT `HUD.int [SubTitle]` table has 4,937 entries
   (1,032 empty, 3,905 loaded); the event id is `scene << 16 | SndResourceM mid`.
   The SND tracking node at `SNDDSound3DDLL+0x15DD0` carries the same id plus sample
   count/rate. The plugin draws SCSC-style two boxes — main = SPEECH + non-bark TALK;
   bark box = bark only (`EPawn::_Talk` outside the Speech/Talk chain) — plus cutscene
   SRT from Bink.
5. **Fonts.** Four engine `UFont` objects have no CJK glyphs. The plugin expands each
   `UTexture` to a 2048×512 DXT3 page (official page kept at top-left, CJK from
   x=512), rebuilds `Characters` + the remap hash table, and allocates those buffers
   with the game's own `GMalloc` so the engine can free them safely.
6. **Audio & transcript.** CHT Speech audio is re-extracted per level/section/key
   (`<Package>.<Key>.wav`, collision-disambiguated) and transcribed with Whisper
   (Faster-Whisper-XXL, `distil-large-v3.5`) into a `GEN` text base.

## Work chain

```
official EN .int ─┐
official CHT .int ┴─ prepare_text / cht2chs ─> CHS .int + CSV ── deploy text ──┐
official CHT HUD [SubTitle] ────────────────> Subtitle_talk.txt ──────────────┤
EN Talk + CHT Speech (EchelonPattern.u) ────> Subtitle_speech.txt ────────────┤
CHT Speech audio ─> Whisper ────────────────> GEN .int (audio_text) ──────────┤
TTF ─> gen_atlas / gen_inject_pages ────────> atlas_*.bgra, *.dxt3 + *.tsv ───┤
                                                                               ▼
                                            game system\  +  SC2Subtitle.asi
```

Full commands and data formats: [docs/work-chain.md](docs/work-chain.md).

## Repository layout

| Path | Contents |
| --- | --- |
| `README.md`, `README.zh-CN.md` | Project overview (English / 中文) |
| `CHANGELOG.md` | Version notes (current: **V0.1.0**) |
| `docs/localization-analysis.md` | Game text system, Talk vs Speech, subtitles, fonts, audio, WSF, crash notes |
| `docs/work-chain.md` | End-to-end localization pipeline, commands, tests, log reference |
| `docs/plugin-internals.md` | ASI architecture, key implementation points, configuration, history |
| `docs/credits.md` | Open-source projects that helped |
| `src/` | ASI plugin source: composition root, core services (`core/`), game modules (`asi_*.inc`) |
| `tools/` | Pipeline scripts (text / subtitle / speech / font / deploy / smoke), `build_asi.bat` |
| `config/SC2Subtitle.yaml` | Runtime configuration reference |
| `patches/wsf/README.md` | Widescreen Fix compatibility edit (two CJK-aware HUD matchers) |

Not in the repository: official or translated game text, `.u` packages, audio, fonts,
font pages/atlases, generated subtitle tables, built `.asi` binaries.

## Build

Requirements: 32-bit MinGW-w64 (GCC, C++17) and
[MinHook](https://github.com/TsudaKageyu/minhook) sources.

```bat
set MINHOOK_DIR=<path to MinHook>
set MINGW_BIN=<MinGW bin directory>    rem optional, default: PATH
tools\build_asi.bat
```

`tools/build_asi.bat` compiles `src/core/log.cpp`, `src/core/crash.cpp` and
`src/asi.cpp` (which includes the game modules), then links MinHook objects with
static libgcc/libstdc++. Output: `SC2Subtitle.asi` — a Win32 DLL exporting
`InitializeASI`, importing only `KERNEL32.dll`, `USER32.dll`, `GDI32.dll`.
See [docs/plugin-internals.md](docs/plugin-internals.md) §5 for details.

## Tests

No game launch is needed for the smoke and regression checks:

```bash
set SC2_ROOT=<workspace root>                    rem folder containing out/, localization/, package/
python -I tools/scpt_asi/smoke_check.py          # artifacts / data invariants / latest log
python -I tools/scpt_asi/smoke_check.py --skip-log
```

`smoke_check.py` is a read-only regression check that expects the generated workspace
data (`out/CHS`, `out/CHS` vs `tool/SCPTFontASI` artifacts, the game's update overlay
texts, and optionally the latest `SC2Subtitle.log`).

C++ smoke harnesses (`tools/scpt_asi/smoke/smoke_core.cpp`, `smoke_crash.cpp`) cover the
module registry, log rotation/re-init, and the crash handler (UEF takeover, late
override chain, manual/minidump paths). Build commands are in
[docs/work-chain.md](docs/work-chain.md) §6.

## Credits

See [docs/credits.md](docs/credits.md). The main open-source help:

- [WidescreenFixesPack](https://github.com/ThirteenAG/WidescreenFixesPack) —
  widescreen hooks, `SetRes`/video handling and the SC1 precedent for skipping
  redundant SetRes calls. Baseline: release `scpt` asset 2026-09-25
  (SHA-256 `fe75d8ed…5efdff8`, commit `2c176e1`).
- [Ultimate-ASI-Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) — ASI
  loading and the FileLoader `update` overlay.
- [MinHook](https://github.com/TsudaKageyu/minhook) — all runtime hooks.
- [Xidi](https://github.com/samuelgr/Xidi), [DSOAL](https://github.com/kcat/dsoal),
  [Goldberg r2 extended](https://github.com/Detanup01/Goldberg_r2_extended) — input,
  audio and the optional Uplay-overlay replacement.
- [OpenCC](https://github.com/BYVoid/OpenCC) — Traditional → Simplified conversion.
- [Subtitle Edit](https://github.com/SubtitleEdit/subtitleedit) +
  [Faster-Whisper-XXL](https://github.com/Purfview/whisper-standalone-win) — audio
  transcription for GEN.
- [Ghidra](https://github.com/NationalSecurityAgency/ghidra),
  [UELib](https://github.com/EliotVU/Unreal-Library),
  [UE Explorer](https://github.com/UE-Explorer/UE-Explorer),
  [Ubitunedec](https://github.com/ldeon/Ubitunedec) — reverse-engineering / package
  inspection.
- WenQuanYi Bitmap Song (WenQuanYi Project) — default subtitle font, not redistributed.
- [SC1Subtitle](https://github.com/HideonOcean/SC1Subtitle) — sibling project: two-box
  subtitle model, arbiter state machine and diagnostics conventions.

## Versioning

`MAJOR.MINOR.PATCH`; currently **V0.1.0** (2026-12-22). The repository history was reset
on 2026-12-22: the old internal v1.x history and tags were removed; **V0.1.0** is the
current modular ASI source snapshot (internal build v1.2.8). Each version has a
matching section in [CHANGELOG.md](CHANGELOG.md); tags are annotated and their message
is the patch notes. No GitHub Releases are published.

> Unofficial, non-commercial fan work, not affiliated with Ubisoft or the publisher.
> Reverse-engineering notes are included for study and interoperability only.
> The repository contains no game assets; you need your own legal copy of the game.
