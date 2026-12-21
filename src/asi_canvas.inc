// ---- 引擎画布字幕（实验通道） ----

// =====================================================================
// 走“引擎画布”画字幕（官方繁中就是这条路：Canvas.SetPos / DrawTextAligned）
// 不碰 D3D 设备，因此不会和 Uplay 的 D3D8 钩子抢状态。
// =====================================================================
static bool  g_inSubDraw = false;
static DWORD g_subCanvasTick = 0;

static void DrawSubtitleOnCanvas(void* canvas)
{
    if (!canvas || g_inSubDraw) return;
    if (!g_subEnabled || g_chMain.text.empty()) return;
    if (!ChShowing(g_chMain, GetTickCount())) return;

    unsigned char* c = (unsigned char*)canvas;
    void* font = *(void**)(c + CV_FONT);
    if (!font || !g_origClipped) return;

    DWORD oldColor = *(DWORD*)(c + CV_COLOR);
    float ox = *(float*)(c + CV_ORGX), oy = *(float*)(c + CV_ORGY);
    float cx = *(float*)(c + CV_CURX), cy = *(float*)(c + CV_CURY);
    float clipX = *(float*)(c + CV_CLIPX), clipY = *(float*)(c + CV_CLIPY);

    *(float*)(c + CV_ORGX) = 0.0f;  *(float*)(c + CV_ORGY) = 0.0f;
    *(float*)(c + CV_CLIPX) = 640.0f; *(float*)(c + CV_CLIPY) = 480.0f;
    *(DWORD*)(c + CV_COLOR) = g_subColor;

    int w = 0;
    if (g_origClippedStrLen) {
        int xl = 0, yl = 0;
        g_origClippedStrLen(canvas, font, 0.0f, 0.0f, &xl, &yl, g_chMain.text.c_str());
        w = xl;
    }
    float x = (640.0f - (float)w) * 0.5f;
    if (x < 0.0f) x = 0.0f;
    float y = g_subY;

    g_inSubDraw = true;
    g_origClipped(canvas, font, x, y, 0, g_chMain.text.c_str());
    g_inSubDraw = false;

    *(DWORD*)(c + CV_COLOR) = oldColor;
    *(float*)(c + CV_ORGX) = ox;  *(float*)(c + CV_ORGY) = oy;
    *(float*)(c + CV_CURX) = cx;  *(float*)(c + CV_CURY) = cy;
    *(float*)(c + CV_CLIPX) = clipX; *(float*)(c + CV_CLIPY) = clipY;
}

static void __attribute__((thiscall)) HookDrawTileStretched
    (void* canvas, void* material, float xl, float yl, float u, float v)
{
    if (g_origTileStretch) g_origTileStretch(canvas, material, xl, yl, u, v);
    if (g_subCanvas) {
        DWORD now = GetTickCount();
        if (now != g_subCanvasTick) { g_subCanvasTick = now; DrawSubtitleOnCanvas(canvas); }
    }
}

