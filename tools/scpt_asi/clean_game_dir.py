# -*- coding: utf-8 -*-
"""清理游戏 system 目录里属于本项目的历史残留（只搬走，不删）。

保留（当前部署）：
  system\\dinput8.dll                    Ultimate ASI Loader
  system\\global.ini
  system\\SC2Subtitle.asi
  system\\SC2Subtitle\\{yaml, ttf, pages\\}
  system\\update\\Localization\\English\\*.int
  system\\dump\\SC2Subtitle.log          （每次启动由插件清空重写）

搬走（旧插件代际 / 已分析过的崩溃证据）：
  system\\SCPTFont.*  system\\SCPTFont\\
  system\\scripts\\SCPTFont.log          （空 scripts/ 目录一并删除）
  system\\dump\\SCPTFont.log / SCPTFont_crash_*
  system\\dump\\SC2Subtitle_crash_*      （文本+转储一起归档）

用法（项目根）：
  python script/scpt_asi/clean_game_dir.py            # 预演，只列清单
  python script/scpt_asi/clean_game_dir.py --apply    # 实际移动
"""
import os
import shutil
import sys
import time

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\system"
BACKUP = os.path.join(ROOT, "backup", "game_cleanup_" + time.strftime("%Y%m%d"))

STALE = [
    "SCPTFont.asi", "SCPTFont.ini", "SCPTFont",
    os.path.join("scripts", "SCPTFont.log"),
    os.path.join("scripts", "SCPTFont.asi"),
    os.path.join("dump", "SCPTFont.log"),
    os.path.join("dump", "SCPTFont_crash_20261124_233717.txt"),
    os.path.join("dump", "SCPTFont_crash_20261124_233717.dmp"),
    os.path.join("dump", "SC2Subtitle_crash_20261125_150204.txt"),
    os.path.join("dump", "SC2Subtitle_crash_20261125_150204.dmp"),
]


def main():
    apply = "--apply" in sys.argv
    moved = 0
    for rel in STALE:
        src = os.path.join(GAME, rel)
        if not os.path.exists(src):
            continue
        dst = os.path.join(BACKUP, rel)
        print(("[move] " if apply else "[dry ] ") + src + " -> " + dst)
        if apply:
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            shutil.move(src, dst)
        moved += 1
    # scripts/ 空了就删（loader 只扫描存在的目录，删掉不影响 system\ 根下的 asi）
    scripts = os.path.join(GAME, "scripts")
    if os.path.isdir(scripts) and not os.listdir(scripts):
        print(("[rmdir] " if apply else "[dry  ] ") + scripts)
        if apply:
            os.rmdir(scripts)
    print("%d 项%s" % (moved, "已归档到 " + BACKUP if apply else "待归档（加 --apply 执行）"))
    return 0


if __name__ == "__main__":
    sys.exit(main())
