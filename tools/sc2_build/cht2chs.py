# -*- coding: utf-8 -*-
"""官方繁体 .int -> 简体 .int（SCPT 文本层唯一入口）

原则（2026-12-03 定）：官方简体包有删改（和谐），不再使用；文本只从**官方繁体**来，
用 OpenCC 做**汉字繁化简**，措辞由人工校对，不做机器改写。

转换链：
    官方繁体 zip  ->  解码  ->  OpenCC t2s（仅字形，默认不换词）
                  ->  人工词表 localization/cht2chs_terms.tsv（可选，逐条覆盖）
                  ->  去 CJK 排版空格（引擎按空格断行）
                  ->  UTF-16LE+BOM / CRLF

产出：
    localization/txt/CHS/*.int        简体工作副本（部署源）
    temp/cht2chs_review.tsv           审校清单：t2s 基线 vs tw2sp 建议（人工决定是否入词表）
    temp/cht2chs_report.txt           统计：改动字数、残留繁体、字体覆盖

用法：
    python -I script/sc2_build/cht2chs.py                     # 全量重建
    python -I script/sc2_build/cht2chs.py --mode tw2sp        # 直接用台湾->大陆整词转换（不推荐即用）
    python -I script/sc2_build/cht2chs.py --src <目录>         # 用已解包的目录做源
"""
import argparse
import os
import sys
import zipfile
from collections import Counter

import opencc

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DEFAULT_SRC = os.path.join(ROOT, "backup", "官方繁体.zip")
DEFAULT_SRC_IN_ZIP = "system/Localization/English"
DEFAULT_OUT = os.path.join(ROOT, "localization", "txt", "CHS")
TERMS = os.path.join(ROOT, "localization", "cht2chs_terms.tsv")
REVIEW = os.path.join(ROOT, "temp", "cht2chs_review.tsv")
REPORT = os.path.join(ROOT, "temp", "cht2chs_report.txt")

CJK_RANGES = ((0x4E00, 0x9FFF), (0x3400, 0x4DBF), (0x3000, 0x303F), (0xFF00, 0xFFEF))


def is_cjk(ch):
    o = ord(ch)
    return any(a <= o <= b for a, b in CJK_RANGES)


def clean_span(s):
    """删掉至少一侧是 CJK 的空格；两个 ASCII 字母之间的空格保留（英文单词）。"""
    out, n, i = [], 0, 0
    while i < len(s):
        ch = s[i]
        if ch == " " and 0 < i < len(s) - 1:
            a, b = s[i - 1], s[i + 1]
            if not (a.isascii() and a.isalpha() and b.isascii() and b.isalpha()) and (is_cjk(a) or is_cjk(b)):
                n += 1
                i += 1
                continue
        out.append(ch)
        i += 1
    return "".join(out), n


def decode(raw):
    if raw[:2] == b"\xff\xfe":
        return raw[2:].decode("utf-16-le")
    if raw[:2] == b"\xfe\xff":
        return raw[2:].decode("utf-16-be")
    for enc in ("utf-8-sig", "cp950", "gbk"):
        try:
            return raw.decode(enc)
        except UnicodeDecodeError:
            continue
    return raw.decode("utf-8", "replace")


def encode(text):
    text = text.replace("\r\n", "\n").replace("\r", "\n").replace("\n", "\r\n")
    return b"\xff\xfe" + text.encode("utf-16-le")


def load_terms(path):
    """人工词表：繁体<TAB>简体<TAB>说明；# 开头是注释。"""
    if not os.path.isfile(path):
        return []
    rows = []
    for line in open(path, encoding="utf-8"):
        line = line.rstrip("\n")
        if not line or line.startswith("#"):
            continue
        parts = line.split("\t")
        if len(parts) >= 2 and parts[0] and parts[1]:
            rows.append((parts[0], parts[1]))
    # 长词优先，避免短词先吃掉长词的一部分
    rows.sort(key=lambda r: -len(r[0]))
    return rows


def iter_sources(src):
    """返回 [(文件名, bytes)]，src 可以是 zip 或目录。"""
    if os.path.isdir(src):
        for name in sorted(os.listdir(src)):
            if name.lower().endswith(".int"):
                yield name, open(os.path.join(src, name), "rb").read()
        return
    with zipfile.ZipFile(src) as z:
        for n in sorted(z.namelist()):
            if n.lower().endswith(".int") and n.startswith(DEFAULT_SRC_IN_ZIP + "/"):
                yield os.path.basename(n), z.read(n)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--src", default=DEFAULT_SRC)
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--mode", choices=("t2s", "tw2sp"), default="t2s",
                    help="t2s=只换字形（默认）；tw2sp=台湾用词一起换（会把 支援->支持，慎用）")
    ap.add_argument("--terms", default=TERMS)
    ap.add_argument("--review", default=REVIEW)
    ap.add_argument("--report", default=REPORT)
    ap.add_argument("--dry-run", action="store_true")
    args = ap.parse_args()

    if not os.path.exists(args.src):
        sys.exit("找不到繁体源：" + args.src)

    cc = opencc.OpenCC(args.mode)
    ref = opencc.OpenCC("tw2sp") if args.mode != "tw2sp" else None
    terms = load_terms(args.terms)
    os.makedirs(args.out, exist_ok=True)
    os.makedirs(os.path.dirname(args.review) or ".", exist_ok=True)

    report = []
    review = []
    total_files = total_changed = total_spaces = 0
    for name, raw in iter_sources(args.src):
        text = decode(raw)
        conv = cc.convert(text)
        n_terms = 0
        for a, b in terms:
            if a in conv:
                n_terms += conv.count(a)
                conv = conv.replace(a, b)

        # 去排版空格（逐行，只处理键值行）
        out_lines, spaces = [], 0
        for line in conv.splitlines(True):
            if "=" in line:
                k, _, v = line.partition("=")
                v2, n = clean_span(v)
                spaces += n
                out_lines.append(k + "=" + v2)
            else:
                out_lines.append(line)
        conv = "".join(out_lines)

        changed = sum(1 for a, b in zip(text, conv) if a != b)
        total_files += 1
        total_changed += changed
        total_spaces += spaces
        report.append("%-28s bytes=%-7d changed=%-5d terms=%-3d spaces=%d"
                      % (name, len(raw), changed, n_terms, spaces))

        # 审校清单：t2s 基线 vs tw2sp 建议（只列不同的行）
        if ref is not None:
            base = cc.convert(text)
            sug = ref.convert(text)
            for a, b in zip(base.splitlines(), sug.splitlines()):
                if a != b and "=" in a:
                    review.append(a + "\t" + b.split("=", 1)[1])

        if not args.dry_run:
            open(os.path.join(args.out, name), "wb").write(encode(conv))

    report.append("")
    report.append("files=%d char_changed=%d cjk_spaces_removed=%d mode=%s terms=%d"
                  % (total_files, total_changed, total_spaces, args.mode, len(terms)))

    if review and not args.dry_run:
        with open(args.review, "w", encoding="utf-8", newline="\n") as f:
            f.write("# t2s 基线\tTAB\ttw2sp 建议值（左为当前采用的简中，右为台湾用词整词转换结果）\n")
            for line in review:
                f.write(line + "\n")
        report.append("review_candidates=%d -> %s" % (len(review), args.review))

    # 残留繁体抽检 + 字体覆盖
    chars = Counter()
    for name in sorted(f for f in os.listdir(args.out) if f.lower().endswith(".int")):
        t = decode(open(os.path.join(args.out, name), "rb").read())
        chars.update(c for c in t if 0x4E00 <= ord(c) <= 0x9fff)
    report.append("unique_cjk=%d" % len(chars))
    try:
        from fontTools.ttLib import TTFont
        font_path = os.path.join(ROOT, "tool", "SCPTFontASI", "SC2Subtitle", "SourceHanSansSC-VF.ttf")
        if os.path.isfile(font_path):
            cmap = TTFont(font_path).getBestCmap() or {}
            missing = [c for c in chars if ord(c) not in cmap]
            report.append("font_coverage=%d/%d missing=%d"
                          % (len(chars) - len(missing), len(chars), len(missing)))
            if missing:
                report.append("missing_chars=" + "".join(sorted(missing)[:300]))
    except Exception as e:  # 字体检查是附加信息，失败不影响转换
        report.append("font_check_skipped: %s" % e)

    if not args.dry_run:
        with open(args.report, "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(report) + "\n")
    print("\n".join(report))
    return 0


if __name__ == "__main__":
    sys.exit(main())
