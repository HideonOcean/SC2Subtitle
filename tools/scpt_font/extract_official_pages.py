# -*- coding: utf-8 -*-
"""提取官繁 Engine.u 四套中文字体的 DXT1 页 + 字形度量（2026-12-15）。

输入：package/Splinter Cell Pandora Tomorrow_CHT/system/Engine.u
输出：package/ref/font_pages_cht/<Font>/page_<n>.png / metrics.tsv
      以及 package/ref/font_pages_cht/summary.tsv

DXT1 页布局（已由 UTexture::Init/CreateMips 反汇编 + 实测确认）：
  mip 数组：skip_offset（4B，指向 dims），packed data_len，data_len 字节 DXT1，
  dims：USize,VSize(int32) + UBits,VBits(byte)，数据长度 = USize*VSize/2。
字形是 alpha 掩码：DXT1 索引 3 = 透明，其余不透明；RGB 全白。
"""
import os
import re
import struct
import subprocess
import sys

from PIL import Image

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PKG = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow_CHT", "system", "Engine.u")
OUT = os.path.join(ROOT, "package", "ref", "font_pages_cht")
UE2DUMP = os.path.join(ROOT, "tool", "ue2dump.exe")

# 字体 -> CharactersPerPage（由 --fonts 的 chars/pages 得到）
CPP = {
    "ETextFont": 128,
    "EHUDFont": 128,
    "ETitleFont": 64,
    "ETitleBoldFont": 64,
}


def compact(d, q):
    """UE2 FCompactIndex：首字节低 6 位，0x40 表示还有后续；不是 7-bit LEB128。"""
    b0 = d[q]
    q += 1
    idx = 0
    if b0 & 0x40:
        b1 = d[q]; q += 1
        if b1 & 0x80:
            b2 = d[q]; q += 1
            if b2 & 0x80:
                b3 = d[q]; q += 1
                if b3 & 0x80:
                    b4 = d[q]; q += 1
                    idx = b4
                idx = (idx << 7) | (b3 & 0x7F)
            idx = (idx << 7) | (b2 & 0x7F)
        idx = (idx << 7) | (b1 & 0x7F)
    idx = (idx << 6) | (b0 & 0x3F)
    if b0 & 0x80:
        idx = -idx
    return idx, q


def exports_sizes(path):
    """ue2dump --sizes：name -> (size, offset)（同名取第一个）。"""
    r = subprocess.run([UE2DUMP, "--sizes", path], capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    m = {}
    for line in r.stdout.splitlines():
        if line.startswith("#") or not line:
            continue
        a = line.split("\t")
        if len(a) == 5 and a[0].isdigit():
            name, size, off = a[1], int(a[3]), int(a[4])
            m.setdefault(name, (size, off))
    return m


def parse_mip(blob, off, size):
    """在导出内找 mip 描述，返回 (data, usize, vsize)。"""
    for p in range(0, min(220, len(blob) - 4)):
        skip = struct.unpack("<I", blob[p:p + 4])[0]
        if not (off <= skip <= off + size + 64):
            continue
        n, q = compact(blob, p + 4)
        if n <= 0 or n > size:
            continue
        ds = q
        if ds + n > len(blob):
            continue
        # skip 应指向数据末尾（dims 起点）
        if abs(skip - (off + ds + n)) > 16:
            continue
        dimpos = skip - off
        if dimpos + 10 > len(blob):
            continue
        w, h = struct.unpack("<ii", blob[dimpos:dimpos + 8])
        ub, vb = blob[dimpos + 8], blob[dimpos + 9]
        if not (1 <= w <= 4096 and 1 <= h <= 4096):
            continue
        if w * h // 2 != n:
            continue
        return blob[ds:ds + n], w, h, ub, vb
    return None


def dxt1_alpha(data, w, h):
    img = Image.new("L", (w, h), 0)
    px = img.load()
    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            o = ((by // 4) * (w // 4) + bx // 4) * 8
            c0, c1, idx = struct.unpack("<HHI", data[o:o + 8])
            for y in range(4):
                for x in range(4):
                    i = (idx >> (2 * (y * 4 + x))) & 3
                    # c0<=c1: 索引 3 = 透明；c0>c1: 四色都不透明（字体页不走这条）
                    px[bx + x, by + y] = 0 if (c0 <= c1 and i == 3) else 255
    return img


def main():
    sizes = exports_sizes(PKG)
    pkgdata = open(PKG, "rb").read()
    os.makedirs(OUT, exist_ok=True)
    summary = ["font\tpages\tcpp\tpage\ttexture\twidth\theight\tubits\tvbits"]
    for font, cpp in CPP.items():
        d = os.path.join(OUT, "Engine_" + font)
        if not os.path.isdir(d):
            print("skip missing", font)
            continue
        metas = sorted([f for f in os.listdir(d) if f.startswith("page") and f.endswith("_meta.txt")],
                       key=lambda x: int(re.findall(r"\d+", x)[0]))
        rows = []
        for i, m in enumerate(metas):
            t = open(os.path.join(d, m), encoding="utf-8", errors="replace").read()
            mm = re.search(r"^name=(.+)$", t, re.M)
            tex = mm.group(1).strip() if mm else None
            if not tex or tex not in sizes:
                print("no texture", font, m, tex)
                continue
            size, off = sizes[tex]
            blob = pkgdata[off:off + size]
            r = parse_mip(blob, off, size)
            if not r:
                print("mip parse fail", font, tex, size, hex(off))
                continue
            data, w, h, ub, vb = r
            img = dxt1_alpha(data, w, h)
            img.save(os.path.join(d, "page_%02d.png" % i))
            rows.append("%s\t%d\t%d\t%d\t%s\t%d\t%d\t%d\t%d" % (font, len(metas), cpp, i, tex, w, h, ub, vb))
            summary.append(rows[-1])
        open(os.path.join(d, "pages.tsv"), "w", encoding="utf-8", newline="\n").write("\n".join(rows) + "\n")
        print("%-14s pages=%d cpp=%d wrote %d png" % (font, len(metas), cpp, len(rows)))
    open(os.path.join(OUT, "summary.tsv"), "w", encoding="utf-8", newline="\n").write("\n".join(summary) + "\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
