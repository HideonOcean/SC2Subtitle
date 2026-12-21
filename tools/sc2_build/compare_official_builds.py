# -*- coding: utf-8 -*-
"""官英 / 官繁 两套发行版深度对比（2026-12-05）。

对比对象：
  package/Splinter Cell Pandora Tomorrow      官英（Steam 2025 重编译）
  package/Splinter Cell Pandora Tomorrow_CHT  官繁（2004 零售）

产出：
  temp/official_diff/01_files.txt            文件清单（相同/不同/单边）
  temp/official_diff/02_packages.txt         .u 导出名+类 差异（调用 ue2dump --exports）
  temp/official_diff/03_pe_summary.txt       DLL/EXE 的 PE 摘要
  temp/official_diff/04_pe_exports_imports.txt  DLL 导出/导入差异（已做 wchar_t 归一化）

注意：包内导出名解析交给 tool/ue2dump.exe（UELib），本脚本不自己实现 UE2 头部解析。
"""
import collections
import hashlib
import os
import struct
import subprocess
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
EN = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow")
CHT = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow_CHT")
OUT = os.path.join(ROOT, "temp", "official_diff")
UE2DUMP = os.path.join(ROOT, "tool", "ue2dump.exe")


def md5(path, block=1 << 20):
    h = hashlib.md5()
    with open(path, "rb") as f:
        while True:
            b = f.read(block)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def walk(root):
    out = {}
    for dp, dn, fn in os.walk(root):
        for f in fn:
            p = os.path.join(dp, f)
            rel = os.path.relpath(p, root).replace(os.sep, "/")
            out[rel] = (os.path.getsize(p), md5(p))
    return out


# ---------------- PE ----------------
def pe_info(path):
    try:
        import pefile
        pe = pefile.PE(path, fast_load=True)
        pe.parse_data_directories(directories=[
            pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_EXPORT"],
            pefile.DIRECTORY_ENTRY["IMAGE_DIRECTORY_ENTRY_IMPORT"],
        ])
        exp = []
        if hasattr(pe, "DIRECTORY_ENTRY_EXPORT"):
            exp = [e.name.decode("latin-1") if e.name else "ord#%d" % e.ordinal
                   for e in pe.DIRECTORY_ENTRY_EXPORT.symbols]
        imp = []
        if hasattr(pe, "DIRECTORY_ENTRY_IMPORT"):
            for m in pe.DIRECTORY_ENTRY_IMPORT:
                imp.append((m.dll.decode("latin-1"),
                            [i.name.decode("latin-1") if i.name else "ord#%d" % i.ordinal
                             for i in m.imports]))
        return {
            "timestamp": pe.FILE_HEADER.TimeDateStamp,
            "linker": "%d.%d" % (pe.OPTIONAL_HEADER.MajorLinkerVersion,
                                 pe.OPTIONAL_HEADER.MinorLinkerVersion),
            "machine": hex(pe.FILE_HEADER.Machine),
            "subsystem": pe.OPTIONAL_HEADER.Subsystem,
            "imagebase": hex(pe.OPTIONAL_HEADER.ImageBase),
            "exports": exp, "imports": imp,
            "size_of_code": pe.OPTIONAL_HEADER.SizeOfCode,
        }
    except Exception as e:
        return {"ok": False, "err": str(e)}


# ---------------- UE2 包（经 ue2dump） ----------------
def ue_exports(path):
    """返回 [(name, class)]；顺序=导出表顺序。"""
    r = subprocess.run([UE2DUMP, "--exports", path], capture_output=True,
                       text=True, encoding="utf-8", errors="replace")
    rows = []
    for line in (r.stdout or "").splitlines():
        if line and line[0].isdigit() and "\t" in line:
            a = line.split("\t")
            rows.append((a[1], a[2] if len(a) > 2 else ""))
    return rows


def norm_mangle(n):
    """把 VS 编译期差异归一到同一形式：wchar_t / 右值引用。"""
    return n.replace("_W", "G").replace("$$Q", "$$R")


def main():
    os.makedirs(OUT, exist_ok=True)
    a, b = walk(EN), walk(CHT)
    lines = []
    w = lines.append

    w("官英: %s  (%d 文件)" % (EN, len(a)))
    w("官繁: %s  (%d 文件，仅 system/)" % (CHT, len(b)))
    w("")
    w("=== 只在官英 ===")
    for k in sorted(set(a) - set(b)):
        w("  %-70s %10d" % (k, a[k][0]))
    w("")
    w("=== 只在官繁 ===")
    for k in sorted(set(b) - set(a)):
        w("  %-70s %10d" % (k, b[k][0]))
    w("")
    same = [k for k in sorted(set(a) & set(b)) if a[k] == b[k]]
    diff = [k for k in sorted(set(a) & set(b)) if a[k] != b[k]]
    w("=== 共有且逐字节相同 (%d) ===" % len(same))
    for k in same:
        w("  SAME %-65s %10d" % (k, a[k][0]))
    w("")
    w("=== 共有但不同 (%d) ===" % len(diff))
    for k in diff:
        w("  DIFF %-65s EN=%-10d CHT=%d" % (k, a[k][0], b[k][0]))
    open(os.path.join(OUT, "01_files.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("files: %d same, %d diff, %d only-EN, %d only-CHT"
          % (len(same), len(diff), len(set(a) - set(b)), len(set(b) - set(a))))

    # ---------------- system 下的 .u ----------------
    lines = []
    w = lines.append
    pkgs = sorted(set(os.path.splitext(f)[0]
                      for f in os.listdir(os.path.join(EN, "system")) if f.lower().endswith(".u"))
                  & set(os.path.splitext(f)[0]
                        for f in os.listdir(os.path.join(CHT, "system")) if f.lower().endswith(".u")))
    for p in pkgs:
        fa = os.path.join(EN, "system", p + ".u")
        fb = os.path.join(CHT, "system", p + ".u")
        ea, eb = ue_exports(fa), ue_exports(fb)
        ca, cb = collections.Counter(ea), collections.Counter(eb)
        only_c = cb - ca          # 官繁多
        only_e = ca - cb          # 官英多
        w("[%s]  官英导出 %d / 官繁导出 %d" % (p, len(ea), len(eb)))
        if not only_e and not only_c:
            w("  导出名+类 完全一致")
        else:
            if only_c:
                w("  仅官繁 (%d): %s" % (sum(only_c.values()),
                                       ", ".join("%s:%s" % k for k in sorted(only_c))))
            if only_e:
                w("  仅官英 (%d): %s" % (sum(only_e.values()),
                                       ", ".join("%s:%s" % k for k in sorted(only_e))))
        w("")
    open(os.path.join(OUT, "02_packages.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("packages -> 02_packages.txt")

    # ---------------- DLL / EXE 摘要 ----------------
    lines = []
    w = lines.append
    for tag, sd in (("EN", os.path.join(EN, "system")), ("CHT", os.path.join(CHT, "system"))):
        for f in sorted(os.listdir(sd)):
            if not f.lower().endswith((".dll", ".exe")):
                continue
            info = pe_info(os.path.join(sd, f))
            if not info.get("ok", True):
                w("%-4s %-24s PE-FAIL %s" % (tag, f, info["err"]))
                continue
            w("%-4s %-24s ts=%08X linker=%s machine=%s sub=%d base=%s code=%d exps=%d imps=%d/%d"
              % (tag, f, info["timestamp"], info["linker"], info["machine"],
                 info["subsystem"], info["imagebase"], info["size_of_code"],
                 len(info["exports"]), len(info["imports"]),
                 sum(len(x[1]) for x in info["imports"])))
    open(os.path.join(OUT, "03_pe_summary.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("pe summary -> 03_pe_summary.txt")

    # ---------------- 导出/导入差异（归一化） ----------------
    lines = []
    w = lines.append
    common = sorted(set(os.listdir(os.path.join(EN, "system")))
                    & set(os.listdir(os.path.join(CHT, "system"))))
    for f in common:
        if not f.lower().endswith((".dll", ".exe")):
            continue
        pa = os.path.join(EN, "system", f)
        pb = os.path.join(CHT, "system", f)
        if not (os.path.isfile(pa) and os.path.isfile(pb)):
            continue
        ea, eb = pe_info(pa), pe_info(pb)
        if ea.get("exports") is None or eb.get("exports") is None:
            continue
        sa = set(norm_mangle(x) for x in ea["exports"])
        sb = set(norm_mangle(x) for x in eb["exports"])
        if sa != sb:
            w("")
            w("[%s] EN exports=%d CHT exports=%d（已归一化 wchar_t/右值引用）"
              % (f, len(ea["exports"]), len(eb["exports"])))
            if sb - sa:
                w("  仅官繁: %s" % ", ".join(sorted(sb - sa)[:80]))
            if sa - sb:
                w("  仅官英: %s" % ", ".join(sorted(sa - sb)[:80]))
        ia = {d: set(n) for d, n in ea["imports"]}
        ib = {d: set(n) for d, n in eb["imports"]}
        for dll in sorted(set(ia) | set(ib)):
            if ia.get(dll, set()) != ib.get(dll, set()):
                w("")
                w("[%s] import %s" % (f, dll))
                oe = sorted(ia.get(dll, set()) - ib.get(dll, set()))
                oc = sorted(ib.get(dll, set()) - ia.get(dll, set()))
                if oe:
                    w("  仅官英引用: %s" % ", ".join(oe[:60]))
                if oc:
                    w("  仅官繁引用: %s" % ", ".join(oc[:60]))
    open(os.path.join(OUT, "04_pe_exports_imports.txt"), "w", encoding="utf-8").write("\n".join(lines) + "\n")
    print("pe detail -> 04_pe_exports_imports.txt")
    return 0


if __name__ == "__main__":
    sys.exit(main())
