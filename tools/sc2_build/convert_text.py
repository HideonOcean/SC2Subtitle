# -*- coding: utf-8 -*-
"""SCPT 官方繁体中文 -> 简体中文（文本层）

输入/输出约定：
  localization/txt/CHS/*.int   工作副本（本脚本原地改写为简体，UTF-16LE+BOM，CRLF）
  localization/txt/CHT/*.int   官方繁体原件（首次运行时从 CHS 复制，之后只读）
  backup/txt_CHS_TC_<日期>/    原样备份（首次运行时）

只处理 .int；.ini 是引擎配置，保持原编码。
"""
import argparse
import datetime
import os
import shutil
import sys

import opencc

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CHS = os.path.join(ROOT, "localization", "txt", "CHS")
CHT = os.path.join(ROOT, "localization", "txt", "CHT")
BACKUP = os.path.join(ROOT, "backup", "txt_CHS_TC_" + datetime.date.today().strftime("%Y%m%d"))

TRAD_ONLY = "們個來說時會發現實戰國軍問題點沒還這讓暫選單熱應顯儀擊鍵躍準"

# 简繁一对多之外的统一规范（含官方文本里的异体/形近字）
EXTRA_MAP = {
    "牠": "它",
    "妳": "你",
    "踨": "踪",   # “找到踨迹”实为“踪迹”
    "掔": "击",   # “被攻掔”实为“被攻击”
    "奜": "斐",   # 人名“拉奜克”->“拉斐克”
    "﹝": "[",    # 字体缺 U+FE5D/FE5E，用 ASCII 方括号
    "﹞": "]",
}


def decode(raw: bytes) -> str:
    if raw[:2] == b"\xff\xfe":
        return raw[2:].decode("utf-16-le")
    if raw[:2] == b"\xfe\xff":
        return raw[2:].decode("utf-16-be")
    for enc in ("utf-8-sig", "gbk", "cp950"):
        try:
            return raw.decode(enc)
        except UnicodeDecodeError:
            continue
    raise UnicodeDecodeError("unknown", raw, 0, len(raw), "无法识别编码")


def encode(text: str) -> bytes:
    text = text.replace("\r\n", "\n").replace("\r", "\n").replace("\n", "\r\n")
    return b"\xff\xfe" + text.encode("utf-16-le")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--dry-run", action="store_true")
    ap.add_argument("--src", default=CHS)
    ap.add_argument("--cht", default=CHT)
    args = ap.parse_args()

    files = sorted(f for f in os.listdir(args.src) if f.lower().endswith(".int"))
    if not files:
        sys.exit("没有 .int 文件：" + args.src)

    if not args.dry_run:
        os.makedirs(args.cht, exist_ok=True)
        os.makedirs(BACKUP, exist_ok=True)

    cc = opencc.OpenCC("t2s")
    total_changed = 0
    for name in files:
        src = os.path.join(args.src, name)
        raw = open(src, "rb").read()
        text = decode(raw)
        simp = cc.convert(text)
        for a, b in EXTRA_MAP.items():
            simp = simp.replace(a, b)
        changed = sum(1 for a, b in zip(text, simp) if a != b)
        total_changed += changed
        print(f"{name:30} cjk={sum(1 for c in simp if 0x4e00 <= ord(c) <= 0x9fff):5} changed={changed:4}")
        if args.dry_run:
            continue
        # 首次运行：备份原件 + 建立 CHT 只读副本
        cht_path = os.path.join(args.cht, name)
        bak_path = os.path.join(BACKUP, name)
        if not os.path.exists(cht_path):
            shutil.copy2(src, cht_path)
        if not os.path.exists(bak_path):
            shutil.copy2(src, bak_path)
        open(src, "wb").write(encode(simp))

    if not args.dry_run:
        # 残留繁体抽检
        left = 0
        for name in files:
            t = decode(open(os.path.join(args.src, name), "rb").read())
            left += sum(t.count(c) for c in TRAD_ONLY)
        print(f"转换完成：{len(files)} 个 .int，改动 {total_changed} 字；残留繁体抽检={left}")
        print("繁体原件：" + args.cht)
        print("备份：" + BACKUP)


if __name__ == "__main__":
    main()
