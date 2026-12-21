// ---- D3D8 绘制 / 内联绘制 ----
// 崩溃抓取已移到 core/crash.cpp（文本报告 + MiniDump，含导出符号/栈扫描/日志尾部）。

// =====================================================================
// D3D8
// =====================================================================
typedef void (__attribute__((thiscall)) *Present_t)(void* self, void* viewport);
static Present_t g_origPresent = nullptr;
static bool g_presentBroken = false;
static int g_devOffset = 0x4694;

struct TLVertex { float x, y, z, rhw; DWORD color; float tu, tv; };
static const DWORD kFVF = D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1;

struct TexItem { IDirect3DTexture8* tex; int w, h; int ox, oy; IDirect3DDevice8* dev; };
static std::unordered_map<std::wstring, TexItem*> g_texCache;


static const char* ModuleNameOf(const void* p)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return nullptr;
    if (mbi.Type != MEM_IMAGE) return nullptr;
    static char name[MAX_PATH];
    name[0] = 0;
    if (GetModuleFileNameA((HMODULE)mbi.AllocationBase, name, MAX_PATH) == 0) return nullptr;
    return name;
}

static bool StrHas(const char* s, const char* sub)
{
    if (!s || !sub) return false;
    for (const char* p = s; *p; ++p) {
        const char* a = p; const char* b = sub;
        while (*a && *b && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

// Steam overlay 用 gameoverlayrenderer.dll 里的代理对象包装 IDirect3DDevice8，
// 所以 vtable 不一定在 d3d8.dll：这里接受 d3d8 与常见包装器。
static bool VtableIsD3DLike(const void* obj)
{
    if (!Readable(obj, 4)) return false;
    void* vt = *(void**)obj;
    if (!Readable(vt, 4)) return false;
    const char* mod = ModuleNameOf(vt);
    if (!mod) return false;
    return StrHas(mod, "d3d8") || StrHas(mod, "gameoverlay") || StrHas(mod, "d3d9")
        || StrHas(mod, "dxvk") || StrHas(mod, "d3d1") || StrHas(mod, "d3d");
}

static IDirect3DDevice8* FindDevice(void* self)
{
    if (!self) return nullptr;
    if (Readable((char*)self + g_devOffset, 4)) {
        void* cand = *(void**)((char*)self + g_devOffset);
        if (VtableIsD3DLike(cand)) return (IDirect3DDevice8*)cand;
    }
    for (int off = 0x4600; off < 0x4800; off += 4) {
        if (!Readable((char*)self + off, 4)) continue;
        void* cand = *(void**)((char*)self + off);
        if (!cand || !VtableIsD3DLike(cand)) continue;
        Log("P2 device found by scan at +0x%X (was +0x%X)", off, g_devOffset);
        g_devOffset = off;
        return (IDirect3DDevice8*)cand;
    }
    return nullptr;
}

// GDI 画一行白字到 32bpp DIB → 亮度当 alpha → 纹理
static TexItem* MakeTextTexture(IDirect3DDevice8* dev, const std::wstring& s, int px)
{
    int w = MeasureWidth(s.c_str(), s.size(), px) + 4;
    int h = px + 6;
    if (w <= 0 || h <= 0 || w > 2048) return nullptr;

    EnterCriticalSection(&g_gdiLock);
    HDC dc = CreateCompatibleDC(g_measDC);
    BITMAPINFO bmi;
    memset(&bmi, 0, sizeof(bmi));
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) {
        if (bmp) DeleteObject(bmp);
        DeleteDC(dc);
        LeaveCriticalSection(&g_gdiLock);
        return nullptr;
    }
    HGDIOBJ oldBmp = SelectObject(dc, bmp);
    HGDIOBJ oldFont = SelectObject(dc, FontFor(px));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    TextOutW(dc, 2, 3, s.c_str(), (int)s.size());
    SelectObject(dc, oldFont);
    SelectObject(dc, oldBmp);

    unsigned char* p32 = (unsigned char*)bits;
    for (int y = 0; y < h; ++y) {
        unsigned char* row = p32 + (size_t)y * w * 4;
        for (int x = 0; x < w; ++x) {
            unsigned char* p = row + (size_t)x * 4;
            unsigned char cov = p[0];
            if (p[1] > cov) cov = p[1];
            if (p[2] > cov) cov = p[2];
            p[0] = p[1] = p[2] = 255;     // B,G,R 白
            p[3] = cov;                   // A = 覆盖率
        }
    }

    // 墨迹包围盒：把字形的实际左上角对齐到引擎给的 (X, Y)
    int minX = w, minY = h, maxX = -1, maxY = -1;
    for (int y = 0; y < h; ++y) {
        unsigned char* row = p32 + (size_t)y * w * 4;
        for (int x = 0; x < w; ++x) {
            if (row[(size_t)x * 4 + 3] > 8) {
                if (x < minX) minX = x;
                if (x > maxX) maxX = x;
                if (y < minY) minY = y;
                if (y > maxY) maxY = y;
            }
        }
    }
    int inkX = (maxX >= 0) ? minX : 0;
    int inkY = (maxY >= 0) ? minY : 0;

    IDirect3DTexture8* tex = nullptr;
    HRESULT hr = dev->CreateTexture(w, h, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &tex);
    if (SUCCEEDED(hr) && tex) {
        D3DLOCKED_RECT lr;
        memset(&lr, 0, sizeof(lr));
        if (SUCCEEDED(tex->LockRect(0, &lr, nullptr, 0))) {
            for (int y = 0; y < h; ++y)
                memcpy((unsigned char*)lr.pBits + (size_t)y * lr.Pitch,
                       p32 + (size_t)y * w * 4, (size_t)w * 4);
            tex->UnlockRect(0);
        } else {
            tex->Release();
            tex = nullptr;
        }
    } else {
        static bool logged = false;
        if (!logged) { logged = true; Log("P2 CreateTexture failed hr=0x%08lX %dx%d", (unsigned long)hr, w, h); }
        tex = nullptr;
    }

    DeleteObject(bmp);
    DeleteDC(dc);
    LeaveCriticalSection(&g_gdiLock);

    if (!tex) return nullptr;
    TexItem* t = new TexItem();
    t->tex = tex; t->w = w; t->h = h; t->dev = dev; t->ox = inkX; t->oy = inkY;
    return t;
}

static TexItem* GetTextTexture(IDirect3DDevice8* dev, const std::wstring& s, int px)
{
    std::wstring key = std::to_wstring((unsigned long long)(uintptr_t)dev) + L"|" + std::to_wstring((long long)px) + L"|" + s;
    auto it = g_texCache.find(key);
    if (it != g_texCache.end()) {
        TexItem* t = it->second;
        if (t->tex && t->dev == dev) return t;
        if (t->tex) t->tex->Release();
        delete t;
        g_texCache.erase(it);
    }
    if (g_texCache.size() > 600) {
        for (auto& kv : g_texCache) { if (kv.second->tex) kv.second->tex->Release(); delete kv.second; }
        g_texCache.clear();
        Log("P2 texture cache flushed (>600)");
    }
    TexItem* t = MakeTextTexture(dev, s, px);
    if (t) g_texCache[key] = t;
    return t;
}

static const D3DRENDERSTATETYPE kRS[] = {
    D3DRS_ZENABLE, D3DRS_ZWRITEENABLE, D3DRS_CULLMODE, D3DRS_LIGHTING,
    D3DRS_ALPHABLENDENABLE, D3DRS_SRCBLEND, D3DRS_DESTBLEND, D3DRS_ALPHATESTENABLE,
    D3DRS_STENCILENABLE, D3DRS_FOGENABLE, D3DRS_FILLMODE,
    D3DRS_SHADEMODE, D3DRS_COLORWRITEENABLE, D3DRS_CLIPPING,
};
static const D3DTEXTURESTAGESTATETYPE kTSS[] = {
    D3DTSS_COLOROP, D3DTSS_COLORARG1, D3DTSS_COLORARG2,
    D3DTSS_ALPHAOP, D3DTSS_ALPHAARG1, D3DTSS_ALPHAARG2,
    D3DTSS_TEXCOORDINDEX, D3DTSS_TEXTURETRANSFORMFLAGS,
    D3DTSS_MAGFILTER, D3DTSS_MINFILTER, D3DTSS_MIPFILTER,
    D3DTSS_ADDRESSU, D3DTSS_ADDRESSV,
};

struct SavedState {
    DWORD rs[sizeof(kRS)/sizeof(kRS[0])];
    DWORD tss[sizeof(kTSS)/sizeof(kTSS[0])];
    IDirect3DBaseTexture8* tex0;
    DWORD fvf;
    IDirect3DVertexBuffer8* stream;
    UINT stride;
};

static void SaveState(IDirect3DDevice8* dev, SavedState& s)
{
    for (size_t i = 0; i < sizeof(kRS)/sizeof(kRS[0]); ++i) { s.rs[i] = 0; dev->GetRenderState(kRS[i], &s.rs[i]); }
    for (size_t i = 0; i < sizeof(kTSS)/sizeof(kTSS[0]); ++i) { s.tss[i] = 0; dev->GetTextureStageState(0, kTSS[i], &s.tss[i]); }
    s.tex0 = nullptr; dev->GetTexture(0, &s.tex0);
    s.fvf = 0; dev->GetVertexShader(&s.fvf);
    s.stream = nullptr; s.stride = 0;
    dev->GetStreamSource(0, &s.stream, &s.stride);
}

static void RestoreState(IDirect3DDevice8* dev, const SavedState& s)
{
    for (size_t i = 0; i < sizeof(kRS)/sizeof(kRS[0]); ++i) dev->SetRenderState(kRS[i], s.rs[i]);
    for (size_t i = 0; i < sizeof(kTSS)/sizeof(kTSS[0]); ++i) dev->SetTextureStageState(0, kTSS[i], s.tss[i]);
    dev->SetTexture(0, s.tex0);
    if (s.tex0) s.tex0->Release();
    dev->SetVertexShader(s.fvf);
    dev->SetStreamSource(0, s.stream, s.stride);
    if (s.stream) s.stream->Release();
}

static void ApplyPipeline(IDirect3DDevice8* dev, IDirect3DTexture8* tex, bool linear = false, bool additive = false)
{
    dev->SetRenderState(D3DRS_ZENABLE, D3DZB_FALSE);
    dev->SetRenderState(D3DRS_ZWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_LIGHTING, FALSE);
    dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
    dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    // 引擎画字用的是它自己的 2D 混合状态：菜单/HUD 实测是 ONE/ONE（加法）+ COLOROP=ADD，
    // 所以同样是 DrawColor，引擎的字看起来比“普通 alpha 混合”的要亮。auto = 跟随引擎。
    dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
    dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
    dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
    dev->SetRenderState(D3DRS_FOGENABLE, FALSE);
    dev->SetRenderState(D3DRS_STENCILENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0x0F);
    // 实测官方英文文字核心像素 = RGB(84,AA,92) = 2 × ColorTextHUD(66,85,73) ——
    // 引擎用的是 MODULATE2X（贴图×顶点色×2），不是 ADD（ADD 会饱和成纯白）。
    dev->SetTextureStageState(0, D3DTSS_COLOROP, additive ? D3DTOP_MODULATE2X : D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
    dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    dev->SetTextureStageState(0, D3DTSS_TEXCOORDINDEX, 0);
    dev->SetTextureStageState(0, D3DTSS_TEXTURETRANSFORMFLAGS, D3DTTFF_DISABLE);
    // 1:1 的二值页用 POINT（像素风、边缘硬）；2× 超采样页是缩小绘制（36→18），
    // 必须 LINEAR，否则点采样会把笔画打碎。
    dev->SetTextureStageState(0, D3DTSS_MAGFILTER, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    dev->SetTextureStageState(0, D3DTSS_MINFILTER, linear ? D3DTEXF_LINEAR : D3DTEXF_POINT);
    dev->SetTextureStageState(0, D3DTSS_MIPFILTER, D3DTEXF_NONE);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSU, D3DTADDRESS_CLAMP);
    dev->SetTextureStageState(0, D3DTSS_ADDRESSV, D3DTADDRESS_CLAMP);
    dev->SetTexture(0, (IDirect3DBaseTexture8*)tex);
    dev->SetVertexShader(kFVF);
}

// 用图集页画一行串：逐字取四边形，墨迹左上角对齐到引擎给的 (x,y)，
// 再按「画布 → 视口」比例映射（与 GDI 路径同一套，两条链路叠在一起不会错位）。
// 一个字在“画布像素”里的前进量：优先用引擎 Characters[].USize（排版/断句同源），
// 拿不到才退回图集 advance。
static float EngineAdvPx(void* font, wchar_t ch, const AtlasGlyph& g, float sc)
{
    int u = 0, v = 0, code = 0;
    if (font && FontGlyphInfo(font, ch, &u, &v, &code) && u > 0) return (float)u;
    return g.adv * sc;
}

// 1×1 白纹理：字幕底色用（纯色矩形）
static IDirect3DDevice8* g_whiteDev = nullptr;
static IDirect3DTexture8* g_whiteTex = nullptr;

static IDirect3DTexture8* EnsureWhiteTex(IDirect3DDevice8* dev)
{
    if (g_whiteDev == dev && g_whiteTex) return g_whiteTex;
    if (g_whiteTex) { g_whiteTex->Release(); g_whiteTex = nullptr; }
    g_whiteDev = dev;
    if (FAILED(dev->CreateTexture(1, 1, 1, 0, D3DFMT_A8R8G8B8, D3DPOOL_MANAGED, &g_whiteTex)))
        return nullptr;
    D3DLOCKED_RECT lr;
    if (SUCCEEDED(g_whiteTex->LockRect(0, &lr, nullptr, 0))) {
        *(DWORD*)lr.pBits = 0xFFFFFFFFu;
        g_whiteTex->UnlockRect(0);
    }
    return g_whiteTex;
}

// 改分辨率/切全屏前把本插件持有的 D3D 资源全放掉：Reset 期间还挂着旧纹理，
// d3d8 内部会在释放/重建时读到失效指针（实测崩在 d3d8+0x2EC3B，read at 8）。
static volatile LONG g_skipUntil = 0;          // 这段时间内不画（等设备稳定）

static void ReleaseD3DCaches()
{
    EnterCriticalSection(&g_atlasLock);
    for (std::unordered_map<IDirect3DDevice8*, std::unordered_map<int, IDirect3DTexture8*> >::iterator d = g_atlasTex.begin();
         d != g_atlasTex.end(); ++d)
        for (std::unordered_map<int, IDirect3DTexture8*>::iterator p = d->second.begin(); p != d->second.end(); ++p)
            if (p->second) p->second->Release();
    g_atlasTex.clear();
    for (int i = 0; i < kAtlasNum; ++i) { g_atlas[i].tex = nullptr; g_atlas[i].dev = nullptr; }
    LeaveCriticalSection(&g_atlasLock);
    EnterCriticalSection(&g_gdiLock);
    for (std::unordered_map<std::wstring, TexItem*>::iterator it = g_texCache.begin(); it != g_texCache.end(); ++it) {
        if (it->second->tex) it->second->tex->Release();
        delete it->second;
    }
    g_texCache.clear();
    LeaveCriticalSection(&g_gdiLock);
    if (g_whiteTex) { g_whiteTex->Release(); g_whiteTex = nullptr; }
    g_whiteDev = nullptr;
}

static long DrawAtlasString(IDirect3DDevice8* dev, AtlasPage* a, const std::wstring& s,
                            float x, float y, DWORD color, int px,
                            float sx, float sy, float ox, float oy, float spaceX,
                            float clipL = -1e9f, float clipT = -1e9f,
                            float clipR = 1e9f, float clipB = 1e9f, void* font = nullptr,
                            bool center = false)
{
    if (!a || !a->tex || s.empty()) return 0;

    const float sc = (float)px / (float)a->px;      // 图集字号 → 引擎字号
    const float invW = 1.0f / (float)a->W;
    const float invH = 1.0f / (float)a->H;

    // 墨迹左上角对齐到引擎给的 (x,y)。垂直居中由 ClippedStrLen 返回“墨迹高”配合，
    // 两者必须成对使用（见 §11.21）。
    float minX = 0.0f, minY = 0.0f, inkW = 0.0f, inkH = 0.0f;
    if (!AtlasInkBox(a, s, &minX, &minY, &inkW, &inkH)) return 0;
    if (center) x -= inkW * sc * 0.5f;      // 以 x 为中心（字幕）

    // 第二遍：生成顶点（每字 2 个三角形）
    // nGlyph = 本串有多少个字形交给图集（被裁剪掉也算），用来区分“图集能画”和“要回落 GDI”。
    std::vector<TLVertex> v;
    v.reserve(s.size() * 6);
    long nGlyph = 0;
    float pen = 0.0f;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch == L'\r' || ch == L'\n') continue;
        auto it = a->glyphs.find((unsigned)ch);
        if (it == a->glyphs.end()) continue;
        const AtlasGlyph& g = it->second;
        if (g.w > 0 && g.h > 0) {
            ++nGlyph;
            float cx = (pen + (float)g.ox - minX) * sc;
            float cy = ((float)g.oy - minY) * sc;
            float cw = (float)g.w * sc;
            float ch2 = (float)g.h * sc;

            float u0 = (float)g.x * invW, v0 = (float)g.y * invH;
            float u1 = (float)(g.x + g.w) * invW, v1 = (float)(g.y + g.h) * invH;

            // 横向内缩一格（默认 0.5 画布像素）：汉字全角、墨迹几乎顶满字身，相邻两字的
            // LINEAR 采样边缘会连成一片，看上去像“叠字/糊字”。内缩时 UV 同比收回，
            // 字距与前进量都不变，只是不再粘连。
            if (g_glyphInset > 0.0f && cw > g_glyphInset * 2.0f) {
                float t = g_glyphInset / cw;
                float du = (u1 - u0) * t;
                u0 += du; u1 -= du;
                cx += g_glyphInset;
                cw -= g_glyphInset * 2.0f;
            }

            // 先在画布坐标里按引擎的裁剪框裁剪（逐字裁剪 / 逐像素滚动），再映射到视口。
            float cx0 = x + cx, cy0 = y + cy, cx1 = cx0 + cw, cy1 = cy0 + ch2;
            if (!CropQuad(cx0, cy0, cx1, cy1, u0, v0, u1, v1, clipL, clipT, clipR, clipB))
                { pen += (sc > 0.0f ? EngineAdvPx(font, ch, g, sc) / sc : g.adv) + (sc > 0.0f ? spaceX / sc : spaceX); continue; }

            float x0 = ox + cx0 * sx, x1 = ox + cx1 * sx;
            float y0 = oy + cy0 * sy, y1 = oy + cy1 * sy;

            TLVertex q[6] = {
                { x0, y0, 0.0f, 1.0f, color, u0, v0 },
                { x1, y0, 0.0f, 1.0f, color, u1, v0 },
                { x1, y1, 0.0f, 1.0f, color, u1, v1 },
                { x0, y0, 0.0f, 1.0f, color, u0, v0 },
                { x1, y1, 0.0f, 1.0f, color, u1, v1 },
                { x0, y1, 0.0f, 1.0f, color, u0, v1 },
            };
            v.insert(v.end(), q, q + 6);
        }
        pen += (sc > 0.0f ? EngineAdvPx(font, ch, g, sc) / sc : g.adv) + (sc > 0.0f ? spaceX / sc : spaceX);
    }
    if (nGlyph == 0) return 0;                 // 整串都没有字形 → 让调用方回落 GDI
    if (v.empty()) return nGlyph;              // 全被裁剪（滚出文本框）→ 画了，但一个顶点也没有

    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, (UINT)(v.size() / 3), v.data(), sizeof(TLVertex));
    return nGlyph;
}

// 串在画布像素里的宽度（用图集的墨迹盒 × sc 估）
static float MeasureCanvasWidth(int px, const std::wstring& s)
{
    // 出字走哪条路径，宽度就用哪条的度量：GDI → 字宽；图集 → 墨迹盒（两者差 1~2 px 会让底框框不住）
    if (!g_subGdi) {
        AtlasPage* a = GetAtlasForPx(px);
        if (a) {
            float minX = 0, minY = 0, inkW = 0, inkH = 0;
            if (AtlasInkBox(a, s, &minX, &minY, &inkW, &inkH))
                return inkW * ((float)px / (float)a->px);
        }
    }
    return (float)MeasureWidth(s.c_str(), s.size(), px);
}

// 按宽度折行（字幕），逐字累加
static void WrapSubtitle(const std::wstring& s, float maxW, int px, std::vector<std::wstring>& out)
{
    std::wstring cur;
    float w = 0.0f;
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t ch = s[i];
        if (ch == (wchar_t)13) continue;
        if (ch == (wchar_t)10) { out.push_back(cur); cur.clear(); w = 0.0f; continue; }
        float cw = MeasureCanvasWidth(px, std::wstring(1, ch));
        if (!cur.empty() && w + cw > maxW) { out.push_back(cur); cur.clear(); w = 0.0f; }
        cur.push_back(ch);
        w += cw;
    }
    if (!cur.empty()) out.push_back(cur);
}

// =====================================================================
// 内联绘制：引擎调用 FUN_104458A0 时就地画，而不是攒到 Present/Unlock 再画。
// 必须这么做：攒到最后画 = 文字永远盖在所有 UI 之上，下拉菜单糊住下面的按钮时，
// 按钮文字还会浮在菜单上面（英文原版不会有——原版字形是引擎自己按顺序画的）。
// =====================================================================
static DWORD g_inlineTick = 0;
static std::vector<FrameBox> g_inlineRects;

// 画布 → 视口 映射（与 DrawQueue 同一套规则）
static void FrameMapping(IDirect3DDevice8* dev, float& sx, float& sy, float& ox, float& oy)
{
    sx = sy = 1.0f; ox = oy = 0.0f;
    D3DVIEWPORT8 vp;
    memset(&vp, 0, sizeof(vp));
    if (!dev) return;
    if (g_fullVpOk) vp = g_fullVp;
    else if (FAILED(dev->GetViewport(&vp)) || !vp.Width || !vp.Height) return;
    float refW = 640.0f, refH = 480.0f;
    if (!g_engineDraw) {
        if (g_uiMode == 2) return;                        // 不缩放
        if (g_uiMode == 1) { refW = (float)g_uiW; refH = (float)g_uiH; }
        else if (g_canvasW >= 640.0f && g_canvasH >= 360.0f) { refW = g_canvasW; refH = g_canvasH; }
        else { refW = (float)g_uiW; refH = (float)g_uiH; }
    }
    if (g_engineDraw && g_engineFit) {
        float k = (float)vp.Width / refW, k2 = (float)vp.Height / refH;
        if (k2 < k) k = k2;
        if (k < 0.25f || k > 8.0f) k = 1.0f;
        sx = sy = k;
        ox = (float)vp.X + ((float)vp.Width - refW * k) * 0.5f;
        oy = (float)vp.Y + ((float)vp.Height - refH * k) * 0.5f;
    } else {
        sx = (float)vp.Width / refW; sy = (float)vp.Height / refH;
        if (sx < 0.25f || sx > 8.0f) sx = 1.0f;
        if (sy < 0.25f || sy > 8.0f) sy = 1.0f;
        ox = (float)vp.X; oy = (float)vp.Y;
    }
}

static void DrawCmdNow(IDirect3DDevice8* dev, const DrawCmd& cmd)
{
    if (!dev) return;
    // 同帧去重 + 压字探针（内联路径没有队列，另记一份）
    if (HasCJK(cmd.text.c_str())) {
        DWORD now = GetTickCount();
        if (now != g_inlineTick) { g_inlineTick = now; g_inlineRects.clear(); }
        float w = (float)MeasureWidth(cmd.text.c_str(), cmd.text.size(), cmd.px);
        FrameBox r;
        r.w = w; r.h = (float)cmd.px;
        r.x = cmd.center ? cmd.x - w * 0.5f : cmd.x;
        r.y = cmd.y;
        r.t = cmd.text;
        r.c = cmd.color;
        for (size_t i = 0; i < g_inlineRects.size(); ++i) {
            const FrameBox& o = g_inlineRects[i];
            // 只跳过“同文本、同位置、同字号、同颜色”的重复提交（纯叠画）。
            // 颜色不同的必须照画——引擎会按普通/高亮各交一次，跳过会把要显示的那层吃掉。
            if (o.c == r.c && o.t == r.t &&
                fabsf(o.x - r.x) < 0.5f && fabsf(o.y - r.y) < 0.5f && o.w == r.w)
                return;
        }
        // 同帧重复不再跳过：引擎会按“普通/高亮”等不同颜色各画一次，跳过第一次会把
        // 真正该显示的那层吃掉，看起来就是“文字不见了”。重画一次最稳妥（v1.1.9 实测）。
        g_inlineRects.push_back(r);
    }

    float sx, sy, ox, oy;
    FrameMapping(dev, sx, sy, ox, oy);
    SavedState st;
    memset(&st, 0, sizeof(st));
    SaveState(dev, st);
    bool ok = false;
    if (g_backend == BACKEND_ATLAS) {
        AtlasPage* a = GetAtlasForPx(cmd.px);
        if (a && AtlasCovers(a, cmd.text) && AtlasEnsureTexture(dev, *a)) {
            ApplyPipeline(dev, a->tex, a->px > cmd.px, cmd.additive);
            ok = DrawAtlasString(dev, a, cmd.text, cmd.x + g_offX, cmd.y + g_offY, cmd.color, cmd.px,
                                 sx, sy, ox, oy, 0.0f,
                                 cmd.clipL + g_offX, cmd.clipT + g_offY,
                                 cmd.clipR + g_offX, cmd.clipB + g_offY, cmd.font, cmd.center) != 0;
        }
    }
    // 图集缺字 / 页缺失 → 回落 GDI（和队列路径一样）。以前内联路径没有这一步，
    // 只要有一个字不在图集里，整串就一个字都不画——菜单里就表现为“文字丢失”。
    if (!ok) {
        float needW = (float)MeasureWidth(cmd.text.c_str(), cmd.text.size(), cmd.px);
        if (needW > 2000.0f) {          // 单行超过 2048 纹理上限：GDI 也画不下，直接跳过
            RestoreState(dev, st);
            return;
        }
        TexItem* t = GetTextTexture(dev, cmd.text, cmd.px);
        if (t && t->tex) {
            ApplyPipeline(dev, t->tex, false, cmd.additive);
            float cx0 = cmd.x + g_offX - (float)t->ox, cy0 = cmd.y + g_offY - (float)t->oy;
            float cx1 = cx0 + (float)t->w, cy1 = cy0 + (float)t->h;
            float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
            if (CropQuad(cx0, cy0, cx1, cy1, u0, v0, u1, v1,
                         cmd.clipL + g_offX, cmd.clipT + g_offY,
                         cmd.clipR + g_offX, cmd.clipB + g_offY)) {
                float x0 = ox + cx0 * sx, y0 = oy + cy0 * sy;
                float x1 = ox + cx1 * sx, y1 = oy + cy1 * sy;
                TLVertex v[6] = {
                    { x0, y0, 0.0f, 1.0f, cmd.color, u0, v0 },
                    { x1, y0, 0.0f, 1.0f, cmd.color, u1, v0 },
                    { x1, y1, 0.0f, 1.0f, cmd.color, u1, v1 },
                    { x0, y0, 0.0f, 1.0f, cmd.color, u0, v0 },
                    { x1, y1, 0.0f, 1.0f, cmd.color, u1, v1 },
                    { x0, y1, 0.0f, 1.0f, cmd.color, u0, v1 },
                };
                dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(TLVertex));
                ok = true;
            }
        } else {
            static int miss = 0;
            if (miss < 8) { ++miss; Log("inline: no atlas & no gdi for \"%s\" px=%d", WideToUtf8(cmd.text.c_str()).c_str(), cmd.px); }
        }
    }
    RestoreState(dev, st);
    (void)ok;
}

static void DrawQueue(IDirect3DDevice8* dev)
{
    // 刚改过分辨率/全屏：设备还在重建，整帧跳过（SetRes 钩子已经把纹理放掉了）
    if ((LONG)(g_skipUntil - (LONG)GetTickCount()) > 0) {
        EnterCriticalSection(&g_cmdLock);
        g_pending.clear();
        LeaveCriticalSection(&g_cmdLock);
        return;
    }
    // 设备正在丢失/重置（改分辨率、切全屏、Alt-Tab）时，任何 D3D 调用都可能崩在 d3d8 里
    // （2026-12-03 实测：改分辨率 → EIP 落在 d3d8.dll、read at 0）。先问一句，没就绪就整帧跳过。
    if (!DeviceUsable(dev)) return;
    HRESULT coop = dev->TestCooperativeLevel();
    if (coop != D3D_OK) {
        static DWORD lastLog = 0, lastHr = 0;
        DWORD now = GetTickCount();
        if (lastHr != (DWORD)coop || now - lastLog > 3000) {
            lastLog = now; lastHr = (DWORD)coop;
            Log("P2 device not ready hr=0x%08lX; skip draw this frame", (unsigned long)coop);
        }
        EnterCriticalSection(&g_cmdLock);
        g_pending.clear();                 // 丢弃本帧指令，避免重置后补画一堆旧字
        LeaveCriticalSection(&g_cmdLock);
        return;
    }
    g_lastDev = dev;

    // 字幕：全部参数来自 yaml。参考空间固定 640×480（engine_draw 模式下就是这个坐标系）。
    SubtitlePump();
    const float subW = 640.0f, subH = 480.0f;
    const float anchorY = subH * (g_subYPct > 0.0f ? g_subYPct : 91.7f) * 0.01f;

    // 过场视频优先：视频在放时只显示 SRT 当前句。
    std::wstring vtext;
    bool vidOn = UpdateVideoSubtitle(GetTickCount(), &vtext);

    auto wrapCh = [&](const std::wstring& text, int spx, std::vector<std::wstring>& lines) {
        float maxW = subW * (g_subWidthPct > 0.0f ? g_subWidthPct : 100.0f) * 0.01f;
        if (maxW > g_subMaxW && g_subWidthPct <= 0.0f) maxW = g_subMaxW;
        WrapSubtitle(text, maxW, spx, lines);
        if (g_subMaxLines > 0 && (int)lines.size() > g_subMaxLines)
            lines.erase(lines.begin(), lines.end() - g_subMaxLines);
    };
    auto drawCh = [&](const std::vector<std::wstring>& lines, int spx, int bg, float yLast) {
        const float lh = (float)spx * g_subLineH;
        float maxW = subW * (g_subWidthPct > 0.0f ? g_subWidthPct : 100.0f) * 0.01f;
        if (maxW > g_subMaxW && g_subWidthPct <= 0.0f) maxW = g_subMaxW;
        const int n = (int)lines.size();
        for (int i = 0; i < n; ++i) {
            float y = yLast - (float)(n - 1 - i) * lh;
            float tw = MeasureCanvasWidth(spx, lines[i]);
            float x = g_subCenter ? subW * 0.5f : (subW - maxW) * 0.5f;
            if (bg > 0)
                QueueRect(x - tw * 0.5f - g_subBgPadX, y - g_subBgPadY,
                          tw + g_subBgPadX * 2.0f, lh,
                          ((DWORD)bg << 24) | 0x00000000u);
            QueueText(spx, lines[i], x, y, g_subColor,
                      -1e9f, -1e9f, 1e9f, 1e9f, nullptr, false, g_subCenter != 0,
                      g_subGdi != 0);
        }
    };

    if (vidOn) {
        // 视频期间屏蔽游戏内字幕，避免叠两条
        if (!vtext.empty()) {
            int spx = g_videoPx > 0 ? g_videoPx : (g_subPx > 0 ? g_subPx : 16);
            std::vector<std::wstring> vl;
            wrapCh(vtext, spx, vl);
            drawCh(vl, spx, g_videoBg >= 0 ? g_videoBg : g_subBg, anchorY);
        }
    } else if (!g_subCanvas && g_subEnabled) {
        DWORD now = GetTickCount();
        bool mainOn = ChShowing(g_chMain, now);
        bool barkOn = g_barkChannel && ChShowing(g_chBark, now);
        const int mainPx = g_subPx > 0 ? g_subPx : 16;
        const int barkPx = g_barkPx > 0 ? g_barkPx : mainPx;
        std::vector<std::wstring> ml, bl;
        if (mainOn) wrapCh(g_chMain.text, mainPx, ml);
        if (barkOn) wrapCh(g_chBark.text, barkPx, bl);
        float mainLast = anchorY, barkLast = anchorY;
        const float lhM = (float)mainPx * g_subLineH, lhB = (float)barkPx * g_subLineH;
        if (!ml.empty()) {
            float top = mainLast - (float)(ml.size() - 1) * lhM - (float)mainPx;
            if (top < 0.0f) mainLast -= top;
        }
        if (!bl.empty()) {
            if (!ml.empty()) {
                float mainBottom = mainLast + (float)mainPx;
                float gap = (float)barkPx / 3.0f + 2.0f;
                barkLast = mainBottom + gap + (float)(bl.size() - 1) * lhB;
            } else {
                float top = barkLast - (float)(bl.size() - 1) * lhB - (float)barkPx;
                if (top < 0.0f) barkLast -= top;
            }
        }
        // 底部越界：整组上移（SCSC 式：主框 SPEECH+非 bark TALK 在上，bark 框在下）
        float bottom = bl.empty() ? (mainLast + (float)mainPx) : (barkLast + (float)barkPx);
        float overflow = bottom - (subH - 2.0f);
        if (overflow > 0.0f) {
            mainLast -= overflow;
            barkLast -= overflow;
            if (mainLast < 0.0f) mainLast = 0.0f;
            if (barkLast < 0.0f) barkLast = 0.0f;
        }
        if (!ml.empty()) drawCh(ml, mainPx, g_subBg, mainLast);
        if (!bl.empty()) drawCh(bl, barkPx, g_barkBg, barkLast);
    }

    EnterCriticalSection(&g_cmdLock);
    g_drawing.swap(g_pending);
    g_frameRects.clear();                      // 上一帧的矩形用完就丢
    LeaveCriticalSection(&g_cmdLock);
    if (g_drawing.empty()) return;

    // 图集纹理在 BeginScene 之前准备（16 MB 上传 / LockRect 不放场景里做）
    if (g_backend == BACKEND_ATLAS) {
        int seenPx[8], nSeen = 0;
        for (size_t i = 0; i < g_drawing.size() && nSeen < 8; ++i) {
            int px = g_drawing[i].px;
            bool dup = false;
            for (int k = 0; k < nSeen; ++k) if (seenPx[k] == px) { dup = true; break; }
            if (dup) continue;
            seenPx[nSeen++] = px;
            AtlasPage* a = GetAtlasForPx(px);
            if (a) AtlasEnsureTexture(dev, *a);
        }
    }

    // 跟随引擎当前的 2D 混合：DESTBLEND=ONE 视为加法
    bool additive = (g_textStyle == 2);
    if (g_textStyle == 0) {
        DWORD db = 0, ab = 0;
        dev->GetRenderState(D3DRS_ALPHABLENDENABLE, &ab);
        dev->GetRenderState(D3DRS_DESTBLEND, &db);
        additive = (ab != 0) && (db == 2);
    }

    SavedState st;
    memset(&st, 0, sizeof(st));
    SaveState(dev, st);
    HRESULT hs = dev->BeginScene();
    bool began = SUCCEEDED(hs);

    // 画布坐标 → 视口坐标
    D3DVIEWPORT8 vp;
    memset(&vp, 0, sizeof(vp));
    bool vpOk = SUCCEEDED(dev->GetViewport(&vp)) && vp.Width > 0 && vp.Height > 0;
    if (vpOk) { g_fullVp = vp; g_fullVpOk = true; }
    float sx = 1.0f, sy = 1.0f, ox = 0.0f, oy = 0.0f;

    float refW = g_canvasW, refH = g_canvasH;
    const char* refName = "canvas";
    bool uniform = false;
    if (g_engineDraw) {
        refW = 640.0f; refH = 480.0f;
        // 宽屏（>4:3）自动等比：字幕/自绘文字不被横向拉宽；4:3 仍按引擎的拉伸映射。
        const bool wide = vpOk && (float)vp.Width / (float)vp.Height > (4.0f / 3.0f + 0.02f);
        uniform = (g_engineFit != 0) || wide;
        refName = uniform ? "engine640fit" : "engine640";
    } else if (g_uiMode == 2) {
        refW = 0.0f; refH = 0.0f; refName = "off";
    } else if (g_uiMode == 1) {
        refW = (float)g_uiW; refH = (float)g_uiH; refName = "fixed";
    } else if (refW < 640.0f || refH < 360.0f) {
        refW = (float)g_uiW; refH = (float)g_uiH; refName = "ui640";
    }
    if (vpOk && refW > 0.0f && refH > 0.0f) {
        if (uniform) {
            float k = (float)vp.Width / refW;
            float k2 = (float)vp.Height / refH;
            if (k2 < k) k = k2;                       // 等比：取较小的一边
            if (k < 0.25f || k > 8.0f) k = 1.0f;
            if (fabsf(k - 1.0f) < 0.01f) k = 1.0f;
            sx = sy = k;
            ox = (float)vp.X + ((float)vp.Width  - refW * k) * 0.5f;   // 居中
            oy = (float)vp.Y + ((float)vp.Height - refH * k) * 0.5f;
        } else {
            sx = (float)vp.Width / refW;
            sy = (float)vp.Height / refH;
            if (sx < 0.25f || sx > 8.0f) sx = 1.0f;
            if (sy < 0.25f || sy > 8.0f) sy = 1.0f;
            if (fabsf(sx - 1.0f) < 0.01f) sx = 1.0f;
            if (fabsf(sy - 1.0f) < 0.01f) sy = 1.0f;
            ox = (float)vp.X;
            oy = (float)vp.Y;
        }
    }
    long drawn = 0, nAtlas = 0, nGdi = 0;
    for (size_t i = 0; i < g_drawing.size(); ++i) {
        const DrawCmd& cmd = g_drawing[i];
        if (cmd.plate) {                       // 字幕底色：纯色矩形
            IDirect3DTexture8* wt = EnsureWhiteTex(dev);
            if (!wt) continue;
            ApplyPipeline(dev, wt, false, false);
            float x0 = ox + cmd.x * sx, y0 = oy + cmd.y * sy;
            float x1 = x0 + cmd.w * sx, y1 = y0 + cmd.h * sy;
            TLVertex v[6] = {
                { x0, y0, 0.0f, 1.0f, cmd.color, 0.0f, 0.0f },
                { x1, y0, 0.0f, 1.0f, cmd.color, 0.0f, 0.0f },
                { x1, y1, 0.0f, 1.0f, cmd.color, 0.0f, 0.0f },
                { x0, y0, 0.0f, 1.0f, cmd.color, 0.0f, 0.0f },
                { x1, y1, 0.0f, 1.0f, cmd.color, 0.0f, 0.0f },
                { x0, y1, 0.0f, 1.0f, cmd.color, 0.0f, 0.0f },
            };
            dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(TLVertex));
            ++drawn;
            continue;
        }
        if (g_backend == BACKEND_ATLAS && !cmd.gdiOnly) {
            AtlasPage* a = GetAtlasForPx(cmd.px);
            if (a && AtlasCovers(a, cmd.text) && AtlasEnsureTexture(dev, *a)) {
                ApplyPipeline(dev, a->tex, a->px > cmd.px, cmd.additive);   // 超采样页 → LINEAR；混合跟随引擎
                if (DrawAtlasString(dev, a, cmd.text, cmd.x + g_offX, cmd.y + g_offY, cmd.color, cmd.px,
                                    sx, sy, ox, oy, 0.0f,
                                    cmd.clipL + g_offX, cmd.clipT + g_offY,
                                    cmd.clipR + g_offX, cmd.clipB + g_offY, cmd.font, cmd.center)) {
                    ++drawn; ++nAtlas;
                    continue;
                }
            }
            // 缺字 / 页缺失 → 本串回落到 GDI（不会整屏空白）
        }
        TexItem* t = GetTextTexture(dev, cmd.text, cmd.px);
        if (!t || !t->tex) continue;
        ApplyPipeline(dev, t->tex, false, cmd.additive);
        // 用墨迹包围盒把字形左上角对齐到引擎给的坐标，再整体映射到视口
        float cx0 = cmd.x + g_offX - (float)t->ox, cy0 = cmd.y + g_offY - (float)t->oy;
        float cx1 = cx0 + (float)t->w, cy1 = cy0 + (float)t->h;
        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
        if (!CropQuad(cx0, cy0, cx1, cy1, u0, v0, u1, v1,
                      cmd.clipL + g_offX, cmd.clipT + g_offY,
                      cmd.clipR + g_offX, cmd.clipB + g_offY)) {
            ++drawn; ++nGdi;                       // 被裁剪掉也算“画过了”，不再画
            continue;
        }
        float x0 = ox + cx0 * sx, y0 = oy + cy0 * sy;
        float x1 = ox + cx1 * sx, y1 = oy + cy1 * sy;
        TLVertex v[6] = {
            { x0, y0, 0.0f, 1.0f, cmd.color, u0, v0 },
            { x1, y0, 0.0f, 1.0f, cmd.color, u1, v0 },
            { x1, y1, 0.0f, 1.0f, cmd.color, u1, v1 },
            { x0, y0, 0.0f, 1.0f, cmd.color, u0, v0 },
            { x1, y1, 0.0f, 1.0f, cmd.color, u1, v1 },
            { x0, y1, 0.0f, 1.0f, cmd.color, u0, v1 },
        };
        dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST, 2, v, sizeof(TLVertex));
        ++drawn; ++nGdi;
    }

    if (began) dev->EndScene();
    RestoreState(dev, st);

    g_drawing.clear();
    g_canvasW = 0.0f;      // 每帧重新统计画布尺寸
    g_canvasH = 0.0f;
}


// 改分辨率 / 切全屏的唯一入口：UD3DRenderDevice::SetRes(UViewport*, int w, int h, int bpp)
// 在它前后把本插件持有的 D3D 资源全部放掉，并停画一会儿，等设备重建完再恢复。
//
// 冗余 SetRes 跳过（v1.2.8，对齐 SC1 WidescreenFix 的 UD3DRenderDeviceSetRes 做法）：
//   启动期实测会出现同分辨率连续两次 SetRes（间隔约 0.3~0.6s，第二次紧跟 Intro.bik
//   BinkOpen 之后 7ms）：第一次建好设备与 D3D8 对象，第二次走设备重置路径释放了它们，
//   但 D3DDrv 在 [renderDev+0x4698+0x30/+34] 持有的两个 D3D8 接口指针未清空；随后第一次
//   Unlock（D3DDrv+0x90E8760）再次 Release → d3d8.dll+0x2409B/2409D use-after-free
//   （12-17 09:45、12-18 11:42、12:36 三次同型崩溃，均无 ASI/WSF 栈帧）。
//   参数与上次成功的 SetRes 相同、设备存在且 TestCooperativeLevel()==D3D_OK 时，这次调用
//   不会改变任何状态：直接返回 1，不触发设备重置。设备丢失（DEVICELOST/NOTRESET）或参数
//   不同仍走原路径。日志带 caller（调用方 模块+RVA）便于追踪第二次 SetRes 的来源。
typedef int (__attribute__((thiscall)) *SetRes_t)(void* self, void* vp, int w, int h, int bpp);
static SetRes_t g_origSetRes = nullptr;
static int g_setResW = 0, g_setResH = 0, g_setResBpp = 0;   // 上次成功 SetRes 的参数
static bool g_setResSeen = false;

static int __attribute__((thiscall)) HookSetRes(void* self, void* vp, int w, int h, int bpp)
{
    g_renderDev = self;
    void* caller = __builtin_return_address(0);
    char cs[160];
    FormatCaller(caller, cs, sizeof(cs));
    Log("P2 renderDev=%p lastDev=%p caller=%s", self, g_lastDev, cs);
    Log("P2 SetRes %dx%d bpp=%d -> release d3d caches", w, h, bpp);
    if (g_setResSeen && w == g_setResW && h == g_setResH && bpp == g_setResBpp) {
        IDirect3DDevice8* dev = FindDevice(self);
        if (dev && DeviceUsable(dev)) {
            HRESULT coop = dev->TestCooperativeLevel();
            if (coop == D3D_OK) {
                Log("P2 SetRes redundant (%dx%d bpp=%d, device OK) -> skip", w, h, bpp);
                return 1;
            }
            Log("P2 SetRes same args but device coop=0x%08lX -> continue", (unsigned long)coop);
        }
    }
    ReleaseD3DCaches();
    g_skipUntil = (LONG)GetTickCount() + 1500;
    int r = g_origSetRes ? g_origSetRes(self, vp, w, h, bpp) : 0;
    g_skipUntil = (LONG)GetTickCount() + 1500;
    if (r) { g_setResW = w; g_setResH = h; g_setResBpp = bpp; g_setResSeen = true; }
    Log("P2 SetRes done ret=%d", r);
    return r;
}

static void __attribute__((thiscall)) HookPresent(void* self, void* viewport)
{
    if (g_render && !g_presentBroken) {
        IDirect3DDevice8* dev = FindDevice(self);
        if (!dev) {
            static bool logged = false;
            if (!logged) {
                logged = true;
                void* raw = self ? *(void**)((char*)self + g_devOffset) : nullptr;
                const char* mod = raw ? ModuleNameOf(*(void**)raw) : nullptr;
                Log("P2 device not found: self=%p raw[+0x%X]=%p vtable=%p module=%s",
                    self, g_devOffset, raw, raw ? *(void**)raw : nullptr, mod ? mod : "(n/a)");
            }
            g_presentBroken = true;
        } else {
            DrawQueue(dev);
        }
    }
    if (g_origPresent) g_origPresent(self, viewport);
}

// 同一套绘制，但挂在 UD3DRenderDevice::Unlock 上：Uplay 钩的是 Present，
// 换到 Unlock 可以避开与它的状态冲突。
typedef void (__attribute__((thiscall)) *Unlock_t)(void* self, void* ri);
static Unlock_t g_origUnlock = nullptr;

static void __attribute__((thiscall)) HookUnlock(void* self, void* ri)
{
    if (g_render && !g_presentBroken) {
        IDirect3DDevice8* dev = FindDevice(self);
        if (dev) {
            DrawQueue(dev);
        } else {
            g_presentBroken = true;
            Log("P2 unlock: device not found");
        }
    }
    if (g_origUnlock) g_origUnlock(self, ri);
}

