# -*- coding: utf-8 -*-
"""组装 out/optional 下的两个可选包：WSF 兼容版、Goldberg。

WSF 包：
  - 以官方 release 包为基底（sha256 固定为 fe75...，对应源码 commit 2c176e1）；
  - 仅替换 scripts/SplinterCellPandoraTomorrow.WidescreenFix.asi 为本项目用
    同版本源码重编的兼容版（放宽装备名 HUD 匹配器，适配简中 16px CJK 字形）；
  - 其余 Xidi / UAL / DSOAL / GUI.u / 英文 int 保持 release 原样。

Goldberg 包：
  - 仅放 full/upc_r2_loader.dll（32 位游戏用），替换游戏原文件前需备份。

用法：python -I script/scpt_asi/pack_optional.py
"""
import hashlib
import os
import shutil
import sys
import zipfile

ROOT = os.environ.get("SC2_ROOT") or os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
WSF_ZIP = os.path.join(ROOT, "backup", "SplinterCellPandoraTomorrow.WidescreenFix.zip")
# 必须用 release 基线源码（commit 2c176e1）的工程编译；不能用 master 源码，
# master 的资源/模块布局已经变化。
WSF_ASI = os.path.join(ROOT, "temp", "wsf_release_src", "data",
                       "SplinterCellPandoraTomorrow.WidescreenFix", "system", "scripts",
                       "SplinterCellPandoraTomorrow.WidescreenFix.asi")
GOLDBERG_ZIP = os.path.join(ROOT, "backup", "Goldberg_r2_extended_v0.5.zip")
OUT = os.path.join(ROOT, "out", "optional")
WSF_OUT = os.path.join(OUT, "WSF")
GOLDBERG_OUT = os.path.join(OUT, "Goldberg")

WSF_SHA256 = "fe75d8ede326b16840cf6d307f317d751a3b416ab1096caa96e6627fc5efdff8"

WSF_README = """SCPT 宽屏补丁（WSF）· 简中兼容版

基于：ThirteenAG WidescreenFixesPack release (scpt, commit 2c176e1)
基线包 SHA-256：{base}
兼容版 ASI SHA-256：{asi}

改动
  - 仅重编 scripts/SplinterCellPandoraTomorrow.WidescreenFix.asi。
  - 放宽 HUD 装备名匹配器：原版按英文字体 14px 字形精确匹配 Y=423..437；
    简中补丁注入的 CJK 字形为 16px，且最长装备缩写（如“雷射指向型麦克风”）
    居中后会略向左超出 491。兼容版接受 Y=420..426 / Y2=435..442、X=470..610，
    使每个汉字都能跟着右侧 HUD 一起平移。
  - 放宽左上角剧情通讯框文字匹配器：超过 3 行的消息由 PixelScrollText 滚动，
    首行画在 Y=43-iPartialPixels（约 30..42）；兼容版把 Y 下界从 43 放宽到 27，
    避免滚动首行留在 4:3 的 X 位置。
  - Xidi、Ultimate ASI Loader、DSOAL、GUI.u、update/Localization 英文 int
    均保持 release 原样。
  - 兼容版 ASI 为本项目用同版本源码本地重编，未做数字签名；其余文件与官方
    release 逐字节一致（可用上方 SHA-256 核对）。

安装
  1. 备份游戏 system 目录。
  2. 将本目录的 system 覆盖到 <游戏>\\system\\。
  3. 再安装 SCPT 简中补丁（out/CHS）；安装 CHS 时跳过它自带的 dinput8.dll，
     保留本包的 Xidi。
  4. 若先装过 CHS，后装本包，本包的 WSF 英文 int 会覆盖 update 文本；
     请把 CHS 的 update/Localization/English 重新覆盖一次。

注意
  - 本包是可选的 WSF 兼容层，不包含简中文本/字库/字幕。
  - 原 WSF 由 ThirteenAG 开发（MIT License）；本包只重编了 ASI。
  - 如果切换关卡崩溃在 Echelon.dll+0x30DA0（AEPattern::execSpeech），该异常发生在
    脚本调用 Speech 之前，与本兼容 ASI 的 HUD 改动无关；可先把 EnableCheckpoints=0
    以隔离 WSF 检查点的延迟 SAVEGAME/LOADGAME 时序。
  - 如果不使用 WSF，只需安装 out/CHS。
"""

GOLDBERG_README = """SCPT Goldberg 可选包

来源：Goldberg_r2_extended_v0.5.zip / full/upc_r2_loader.dll
SHA-256：{sha}
适用：Steam 版 32 位 Splinter Cell: Pandora Tomorrow

用途
  - 替换游戏原版 upc_r2_loader.dll，绕过 Ubisoft Connect 覆盖层；
    适用于 Uplay 覆盖层导致启动/字幕自绘崩溃时的可选规避。

安装
  1. 备份 <游戏>\\system\\upc_r2_loader.dll。
  2. 将本目录 system\\upc_r2_loader.dll 覆盖到 <游戏>\\system\\。
  3. 启动游戏。

注意
  - Goldberg 是 Uplay 模拟器，Ubisoft 服务/成就/正版校验可能受影响。
  - 不需要时删除该 DLL 并还原备份即可。
  - 本包与 WSF/简中补丁的文件不冲突；是否安装由你决定。
"""


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def safe_extract(z, dest):
    dest = os.path.abspath(dest)
    for info in z.infolist():
        name = info.filename.replace("\\", "/")
        if name.startswith("/") or ".." in name.split("/"):
            raise RuntimeError("不安全的压缩包路径: " + info.filename)
        target = os.path.abspath(os.path.join(dest, *name.split("/")))
        if not (target == dest or target.startswith(dest + os.sep)):
            raise RuntimeError("越界路径: " + info.filename)
        if info.is_dir():
            os.makedirs(target, exist_ok=True)
            continue
        os.makedirs(os.path.dirname(target), exist_ok=True)
        with z.open(info) as src, open(target, "wb") as dst:
            shutil.copyfileobj(src, dst)


def build_wsf():
    base = sha256(WSF_ZIP)
    if base.lower() != WSF_SHA256:
        sys.exit("WSF 基线哈希不匹配：%s" % base)
    if not os.path.isfile(WSF_ASI):
        sys.exit("缺少重编 ASI：%s（先运行 MSBuild）" % WSF_ASI)
    if os.path.isdir(WSF_OUT):
        shutil.rmtree(WSF_OUT)
    os.makedirs(WSF_OUT, exist_ok=True)
    with zipfile.ZipFile(WSF_ZIP) as z:
        safe_extract(z, WSF_OUT)
    dst = os.path.join(WSF_OUT, "system", "scripts", "SplinterCellPandoraTomorrow.WidescreenFix.asi")
    shutil.copy2(WSF_ASI, dst)
    asi = sha256(dst)
    with open(os.path.join(WSF_OUT, "兼容说明.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(WSF_README.format(base=base, asi=asi))
    print("WSF  -> %s (asi %d B, sha256 %s)" % (WSF_OUT, os.path.getsize(dst), asi))
    return asi


def build_goldberg():
    if os.path.isdir(GOLDBERG_OUT):
        shutil.rmtree(GOLDBERG_OUT)
    os.makedirs(os.path.join(GOLDBERG_OUT, "system"), exist_ok=True)
    with zipfile.ZipFile(GOLDBERG_ZIP) as z:
        name = "full/upc_r2_loader.dll"
        with z.open(name) as src, open(os.path.join(GOLDBERG_OUT, "system", "upc_r2_loader.dll"), "wb") as dst:
            shutil.copyfileobj(src, dst)
    dll = os.path.join(GOLDBERG_OUT, "system", "upc_r2_loader.dll")
    digest = sha256(dll)
    with open(os.path.join(GOLDBERG_OUT, "安装说明.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write(GOLDBERG_README.format(sha=digest))
    print("Goldberg -> %s (dll %d B, sha256 %s)" % (GOLDBERG_OUT, os.path.getsize(dll), digest))


def main():
    os.makedirs(OUT, exist_ok=True)
    build_wsf()
    build_goldberg()
    with open(os.path.join(OUT, "README.txt"), "w", encoding="utf-8", newline="\r\n") as f:
        f.write("可选组件（不影响 out/CHS 主发布包）\n\n"
                "WSF\\       宽屏补丁简中兼容版（官方 release 基底 + 重编 ASI）\n"
                "Goldberg\\  可选 Uplay 覆盖层规避 DLL\n\n"
                "主发布包仍在 out\\CHS。先装 WSF，再装 CHS；安装 CHS 时跳过 dinput8.dll。\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())
