// ---- 模块安装（由 asi.cpp 组合根调用；每个函数对应一个 ModuleRegistry 模块） ----

static void* Resolve(HMODULE mod, const char* name)
{
    void* p = (void*)GetProcAddress(mod, name);
    Log("resolve %s -> %p", name, p);
    return p;
}

static void AsiResolveCoreSymbols()
{
    HMODULE core = GetModuleHandleA("Core.dll");
    if (!core) core = LoadLibraryA("Core.dll");
    if (core) {
        if (!g_getName)
            g_getName = (GetName_t)GetProcAddress(core, "?GetName@UObject@@QBEPB_WXZ");
        if (!g_getClass)
            g_getClass = (GetClass_t)GetProcAddress(core, "?GetClass@UObject@@QBEPAVUClass@@XZ");
        if (!g_coreLocalize)
            g_coreLocalize = (CoreLocalize_t)GetProcAddress(core, "?Localize@@YAPB_WPB_W000H@Z");
        if (!g_coreLocalize)
            g_coreLocalize = (CoreLocalize_t)GetProcAddress(core, "?Localize@@YAPBGPBG000H@Z");
        if (!g_gmalloc) {
            void** pp = (void**)GetProcAddress(core, "?GMalloc@@3PAVFMalloc@@A");
            if (pp) g_gmalloc = *pp;
        }
    }
    Log("core symbols: GetName=%p GetClass=%p Localize=%p GMalloc=%p",
        (void*)g_getName, (void*)g_getClass, (void*)g_coreLocalize, g_gmalloc);
}

static bool AsiInstallVideoModule(void*)
{
    EnsureVideoHooks();
    return true;
}

static bool AsiInstallEngineTextModule(void* ctx)
{
    HMODULE engine = (HMODULE)ctx;
    g_remapChar = (RemapChar_t)Resolve(engine, "?RemapChar@UFont@@QAE_W_W@Z");
    g_texInit = (TexInit_t)Resolve(engine, "?Init@UTexture@@UAEXHH@Z");
    g_texDestroy = (TexDestroy_t)Resolve(engine, "?Destroy@UTexture@@UAEXXZ");
    g_texGetRI = (TexGetRI_t)Resolve(engine, "?GetRenderInterface@UTexture@@UAEPAVFBaseTexture@@XZ");
    g_texGetTime = (TexGetTime_t)Resolve(engine, "?GetLastUpdateTime@UTexture@@QAENXZ");
    g_texSetTime = (TexSetTime_t)Resolve(engine, "?SetLastUpdateTime@UTexture@@QAEXN@Z");
    g_fstCtor = (FStaticCtor_t)Resolve(engine, "??0FStaticTexture@@QAE@PAVUTexture@@@Z");

    struct Item { void* target; void* detour; void** orig; const char* name; };
    Item items[] = {
        { Resolve(engine, "?WrappedPrint@UCanvas@@IAAXW4ERenderStyle@@AAH1PAVUFont@@HPB_W@Z"),
          (void*)&HookWrappedPrint, (void**)&g_origWrapped, "WrappedPrint" },
        { Resolve(engine, "?ClippedPrint@UCanvas@@UAEXPAVUFont@@MMHPB_W@Z"),
          (void*)&HookClippedPrint, (void**)&g_origClipped, "ClippedPrint" },
        { Resolve(engine, "?TextSize@UCanvas@@UAEXPB_WPAM1@Z"),
          (void*)&HookTextSize, (void**)&g_origTextSize, "TextSize" },
        { Resolve(engine, "?ClippedStrLen@UCanvas@@UAEXPAVUFont@@MMAAH1PB_W@Z"),
          (void*)&HookClippedStrLen, (void**)&g_origClippedStrLen, "ClippedStrLen" },
        { Resolve(engine, "?WrapStringToArray@UCanvas@@UAEXPB_WPAV?$TArray@VFString@@$0A@@@MPAVUFont@@_W@Z"),
          (void*)&HookWrapStringToArray, (void**)&g_origWrap, "WrapStringToArray" },
        { Resolve(engine, "?DrawTileStretched@UCanvas@@UAEXPAVUMaterial@@MMMM@Z"),
          (void*)&HookDrawTileStretched, (void**)&g_origTileStretch, "DrawTileStretched" },
    };
    int installed = 0;
    for (int idx = 0; idx < 6; ++idx) {
        Item& it = items[idx];
        if (!(g_hookMask & (1 << idx))) { Log("skip %s (hookmask)", it.name); continue; }
        if (!it.target) { Log("skip %s (null)", it.name); continue; }
        MH_STATUS st = MH_CreateHook(it.target, it.detour, it.orig);
        Log("MH_CreateHook %s -> %d", it.name, (int)st);
        if (st == MH_OK) {
            st = MH_EnableHook(it.target);
            Log("MH_EnableHook %s -> %d", it.name, (int)st);
            if (st == MH_OK) ++installed;
        }
    }

    // 逐字绘制函数（未导出，按 Engine.dll + RVA 安装；先验 prologue）
    if ((g_render || g_blit) && (g_hookMask & 64)) {
        unsigned char* blit = (unsigned char*)engine + 0x1458A0;
        static const unsigned char sig[9] = { 0x55, 0x8B, 0xEC, 0x8B, 0x45, 0x08, 0x83, 0xEC, 0x38 };
        if (memcmp(blit, sig, sizeof(sig)) != 0) {
            Log("blit: prologue mismatch at %p, skip", blit);
        } else if (MH_CreateHook(blit, (void*)&HookBlitText, (void**)&g_origBlit) == MH_OK) {
            MH_EnableHook(blit);
            Log("blit: hooked %p (Engine+0x1458A0)", blit);
            ++installed;
        } else {
            Log("blit: MH_CreateHook failed");
        }
    }
    return installed > 0;
}

static bool HookOne(const char* tag, void* target, void* detour, void** orig)
{
    if (!target) { Log("%s hook failed (null)", tag); return false; }
    MH_STATUS st = MH_CreateHook(target, detour, orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st == MH_OK) { Log("%s hooked %p", tag, target); return true; }
    Log("%s hook failed (%p, st=%d)", tag, target, (int)st);
    return false;
}

static bool AsiInstallSubtitleModule(void*)
{
    if (!g_subEnabled) return true;
    bool ok = true;

    // SND：事件样本开始（SND+0x15DD0），拿事件 id 与采样数/采样率
    HMODULE snd = GetModuleHandleA("SNDDSound3DDLL.dll");
    if (!snd) snd = LoadLibraryA("SNDDSound3DDLL.dll");
    if (snd) {
        void* pi = (void*)((char*)snd + 0x15DD0);
        static const unsigned char sig[13] = { 0x55,0x8B,0xEC,0x8B,0x4D,0x0C,0x8B,0x45,0x08,0x83,0xF9,0xFF,0x74 };
        if (memcmp(pi, sig, 13) != 0) {
            Log("[SND] playinit prologue mismatch at %p; subtitle disabled", pi);
            ok = false;
        } else if (!HookOne("[SND] playinit", pi, (void*)&HookPlayInit, (void**)&g_origPlayInit)) {
            ok = false;
        }
    } else {
        Log("[SND] SNDDSound3DDLL not loaded");
        ok = false;
    }

    // 字幕：钩 AEPattern::Speech / Talk 与 EPawn::_Talk
    HMODULE ech = GetModuleHandleA("Echelon.dll");
    if (!ech) ech = LoadLibraryA("Echelon.dll");
    if (!ech) {
        Log("subtitle: Echelon.dll not loaded");
        return false;
    }
    void* talk = (void*)GetProcAddress(ech, "?Talk@AEPattern@@QAEXPAVUSound@@HMHM@Z");
    void* speech = (void*)GetProcAddress(ech, "?Speech@AEPattern@@QAEXVFString@@PAVUSound@@HEEMH@Z");
    void* ptalk = (void*)GetProcAddress(ech, "?_Talk@AEPawn@@QAEHPAVUSound@@_N@Z");
    if (!HookOne("subtitle: Speech", speech, (void*)&HookSpeech, (void**)&g_origSpeech)) ok = false;
    if (!HookOne("subtitle: EPawn::_Talk", ptalk, (void*)&HookPawnTalk, (void**)&g_origPawnTalk)) ok = false;
    if (!HookOne("subtitle: Talk", talk, (void*)&HookTalk, (void**)&g_origTalk)) ok = false;
    SubtitleLoad();
    Log("subtitle: ready (subTable=%d speechCatalogKeys=%d)%s",
        (int)g_subTable.size(), (int)g_speechCatalog.size(), ok ? "" : " [partial]");
    return ok;
}

static bool AsiInstallRenderModule(void*)
{
    if (!g_render) {
        Log("render=0; drawing disabled");
        return true;
    }
    HMODULE d3ddrv = nullptr;
    for (int i = 0; i < 600 && !d3ddrv; ++i) {
        d3ddrv = GetModuleHandleA("D3DDrv.dll");
        if (!d3ddrv) Sleep(100);
    }
    if (!d3ddrv) {
        Log("P2 D3DDrv.dll not found; overlay disabled");
        return false;
    }
    bool ok = true;
    void* setres = Resolve(d3ddrv, "?SetRes@UD3DRenderDevice@@UAEHPAVUViewport@@HHH@Z");
    if (!setres) {
        Log("P2 SetRes not resolved");
        ok = false;
    } else {
        MH_STATUS st = MH_CreateHook(setres, (void*)&HookSetRes, (void**)&g_origSetRes);
        Log("MH_CreateHook SetRes -> %d", (int)st);
        if (st == MH_OK) { st = MH_EnableHook(setres); Log("MH_EnableHook SetRes -> %d", (int)st); }
        if (st != MH_OK) ok = false;
    }
    if (g_unlockDraw) {
        void* unlock = Resolve(d3ddrv, "?Unlock@UD3DRenderDevice@@UAEXPAVFRenderInterface@@@Z");
        if (!unlock) {
            Log("P2 Unlock not resolved; fallback to Present");
        } else {
            MH_STATUS st = MH_CreateHook(unlock, (void*)&HookUnlock, (void**)&g_origUnlock);
            Log("MH_CreateHook Unlock -> %d", (int)st);
            if (st == MH_OK) {
                st = MH_EnableHook(unlock);
                Log("MH_EnableHook Unlock -> %d", (int)st);
            }
            return ok && st == MH_OK;
        }
    }
    void* present = Resolve(d3ddrv, "?Present@UD3DRenderDevice@@UAEXPAVUViewport@@@Z");
    if (!present) {
        Log("P2 Present not resolved; overlay disabled");
        return false;
    }
    MH_STATUS st = MH_CreateHook(present, (void*)&HookPresent, (void**)&g_origPresent);
    Log("MH_CreateHook Present -> %d", (int)st);
    if (st == MH_OK) {
        st = MH_EnableHook(present);
        Log("MH_EnableHook Present -> %d", (int)st);
    }
    return ok && st == MH_OK;
}

static void AsiRegisterModules(asi::ModuleRegistry& reg)
{
    reg.Add("video", AsiInstallVideoModule, nullptr);
    reg.Add("engine-text", AsiInstallEngineTextModule, nullptr);
    reg.Add("subtitle", AsiInstallSubtitleModule, nullptr);
    reg.Add("render", AsiInstallRenderModule, nullptr);
}

static DWORD WINAPI AsiInitThread(LPVOID)
{
    HMODULE engine = nullptr;
    for (int i = 0; i < 300 && !engine; ++i) {
        engine = GetModuleHandleA("Engine.dll");
        if (!engine) Sleep(100);
    }
    if (!engine) { Log("Engine.dll not found; abort"); return 0; }

    AsiResolveCoreSymbols();
    MH_STATUS mh = MH_Initialize();
    if (mh != MH_OK && mh != MH_ERROR_ALREADY_INITIALIZED) {
        Log("MH_Initialize failed (%d)", (int)mh);
        return 0;
    }

    g_modules.InitAll((void*)engine);
    Log("init complete; Engine.dll base=%p", engine);
    return 0;
}
