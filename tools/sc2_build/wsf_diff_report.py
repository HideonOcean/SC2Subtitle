# -*- coding: utf-8 -*-
"""生成 WSF 四个文本文件与官方英文的差异报告。

输出：localization/csv/wsf/diff_report.txt
"""
import os

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WSF = os.path.join(ROOT, "package", "ref", "wsf", "ENG")
EN = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow", "system", "Localization", "English")
OUT = os.path.join(ROOT, "localization", "csv", "wsf", "diff_report.txt")


def dec(b):
    if b[:2] == b"\xff\xfe":
        return b[2:].decode("utf-16-le", "ignore")
    if b[:2] == b"\xfe\xff":
        return b[2:].decode("utf-16-be", "ignore")
    for e in ("utf-8-sig", "cp1252", "latin-1"):
        try:
            return b.decode(e)
        except UnicodeDecodeError:
            pass
    return b.decode("utf-8", "replace")


def parse(p):
    sec = None
    rows = []
    for i, line in enumerate(dec(open(p, "rb").read()).splitlines(), 1):
        s = line.strip()
        if not s or s.startswith(";"):
            continue
        if s.startswith("[") and s.endswith("]"):
            sec = s[1:-1]
            continue
        if "=" in s and sec is not None:
            k, v = s.split("=", 1)
            rows.append((sec, k.strip(), v, i))
    return rows


def main():
    out = []
    out.append("WSF vs 官方英文 .int 差异报告\n")
    out.append("说明：按 (Section,Key) 比较；重复键在两边都保留并单独列出。\n\n")
    for name in sorted(os.listdir(WSF)):
        if not name.lower().endswith(".int"):
            continue
        wrows = parse(os.path.join(WSF, name))
        erows = parse(os.path.join(EN, name)) if os.path.isfile(os.path.join(EN, name)) else []
        wmap = {}
        for s, k, v, _ in wrows:
            wmap.setdefault((s, k), []).append(v)
        emap = {}
        for s, k, v, _ in erows:
            emap.setdefault((s, k), []).append(v)
        added = [k for k in wmap if k not in emap]
        removed = [k for k in emap if k not in wmap]
        changed = [k for k in wmap if k in emap and wmap[k] != emap[k]]
        wdup = {k: v for k, v in wmap.items() if len(v) > 1}
        edup = {k: v for k, v in emap.items() if len(v) > 1}
        out.append("== %s ==\n" % name)
        out.append("WSF 行数=%d 唯一键=%d；官方英文 行数=%d 唯一键=%d\n"
                   % (len(wrows), len(wmap), len(erows), len(emap)))
        out.append("新增键=%d 删除键=%d 值不同键=%d\n" % (len(added), len(removed), len(changed)))
        if added:
            out.append("新增：\n")
            for k in sorted(added):
                out.append("  [%s].%s = %s\n" % (k[0], k[1], " | ".join(wmap[k])))
        if removed:
            out.append("删除：\n")
            for k in sorted(removed):
                out.append("  [%s].%s\n" % k)
        if wdup:
            out.append("WSF 重复键：\n")
            for k, vs in sorted(wdup.items()):
                out.append("  [%s].%s x%d = %s\n" % (k[0], k[1], len(vs), " | ".join(vs)))
        if edup:
            out.append("官方英文重复键：\n")
            for k, vs in sorted(edup.items()):
                out.append("  [%s].%s x%d = %s\n" % (k[0], k[1], len(vs), " | ".join(vs)))
        if changed:
            out.append("值不同的键（全部见 csv/wsf/%s.csv）：\n" % os.path.splitext(name)[0])
            for k in sorted(changed)[:20]:
                out.append("  [%s].%s: %s -> %s\n" % (k[0], k[1], " | ".join(emap[k]), " | ".join(wmap[k])))
            if len(changed) > 20:
                out.append("  ...（其余 %d 条）\n" % (len(changed) - 20))
        out.append("\n")
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    open(OUT, "w", encoding="utf-8", newline="\n").write("".join(out))
    print("report ->", OUT)


if __name__ == "__main__":
    main()
