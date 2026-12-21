// ---- 图集后端 / GDI 兜底 / 绘制队列 ----

// =====================================================================
// 图集后端：离线预渲染的字幕字集页（WenQuanYi Bitmap Song 16px）
//   <数据目录>\pages\atlas_<px>.bgra    2048×2048 A8R8G8B8，白 RGB + 字形 alpha
//   <数据目录>\pages\metrics_<px>.txt   表头 "px ascent descent W H"
//                                       行  "cp x y w h ox oy advance"
// 与运行时 GDI 的差别：CPU 少一个数量级，纹理对象从「每串一张」降到「每字号一张」。
// 引擎字号（实测 14 / 18）吸附到不小于它的图集字号（16 / 24）再按比例缩小，
// 只缩小不放大，避免糊字。
// =====================================================================
static CRITICAL_SECTION g_atlasLock;

struct AtlasGlyph { int x, y, w, h, ox, oy; float adv; };

struct AtlasPage {
    int  px;
    int  ascent, descent;
    int  W, H;
    int  state;                                 // 0=未加载 1=就绪 -1=失败
    bool texFailed;
    IDirect3DDevice8*  dev;
    IDirect3DTexture8* tex;
    std::unordered_map<unsigned, AtlasGlyph> glyphs;
};

// 12/14/16/18 = 与引擎字号 1:1 的二值页；24/28/36 = 2 倍超采样页（保留灰度，线性缩放）
static const int kAtlasSizes[] = { 12, 14, 16, 18, 24, 28, 32, 36 };
static const int kAtlasNum = (int)(sizeof(kAtlasSizes) / sizeof(kAtlasSizes[0]));
static AtlasPage g_atlas[kAtlasNum];
static bool g_atlasTableReady = false;

static void AtlasInitTable()
{
    if (g_atlasTableReady) return;
    g_atlasTableReady = true;
    for (int i = 0; i < kAtlasNum; ++i) {
        AtlasPage& a = g_atlas[i];
        a.px = kAtlasSizes[i];
        a.W = 2048;
        a.H = 2048;
        a.state = 0;
    }
}

// 页文件路径：先找 <数据目录>\<pages>\，找不到再退回 <数据目录>\（开发期布局）
static void AtlasPath(char* out, size_t n, const char* name)
{
    _snprintf(out, n, "%s\\%s\\%s", g_dataDirA, g_pageSub.c_str(), name);
    out[n - 1] = 0;
    if (GetFileAttributesA(out) == INVALID_FILE_ATTRIBUTES)
        _snprintf(out, n, "%s\\%s", g_dataDirA, name);
    out[n - 1] = 0;
}

static bool AtlasLoadMetrics(AtlasPage& a)
{
    if (a.state != 0) return a.state > 0;

    char name[64], path[MAX_PATH];
    _snprintf(name, sizeof(name), "metrics_%d.txt", a.px);
    AtlasPath(path, sizeof(path), name);

    FILE* f = fopen(path, "rb");
    if (!f) {
        a.state = -1;
        Log("atlas: metrics missing %s", path);
        return false;
    }
    int hpx = 0;
    if (fscanf(f, "%d %d %d %d %d", &hpx, &a.ascent, &a.descent, &a.W, &a.H) != 5) {
        fclose(f);
        a.state = -1;
        Log("atlas: metrics header bad %s", path);
        return false;
    }
    unsigned cp;
    int x = 0, y = 0, w = 0, h = 0, ox = 0, oy = 0;
    float adv = 0.0f;
    int n = 0;
    while (fscanf(f, "%u %d %d %d %d %d %d %f", &cp, &x, &y, &w, &h, &ox, &oy, &adv) == 8) {
        AtlasGlyph g;
        g.x = x; g.y = y; g.w = w; g.h = h;
        g.ox = ox; g.oy = oy; g.adv = adv;
        a.glyphs[cp] = g;
        ++n;
    }
    fclose(f);
    if (n <= 0) {
        a.state = -1;
        Log("atlas: metrics empty %s", path);
        return false;
    }
    a.state = 1;
    Log("atlas: metrics %s glyphs=%d ascent=%d descent=%d page=%dx%d",
        path, n, a.ascent, a.descent, a.W, a.H);
    return true;
}

// 引擎字号 → 图集页：取第一个 >= px 的字号；都小于则用最大页（只放大这一种情况）
static AtlasPage* GetAtlasForPx(int px)
{
    if (g_backend != BACKEND_ATLAS || px <= 0) return nullptr;
    AtlasInitTable();
    // 优先用 2 倍超采样页（36 for 18、28 for 14、24 for 12）：屏幕上 UI 是 2.5 倍放大，
    // 18px 源直接放大到 45px 会糊；36px 源缩到 18 画布像素再放大只要 ×1.25。
    int idx = -1;
    for (int i = 0; i < kAtlasNum; ++i) {
        if (kAtlasSizes[i] >= px * 2) { idx = i; break; }
    }
    if (idx < 0) {                            // 没有 2 倍页就退回最小的 ≥ px 页
        idx = kAtlasNum - 1;
        for (int i = 0; i < kAtlasNum; ++i) {
            if (kAtlasSizes[i] >= px) { idx = i; break; }
        }
    }
    AtlasPage& a = g_atlas[idx];
    EnterCriticalSection(&g_atlasLock);
    bool ok = AtlasLoadMetrics(a);
    LeaveCriticalSection(&g_atlasLock);
    return ok ? &a : nullptr;
}

// 整串的墨迹盒（相对笔位/上升线；单位=图集字号，调用方自己乘 sc）
static bool AtlasInkBox(const AtlasPage* a, const std::wstring& s,
                        float* minX, float* minY, float* inkW, float* inkH)
{
    if (!a) return false;
    float pen = 0.0f, x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
    bool any = false;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch == L'\r' || ch == L'\n') continue;
        auto it = a->glyphs.find((unsigned)ch);
        if (it == a->glyphs.end()) continue;
        const AtlasGlyph& g = it->second;
        if (g.w > 0 && g.h > 0) {
            float gx = pen + (float)g.ox, gy = (float)g.oy;
            if (gx < x0) x0 = gx;
            if (gy < y0) y0 = gy;
            if (gx + g.w > x1) x1 = gx + g.w;
            if (gy + g.h > y1) y1 = gy + g.h;
            any = true;
        }
        pen += g.adv;
    }
    if (!any) return false;
    if (minX) *minX = x0;
    if (minY) *minY = y0;
    if (inkW) *inkW = x1 - x0;
    if (inkH) *inkH = y1 - y0;
    return true;
}

// 串里每个字都在图集里（空格等无墨迹字形也算覆盖）
static bool AtlasCovers(const AtlasPage* a, const std::wstring& s)
{
    if (!a || a->state <= 0) return false;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch == L'\r' || ch == L'\n') continue;
        if (a->glyphs.find((unsigned)ch) == a->glyphs.end()) return false;
    }
    return true;
}

// 每个设备一张：引擎可能用不同的 IDirect3DDevice8* 传进来（不同视口/视频层），
// 以前按设备指针判断会每帧 Release + 重建 16MB 贴图 → 文字闪烁/丢失。
static std::unordered_map<IDirect3DDevice8*, std::unordered_map<int, IDirect3DTexture8*> > g_atlasTex;

static bool AtlasEnsureTexture(IDirect3DDevice8* dev, AtlasPage& a)
{
    {
        std::unordered_map<IDirect3DDevice8*, std::unordered_map<int, IDirect3DTexture8*> >::iterator di = g_atlasTex.find(dev);
        if (di != g_atlasTex.end()) {
            std::unordered_map<int, IDirect3DTexture8*>::iterator pi = di->second.find(a.px);
            if (pi != di->second.end() && pi->second) { a.tex = pi->second; a.dev = dev; return true; }
        }
    }
    if (a.texFailed && a.dev == dev) return false;

    char name[64], path[MAX_PATH];
    _snprintf(name, sizeof(name), "atlas_%d.bgra", a.px);
    AtlasPath(path, sizeof(path), name);

    size_t need = (size_t)a.W * (size_t)a.H * 4;
    FILE* f = fopen(path, "rb");
    if (!f) {
        Log("atlas: page missing %s", path);
        a.texFailed = true;
        return false;
    }
    std::vector<unsigned char> buf(need);
    size_t got = fread(buf.data(), 1, need, f);
    fclose(f);
    if (got != need) {
        Log("atlas: short read %s (%u/%u)", path, (unsigned)got, (unsigned)need);
        a.texFailed = true;
        return false;
    }

    IDirect3DTexture8* tex = nullptr;
    HRESULT hr = dev->CreateTexture((UINT)a.W, (UINT)a.H, 1, 0,
                                    D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex);
    if (FAILED(hr) || !tex) {
        Log("atlas: CreateTexture %dx%d failed hr=0x%08lX", a.W, a.H, (unsigned long)hr);
        a.texFailed = true;
        return false;
    }
    D3DLOCKED_RECT lr;
    memset(&lr, 0, sizeof(lr));
    if (FAILED(tex->LockRect(0, &lr, nullptr, 0))) {
        Log("atlas: LockRect failed (%s)", path);
        tex->Release();
        a.texFailed = true;
        return false;
    }
    for (int y = 0; y < a.H; ++y)
        memcpy((unsigned char*)lr.pBits + (size_t)y * lr.Pitch,
               buf.data() + (size_t)y * a.W * 4, (size_t)a.W * 4);
    tex->UnlockRect(0);

    a.tex = tex;
    a.dev = dev;
    g_atlasTex[dev][a.px] = tex;
    Log("atlas: uploaded %s (%dx%d, %d KB)", path, a.W, a.H, (int)(need / 1024));
    return true;
}

// =====================================================================
// 字体：AddFontResourceEx + GDI（model backend=gdi 或缺字兜底）
// =====================================================================
static std::wstring g_faceW;
static bool g_fontReady = false;
static CRITICAL_SECTION g_gdiLock;
static HDC g_measDC = nullptr;
static HFONT g_curFont = nullptr;
static int g_curFontPx = 0;
static std::unordered_map<long, int> g_advCache;

// 从 TTF 的 name 表读家族名（nameID=1）
static std::string TtfFamilyName(const char* path)
{
    FILE* f = fopen(path, "rb");
    if (!f) return "";
    unsigned char hdr[12];
    if (fread(hdr, 1, 12, f) != 12) { fclose(f); return ""; }
    unsigned short numTables = (unsigned short)((hdr[4] << 8) | hdr[5]);
    long nameOff = 0, nameLen = 0;
    for (int i = 0; i < numTables; ++i) {
        unsigned char rec[16];
        if (fread(rec, 1, 16, f) != 16) break;
        if (memcmp(rec, "name", 4) == 0) {
            nameOff = (long)(((unsigned)rec[8] << 24) | ((unsigned)rec[9] << 16) | ((unsigned)rec[10] << 8) | rec[11]);
            nameLen = (long)(((unsigned)rec[12] << 24) | ((unsigned)rec[13] << 16) | ((unsigned)rec[14] << 8) | rec[15]);
            break;
        }
    }
    if (!nameOff || nameLen < 6) { fclose(f); return ""; }
    std::vector<unsigned char> tbl((size_t)nameLen);
    fseek(f, nameOff, SEEK_SET);
    size_t got = fread(tbl.data(), 1, (size_t)nameLen, f);
    fclose(f);
    if (got < 6) return "";
    unsigned short count = (unsigned short)((tbl[2] << 8) | tbl[3]);
    unsigned short strOff = (unsigned short)((tbl[4] << 8) | tbl[5]);
    for (unsigned short i = 0; i < count; ++i) {
        size_t r = 6 + (size_t)i * 12;
        if (r + 12 > got) break;
        unsigned short pid = (unsigned short)((tbl[r] << 8) | tbl[r + 1]);
        unsigned short nid = (unsigned short)((tbl[r + 6] << 8) | tbl[r + 7]);
        unsigned short len = (unsigned short)((tbl[r + 8] << 8) | tbl[r + 9]);
        unsigned short off = (unsigned short)((tbl[r + 10] << 8) | tbl[r + 11]);
        if (nid != 1) continue;
        size_t p = (size_t)strOff + off;
        if (p + len > got) continue;
        if (pid == 3) {
            std::string out;
            for (size_t k = 0; k + 1 < len; k += 2) {
                unsigned w = (unsigned)((tbl[p + k] << 8) | tbl[p + k + 1]);
                out.push_back(w < 0x80 ? (char)w : '?');
            }
            if (!out.empty()) return out;
        } else if (pid == 1) {
            std::string out((const char*)&tbl[p], len);
            if (!out.empty()) return out;
        }
    }
    return "";
}

static void InitFont()
{
    char path[MAX_PATH];
    _snprintf(path, sizeof(path), "%s\\%s", g_dataDirA, g_fontFile.c_str());

    int added = AddFontResourceExA(path, FR_PRIVATE, 0);
    Log("font: AddFontResourceEx(%s) -> %d", path, added);

    std::string face = g_fontFace;
    if (face.empty()) {
        face = TtfFamilyName(path);
        if (!face.empty()) Log("font: family from ttf = %s", face.c_str());
    }
    if (face.empty()) {
        face = "SourceHanSansSC";
        Log("font: family fallback = %s", face.c_str());
    }
    g_faceW.assign(face.begin(), face.end());

    g_measDC = CreateCompatibleDC(nullptr);
    if (!g_measDC) { Log("font: CreateCompatibleDC failed"); return; }

    LOGFONTA lf;
    memset(&lf, 0, sizeof(lf));
    lf.lfCharSet = DEFAULT_CHARSET;
    lstrcpynA(lf.lfFaceName, face.c_str(), LF_FACESIZE);
    HFONT probe = CreateFontIndirectA(&lf);
    if (probe) {
        HGDIOBJ old = SelectObject(g_measDC, probe);
        TEXTMETRICA tm;
        if (GetTextMetricsA(g_measDC, &tm))
            Log("font: resolved face=%s height=%d avgw=%d charset=%d",
                face.c_str(), tm.tmHeight, tm.tmAveCharWidth, (int)tm.tmCharSet);
        else
            Log("font: GetTextMetrics failed (face=%s)", face.c_str());
        SelectObject(g_measDC, old);
        DeleteObject(probe);
    } else {
        Log("font: CreateFontIndirect failed (face=%s)", face.c_str());
    }
    g_fontReady = true;
}

static HFONT FontFor(int px)
{
    if (g_curFont && g_curFontPx == px) return g_curFont;
    if (g_curFont) { DeleteObject(g_curFont); g_curFont = nullptr; }
    g_curFont = CreateFontW(-px, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                            ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_DONTCARE, g_faceW.c_str());
    g_curFontPx = px;
    return g_curFont;
}

static int CharAdv(int px, wchar_t ch)
{
    long key = ((long)px << 16) | (unsigned short)ch;
    auto it = g_advCache.find(key);
    if (it != g_advCache.end()) return it->second;

    // 图集后端：宽度用离线度量（与绘制完全一致），缺字才回落到 GDI 度量
    if (AtlasPage* a = GetAtlasForPx(px)) {
        auto g = a->glyphs.find((unsigned)ch);
        if (g != a->glyphs.end()) {
            float sc = (float)px / (float)a->px;
            int adv2 = (int)(g->second.adv * sc + 0.5f);
            if (adv2 < 0) adv2 = 0;
            g_advCache[key] = adv2;
            return adv2;
        }
    }

    int adv = px;
    if (g_measDC) {
        HFONT fo = FontFor(px);
        HGDIOBJ old = SelectObject(g_measDC, fo);
        SIZE sz = {0, 0};
        if (GetTextExtentPoint32W(g_measDC, &ch, 1, &sz) && sz.cx > 0) adv = sz.cx;
        SelectObject(g_measDC, old);
    }
    g_advCache[key] = adv;
    return adv;
}

static int MeasureWidth(const wchar_t* s, size_t n, int px)
{
    int w = 0;
    for (size_t i = 0; i < n; ++i) w += CharAdv(px, s[i]);
    return w;
}

// =====================================================================
// 绘制队列
// =====================================================================
// clip*：画布坐标下的裁剪矩形（引擎逐字裁剪 + m_fPixelUpDrawing 逐像素滚动条带）。
// 默认给一个极大的框 = 不裁。
struct DrawCmd {
    std::wstring text; float x, y; DWORD color; int px;
    float clipL, clipT, clipR, clipB;
    void* font;                     // 画的时候按引擎 Characters[].USize 推进笔位（与排版同源）
    bool additive;                  // 引擎画这一串时用的是不是加法混合（one/one）
    bool center;                    // 以 x 为中心（字幕用）
    bool plate;                     // 纯色矩形（字幕底色），用 w/h
    bool gdiOnly;                   // 这一条强制走 GDI（字幕：直接读 TTF，不用图集）
    float w, h;
};

static void DrawCmdNow(IDirect3DDevice8* dev, const DrawCmd& cmd);

static std::vector<DrawCmd> g_pending;
static std::vector<DrawCmd> g_drawing;
static CRITICAL_SECTION g_cmdLock;

// 长文本滑窗：文本 → 首次出现的时刻（GetTickCount64 ms）
static std::unordered_map<std::wstring, long long> g_scrollStart;

// 本帧见过的最大的画布尺寸 = UI 坐标系尺寸（根画布的 ClipX/ClipY 覆盖全屏）。
// 绘制时用它把画布坐标映射到 D3D 视口，窗口模式/分辨率变化都不会错位。
static float g_canvasW = 0.0f, g_canvasH = 0.0f;
static D3DVIEWPORT8 g_fullVp; static bool g_fullVpOk = false;   // 最近一次整屏视口（内联绘制用）
static long g_diagLeft = 24;

// UI 参考空间：菜单/界面是按 640×480 的虚拟坐标画的（官方繁中字幕也是 SetPos(320,400)），
// 实际运行时引擎把整个界面缩放到屏幕。若一帧里只见到 GUI 子画布（clip 只有 240×22 这种），
// 就按 640×480 参考空间换算；若见到的是全屏画布，则按它自己的尺寸算（1:1）。
static void NoteCanvas(float clipX, float clipY)
{
    if (clipX > g_canvasW) g_canvasW = clipX;
    if (clipY > g_canvasH) g_canvasH = clipY;

    // 诊断：进程内出现过的画布尺寸（去重）各记一次，最多 8 种
    static float seenW[8], seenH[8];
    static int seenN = 0;
    for (int i = 0; i < seenN; ++i)
        if (seenW[i] == clipX && seenH[i] == clipY) return;
    if (seenN < 8) {
        seenW[seenN] = clipX;
        seenH[seenN] = clipY;
        ++seenN;
        Log("canvas seen: %gx%g (total distinct=%d)", clipX, clipY, seenN);
    }
}

// 本帧已排队的文字矩形：用来抓“两条中文画在同一块地方”（多级菜单压字）
struct FrameBox { float x, y, w, h; std::wstring t; DWORD c; };
static std::vector<FrameBox> g_frameRects;

static void QueueText(int px, const std::wstring& s, float x, float y, DWORD color,
                      float clipL = -1e9f, float clipT = -1e9f,
                      float clipR = 1e9f, float clipB = 1e9f, void* font = nullptr,
                      bool additive = false, bool center = false, bool gdiOnly = false)
{
    if (s.empty() || px <= 0) return;
    EnterCriticalSection(&g_cmdLock);
    if (g_pending.size() < 4000) {
        // 同一帧里引擎会把同一条文字按同样的位置重复交来 2~3 次（菜单实测 OVERLAP 100%）：
        // 原版是 1-bit 字形，重复画看不出；我们的图集是抗锯齿的，叠画会让笔画发粗、发糊，
        // 看起来就像“字压字”。这里按 (文本, x, y, 字号, 颜色) 去重。
        {
            size_t from = g_pending.size() > 96 ? g_pending.size() - 96 : 0;
            for (size_t i = g_pending.size(); i > from; --i) {
                const DrawCmd& d = g_pending[i - 1];
                // 只比位置/文本，不比颜色：同一标签常被引擎按“普通/高亮”两种颜色各交一次，
                // 颜色不同也得合并，保留最后那次的颜色。
                if (d.plate == false && d.text == s && d.px == px && d.x == x && d.y == y) {
                    g_pending.erase(g_pending.begin() + (long)(i - 1));
                    break;
                }
            }
        }
        DrawCmd c;
        c.text = s; c.x = x; c.y = y; c.color = color; c.px = px;
        c.clipL = clipL; c.clipT = clipT; c.clipR = clipR; c.clipB = clipB;
        c.font = font;
        c.additive = additive;
        c.center = center;
        c.gdiOnly = gdiOnly;
        c.plate = false; c.w = c.h = 0.0f;
        g_pending.push_back(c);

    }
    LeaveCriticalSection(&g_cmdLock);
}

// 纯色矩形（字幕底色）。宽高是画布像素。
static void QueueRect(float x, float y, float w, float h, DWORD color)
{
    if (w <= 0.0f || h <= 0.0f) return;
    EnterCriticalSection(&g_cmdLock);
    if (g_pending.size() < 4000) {
        DrawCmd c;
        c.x = x; c.y = y; c.color = color; c.px = 0;
        c.clipL = -1e9f; c.clipT = -1e9f; c.clipR = 1e9f; c.clipB = 1e9f;
        c.font = nullptr; c.additive = false; c.center = false;
        c.gdiOnly = false;
        c.plate = true; c.w = w; c.h = h;
        g_pending.push_back(c);
    }
    LeaveCriticalSection(&g_cmdLock);
}

// 把 AARRGGBB 往白色提亮 pct%（0 = 原色，100 = 纯白）。只用于 A/B 验证
// “引擎是否真的按 DrawColor 给字形上色”，默认 0（不加料）。
static DWORD BrightenColor(DWORD c, int pct)
{
    if (pct <= 0) return c;
    if (pct > 100) pct = 100;
    int r = (int)((c >> 16) & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)(c & 0xFF);
    r += (255 - r) * pct / 100;
    g += (255 - g) * pct / 100;
    b += (255 - b) * pct / 100;
    return (c & 0xFF000000u) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
}

// 亮度增益：RGB 直接乘 (100+pct)%，保留色相（夜视绿提亮不会洗成白色）。
static DWORD GainColor(DWORD c, int pct)
{
    if (pct <= 0) return c;
    if (pct > 200) pct = 200;
    int r = (int)((c >> 16) & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)(c & 0xFF);
    r = r * (100 + pct) / 100; if (r > 255) r = 255;
    g = g * (100 + pct) / 100; if (g > 255) g = 255;
    b = b * (100 + pct) / 100; if (b > 255) b = 255;
    return (c & 0xFF000000u) | ((DWORD)r << 16) | ((DWORD)g << 8) | (DWORD)b;
}
