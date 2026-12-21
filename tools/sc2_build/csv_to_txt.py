# -*- coding: utf-8 -*-
"""CSV → .int（SCSC 风格的编辑链路，仅基础 CHS）。

  localization/csv/CHS/<File>.csv   [Section].Key,English,中文
      → localization/txt/CHS/<File>.int

WSF 差异只保留在 localization/csv/wsf/ 供核对，不生成部署用文本层。
CSV 里的字面 `\\n` 会原样保留（游戏文本用 `\\n` 表示换行）。
用法：python -I script/sc2_build/csv_to_txt.py
"""
import os
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
from int_io import read_csv, write_int  # noqa: E402

CSV_CHS = os.path.join(ROOT, "localization", "csv", "CHS")
TXT_CHS = os.path.join(ROOT, "localization", "txt", "CHS")


def split_key(key):
    key = key.strip()
    if key.startswith("[") and "]." in key:
        sec, name = key[1:].split("].", 1)
        return sec, name
    return None, None


def main():
    os.makedirs(TXT_CHS, exist_ok=True)
    n = 0
    for name in sorted(os.listdir(CSV_CHS)):
        if not name.lower().endswith(".csv"):
            continue
        rows = []
        for key, _, chv, _ in read_csv(os.path.join(CSV_CHS, name)):
            sec, k = split_key(key)
            if sec:
                rows.append((sec, k, chv))
        write_int(os.path.join(TXT_CHS, os.path.splitext(name)[0] + ".int"), rows)
        n += 1
    print("csv->txt: %d files" % n)


if __name__ == "__main__":
    main()
