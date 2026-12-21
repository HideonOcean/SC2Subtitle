// SCPT（细胞分裂2）UnrealScript 解包器 —— 基于 UE Explorer 1.6.2 的 Eliot.UELib
// 用法：
//   ue2dump <包.u> <输出目录> [NTL文件]      解出该包全部 UClass 到 <输出目录>\<类名>.uc
//   ue2dump --ntl <输出.ntl> <包.u>...       从包内 native 函数声明生成 native token 表
//   ue2dump --natives <包.u>...              列出 native token 与名称（排查 __NFUN_ 用）
// 编译：script\ue2dump\build.bat；一键全量：script\ue2dump\dump_all.bat
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UELib;
using UELib.Core;

internal static class Ue2Dump
{
    private static int Main(string[] args)
    {
        if (args.Length == 0)
        {
            Console.WriteLine("usage:");
            Console.WriteLine("  ue2dump <package.u> <outdir> [ntl]      decompile all classes to .uc");
            Console.WriteLine("  ue2dump --ntl <out.ntl> <package.u>...  build native table from packages");
            Console.WriteLine("  ue2dump --natives <package.u>...        list native functions");
            return 1;
        }

        try
        {
            if (args[0] == "--ntl") return BuildNtl(args);
            if (args[0] == "--natives") return ListNatives(args);
            if (args[0] == "--scripttext") return DumpScriptText(args);
            if (args[0] == "--fonts") return ListFonts(args);
            if (args[0] == "--fontchars") return DumpFontChars(args);
            if (args[0] == "--fontpages") return FontPages(args);
            if (args[0] == "--fontdump") return FontDump(args);
            if (args[0] == "--fontraw") return FontRaw(args);
            if (args[0] == "--exports") return ListExports(args);
            if (args[0] == "--sizes") return ListSizes(args);
            if (args[0] == "--texinfo") return TextureInfo(args);
            if (args[0] == "--props") return DumpObjectProps(args);
            if (args[0] == "--sounds") return ListSoundProps(args);
            return DumpPackage(args);
        }
        catch (Exception e)
        {
            Console.WriteLine("FATAL: " + e);
            return 2;
        }
    }

    private static UnrealPackage Load(string path, string ntlPath)
    {
        var stream = new UPackageStream(path, FileMode.Open, FileAccess.Read);
        var package = new UnrealPackage(stream);
        package.Deserialize();
        if (!string.IsNullOrEmpty(ntlPath) && File.Exists(ntlPath))
        {
            package.NTLPackage = new NativesTablePackage();
            using (var ntl = File.OpenRead(ntlPath))
                package.NTLPackage.Deserialize(ntl);
        }
        package.InitializePackage(UnrealPackage.InitFlags.All);
        return package;
    }

    private static IEnumerable<UFunction> NativeFunctions(UnrealPackage p)
    {
        return p.Objects.OfType<UFunction>().Where(f => f.NativeToken != 0);
    }

    // --exports <package>: 按导出表顺序列出 index<TAB>name<TAB>class
    // --sounds <package>: 逐个 Sound 导出打印其属性（找 文件/偏移/长度 这类字段）
    private static int ListSoundProps(string[] args)
    {
        for (int a = 1; a < args.Length; ++a)
        {
            var p = Load(args[a], null);
            Console.WriteLine("# " + System.IO.Path.GetFileName(args[a]));
            int n = 0;
            foreach (var o in p.Objects)
            {
                if (o == null || o.Class == null || o.Class.Name != "Sound") continue;
                Console.Write(o.Name);
                try
                {
                    foreach (var prop in o.Properties)
                    {
                        string pn = "?", v = "?";
                        try { pn = prop.Name; } catch { }
                        try { v = prop.ToString(); } catch { }
                        Console.Write(" | " + pn + "=" + v);
                    }
                }
                catch (Exception ex) { Console.Write(" [props err " + ex.GetType().Name + "]"); }
                Console.WriteLine();
                if (++n >= 6) break;
            }
        }
        return 0;
    }

    private static int ListExports(string[] args)
    {
        for (int a = 1; a < args.Length; ++a)
        {
            var p = Load(args[a], null);
            Console.WriteLine("# " + System.IO.Path.GetFileName(args[a]));
            int i = 0;
            foreach (var o in p.Objects)
            {
                if (o == null || o.ExportTable == null) { ++i; continue; }
                Console.WriteLine("{0}	{1}	{2}", i, o.Name, o.Class != null ? o.Class.Name : "?");
                ++i;
            }
        }
        return 0;
    }

    // --sizes <package>...: 列出每个导出对象的 serial size / offset
    private static int ListSizes(string[] args)
    {
        for (int a = 1; a < args.Length; ++a)
        {
            var p = Load(args[a], null);
            Console.WriteLine("# " + System.IO.Path.GetFileName(args[a]));
            int i = 0;
            foreach (var o in p.Objects)
            {
                if (o == null || o.ExportTable == null) { ++i; continue; }
                Console.WriteLine("{0}\t{1}\t{2}\t{3}\t{4}", i, o.Name,
                    o.Class != null ? o.Class.Name : "?",
                    o.ExportTable.SerialSize, o.ExportTable.SerialOffset);
                ++i;
            }
        }
        return 0;
    }

    // --props <package> <objectName>: 打印该对象序列化的属性（名称<TAB>类型<TAB>值）
    private static int DumpObjectProps(string[] args)
    {
        if (args.Length < 3) { Console.WriteLine("<package.u> <objectName>"); return 1; }
        var p = Load(args[1], null);
        foreach (var o in p.Objects)
        {
            if (o == null || o.ExportTable == null || o.Name != args[2]) continue;
            Console.WriteLine("# {0} ({1})", o.Name, o.Class != null ? o.Class.Name : "?");
            try
            {
                foreach (var prop in o.Properties)
                {
                    string pn = prop.Name, pt = "?", v = "?";
                    try { pt = prop.GetType().Name; } catch { }
                    try { v = prop.ToString(); } catch { }
                    Console.WriteLine("{0}\t{1}\t{2}", pn, pt, v);
                }
            }
            catch (Exception ex) { Console.WriteLine("PROPS-ERR " + ex.Message); }
        }
        return 0;
    }

    // --texinfo <package>...: 列出 UTexture 的 Format / Palette / Mips（宽高、数据长度）
    private static int TextureInfo(string[] args)
    {
        for (int a = 1; a < args.Length; ++a)
        {
            var p = Load(args[a], null);
            Console.WriteLine("== " + System.IO.Path.GetFileName(args[a]));
            foreach (var o in p.Objects)
            {
                if (o == null || o.ExportTable == null) continue;
                if (o.Class == null || o.Class.Name != "Texture") continue;
                object fmt = Prop(o, "Format");
                object pal = Prop(o, "Palette");
                // 反射补齐基类字段（UELib 的属性表在 SCPT 上常解析失败）
                foreach (var fi in o.GetType().GetFields(System.Reflection.BindingFlags.Public |
                         System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance |
                         System.Reflection.BindingFlags.FlattenHierarchy))
                {
                    string fn = fi.Name.ToLowerInvariant();
                    if (!(fn.Contains("size") || fn.Contains("format") || fn.Contains("mip") || fn.Contains("palette"))) continue;
                    object fv = null;
                    try { fv = fi.GetValue(o); } catch { }
                    if (fv == null) continue;
                    Console.WriteLine("   field {0} = {1}", fi.Name, fv);
                }
                string palName = "?";
                var po = pal as UELib.Core.UObject;
                if (po != null) palName = po.Name;
                else if (pal != null) palName = pal.ToString();
                Console.WriteLine("{0}\tfmt={1}\tpalette={2}", o.Name, fmt, palName);
                object mips = Prop(o, "Mips");
                var en = mips as System.Collections.IEnumerable;
                if (en == null) { Console.WriteLine("   mips=? ({0})", mips == null ? "null" : mips.GetType().Name); continue; }
                int mi = 0;
                foreach (var m in en)
                {
                    object u = Prop(m, "USize"), v = Prop(m, "VSize"),
                           ub = Prop(m, "UBits"), vb = Prop(m, "VBits"), dat = Prop(m, "Data");
                    int len = -1;
                    if (dat != null)
                    {
                        object dl = Prop(dat, "Length");
                        if (dl != null) len = Convert.ToInt32(dl);
                        else { var da = dat as Array; if (da != null) len = da.Length; }
                    }
                    Console.WriteLine("   mip{0}\t{1}x{2}\tUBits={3} VBits={4}\tdata={5}",
                        mi++, u, v, ub, vb, len);
                }
            }
        }
        return 0;
    }

    private static int ListNatives(string[] args)
    {
        for (int i = 1; i < args.Length; i++)
        {
            var p = Load(args[i], null);
            Console.WriteLine("== " + Path.GetFileName(args[i]));
            foreach (var f in NativeFunctions(p).OrderBy(f => f.NativeToken))
                Console.WriteLine("{0}\t{1}\t{2}", f.NativeToken, f.FriendlyName, f.IsOperator() ? "op" : "fn");
        }
        return 0;
    }

    private static int BuildNtl(string[] args)
    {
        if (args.Length < 3) { Console.WriteLine("--ntl <out.ntl> <pkg...>"); return 1; }
        var outPath = args[1];
        var map = new Dictionary<ushort, NativeTableItem>();
        var conflicts = new List<string>();
        foreach (var pkgPath in args.Skip(2))
        {
            var p = Load(pkgPath, null);
            foreach (var f in NativeFunctions(p))
            {
                var item = new NativeTableItem(f);
                NativeTableItem existing;
                if (map.TryGetValue(f.NativeToken, out existing))
                {
                    if (existing.Name != item.Name)
                        conflicts.Add(string.Format("token {0}: {1} ({2}) vs {3} ({4})",
                            f.NativeToken, existing.Name, "earlier", item.Name, Path.GetFileName(pkgPath)));
                    continue;
                }
                map[f.NativeToken] = item;
            }
        }
        var pkg = new NativesTablePackage { NativeTableList = map.Values.OrderBy(i => i.ByteToken).ToList() };
        using (var fs = File.Create(outPath))
            pkg.Serialize(fs);
        Console.WriteLine("Wrote {0} entries to {1}", pkg.NativeTableList.Count, outPath);
        if (conflicts.Count > 0)
        {
            Console.WriteLine("CONFLICTS ({0}):", conflicts.Count);
            foreach (var c in conflicts.Take(50)) Console.WriteLine("  " + c);
        }
        return 0;
    }

    // 把 UFont.CharRemap 的 Unicode 键导出为字符集文件，用于与 .int 文本做覆盖率比对。
    private static int DumpFontChars(string[] args)
    {
        if (args.Length < 3) { Console.WriteLine("--fontchars <outdir> <pkg.u>..."); return 1; }
        var outDir = args[1];
        Directory.CreateDirectory(outDir);
        foreach (var pkgPath in args.Skip(2))
        {
            var p = Load(pkgPath, null);
            var pkgName = Path.GetFileNameWithoutExtension(pkgPath);
            foreach (var f in p.Objects.OfType<UELib.Engine.UFont>())
            {
                try { if (f.Characters == null) f.Load(); } catch { }
                var sb = new System.Text.StringBuilder();
                int count = 0;
                if (f.CharRemap != null)
                {
                    foreach (var kv in f.CharRemap)
                    {
                        sb.Append((char)kv.Key);
                        count++;
                    }
                }
                File.WriteAllText(Path.Combine(outDir, pkgName + "_" + f.Name + ".txt"), sb.ToString(),
                    new System.Text.UTF8Encoding(false));
                int rc = -1;
                if (f.CharRemap != null)
                {
                    var ct = f.CharRemap.GetType();
                    var cp = ct.GetProperty("Count", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance | System.Reflection.BindingFlags.Public);
                    if (cp != null) rc = Convert.ToInt32(cp.GetValue(f.CharRemap, null));
                    else
                    {
                        var cf = ct.GetField("Count", System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance);
                        if (cf != null) rc = Convert.ToInt32(cf.GetValue(f.CharRemap));
                    }
                }
                Console.WriteLine("FONTCHARS {0}/{1}: {2} chars (remap {3})", pkgName, f.Name, count,
                    f.CharRemap == null ? "null" : rc.ToString());
            }
        }
        return 0;
    }



    // 把每个 UFont 的导出原始字节落盘（含属性、Pages、字形表、remap），便于离线解析包内布局。
    private static int FontRaw(string[] args)
    {
        if (args.Length < 3) { Console.WriteLine("--fontraw <outdir> <pkg.u>..."); return 1; }
        var outRoot = args[1];
        Directory.CreateDirectory(outRoot);
        foreach (var pkgPath in args.Skip(2))
        {
            var p = Load(pkgPath, null);
            var pkgName = Path.GetFileNameWithoutExtension(pkgPath);
            var bytes = File.ReadAllBytes(pkgPath);
            foreach (var f in p.Objects.OfType<UELib.Engine.UFont>())
            {
                object et = Prop(f, "ExportTable");
                long off = Convert.ToInt64(Prop(et, "SerialOffset") ?? 0);
                long size = Convert.ToInt64(Prop(et, "SerialSize") ?? 0);
                if (size <= 0 || off + size > bytes.Length) { Console.WriteLine("skip {0}", f.Name); continue; }
                var buf = new byte[size];
                Array.Copy(bytes, off, buf, 0, size);
                var path = Path.Combine(outRoot, pkgName + "_" + f.Name + ".bin");
                File.WriteAllBytes(path, buf);
                Console.WriteLine("FONTRAW {0}\toff=0x{1:X}\tsize={2}", f.Name, off, size);
            }
        }
        return 0;
    }
    private static string SafeStr(Func<object> f)
    {
        try { var v = f(); return v == null ? "null" : v.ToString(); } catch (Exception e) { return "<err " + e.GetType().Name + ">"; }
    }

    // 把每个 UFont 的字形表/重映射/每页纹理的 mip 与调色板落盘，用于分析中文包的字形存储形式。
    private static int FontDump(string[] args)
    {
        if (args.Length < 3) { Console.WriteLine("--fontdump <outdir> <pkg.u>..."); return 1; }
        var outRoot = args[1];
        Directory.CreateDirectory(outRoot);
        foreach (var pkgPath in args.Skip(2))
        {
            var p = Load(pkgPath, null);
            var pkgName = Path.GetFileNameWithoutExtension(pkgPath);
            foreach (var f in p.Objects.OfType<UELib.Engine.UFont>())
            {
                var fdir = Path.Combine(outRoot, pkgName + "_" + f.Name);
                Directory.CreateDirectory(fdir);
                try { if (f.Characters == null) f.Load(); } catch { }
                var sb = new System.Text.StringBuilder("idx\tstartU\tstartV\tusize\tvsize\n");
                if (f.Characters != null)
                {
                    int i = 0;
                    foreach (var c in f.Characters)
                    {
                        sb.AppendFormat("{0}\t{1}\t{2}\t{3}\t{4}\n", i++,
                            Prop(c, "StartU") ?? Prop(c, "Value") ?? 0,
                            Prop(c, "StartV") ?? 0, Prop(c, "USize") ?? 0, Prop(c, "VSize") ?? 0);
                    }
                }
                File.WriteAllText(Path.Combine(fdir, "chars.tsv"), sb.ToString(), new System.Text.UTF8Encoding(false));
                if (f.CharRemap != null)
                {
                    var rb = new System.Text.StringBuilder("cp\tglyph\n");
                    foreach (var kvObj in (System.Collections.IEnumerable)f.CharRemap)
                    {
                        var kt = kvObj.GetType();
                        int kk = Convert.ToInt32(kt.GetProperty("Key").GetValue(kvObj, null));
                        int vv = Convert.ToInt32(kt.GetProperty("Value").GetValue(kvObj, null));
                        rb.AppendFormat("{0:x4}\t{1}\n", kk, vv);
                    }
                    File.WriteAllText(Path.Combine(fdir, "remap.tsv"), rb.ToString(), new System.Text.UTF8Encoding(false));
                }
                int pi = 0;
                if (f.Textures != null)
                {
                    foreach (var t in f.Textures)
                    {
                        try { t.Load(); } catch { }
                        try { var sd = t.GetType().GetProperty("ShouldDeserializeOnDemand", System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance); if (sd != null && sd.CanWrite) sd.SetValue(t, false, null); } catch { }
                        try { var dm = t.GetType().GetMethod("Deserialize", System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.NonPublic | System.Reflection.BindingFlags.Instance); if (dm != null) dm.Invoke(t, null); } catch { }
                        var mb = new System.Text.StringBuilder();
                        mb.AppendFormat("name={0}\nformat={1}\n", Prop(t, "Name"), Prop(t, "Format"));
                        foreach (var pr in t.GetType().GetProperties(System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance))
                            mb.AppendFormat("prop {0} = {1}\n", pr.Name, SafeStr(delegate { return pr.GetValue(t, null); }));
                        var mips = Prop(t, "Mips") as System.Collections.IEnumerable;
                        int mi = 0;
                        if (mips != null)
                        {
                            foreach (var m in mips)
                            {
                                int w = Convert.ToInt32(Prop(m, "Width") ?? 0), h = Convert.ToInt32(Prop(m, "Height") ?? 0);
                                var data = Prop(m, "Data") as byte[];
                                bool comp = Convert.ToBoolean(Prop(m, "Compressed") ?? false);
                                mb.AppendFormat("mip{0} {1}x{2} bytes={3} compressed={4}\n", mi, w, h, data == null ? -1 : data.Length, comp);
                                if (data != null) File.WriteAllBytes(Path.Combine(fdir, string.Format("page{0}_m{1}.bin", pi, mi)), data);
                                mi++;
                            }
                        }
                        var pal = Prop(t, "Palette") as byte[];
                        if (pal != null) File.WriteAllBytes(Path.Combine(fdir, string.Format("page{0}_pal.bin", pi)), pal);
                        File.WriteAllText(Path.Combine(fdir, string.Format("page{0}_meta.txt", pi)), mb.ToString(), new System.Text.UTF8Encoding(false));
                        pi++;
                    }
                }
                Console.WriteLine("FONTDIR {0}\tchars={1}\tpages={2}", fdir, f.Characters != null ? f.Characters.Count : -1, pi);
            }
        }
        return 0;
    }
    private static object Prop(object o, string name)
    {
        if (o == null) return null;
        var t = o.GetType();
        var p = t.GetProperty(name, System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance);
        if (p != null) return p.GetValue(o, null);
        var f = t.GetField(name, System.Reflection.BindingFlags.Public | System.Reflection.BindingFlags.Instance);
        return f != null ? f.GetValue(o) : null;
    }

    // 列出 UFont 的每一页纹理：尺寸/格式/mip 数/导出偏移，用于判断能否原地改字体数据。
    private static int FontPages(string[] args)
    {
        for (int i = 1; i < args.Length; i++)
        {
            var p = Load(args[i], null);
            Console.WriteLine("== " + Path.GetFileName(args[i]));
            foreach (var f in p.Objects.OfType<UELib.Engine.UFont>())
            {
                try { if (f.Characters == null) f.Load(); } catch { }
                Console.WriteLine("FONT {0} pages={1} chars={2} remapped={3}",
                    f.Name, f.Textures != null ? f.Textures.Count : -1,
                    f.Characters != null ? f.Characters.Count : -1, f.IsRemapped);
                if (f.Characters != null && f.Characters.Count > 0)
                {
                    for (int k = 0; k < Math.Min(3, f.Characters.Count); ++k)
                    {
                        var c = f.Characters[k];
                        Console.WriteLine("   char[{0}] V={1} U={2} USize={3} VSize={4}",
                            k, Prop(c, "Value") ?? Prop(c, "StartU"), Prop(c, "StartV"),
                            Prop(c, "USize"), Prop(c, "VSize"));
                    }
                }
                if (f.Textures == null) continue;
                foreach (var t in f.Textures)
                {
                    object et = Prop(t, "ExportTable");
                    var off = Prop(et, "SerialOffset") ?? Prop(et, "Offset");
                    var size = Prop(et, "SerialSize") ?? Prop(et, "Size");
                    var mips = Prop(t, "Mips") as System.Collections.IEnumerable;
                    string mipDesc = "";
                    int mipIdx = 0;
                    if (mips != null)
                        foreach (var m in mips)
                        {
                            var w = Prop(m, "Width"); var h = Prop(m, "Height"); var d = Prop(m, "Data");
                            int len = d is Array ? ((Array)d).Length : -1;
                            mipDesc += string.Format(" [m{0} {1}x{2} {3}B]", mipIdx++, w, h, len);
                        }
                    Console.WriteLine("   page {0}: fmt={1}{2} off=0x{3:X} size={4}",
                        Prop(t, "Name") ?? t.ToString(), Prop(t, "Format"), mipDesc,
                        off == null ? 0L : Convert.ToInt64(off),
                        size == null ? 0L : Convert.ToInt64(size));
                }
            }
        }
        return 0;
    }

    private static int ListFonts(string[] args)
    {
        for (int i = 1; i < args.Length; i++)
        {
            var p = Load(args[i], null);
            Console.WriteLine("== " + Path.GetFileName(args[i]));
            foreach (var f in p.Objects.OfType<UELib.Engine.UFont>())
            {
                try { if (f.Characters == null) f.Load(); } catch (Exception e) { Console.WriteLine("  font load fail " + f.Name + ": " + e.Message); }
                int tex = f.Textures != null ? f.Textures.Count : -1;
                int chars = f.Characters != null ? f.Characters.Count : -1;
                Console.WriteLine("FONT {0}\ttextures={1}\tchars={2}\tremapped={3}", f.Name, tex, chars, f.IsRemapped);
            }
        }
        return 0;
    }

    // 导出包内嵌的原始 ScriptText（若存在）。与 --natives 不同，这是作者源码而非字节码反编译。
    private static int DumpScriptText(string[] args)
    {
        if (args.Length < 3) { Console.WriteLine("--scripttext <outdir> <pkg.u>..."); return 1; }
        var outRoot = args[1];
        foreach (var pkgPath in args.Skip(2))
        {
            var p = Load(pkgPath, null);
            var outDir = Path.Combine(outRoot, Path.GetFileNameWithoutExtension(pkgPath));
            Directory.CreateDirectory(outDir);
            int cls = 0, with = 0;
            foreach (var c in p.Objects.OfType<UClass>().Where(x => x.ExportTable != null))
            {
                cls++;
                try
                {
                    var st = c.ScriptText;
                    if (st == null) continue;
                    var txt = st.Decompile();
                    if (string.IsNullOrWhiteSpace(txt)) continue;
                    File.WriteAllText(Path.Combine(outDir, c.Name + ".uc"), txt, new System.Text.UTF8Encoding(false));
                    with++;
                }
                catch (Exception e) { Console.WriteLine("FAIL {0}: {1}", c.Name, e.Message); }
            }
            Console.WriteLine("SCRIPTS {0}: classes={1} withScriptText={2}", Path.GetFileName(pkgPath), cls, with);
        }
        return 0;
    }

    private static int DumpPackage(string[] args)
    {
        if (args.Length < 2) { Console.WriteLine("<package.u> <outdir> [ntl]"); return 1; }
        var path = args[0];
        var outDir = args[1];
        var ntl = args.Length > 2 ? args[2] : null;

        var package = Load(path, ntl);
        Console.WriteLine("{0}: Version={1}/{2} Build={3} Names={4} Exports={5} Imports={6} Objects={7}",
            Path.GetFileName(path), package.Summary.Version, package.Summary.LicenseeVersion, package.Build,
            package.Summary.NameCount, package.Summary.ExportCount, package.Summary.ImportCount,
            package.Objects.Count);

        Directory.CreateDirectory(outDir);
        var classes = package.Objects.OfType<UClass>().Where(c => c.ExportTable != null).ToList();
        int ok = 0, fail = 0;
        foreach (var c in classes)
        {
            try
            {
                var text = c.Decompile();
                File.WriteAllText(Path.Combine(outDir, c.Name + ".uc"), text, new System.Text.UTF8Encoding(false));
                ok++;
            }
            catch (Exception e)
            {
                Console.WriteLine("FAIL {0}: {1}", c.Name, e.Message);
                fail++;
            }
        }
        Console.WriteLine("RESULT {0}: classes={1} ok={2} fail={3}", Path.GetFileName(path), classes.Count, ok, fail);
        return fail == 0 ? 0 : 3;
    }
}
