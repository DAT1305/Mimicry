// =====================================================
// OVERRIDE: SteamApps (Manual with Hook)
// =====================================================
__attribute__((dllexport)) void* SteamApps() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;

    typedef void* (*Func_t)();
    static Func_t realFunc = nullptr;
    if (!realFunc) realFunc = (Func_t)GetProcAddress(real, "SteamApps");
    
    void* result = nullptr;
    if (realFunc) {
        result = realFunc();
        // Hook ISteamApps methods
        if (result) {
            void** vtable = *(void***)result;
            // Hook BIsSubscribedApp (index 6)
            if (MH_CreateHook(vtable[6], (void*)Detour_BIsSubscribedApp, (void**)&g_OrigBIsSubscribedApp) == MH_OK)
                 MH_EnableHook(vtable[6]);
            // Hook BIsDlcInstalled (index 7)
            if (MH_CreateHook(vtable[7], (void*)Detour_BIsDlcInstalled, (void**)&g_OrigBIsDlcInstalled) == MH_OK)
                 MH_EnableHook(vtable[7]);
        }
    }
    return result;
}

__attribute__((dllexport)) void* SteamUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*Func_t)();
    static Func_t realFunc = nullptr;
    if (!realFunc) realFunc = (Func_t)GetProcAddress(real, "SteamUtils");
    if (realFunc) return realFunc();
    return nullptr;
}

__attribute__((dllexport)) void* SteamUser() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*Func_t)();
    static Func_t realFunc = nullptr;
    if (!realFunc) realFunc = (Func_t)GetProcAddress(real, "SteamUser");
    if (realFunc) return realFunc();
    return nullptr;
}

__attribute__((dllexport)) void* SteamClient() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*Func_t)();
    static Func_t realFunc = nullptr;
    if (!realFunc) realFunc = (Func_t)GetProcAddress(real, "SteamClient");
    if (realFunc) return realFunc();
    return nullptr;
}
