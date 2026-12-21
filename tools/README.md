# tools/

Pipeline scripts used to build the *Splinter Cell: Pandora Tomorrow* Simplified
Chinese localization data, the runtime plugin outputs, and the smoke tests.

They are snapshots of the working project's `script/` tree, collected here so the
work chain can be read and reused. **No game data is shipped**: the scripts operate on
a local workspace that you prepare from your own game files.

## Workspace expectation

Most scripts resolve the workspace root like this:

```python
ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
```

* In the original workspace, scripts live at `<workspace>/script/<group>/x.py`, so
  `ROOT` resolves to `<workspace>` automatically.
* When run from this repository (`<repo>/tools/<group>/x.py`), set `SC2_ROOT` to the
  workspace root that contains `localization/`, `package/`, `backup/`, `out/` and
  `temp/`:

```bash
set SC2_ROOT=D:\MySCPTWorkspace
python -I tools\scpt_asi\smoke_check.py --skip-log
```

Game installation paths (`GAME`, `GAME_SOUNDS`) are constants at the top of the
scripts that touch the game directory (`tools/scpt_asi/deploy.py`, `pack_chs.py`,
`tools/sc2_build/export_speech.py`, `export_voices.py`, ...). Adjust them to your
install path; `tools/scpt_asi/smoke_check.py` accepts `--game`.

## Groups

| Group | Purpose |
| --- | --- |
| `sc2_build/` | Text rebuild, subtitle tables, speech catalog, audio extraction, Whisper GEN backfill, WSF diff checks, UE2/audio exploration helpers |
| `scpt_font/` | Font analysis and page generation: TTF → atlas (`atlas_<px>.bgra` + `metrics_<px>.txt`), UFont page injection (`<Font>.dxt3` + `.tsv`), official page extraction for comparison |
| `scpt_asi/` | Deploy to the game (`deploy.py`), package CHS / optional WSF+Goldberg bundles (`pack_chs.py`, `pack_optional.py`), legacy cleanup, smoke checks (`smoke_check.py`, `smoke/smoke_core.cpp`, `smoke/smoke_crash.cpp`) |
| `ue2dump/` | C# package dumper built on UELib (analysis aid) |
| `ghidra/` | Ghidra headless scripts used for reverse-engineering the SND / AI / text functions |
| `build_asi.bat` | Build `SC2Subtitle.asi` from `../src` (MinGW 32-bit + MinHook) |

## Notes

- Python scripts are run with `python -I` in the workspace. Extra Python packages:
  `opencc` (text conversion), `Pillow` (font page generation).
- `sc2_build/` contains both current pipeline steps and historical analysis helpers
  (`build.py`, `prepare_tree.py`, `convert_text.py`, `export_leaf_sizes.py`,
  `export_mid_map.py`, `scene_bank_mid.py`, ...). See `docs/work-chain.md` for the
  current path; the rest are kept for reference.
- Checked-in scripts never include official or translated game text.
