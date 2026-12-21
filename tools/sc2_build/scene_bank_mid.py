# -*- coding: utf-8 -*-
"""按 SndResourceM mid 关联求解 scene → 角色包（2026-12-17）。

旧 scene_bank.py 用“字幕行号 ↔ 包内叶序号 + offset”，是 leaf 键时代的做法。
现在字幕键低 16 位就是 mid，可直接用 mid_map 把 mid 映射到 leaf/wav，
再用“文本字数 ↔ wav 时长”的相关性给 (scene, bank) 打分；最后做全局一对一分配。

输出：data/scene_bank_mid.txt
    scene<TAB>bank<TAB>r<TAB>samples
"""
import collections
import math
import os
import struct

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
T = os.path.join(ROOT, "tool", "SCPTFontASI", "data")
GAME = r"E:\SteamLibrary\steamapps\common\Splinter Cell Pandora Tomorrow\data\Sounds\ENGLISH"
OUT = os.path.join(ROOT, "data", "scene_bank_mid.txt")


def load_tables():
    mid = collections.defaultdict(dict)
    files = collections.defaultdict(dict)
    for line in open(os.path.join(T, "mid_map.txt"), encoding="utf-8"):
        a = line.rstrip("\n").split("\t")
        if len(a) >= 3 and not line.startswith("#"):
            try:
                mid[a[0]][int(a[1])] = int(a[2])
            except ValueError:
                pass
    for line in open(os.path.join(T, "leaf_sizes.txt"), encoding="utf-8"):
        a = line.rstrip("\n").split("\t")
        if len(a) >= 4 and not line.startswith("#"):
            try:
                files[a[0]][int(a[2])] = a[3]
            except ValueError:
                pass
    return mid, files


def wav_ms(name):
    p = os.path.join(GAME, name)
    try:
        b = open(p, "rb").read(4096)
        if b[:4] != b"RIFF":
            return None
        pos, br = 12, None
        while pos + 8 <= len(b):
            cid = b[pos:pos + 4]
            sz = struct.unpack("<I", b[pos + 4:pos + 8])[0]
            if cid == b"fmt ":
                br = struct.unpack("<I", b[pos + 16:pos + 20])[0]
            elif cid == b"data":
                return sz * 1000.0 / br if br else None
            pos += 8 + sz + (sz & 1)
    except OSError:
        return None
    return None


def cjk_len(t):
    return sum(1 for c in t if 0x3400 <= ord(c) <= 0x9FFF or 0x3000 <= ord(c) <= 0x303F)


def corr(xs, ys):
    n = len(xs)
    if n < 8:
        return None
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    syy = sum((y - my) ** 2 for y in ys)
    if sxx <= 0 or syy <= 0:
        return None
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    return sxy / math.sqrt(sxx * syy)


def main():
    mid, files = load_tables()
    dur = {}
    for bank, mm in files.items():
        for leaf, w in mm.items():
            if w not in dur:
                dur[w] = wav_ms(w)
    scenes = collections.defaultdict(list)
    for line in open(os.path.join(T, "Subtitle_talk.txt"), encoding="utf-8"):
        if "=" in line and line[0].isdigit():
            k, v = line.rstrip("\n").split("=", 1)
            if v:
                scenes[int(k) >> 16].append((int(k) & 0xFFFF, cjk_len(v)))
    score = {}
    for sc, rows in scenes.items():
        for bank, mm in mid.items():
            xs, ys = [], []
            for m, ln in rows:
                leaf = mm.get(m)
                w = files.get(bank, {}).get(leaf) if leaf is not None else None
                d = dur.get(w) if w else None
                if d:
                    xs.append(d)
                    ys.append(ln)
            r = corr(xs, ys)
            if r is not None:
                score[(sc, bank)] = (r, len(xs))
    # 运行时已实测的 scene→bank 作为硬约束（旧日志）
    known = {
        0x9C: "B_LAXEmployee3", 0x9D: "B_LAXSecurity3", 0xA3: "B_CivMaleHostage",
        0xA7: "B_CivMaleOldFrench", 0xB8: "B_IndoMilitia1", 0xBD: "B_LAXMercSyrian",
    }
    # 全局一对一：先放已知，再按 r 从高到低贪心，最后 2-swap 改进
    assign, used = {}, set()
    for sc, bank in known.items():
        assign[sc] = bank
        used.add(bank)
    for sc, bank in list(assign.items()):
        score.setdefault((sc, bank), (0.0, 0))
    pairs = sorted(score.items(), key=lambda kv: -kv[1][0])
    for (sc, bank), (r, n) in pairs:
        if sc in assign or bank in used:
            continue
        assign[sc] = bank
        used.add(bank)
    for _ in range(200):
        improved = False
        scl = list(assign)
        for i in range(len(scl)):
            for j in range(i + 1, len(scl)):
                s1, s2 = scl[i], scl[j]
                if s1 in known or s2 in known:
                    continue
                b1, b2 = assign[s1], assign[s2]
                r11 = score.get((s1, b1), (0, 0))[0]
                r22 = score.get((s2, b2), (0, 0))[0]
                r12 = score.get((s1, b2), (0, 0))[0]
                r21 = score.get((s2, b1), (0, 0))[0]
                if r12 + r21 > r11 + r22 + 1e-9:
                    assign[s1], assign[s2] = b2, b1
                    improved = True
        if not improved:
            break
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("# scene\tbank\tr\tsamples\n")
        for sc in sorted(assign):
            r, n = score.get((sc, assign[sc]), (0.0, 0))
            f.write("%02X\t%s\t%.3f\t%d\n" % (sc, assign[sc], r, n))
    print("scenes=%d -> %s" % (len(assign), OUT))


if __name__ == "__main__":
    main()
