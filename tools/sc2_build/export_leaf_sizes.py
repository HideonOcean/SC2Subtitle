#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""导出每个角色包里 11025 叶资源的 (银行名, 数据字节数, 序号, 文件名)。

插件用它把运行时拿到的“样本字节数”换算成包内序号，再查官方 [SubTitle] 表
（row = 序号，已在 0x9D / 0x9C / 0xBD 上验证）。

输出 data/leaf_sizes.txt：bank<TAB>size<TAB>index<TAB>file
size = wav 文件大小 - 44（b[9] 记的是纯数据字节数）
"""
import os
import re

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
EN = os.path.join(ROOT, "temp", "sc2_hanhua_ref", "..", "..", "..")  # 占位，实际用下面的 GAME
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\data\Sounds\ENGLISH"
M_RE = re.compile(r"\{SndResourceM:(\d+)\b(.*?)(?=\{SndResourceM:|\Z)", re.S)


def get(b, k):
    m = re.search(k + r"\(([^)]*)\)", b)
    return m.group(1) if m else ""


def main():
    out = os.path.join(ROOT, "data", "leaf_sizes.txt")
    n = 0
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("# bank\tsize\tindex（size = wav 文件大小 - 44）\n")
        for name in sorted(os.listdir(GAME)):
            if not (name.startswith("B_") and name.lower().endswith(".csb")):
                continue
            bank = name[:-4]
            txt = open(os.path.join(GAME, name), encoding="latin-1").read()
            idx = 0
            for m in M_RE.finditer(txt):
                body = m.group(2)
                fn = get(body, "SetFileName").strip('"')
                if not fn or get(body, "SetSampleFrequency") != "11025":
                    continue
                p = os.path.join(GAME, fn)
                if not os.path.isfile(p):
                    idx += 1
                    continue
                f.write("%s\t%d\t%d\t%s\n" % (bank, os.path.getsize(p) - 44, idx, fn))
                n += 1
                idx += 1
    print("wrote %s (%d rows)" % (out, n))


if __name__ == "__main__":
    main()
