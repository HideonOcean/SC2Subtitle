# -*- coding: utf-8 -*-
"""枚举 data/Sounds/*.uax 里的全部音效名（离线，不玩游戏）。

产出：
  tool/SCPTFontASI/data/sound_names.txt      包名<TAB>音效名        （全量清单，参考用）
  tool/SCPTFontASI/data/subtitle_by_name.txt 音效名<TAB>中文        （方案A 的手工表骨架，中文留空）

用法：
    python script/sc2_build/export_sound_names.py
    python script/sc2_build/export_sound_names.py --game "E:/.../Splinter Cell Pandora Tomorrow"
"""
import argparse
import glob
import os
import re
import subprocess

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_GAME = r"E:/SteamLibrary/steamapps/common/Splinter Cell Pandora Tomorrow"
TOOL = os.path.join(ROOT, "tool", "ue2dump.exe")
OUT_DIR = os.path.join(ROOT, "tool", "SCPTFontASI", "data")


def list_sounds(uax):
    """用 ue2dump --exports 列出包内 Sound 导出（index/name/class）。"""
    try:
        out = subprocess.run([TOOL, "--exports", uax], capture_output=True, text=True,
                             errors="ignore", timeout=120).stdout
    except Exception as e:
        print("skip", uax, e)
        return []
    res = []
    for line in out.splitlines():
        parts = line.split("\t")
        if len(parts) == 3 and parts[2].strip() == "Sound":
            res.append(parts[1].strip())
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--game", default=DEFAULT_GAME)
    ap.add_argument("--force", action="store_true", help="重写 subtitle_by_name.txt")
    ap.add_argument("--fill-key", action="store_true",
                    help="值先填成键名（游戏内显示音效名，便于对照）")
    a = ap.parse_args()

    sound_dir = os.path.join(a.game, "data", "Sounds")
    if not os.path.isdir(sound_dir):
        raise SystemExit("找不到 %s" % sound_dir)

    os.makedirs(OUT_DIR, exist_ok=True)
    all_names = []
    per_pkg = {}
    for uax in sorted(glob.glob(os.path.join(sound_dir, "*.uax"))):
        names = list_sounds(uax)
        if not names:
            continue
        pkg = os.path.basename(uax)
        per_pkg[pkg] = names
        all_names.extend((pkg, n) for n in names)

    with open(os.path.join(OUT_DIR, "sound_names.txt"), "w", encoding="utf-8", newline="\n") as fh:
        for pkg, n in all_names:
            fh.write("%s\t%s\n" % (pkg, n))

    # 方案A 骨架：优先 Switch 呼喝，其次关卡对白（Play_ss_rrr_vv）
    uniq = sorted(set(n for _, n in all_names))
    switch = [n for n in uniq if n.startswith("Play_Switch")]
    dialog = [n for n in uniq if re.match(r"Play_\d{1,3}_\d{1,3}_\d{1,2}$", n)]
    # 自建表：键=值；--fill-key 时值先填成键名（游戏内直接显示音效名，便于对照）
    path = os.path.join(OUT_DIR, "subtitle_by_name.txt")
    if a.force or not os.path.exists(path):
        with open(path, "w", encoding="utf-8", newline="\n") as fh:
            fh.write("# 音效名=中文（等号分隔；值留空 = 不显示字幕）。改完重启游戏生效。\n")
            for n in switch:
                fh.write("%s=%s\n" % (n, n if a.fill_key else ""))
            for n in dialog:
                fh.write("%s=%s\n" % (n, n if a.fill_key else ""))
        print("written ->", path)
    else:
        print("keep existing", path)

    print("packages=%d sounds=%d unique=%d switch=%d dialog=%d"
          % (len(per_pkg), len(all_names), len(uniq), len(switch), len(dialog)))


if __name__ == "__main__":
    main()
