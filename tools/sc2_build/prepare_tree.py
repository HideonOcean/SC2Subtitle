# -*- coding: utf-8 -*-
"""搭建 SCPT 重编译树 tool/SC2_CHS_Attempt（模仿 SCSC/tool/SC ENG Attempt）。

来源：
  源码  package/ref/sc2_source_patch/<Pkg>/*.uc      官方繁中 .u 内嵌 ScriptText（613 个真源码 + 872 个反编译回退）
  System package/ref/sc2_hanhua_ref/system/*          2004 官方繁中 DLL/.u/.int/ini
  资源  package/Splinter Cell Pandora Tomorrow/data/*
"""
import os
import re
import shutil
import subprocess
import sys

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(ROOT, "temp", "sc2_source_patch")
SYS_REF = os.path.join(ROOT, "temp", "sc2_hanhua_ref", "system")
TOOLS = os.path.join(ROOT, "tool", "system")
TREE = os.path.join(ROOT, "tool", "SC2_CHS_Attempt")
PKG_ROOT = os.path.join(ROOT, "package", "Splinter Cell Pandora Tomorrow")
TXT = os.path.join(ROOT, "localization", "txt", "CHS")
FONT = "ChangBanDianSong 12"
HEIGHT = "12"

PACKAGES = ["Core", "Engine", "Editor", "GUI", "UWindow", "UDebugMenu",
            "Echelon", "EchelonCharacter", "EchelonEffect", "EchelonGameObject",
            "EchelonHUD", "EchelonIngredient", "EchelonPattern"]

ASSETS = {
    "Textures": os.path.join(PKG_ROOT, "data", "Textures"),
    "Sounds": os.path.join(PKG_ROOT, "data", "Sounds"),
    "staticmeshes": os.path.join(PKG_ROOT, "data", "Staticmeshes"),
    "animations": os.path.join(PKG_ROOT, "data", "Animations"),
    "maps": os.path.join(PKG_ROOT, "data", "Maps"),
    "LIPSYNCH": os.path.join(PKG_ROOT, "data", "Lipsynch"),
    "Videos": os.path.join(PKG_ROOT, "Videos"),
}

ARRAY_RE = re.compile(r"^[ \t]*[A-Za-z_][A-Za-z0-9_]*=[ \t]*/\* Array type was not detected\. \*/[ \t]*\r?\n", re.M)

CANVAS_OLD_RE = re.compile(
    r"// Zhang Jian: Chinese version start.*?// Zhang Jian: Chinese version end",
    re.S)


def font_line(name, h):
    return (f'\t#exec new TrueTypeFontFactory Name={name} FontName="{FONT}" '
            f'Height={h} AntiAlias=1 CharactersPerPage=128 '
            f'Path=..\\System\\Localization\\English Wildcard=*.int')


def patch_canvas(path):
    text = open(path, "r", encoding="utf-8", errors="replace").read()
    block = "\r\n".join([
        "// Zhang Jian: Chinese version start (SC2 CHS rebuild)",
        font_line("ETextFont", HEIGHT),
        font_line("ETitleFont", HEIGHT),
        font_line("ETitleBoldFont", HEIGHT),
        font_line("EHUDFont", HEIGHT),
        '\t#exec new TrueTypeFontFactory Name=Verdana FontName="Verdana" Height=12 AntiAlias=1 CharactersPerPage=64',
        "// Zhang Jian: Chinese version end",
    ])
    if CANVAS_OLD_RE.search(text):
        text = CANVAS_OLD_RE.sub(lambda m: block, text, count=1)
    else:
        sys.exit("Canvas.uc 未找到 Zhang Jian 区块：" + path)
    open(path, "w", encoding="utf-8", newline="\r\n").write(text)


def patch_hud_conditionals(path):
    text = open(path, "r", encoding="utf-8", errors="replace").read()
    # 去掉 #IfnDefChinese ... #EndIf（非中文日志）
    text = re.sub(r"#If[nN]DefChinese.*?#EndIf", "", text, flags=re.S | re.I)
    # 中文块无条件保留
    text = re.sub(r"#IfDefChinese\s*", "", text, flags=re.I)
    text = re.sub(r"#EndIf\s*", "", text, flags=re.I)
    open(path, "w", encoding="utf-8", newline="\r\n").write(text)


def copy_sources():
    for pkg in PACKAGES:
        src = os.path.join(SRC, pkg)
        dst = os.path.join(TREE, pkg, "Classes")
        os.makedirs(dst, exist_ok=True)
        os.makedirs(os.path.join(TREE, pkg, "Inc"), exist_ok=True)
        n = 0
        for name in sorted(os.listdir(src)):
            if not name.endswith(".uc"):
                continue
            raw = open(os.path.join(src, name), "rb").read().decode("utf-8", "replace")
            raw = ARRAY_RE.sub("", raw)
            raw = raw.replace("\r\n", "\n").replace("\r", "\n").replace("\n", "\r\n")
            open(os.path.join(dst, name), "w", encoding="utf-8", newline="").write(raw)
            n += 1
        print(f"  {pkg}: {n} .uc")
    patch_canvas(os.path.join(TREE, "Engine", "Classes", "Canvas.uc"))
    patch_hud_conditionals(os.path.join(TREE, "EchelonHUD", "Classes", "EchelonMainHUD.uc"))


def copy_system():
    dst = os.path.join(TREE, "System")
    os.makedirs(dst, exist_ok=True)
    n = 0
    for name in os.listdir(SYS_REF):
        s = os.path.join(SYS_REF, name)
        if os.path.isfile(s):
            shutil.copy2(s, os.path.join(dst, name))
            n += 1
    for name in ("UCC.exe", "Editor.dll", "Editor.int"):
        shutil.copy2(os.path.join(TOOLS, name), os.path.join(dst, name))
    # 官方繁中 13 个包的备份（编译会删 System 里的 .u）
    bak = os.path.join(ROOT, "backup", "SCPT_official_CHT_20261124")
    os.makedirs(bak, exist_ok=True)
    for pkg in PACKAGES:
        u = os.path.join(dst, pkg + ".u")
        if os.path.exists(u):
            shutil.copy2(u, os.path.join(bak, pkg + ".u"))
    print(f"  System: {n} 个文件；官方 .u 备份 -> {bak}")

    loc = os.path.join(dst, "Localization", "English")
    os.makedirs(loc, exist_ok=True)
    for name in os.listdir(TXT):
        if name.lower().endswith(".int"):
            shutil.copy2(os.path.join(TXT, name), os.path.join(loc, name))
    print(f"  LOCALIZATION/English: {len([x for x in os.listdir(loc) if x.lower().endswith('.int')])} 个 .int")


def make_links():
    for link, target in ASSETS.items():
        p = os.path.join(TREE, link)
        if os.path.exists(p):
            continue
        if not os.path.isdir(target):
            print("  [skip] 资源目录不存在:", target)
            continue
        r = subprocess.run(["cmd", "/c", "mklink", "/J", p, target],
                           capture_output=True, text=True)
        print(f"  {link} -> {target}: {'OK' if r.returncode == 0 else r.stderr.strip()}")


def main():
    os.makedirs(TREE, exist_ok=True)
    print("复制源码：")
    copy_sources()
    print("复制 System：")
    copy_system()
    print("资源联接：")
    make_links()
    print("完成：", TREE)


if __name__ == "__main__":
    main()
