#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""把 EN 运行时的 `SndResourceM` id 映射到「包内文件序号」。

实测结论（B_LAXSecurity3/B_LAXEmployee3/B_LAXMercSyrian 五例全中）：
    运行时节点 id 的低 16 位 == .csb 里的 {SndResourceM:<id>} 编号
    而官繁 [SubTitle] 的行号 == 该包里“有 SetFileName 的块”的顺序号
所以   mid ──▶ leafpos ──▶ (scene<<16|leafpos) 就是官繁那条字幕键。

输出 data/mid_map.txt：bank<TAB>mid<TAB>leafpos
"""
import os
import re

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\data\Sounds\ENGLISH"
OUT = os.path.join(ROOT, "data", "mid_map.txt")
M_RE = re.compile(r"\{SndResourceM:(\d+)\b(.*?)(?=\{SndResourceM:|\Z)", re.S)


def get(b, k):
    m = re.search(k + r"\(([^)]*)\)", b)
    return m.group(1) if m else ""


def main():
    n = 0
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("# bank\tmid\tleafpos\n")
        for name in sorted(os.listdir(GAME)):
            if not (name.startswith("B_") and name.lower().endswith(".csb")):
                continue
            bank = name[:-4]
            txt = open(os.path.join(GAME, name), encoding="latin-1").read()
            lp = 0
            for m in M_RE.finditer(txt):
                if get(m.group(2), "SetFileName").strip('"'):
                    f.write("%s\t%d\t%d\n" % (bank, int(m.group(1)), lp))
                    lp += 1
                    n += 1
    print("rows=%d -> %s" % (n, OUT))


if __name__ == "__main__":
    main()
