# -*- coding: utf-8 -*-
"""校验 gen_atlas.py 产物：页尺寸/字形边界/字符覆盖/是否越格。只读。"""
import glob
import os
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DATA = os.path.join(ROOT, "tool", "SCPTFontASI", "data")
TXT = os.path.join(ROOT, "localization", "txt", "CHS")


def used_chars():
    s = set(chr(c) for c in range(0x20, 0x7F))
    for p in glob.glob(os.path.join(TXT, "*.int")):
        raw = open(p, "rb").read()
        t = raw[2:].decode("utf-16-le") if raw[:2] == b"\xff\xfe" else raw.decode("utf-8", "ignore")
        s.update(t)
    return set(c for c in s if ord(c) >= 0x20 and c not in "\r\n\t")


def main():
    need = used_chars()
    print("chars used by .int =", len(need))
    ok_all = True
    for px in (12, 14, 16, 18, 24, 28, 32, 36):
        mpath = os.path.join(DATA, "metrics_%d.txt" % px)
        apath = os.path.join(DATA, "atlas_%d.bgra" % px)
        if not os.path.exists(mpath) or not os.path.exists(apath):
            print("px=%d MISSING" % px)
            ok_all = False
            continue
        size = os.path.getsize(apath)
        with open(mpath, "r", encoding="ascii") as f:
            lines = f.read().splitlines()
        head = lines[0].split()
        hpx, asc, desc, W, H = int(head[0]), int(head[1]), int(head[2]), int(head[3]), int(head[4])
        glyphs = {}
        maxw = maxh = 0
        bad = 0
        for ln in lines[1:]:
            c = ln.split()
            if len(c) != 8:
                bad += 1
                continue
            cp, x, y, w, h, ox, oy, adv = int(c[0]), int(c[1]), int(c[2]), int(c[3]), int(c[4]), int(c[5]), int(c[6]), float(c[7])
            glyphs[cp] = (x, y, w, h, ox, oy, adv)
            maxw, maxh = max(maxw, w), max(maxh, h)
            if x < 0 or y < 0 or x + w > W or y + h > H:
                bad += 1
        missing = sorted(cp for cp in (ord(c) for c in need) if cp not in glyphs)
        cell = px + 8
        ok = (hpx == px and size == W * H * 4 and bad == 0 and not missing
              and maxw <= cell and maxh <= cell)
        ok_all = ok_all and ok
        print("px=%-2d page=%dx%d file=%dMB glyphs=%d max_ink=%dx%d cell=%d missing=%d badrect=%d %s"
              % (px, W, H, size // 1048576, len(glyphs), maxw, maxh, cell,
                 len(missing), bad, "OK" if ok else "FAIL"))
        if missing:
            print("   missing:", "".join(chr(c) for c in missing[:40]))
    print("RESULT:", "ALL OK" if ok_all else "HAS PROBLEMS")
    return 0 if ok_all else 1


if __name__ == "__main__":
    sys.exit(main())
