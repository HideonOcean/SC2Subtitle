# -*- coding: utf-8 -*-
"""去掉中文与数字/西文之间的排版空格。

为什么要动数据：引擎的换行是 **按空格优先断行** 的（word wrap）。中文句子里出现
“感光度到 3 的话…”这种空格时，行宽不够它会回退到最近的空格断行，于是“这一行还能
塞字却先换行”。CJK 排版本来就不该在这些位置留空格。

规则：空格两侧只要有一侧是 CJK，就删掉（两个 ASCII 字母之间的空格保留，用于英文单词）。

用法：
    python script/sc2_build/fix_cjk_spaces.py            # 预演，只统计
    python script/sc2_build/fix_cjk_spaces.py --apply    # 写入（原文件备份到 backup/）
"""
import argparse
import glob
import os
import shutil

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TXT = os.path.join(ROOT, "localization", "txt", "CHS")
BACKUP = os.path.join(ROOT, "backup", "txt_CHS_nospace_20261126")

CJK_RANGES = ((0x4E00, 0x9FFF), (0x3400, 0x4DBF), (0x3000, 0x303F), (0xFF00, 0xFFEF))


def is_cjk(ch):
    o = ord(ch)
    return any(a <= o <= b for a, b in CJK_RANGES)


def clean_span(s):
    """删除“至少一侧是 CJK”的空格；两字母之间的空格保留。"""
    out = []
    n = len(s)
    i = 0
    removed = 0
    while i < n:
        ch = s[i]
        if ch == " " and 0 < i < n - 1:
            a, b = s[i - 1], s[i + 1]
            keep = a.isascii() and a.isalpha() and b.isascii() and b.isalpha()
            if not keep and (is_cjk(a) or is_cjk(b)):
                removed += 1
                i += 1
                continue
        out.append(ch)
        i += 1
    return "".join(out), removed


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--apply", action="store_true")
    a = ap.parse_args()

    total = 0
    files = 0
    for path in sorted(glob.glob(os.path.join(TXT, "*.int"))):
        raw = open(path, "rb").read()
        if raw[:2] == b"\xff\xfe":
            text = raw[2:].decode("utf-16-le")
            enc = "utf-16-le"
        else:
            text = raw.decode("utf-8", "ignore")
            enc = "utf-8"

        lines = text.splitlines(True)
        n_removed = 0
        new_lines = []
        for line in lines:
            if "=" in line:
                k, _, v = line.partition("=")
                v2, r = clean_span(v)
                n_removed += r
                new_lines.append(k + "=" + v2)
            else:
                new_lines.append(line)
        if n_removed:
            files += 1
            total += n_removed
            print("%-28s -%d" % (os.path.basename(path), n_removed))
            if a.apply:
                os.makedirs(BACKUP, exist_ok=True)
                shutil.copy2(path, os.path.join(BACKUP, os.path.basename(path)))
                body = "".join(new_lines).encode(enc, "surrogatepass")
                with open(path, "wb") as fh:
                    fh.write((b"\xff\xfe" if enc == "utf-16-le" else b"") + body)
    print("files=%d spaces_removed=%d %s" % (files, total, "APPLIED" if a.apply else "DRY-RUN"))


if __name__ == "__main__":
    main()
