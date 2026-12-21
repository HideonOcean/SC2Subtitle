# -*- coding: utf-8 -*-
"""SCPT .int 读写与 CSV 工具（供 prepare_text / csv_to_txt 共用）。

.int：UTF-16LE+BOM 优先，兼容 UTF-8/ANSI；保留“段→键顺序”。
CSV：每行 `[Section].Key,English,中文`，换行转义为字面 `\\n`（与 SCSC 一致）。
"""
import csv
import os


def decode(raw):
    if raw[:2] == b"\xff\xfe":
        return raw[2:].decode("utf-16-le", "ignore"), True
    if raw[:2] == b"\xfe\xff":
        return raw[2:].decode("utf-16-be", "ignore"), False
    for enc in ("utf-8-sig", "cp1252", "latin-1"):
        try:
            return raw.decode(enc), False
        except UnicodeDecodeError:
            pass
    return raw.decode("utf-8", "replace"), False


def read_int(path):
    text, utf16 = decode(open(path, "rb").read())
    sec = None
    out = []  # (section, key, value)
    for line in text.splitlines():
        s = line.strip()
        if not s or s.startswith(";"):
            continue
        if s.startswith("[") and s.endswith("]"):
            sec = s[1:-1]
            continue
        if "=" in s and sec is not None:
            k, v = s.split("=", 1)
            out.append((sec, k.strip(), v))
    return out, utf16


def write_int(path, rows, utf16=True):
    out = []
    sec = None
    for s, k, v in rows:
        if s != sec:
            out.append("")
            out.append("[%s]" % s)
            sec = s
        out.append("%s=%s" % (k, v))
    text = "\r\n".join(out).strip("\r\n") + "\r\n"
    data = text.encode("utf-16-le" if utf16 else "utf-8")
    open(path, "wb").write((b"\xff\xfe" if utf16 else b"") + data)


def esc(s):
    return s.replace("\r", "").replace("\n", "\\n")


def unesc(s):
    return s.replace("\\n", "\n")


def read_csv(path):
    rows = []
    with open(path, encoding="utf-8-sig", newline="") as f:
        for r in csv.reader(f):
            if len(r) >= 3 and r[0].startswith("["):
                rows.append((r[0], r[1], r[2], r[3] if len(r) > 3 else ""))
    return rows


def write_csv(path, rows, header=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8-sig", newline="") as f:
        w = csv.writer(f)
        if header:
            w.writerow(header)
        for r in rows:
            w.writerow([esc(x) for x in r])
