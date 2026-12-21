# -*- coding: utf-8 -*-
"""按字幕 ID 导出游戏语音（wav），文件名 = 8 位十六进制字幕 ID。

映射：ID = scene<<16 | mid
  scene -> bank   data/scene_bank_mid.txt（mid 相关性 + 运行时实测约束）
  mid   -> leaf   tool/SCPTFontASI/data/mid_map.txt
  leaf  -> wav    tool/SCPTFontASI/data/leaf_sizes.txt
语音源目录：<游戏>\\data\\Sounds\\ENGLISH

输出：
  temp/voices/<ID>.wav          例：12386457.wav（ID 用 Subtitle_talk.txt 的十进制键）
  temp/voices/manifest.tsv      ID(hex)\t十进制\tbank\tleaf\twav\t文本
"""
import os
import shutil

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = os.path.join(ROOT, "tool", "SCPTFontASI", "data")
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\data\Sounds\ENGLISH"
BANK = os.path.join(ROOT, "data", "scene_bank_mid.txt")
OUT = os.path.join(ROOT, "temp", "voices")


def load_bank():
    m = {}
    for line in open(BANK, encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        a = line.rstrip("\n").split("\t")
        if len(a) >= 2:
            m[int(a[0], 16)] = a[1]
    return m


def load_mid():
    m = {}
    for line in open(os.path.join(T, "mid_map.txt"), encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        a = line.rstrip("\n").split("\t")
        if len(a) >= 3:
            m.setdefault(a[0], {})[int(a[1])] = int(a[2])
    return m


def load_files():
    m = {}
    for line in open(os.path.join(T, "leaf_sizes.txt"), encoding="utf-8"):
        if line.startswith("#") or not line.strip():
            continue
        a = line.rstrip("\n").split("\t")
        if len(a) >= 4:
            m.setdefault(a[0], {})[int(a[2])] = a[3]
    return m


def main():
    banks = load_bank()
    mids = load_mid()
    files = load_files()
    os.makedirs(OUT, exist_ok=True)
    rows = []
    ok = miss = 0
    total = 0
    for line in open(os.path.join(T, "Subtitle_talk.txt"), encoding="utf-8"):
        if "=" not in line or not line[0].isdigit():
            continue
        k, v = line.rstrip("\n").split("=", 1)
        if not v:
            continue
        key = int(k)
        scene, mid = key >> 16, key & 0xFFFF
        bank = banks.get(scene)
        leaf = mids.get(bank, {}).get(mid) if bank else None
        wav = files.get(bank, {}).get(leaf) if leaf is not None else None
        src = os.path.join(GAME, wav) if wav else None
        if not src or not os.path.isfile(src):
            miss += 1
            rows.append("%d\t%08X\t%s\t%s\t%s\t%s" % (key, key, bank or "-", leaf if leaf is not None else "-", wav or "-", v))
            continue
        dst = os.path.join(OUT, "%d.wav" % key)
        if not os.path.isfile(dst) or os.path.getsize(dst) != os.path.getsize(src):
            shutil.copy2(src, dst)
        total += os.path.getsize(src)
        ok += 1
        rows.append("%d\t%08X\t%s\t%s\t%s\t%s" % (key, key, bank, leaf, wav, v))
    with open(os.path.join(OUT, "manifest.tsv"), "w", encoding="utf-8", newline="\n") as f:
        f.write("# ID_dec\tID_hex\tbank\tleaf\twav\ttext\n")
        f.write("\n".join(rows) + "\n")
    print("voices: ok=%d miss=%d total=%.1f MB -> %s" % (ok, miss, total / 1048576.0, OUT))
    if miss:
        print("miss ids:", ", ".join(r.split("\t")[0] for r in rows if r.split("\t")[4] == "-")[:400])


if __name__ == "__main__":
    main()
