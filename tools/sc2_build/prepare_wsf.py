# -*- coding: utf-8 -*-
"""核对 WSF 四个英文 int 与官方英文的差异，生成只读 CSV 参考。

策略（2026-12-17 定）：
  - 简中只按官方繁体逐键取样，WSF 改动不进入译文；
  - WSF 新增键不翻译，以英文原值并入基础 HUD.int，仅用于兼容；
  - 本脚本不生成、也不部署 txt/wsf 文本层。

产物：
  localization/csv/wsf/<File>.csv
      Key,Official English,WSF English,最终文本
      （最终文本 = 基础 CHS 同键值；WSF 新增键保留英文）

用法：python -I script/sc2_build/prepare_wsf.py
"""
import os
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "script", "sc2_build"))
from int_io import read_int, write_csv  # noqa: E402

WSF_DIR = os.path.join(ROOT, "package", "ref", "wsf", "ENG")
EN_DIR = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow", "system", "Localization", "English")
CHS_DIR = os.path.join(ROOT, "localization", "txt", "CHS")
CSV_OUT = os.path.join(ROOT, "localization", "csv", "wsf")


def main():
    os.makedirs(CSV_OUT, exist_ok=True)
    nfiles = nrows = 0
    for name in sorted(os.listdir(WSF_DIR)):
        if not name.lower().endswith(".int"):
            continue
        wsf, _ = read_int(os.path.join(WSF_DIR, name))
        en_path = os.path.join(EN_DIR, name)
        en = {(s, k): v for s, k, v in read_int(en_path)[0]} if os.path.isfile(en_path) else {}
        chs_path = os.path.join(CHS_DIR, name)
        chs = {(s, k): v for s, k, v in read_int(chs_path)[0]} if os.path.isfile(chs_path) else {}
        rows = []
        for s, k, v in wsf:
            if (s, k) in en and en[(s, k)] == v:
                continue
            final = chs.get((s, k), "")
            if not final.strip():
                final = v          # 官繁无此键：保留英文，不翻译 WSF 文本
            rows.append(("[%s].%s" % (s, k), en.get((s, k), ""), v, final))
        if not rows:
            continue
        write_csv(os.path.join(CSV_OUT, os.path.splitext(name)[0] + ".csv"), rows,
                  header=["Key", "Official English", "WSF English", "最终文本"])
        nfiles += 1
        nrows += len(rows)
        print("%-28s diffs=%-4d" % (name, len(rows)))
    print("wsf files=%d rows=%d -> %s" % (nfiles, nrows, CSV_OUT))


if __name__ == "__main__":
    main()
