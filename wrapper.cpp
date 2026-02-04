#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "MinHook.h"

// Forward declarations
void Log(const char* fmt, ...);
HMODULE LoadRealSteamAPI();
void SetupAppID();
void ApplyInterfaceHooks(void* interfacePtr, const char* version);
void RegisterLobbyJoinCallback();  // Register callback for lobby join
void StartCallbackPollingThread(); // Start background thread to poll callbacks
void WriteJoinRequestCallback(unsigned long long lobbyId, unsigned long long friendId); // Write callback to file

// Globals
static HMODULE g_RealSteamAPI = nullptr;
static FILE* g_Log = nullptr;
void* g_OrigBIsSubscribedApp = nullptr;
void* g_OrigBIsDlcInstalled = nullptr;
void* g_OrigBIsAppInstalled = nullptr;
void* g_OrigGetISteamApps = nullptr;
void* g_OrigGetISteamGenericInterface = nullptr;

// Config
static unsigned int g_ConfigAppID = 480;       // AppID for Steam client (default Spacewar)
static unsigned int g_ConfigRealAppID = 0;     // AppID to report to game (0 = same as ConfigAppID)
static bool g_ConfigEmulatorMode = false;      // If true, don't call real Steam - fake everything
static bool g_ConfigLoaded = false;

// Helper Implementations
void Log(const char* fmt, ...) {
    if (!g_Log) g_Log = fopen("spacewar_wrapper.log", "w");
    if (g_Log) {
        va_list args;
        va_start(args, fmt);
        vfprintf(g_Log, fmt, args);
        va_end(args);
        fprintf(g_Log, "\n");
        fflush(g_Log);
    }
}

// Load config from spacewar_wrapper.ini
void LoadConfig() {
    if (g_ConfigLoaded) return;
    g_ConfigLoaded = true;
    
    // Try to read from ini file
    FILE* f = fopen("spacewar_wrapper.ini", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof(line), f)) {
            // Skip comments and empty lines
            if (line[0] == ';' || line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
            
            // Parse AppID=xxx (for Steam client)
            unsigned int appId;
            if (sscanf(line, "AppID=%u", &appId) == 1) {
                g_ConfigAppID = appId;
                Log("[Config] Loaded AppID=%u (Steam client)", g_ConfigAppID);
            }
            // Parse RealAppID=xxx (for game to see)
            if (sscanf(line, "RealAppID=%u", &appId) == 1) {
                g_ConfigRealAppID = appId;
                Log("[Config] Loaded RealAppID=%u (game sees this)", g_ConfigRealAppID);
            }
        }
        fclose(f);
        
        // If RealAppID not set, default to ConfigAppID
        if (g_ConfigRealAppID == 0) {
            g_ConfigRealAppID = g_ConfigAppID;
        }
        Log("[Config] Final: Steam=%u, Game=%u", g_ConfigAppID, g_ConfigRealAppID);
    } else {
        // No ini file - use default 480
        g_ConfigAppID = 480;
        g_ConfigRealAppID = 480;
        Log("[Config] No spacewar_wrapper.ini, using default AppID=480");
    }
}

// Get RealAppID for game's GetAppID() calls
unsigned int GetRealAppID() {
    LoadConfig();
    return g_ConfigRealAppID;
}

// Setup AppID based on config
void SetupAppID() {
    LoadConfig();
    
    if (g_ConfigAppID == 0) {
        Log("[SpacewarWrapper] AppID=0, keeping original game AppID (no override)");
    } else {
        char appIdStr[32];
        snprintf(appIdStr, sizeof(appIdStr), "%u", g_ConfigAppID);
        SetEnvironmentVariableA("SteamAppId", appIdStr);
        Log("[SpacewarWrapper] Set SteamAppId=%s", appIdStr);
    }
}

// Get configured AppID for RestartAppIfNecessary
unsigned int GetConfiguredAppID(unsigned int originalAppID) {
    LoadConfig();
    if (g_ConfigAppID == 0) {
        return originalAppID;  // Keep original
    }
    return g_ConfigAppID;
}

HMODULE LoadRealSteamAPI() {
    if (g_RealSteamAPI) return g_RealSteamAPI;
    
    char path[MAX_PATH];
    // Get path to THIS dll
    HMODULE hThis = GetModuleHandleA("steam_api64.dll");
    if (!hThis) hThis = GetModuleHandleA(NULL); // Fallback to exe path if dll not found by name?
    
    if (GetModuleFileNameA(hThis, path, MAX_PATH) == 0) {
        Log("[Debug] Failed to get module filename");
        return nullptr;
    }
    
    // Strip filename to get directory
    char* lastSlash = strrchr(path, '\\');
    if (lastSlash) *lastSlash = '\0';
    else {
        // Fallback: try current directory
        strcpy(path, ".");
    }
    
    Log("[Debug] DLL Directory: %s", path);

    char dllPath[MAX_PATH];
    snprintf(dllPath, sizeof(dllPath), "%s\\steam_api64.dll.original", path);
    Log("[Debug] Trying to load: %s", dllPath);
    g_RealSteamAPI = LoadLibraryA(dllPath);
    
    if (!g_RealSteamAPI) {
        snprintf(dllPath, sizeof(dllPath), "%s\\steam_api64_original.dll", path);
        Log("[Debug] Trying to load: %s", dllPath);
        g_RealSteamAPI = LoadLibraryA(dllPath);
    }
    
    return g_RealSteamAPI;
}

// Detours
bool Detour_BIsSubscribedApp(void* self, unsigned int appID) {
    Log("[Hook] BIsSubscribedApp(%u) -> TRUE", appID);
    return true;
}
bool Detour_BIsDlcInstalled(void* self, unsigned int appID) {
    Log("[Hook] BIsDlcInstalled(%u) -> TRUE", appID);
    return true;
}
bool Detour_BIsAppInstalled(void* self, unsigned int appID) {
    Log("[Hook] BIsAppInstalled(%u) -> TRUE", appID);
    return true;
}

// ISteamUser hooks for license bypass
void* g_OrigBLoggedOn = nullptr;
void* g_OrigGetSteamID = nullptr;

bool Detour_BLoggedOn(void* self) {
    Log("[Hook] ISteamUser::BLoggedOn() -> TRUE");
    return true;
}

// ISteamApps additional hooks
void* g_OrigBIsSubscribed = nullptr;
void* g_OrigBIsLowViolence = nullptr;
void* g_OrigBIsCybercafe = nullptr;
void* g_OrigBIsVACBanned = nullptr;
void* g_OrigGetAppID = nullptr;

// Forward declaration
unsigned int GetRealAppID();

bool Detour_BIsSubscribed(void* self) {
    Log("[Hook] ISteamApps::BIsSubscribed() -> TRUE");
    return true;
}

bool Detour_BIsLowViolence(void* self) {
    return false;
}

bool Detour_BIsCybercafe(void* self) {
    return false;
}

bool Detour_BIsVACBanned(void* self) {
    return false;
}

// Hook GetAppID to return RealAppID to game
unsigned int Detour_GetAppID(void* self) {
    unsigned int realAppID = GetRealAppID();
    Log("[Hook] ISteamApps::GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}
void* Detour_GetISteamApps(void* self, int hUser, int hPipe, const char* version) {
    typedef void* (*F)(void*, int, int, const char*);
    void* result = ((F)g_OrigGetISteamApps)(self, hUser, hPipe, version);
    Log("[Hook] ISteamClient::GetISteamApps(%s) -> %p", version ? version : "NULL", result);
    if (result) ApplyInterfaceHooks(result, "STEAMAPPS_INTERFACE_VERSION");
    return result;
}
void* Detour_GetISteamGenericInterface(void* self, int hUser, int hPipe, const char* version) {
    typedef void* (*F)(void*, int, int, const char*);
    void* result = ((F)g_OrigGetISteamGenericInterface)(self, hUser, hPipe, version);
    Log("[Hook] ISteamClient::GetISteamGenericInterface(%s) -> %p", version ? version : "NULL", result);
    if (result) ApplyInterfaceHooks(result, version);
    return result;
}

// ISteamUtils hook for GetAppID
void* g_OrigUtilsGetAppID = nullptr;

unsigned int Detour_UtilsGetAppID(void* self) {
    unsigned int realAppID = GetRealAppID();
    Log("[Hook] ISteamUtils::GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

// ISteamUserStats hooks for achievements
void* g_OrigSetAchievement = nullptr;
void* g_OrigGetAchievement = nullptr;

// Forward declarations from achievement_notify.cpp
extern "C" bool HandleSetAchievement(const char* pchName);
extern "C" bool HandleGetAchievement(const char* pchName, bool* pbAchieved);

bool Detour_SetAchievement(void* self, const char* pchName) {
    Log("[Hook] ISteamUserStats::SetAchievement(%s)", pchName ? pchName : "NULL");
    
    // Call our achievement handler
    HandleSetAchievement(pchName);
    
    // Call original
    typedef bool (*F)(void*, const char*);
    if (g_OrigSetAchievement) {
        return ((F)g_OrigSetAchievement)(self, pchName);
    }
    return true;
}

bool Detour_GetAchievement(void* self, const char* pchName, bool* pbAchieved) {
    Log("[Hook] ISteamUserStats::GetAchievement(%s)", pchName ? pchName : "NULL");
    
    // Call original first
    typedef bool (*F)(void*, const char*, bool*);
    bool result = false;
    if (g_OrigGetAchievement) {
        result = ((F)g_OrigGetAchievement)(self, pchName, pbAchieved);
    }
    
    Log("[Hook] ISteamUserStats::GetAchievement(%s) -> %s", pchName, (pbAchieved && *pbAchieved) ? "true" : "false");
    return result;
}

void ApplyInterfaceHooks(void* interfacePtr, const char* version) {
    if (!interfacePtr) return;
    if (version && (strstr(version, "STEAMAPPS") || strstr(version, "SteamApps"))) {
        Log("[SpacewarWrapper] Hooking ISteamApps methods for version: %s", version);
        void** vtable = *(void***)interfacePtr;
        // BIsSubscribed = index 0
        if (MH_CreateHook(vtable[0], (void*)Detour_BIsSubscribed, (void**)&g_OrigBIsSubscribed) == MH_OK) MH_EnableHook(vtable[0]);
        // BIsLowViolence = index 1
        if (MH_CreateHook(vtable[1], (void*)Detour_BIsLowViolence, (void**)&g_OrigBIsLowViolence) == MH_OK) MH_EnableHook(vtable[1]);
        // BIsCybercafe = index 2
        if (MH_CreateHook(vtable[2], (void*)Detour_BIsCybercafe, (void**)&g_OrigBIsCybercafe) == MH_OK) MH_EnableHook(vtable[2]);
        // BIsVACBanned = index 3
        if (MH_CreateHook(vtable[3], (void*)Detour_BIsVACBanned, (void**)&g_OrigBIsVACBanned) == MH_OK) MH_EnableHook(vtable[3]);
        // GetAppID = index 5 (returns AppID to game)
        if (MH_CreateHook(vtable[5], (void*)Detour_GetAppID, (void**)&g_OrigGetAppID) == MH_OK) MH_EnableHook(vtable[5]);
        // BIsSubscribedApp = index 6
        if (MH_CreateHook(vtable[6], (void*)Detour_BIsSubscribedApp, (void**)&g_OrigBIsSubscribedApp) == MH_OK) MH_EnableHook(vtable[6]);
        // BIsDlcInstalled = index 7
        if (MH_CreateHook(vtable[7], (void*)Detour_BIsDlcInstalled, (void**)&g_OrigBIsDlcInstalled) == MH_OK) MH_EnableHook(vtable[7]);
        // BIsAppInstalled = index 19
        if (MH_CreateHook(vtable[19], (void*)Detour_BIsAppInstalled, (void**)&g_OrigBIsAppInstalled) == MH_OK) MH_EnableHook(vtable[19]);
    }
    else if (version && (strstr(version, "SteamClient") || strstr(version, "STEAMCLIENT"))) {
        Log("[SpacewarWrapper] Hooking ISteamClient methods for version: %s", version);
        void** vtable = *(void***)interfacePtr;
        if (MH_CreateHook(vtable[15], (void*)Detour_GetISteamApps, (void**)&g_OrigGetISteamApps) == MH_OK) MH_EnableHook(vtable[15]);
        if (MH_CreateHook(vtable[12], (void*)Detour_GetISteamGenericInterface, (void**)&g_OrigGetISteamGenericInterface) == MH_OK) MH_EnableHook(vtable[12]);
    }
    else if (version && (strstr(version, "SteamUser") || strstr(version, "STEAMUSER"))) {
        Log("[SpacewarWrapper] Hooking ISteamUser methods for version: %s", version);
        void** vtable = *(void***)interfacePtr;
        // BLoggedOn = index 1
        if (MH_CreateHook(vtable[1], (void*)Detour_BLoggedOn, (void**)&g_OrigBLoggedOn) == MH_OK) MH_EnableHook(vtable[1]);
    }
    else if (version && (strstr(version, "SteamUtils") || strstr(version, "STEAMUTILS"))) {
        Log("[SpacewarWrapper] Hooking ISteamUtils methods for version: %s", version);
        void** vtable = *(void***)interfacePtr;
        // GetAppID = index 9
        if (MH_CreateHook(vtable[9], (void*)Detour_UtilsGetAppID, (void**)&g_OrigUtilsGetAppID) == MH_OK) MH_EnableHook(vtable[9]);
    }
    else if (version && (strstr(version, "SteamUserStats") || strstr(version, "STEAMUSERSTATS"))) {
        Log("[SpacewarWrapper] Hooking ISteamUserStats methods for version: %s", version);
        void** vtable = *(void***)interfacePtr;
        // ISteamUserStats vtable indices (from SDK):
        // RequestCurrentStats = 0
        // GetStatInt32 = 1
        // GetStatFloat = 2
        // SetStatInt32 = 3
        // SetStatFloat = 4
        // UpdateAvgRateStat = 5
        // GetAchievement = 6
        // SetAchievement = 7
        // ClearAchievement = 8
        
        // Hook GetAchievement (index 6)
        if (MH_CreateHook(vtable[6], (void*)Detour_GetAchievement, (void**)&g_OrigGetAchievement) == MH_OK) {
            MH_EnableHook(vtable[6]);
            Log("[SpacewarWrapper] Hooked ISteamUserStats::GetAchievement");
        }
        // Hook SetAchievement (index 7)
        if (MH_CreateHook(vtable[7], (void*)Detour_SetAchievement, (void**)&g_OrigSetAchievement) == MH_OK) {
            MH_EnableHook(vtable[7]);
            Log("[SpacewarWrapper] Hooked ISteamUserStats::SetAchievement");
        }
    }
}

// Manual Overrides (HEAD)
extern "C" {
__attribute__((dllexport)) int SteamInternal_SteamAPI_Init(const char* pszInternalCheckInterfaceVersions, void* pOutErrMsg) {
    Log("[SpacewarWrapper] SteamInternal_SteamAPI_Init()");
    SetupAppID();
    
    Log("[Debug] Loading Real Steam API...");
    HMODULE real = LoadRealSteamAPI();
    Log("[Debug] Real Steam API Handle: %p", real);
    if (!real) return 1;
    
    Log("[Debug] Getting Proc Address...");
    typedef int (__cdecl *F)(const char*, void*);
    F f = (F)GetProcAddress(real, "SteamInternal_SteamAPI_Init");
    Log("[Debug] Proc Address: %p", f);
    
    if (f) {
        Log("[Debug] Calling Real Function...");
        int res = f(pszInternalCheckInterfaceVersions, pOutErrMsg);
        Log("[Debug] Returned from Real Function. Result: %d", res);
        
        Log("[SpacewarWrapper] Real SteamInternal_SteamAPI_Init() returned: %d", res);
        if (pOutErrMsg && ((char*)pOutErrMsg)[0]) Log("[SpacewarWrapper] Init Msg: %s", (char*)pOutErrMsg);
        
        // Register our callback for lobby join requests
        if (res == 0) {
            RegisterLobbyJoinCallback();
            StartCallbackPollingThread();  // Start background polling since game doesn't call RunCallbacks
            
            // Check for +connect_lobby command line argument (when joining from Steam while game not running)
            char* cmdLine = GetCommandLineA();
            Log("[SpacewarWrapper] Command line: %s", cmdLine);
            
            char* connectLobby = strstr(cmdLine, "+connect_lobby");
            if (connectLobby) {
                unsigned long long lobbyId = 0;
                if (sscanf(connectLobby, "+connect_lobby %llu", &lobbyId) == 1 && lobbyId != 0) {
                    Log("[SpacewarWrapper] !!! Found +connect_lobby in command line !!!");
                    Log("[SpacewarWrapper] LobbyID from cmdline: %llu", lobbyId);
                    
                    // Write to callback file for plugin to read
                    WriteJoinRequestCallback(lobbyId, 0);
                }
            }
        }
        
        return res;
    }
    Log("[Debug] Failed to get Proc Address");
    return 1;
}

__attribute__((dllexport)) bool SteamAPI_RestartAppIfNecessary(unsigned int unOwnAppID) {
    unsigned int useAppID = GetConfiguredAppID(unOwnAppID);
    Log("[SpacewarWrapper] SteamAPI_RestartAppIfNecessary(%u) -> Using AppID %u", unOwnAppID, useAppID);
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(unsigned int);
    F f = (F)GetProcAddress(real, "SteamAPI_RestartAppIfNecessary");
    if (f) return f(useAppID);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_Init() {
    Log("[SpacewarWrapper] SteamAPI_Init()");
    SetupAppID();
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_Init");
    if (f) return f();
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsSubscribedApp(void* self, unsigned int appID) {
    Log("[SpacewarWrapper] SteamAPI_ISteamApps_BIsSubscribedApp(%u) -> TRUE", appID);
    return true;
}

} // extern C for manual overrides

// Generated Code follows...

// =====================================================
// AUTO-GENERATED FORWARDING FUNCTIONS
// Generated from GBE flat.cpp
// All types simplified to void*/int/etc for MinGW compatibility
// =====================================================

__attribute__((dllexport)) int SteamAPI_ISteamClient_CreateSteamPipe(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_CreateSteamPipe");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_CreateSteamPipe");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamClient_BReleaseSteamPipe(void* self, int hSteamPipe) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_BReleaseSteamPipe");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_BReleaseSteamPipe");
    if (fn) {
        typedef bool (*F)(void* self, int hSteamPipe);
        return ((F)fn)(self, hSteamPipe);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamClient_ConnectToGlobalUser(void* self, int hSteamPipe) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_ConnectToGlobalUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_ConnectToGlobalUser");
    if (fn) {
        typedef int (*F)(void* self, int hSteamPipe);
        return ((F)fn)(self, hSteamPipe);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamClient_CreateLocalUser(void* self, int * phSteamPipe, int eAccountType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_CreateLocalUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_CreateLocalUser");
    if (fn) {
        typedef int (*F)(void* self, int * phSteamPipe, int eAccountType);
        return ((F)fn)(self, phSteamPipe, eAccountType);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamClient_ReleaseUser(void* self, int hSteamPipe, int hUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_ReleaseUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_ReleaseUser");
    if (fn) {
        typedef void (*F)(void* self, int hSteamPipe, int hUser);
        ((F)fn)(self, hSteamPipe, hUser);
    }
    return;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUser(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUser");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameServer(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamGameServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameServer");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void SteamAPI_ISteamClient_SetLocalIPBinding(void* self, const void * unIP, unsigned short usPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_SetLocalIPBinding");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_SetLocalIPBinding");
    if (fn) {
        typedef void (*F)(void* self, const void * unIP, unsigned short usPort);
        ((F)fn)(self, unIP, usPort);
    }
    return;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamFriends(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamFriends");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamFriends");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUtils(void* self, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamUtils");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUtils");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMatchmaking(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamMatchmaking");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMatchmaking");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMatchmakingServers(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamMatchmakingServers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMatchmakingServers");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void * SteamAPI_ISteamClient_GetISteamGenericInterface(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamGenericInterface");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGenericInterface");
    if (fn) {
        typedef void * (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUserStats(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamUserStats(%s)", pchVersion ? pchVersion : "NULL");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUserStats");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        void* result = ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
        if (result) {
            ApplyInterfaceHooks(result, "SteamUserStats");
        }
        return result;
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameServerStats(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamGameServerStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameServerStats");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamApps(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamApps");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamApps");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamNetworking(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamNetworking");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamNetworking");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamRemoteStorage(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamRemoteStorage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamRemoteStorage");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamScreenshots(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamScreenshots");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamScreenshots");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameSearch(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamGameSearch");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameSearch");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamClient_GetIPCCallCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetIPCCallCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetIPCCallCount");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamClient_SetWarningMessageHook(void* self, void* pFunction) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_SetWarningMessageHook");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_SetWarningMessageHook");
    if (fn) {
        typedef void (*F)(void* self, void* pFunction);
        ((F)fn)(self, pFunction);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamClient_BShutdownIfAllPipesClosed(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_BShutdownIfAllPipesClosed");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_BShutdownIfAllPipesClosed");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamHTTP(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamHTTP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamHTTP");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamController(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamController");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamController");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUGC(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamUGC");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUGC");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamAppList(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamAppList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamAppList");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMusic(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamMusic");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMusic");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMusicRemote(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamMusicRemote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMusicRemote");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamHTMLSurface(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamHTMLSurface");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamHTMLSurface");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamInventory(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamInventory");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamInventory");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamVideo(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamVideo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamVideo");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamParentalSettings(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamParentalSettings");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamParentalSettings");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamuser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamuser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamInput(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamInput");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamParties(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamParties");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamParties");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamRemotePlay(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamClient_GetISteamRemotePlay");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamRemotePlay");
    if (fn) {
        typedef void* (*F)(void* self, int hSteamUser, int hSteamPipe, const char * pchVersion);
        return ((F)fn)(self, hSteamUser, hSteamPipe, pchVersion);
    }
    return nullptr;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_GetHSteamUser(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetHSteamUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetHSteamUser");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BLoggedOn(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BLoggedOn");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BLoggedOn");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_GetSteamID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetSteamID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetSteamID");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_InitiateGameConnection(void* self, void * pAuthBlob, int cbMaxAuthBlob, unsigned long long steamIDGameServer, unsigned int unIPServer, unsigned short usPortServer, bool bSecure) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_InitiateGameConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_InitiateGameConnection");
    if (fn) {
        typedef int (*F)(void* self, void * pAuthBlob, int cbMaxAuthBlob, unsigned long long steamIDGameServer, unsigned int unIPServer, unsigned short usPortServer, bool bSecure);
        return ((F)fn)(self, pAuthBlob, cbMaxAuthBlob, steamIDGameServer, unIPServer, usPortServer, bSecure);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_TerminateGameConnection(void* self, unsigned int unIPServer, unsigned short usPortServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_TerminateGameConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_TerminateGameConnection");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unIPServer, unsigned short usPortServer);
        ((F)fn)(self, unIPServer, usPortServer);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_InitiateGameConnection_DEPRECATED(void* self, void * pAuthBlob, int cbMaxAuthBlob, unsigned long long steamIDGameServer, unsigned int unIPServer, unsigned short usPortServer, bool bSecure) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_InitiateGameConnection_DEPRECATED");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_InitiateGameConnection_DEPRECATED");
    if (fn) {
        typedef int (*F)(void* self, void * pAuthBlob, int cbMaxAuthBlob, unsigned long long steamIDGameServer, unsigned int unIPServer, unsigned short usPortServer, bool bSecure);
        return ((F)fn)(self, pAuthBlob, cbMaxAuthBlob, steamIDGameServer, unIPServer, usPortServer, bSecure);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_TerminateGameConnection_DEPRECATED(void* self, unsigned int unIPServer, unsigned short usPortServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_TerminateGameConnection_DEPRECATED");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_TerminateGameConnection_DEPRECATED");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unIPServer, unsigned short usPortServer);
        ((F)fn)(self, unIPServer, usPortServer);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_TrackAppUsageEvent(void* self, unsigned long long gameID, int eAppUsageEvent, const char * pchExtraInfo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_TrackAppUsageEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_TrackAppUsageEvent");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long gameID, int eAppUsageEvent, const char * pchExtraInfo);
        ((F)fn)(self, gameID, eAppUsageEvent, pchExtraInfo);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_GetUserDataFolder(void* self, char * pchBuffer, int cubBuffer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetUserDataFolder");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetUserDataFolder");
    if (fn) {
        typedef bool (*F)(void* self, char * pchBuffer, int cubBuffer);
        return ((F)fn)(self, pchBuffer, cubBuffer);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_StartVoiceRecording(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_StartVoiceRecording");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_StartVoiceRecording");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_StopVoiceRecording(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_StopVoiceRecording");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_StopVoiceRecording");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_GetAvailableVoice(void* self, unsigned int * pcbCompressed, unsigned int * pcbUncompressed_Deprecated, unsigned int nUncompressedVoiceDesiredSampleRate_Deprecated) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetAvailableVoice");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetAvailableVoice");
    if (fn) {
        typedef int (*F)(void* self, unsigned int * pcbCompressed, unsigned int * pcbUncompressed_Deprecated, unsigned int nUncompressedVoiceDesiredSampleRate_Deprecated);
        return ((F)fn)(self, pcbCompressed, pcbUncompressed_Deprecated, nUncompressedVoiceDesiredSampleRate_Deprecated);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_GetVoice(void* self, bool bWantCompressed, void * pDestBuffer, unsigned int cbDestBufferSize, unsigned int * nBytesWritten, bool bWantUncompressed_Deprecated, void * pUncompressedDestBuffer_Deprecated, unsigned int cbUncompressedDestBufferSize_Deprecated, unsigned int * nUncompressBytesWritten_Deprecated, unsigned int nUncompressedVoiceDesiredSampleRate_Deprecated) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetVoice");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetVoice");
    if (fn) {
        typedef int (*F)(void* self, bool bWantCompressed, void * pDestBuffer, unsigned int cbDestBufferSize, unsigned int * nBytesWritten, bool bWantUncompressed_Deprecated, void * pUncompressedDestBuffer_Deprecated, unsigned int cbUncompressedDestBufferSize_Deprecated, unsigned int * nUncompressBytesWritten_Deprecated, unsigned int nUncompressedVoiceDesiredSampleRate_Deprecated);
        return ((F)fn)(self, bWantCompressed, pDestBuffer, cbDestBufferSize, nBytesWritten, bWantUncompressed_Deprecated, pUncompressedDestBuffer_Deprecated, cbUncompressedDestBufferSize_Deprecated, nUncompressBytesWritten_Deprecated, nUncompressedVoiceDesiredSampleRate_Deprecated);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_DecompressVoice(void* self, const void * pCompressed, unsigned int cbCompressed, void * pDestBuffer, unsigned int cbDestBufferSize, unsigned int * nBytesWritten, unsigned int nDesiredSampleRate) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_DecompressVoice");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_DecompressVoice");
    if (fn) {
        typedef int (*F)(void* self, const void * pCompressed, unsigned int cbCompressed, void * pDestBuffer, unsigned int cbDestBufferSize, unsigned int * nBytesWritten, unsigned int nDesiredSampleRate);
        return ((F)fn)(self, pCompressed, cbCompressed, pDestBuffer, cbDestBufferSize, nBytesWritten, nDesiredSampleRate);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetVoiceOptimalSampleRate(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetVoiceOptimalSampleRate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetVoiceOptimalSampleRate");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetAuthSessionTicket(void* self, void * pTicket, int cbMaxTicket, unsigned int * pcbTicket, const void * pSteamNetworkingIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetAuthSessionTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetAuthSessionTicket");
    if (fn) {
        typedef unsigned int (*F)(void* self, void * pTicket, int cbMaxTicket, unsigned int * pcbTicket, const void * pSteamNetworkingIdentity);
        return ((F)fn)(self, pTicket, cbMaxTicket, pcbTicket, pSteamNetworkingIdentity);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetAuthTicketForWebApi(void* self, const char * pchIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetAuthTicketForWebApi");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetAuthTicketForWebApi");
    if (fn) {
        typedef unsigned int (*F)(void* self, const char * pchIdentity);
        return ((F)fn)(self, pchIdentity);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_BeginAuthSession(void* self, const void * pAuthTicket, int cbAuthTicket, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BeginAuthSession");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BeginAuthSession");
    if (fn) {
        typedef int (*F)(void* self, const void * pAuthTicket, int cbAuthTicket, unsigned long long steamID);
        return ((F)fn)(self, pAuthTicket, cbAuthTicket, steamID);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_EndAuthSession(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_EndAuthSession");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_EndAuthSession");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamID);
        ((F)fn)(self, steamID);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_CancelAuthTicket(void* self, unsigned int hAuthTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_CancelAuthTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_CancelAuthTicket");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hAuthTicket);
        ((F)fn)(self, hAuthTicket);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_UserHasLicenseForApp(void* self, unsigned long long steamID, unsigned int appID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_UserHasLicenseForApp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_UserHasLicenseForApp");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamID, unsigned int appID);
        return ((F)fn)(self, steamID, appID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BIsBehindNAT(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BIsBehindNAT");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BIsBehindNAT");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_AdvertiseGame(void* self, unsigned long long steamIDGameServer, unsigned int unIPServer, unsigned short usPortServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_AdvertiseGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_AdvertiseGame");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDGameServer, unsigned int unIPServer, unsigned short usPortServer);
        ((F)fn)(self, steamIDGameServer, unIPServer, usPortServer);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_RequestEncryptedAppTicket(void* self, void * pDataToInclude, int cbDataToInclude) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_RequestEncryptedAppTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_RequestEncryptedAppTicket");
    if (fn) {
        typedef unsigned long long (*F)(void* self, void * pDataToInclude, int cbDataToInclude);
        return ((F)fn)(self, pDataToInclude, cbDataToInclude);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_GetEncryptedAppTicket(void* self, void * pTicket, int cbMaxTicket, unsigned int * pcbTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetEncryptedAppTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetEncryptedAppTicket");
    if (fn) {
        typedef bool (*F)(void* self, void * pTicket, int cbMaxTicket, unsigned int * pcbTicket);
        return ((F)fn)(self, pTicket, cbMaxTicket, pcbTicket);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_GetGameBadgeLevel(void* self, int nSeries, bool bFoil) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetGameBadgeLevel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetGameBadgeLevel");
    if (fn) {
        typedef int (*F)(void* self, int nSeries, bool bFoil);
        return ((F)fn)(self, nSeries, bFoil);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUser_GetPlayerSteamLevel(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetPlayerSteamLevel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetPlayerSteamLevel");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_RequestStoreAuthURL(void* self, const char * pchRedirectURL) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_RequestStoreAuthURL");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_RequestStoreAuthURL");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchRedirectURL);
        return ((F)fn)(self, pchRedirectURL);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BIsPhoneVerified(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BIsPhoneVerified");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BIsPhoneVerified");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BIsTwoFactorEnabled(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BIsTwoFactorEnabled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BIsTwoFactorEnabled");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BIsPhoneIdentifying(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BIsPhoneIdentifying");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BIsPhoneIdentifying");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BIsPhoneRequiringVerification(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BIsPhoneRequiringVerification");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BIsPhoneRequiringVerification");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_GetMarketEligibility(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetMarketEligibility");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetMarketEligibility");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_GetDurationControl(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_GetDurationControl");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_GetDurationControl");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUser_BSetDurationControlOnlineState(void* self, int eNewState) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUser_BSetDurationControlOnlineState");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUser_BSetDurationControlOnlineState");
    if (fn) {
        typedef bool (*F)(void* self, int eNewState);
        return ((F)fn)(self, eNewState);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_SetPersonaName(void* self, const char * pchPersonaName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_SetPersonaName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_SetPersonaName");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchPersonaName);
        return ((F)fn)(self, pchPersonaName);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetPersonaState(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetPersonaState");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetPersonaState");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendCount(void* self, int iFriendFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendCount");
    if (fn) {
        typedef int (*F)(void* self, int iFriendFlags);
        return ((F)fn)(self, iFriendFlags);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetFriendByIndex(void* self, int iFriend, int iFriendFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iFriend, int iFriendFlags);
        return ((F)fn)(self, iFriend, iFriendFlags);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendRelationship(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendRelationship");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendRelationship");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendPersonaState(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendPersonaState");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendPersonaState");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_GetFriendGamePlayed(void* self, unsigned long long steamIDFriend, void* pFriendGameInfo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendGamePlayed");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendGamePlayed");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDFriend, void* pFriendGameInfo);
        return ((F)fn)(self, steamIDFriend, pFriendGameInfo);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendSteamLevel(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendSteamLevel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendSteamLevel");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendsGroupCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendsGroupCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendsGroupCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetFriendsGroupIDByIndex(void* self, int iFG) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendsGroupIDByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendsGroupIDByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iFG);
        return ((F)fn)(self, iFG);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendsGroupMembersCount(void* self, unsigned long long friendsGroupID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendsGroupMembersCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendsGroupMembersCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long friendsGroupID);
        return ((F)fn)(self, friendsGroupID);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_GetFriendsGroupMembersList(void* self, unsigned long long friendsGroupID, void* pOutSteamIDMembers, int nMembersCount) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendsGroupMembersList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendsGroupMembersList");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long friendsGroupID, void* pOutSteamIDMembers, int nMembersCount);
        ((F)fn)(self, friendsGroupID, pOutSteamIDMembers, nMembersCount);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_HasFriend(void* self, unsigned long long steamIDFriend, int iFriendFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_HasFriend");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_HasFriend");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDFriend, int iFriendFlags);
        return ((F)fn)(self, steamIDFriend, iFriendFlags);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetClanCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetClanByIndex(void* self, int iClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iClan);
        return ((F)fn)(self, iClan);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_GetClanActivityCounts(void* self, unsigned long long steamIDClan, int * pnOnline, int * pnInGame, int * pnChatting) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanActivityCounts");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanActivityCounts");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClan, int * pnOnline, int * pnInGame, int * pnChatting);
        return ((F)fn)(self, steamIDClan, pnOnline, pnInGame, pnChatting);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_DownloadClanActivityCounts(void* self, void* psteamIDClans, int cClansToRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_DownloadClanActivityCounts");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_DownloadClanActivityCounts");
    if (fn) {
        typedef unsigned long long (*F)(void* self, void* psteamIDClans, int cClansToRequest);
        return ((F)fn)(self, psteamIDClans, cClansToRequest);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendCountFromSource(void* self, unsigned long long steamIDSource) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendCountFromSource");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendCountFromSource");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDSource);
        return ((F)fn)(self, steamIDSource);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetFriendFromSourceByIndex(void* self, unsigned long long steamIDSource, int iFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendFromSourceByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendFromSourceByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDSource, int iFriend);
        return ((F)fn)(self, steamIDSource, iFriend);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_IsUserInSource(void* self, unsigned long long steamIDUser, unsigned long long steamIDSource) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_IsUserInSource");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_IsUserInSource");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, unsigned long long steamIDSource);
        return ((F)fn)(self, steamIDUser, steamIDSource);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_SetInGameVoiceSpeaking(void* self, unsigned long long steamIDUser, bool bSpeaking) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_SetInGameVoiceSpeaking");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_SetInGameVoiceSpeaking");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDUser, bool bSpeaking);
        ((F)fn)(self, steamIDUser, bSpeaking);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlay(void* self, const char * pchDialog) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlay");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlay");
    if (fn) {
        typedef void (*F)(void* self, const char * pchDialog);
        ((F)fn)(self, pchDialog);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayToUser(void* self, const char * pchDialog, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlayToUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayToUser");
    if (fn) {
        typedef void (*F)(void* self, const char * pchDialog, unsigned long long steamID);
        ((F)fn)(self, pchDialog, steamID);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayToWebPage(void* self, const char * pchURL, int eMode) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlayToWebPage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayToWebPage");
    if (fn) {
        typedef void (*F)(void* self, const char * pchURL, int eMode);
        ((F)fn)(self, pchURL, eMode);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayToStore(void* self, unsigned int nAppID, int eFlag) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlayToStore");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayToStore");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nAppID, int eFlag);
        ((F)fn)(self, nAppID, eFlag);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_SetPlayedWith(void* self, unsigned long long steamIDUserPlayedWith) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_SetPlayedWith");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_SetPlayedWith");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDUserPlayedWith);
        ((F)fn)(self, steamIDUserPlayedWith);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDLobby);
        ((F)fn)(self, steamIDLobby);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetSmallFriendAvatar(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetSmallFriendAvatar");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetSmallFriendAvatar");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetMediumFriendAvatar(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetMediumFriendAvatar");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetMediumFriendAvatar");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetLargeFriendAvatar(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetLargeFriendAvatar");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetLargeFriendAvatar");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_RequestUserInformation(void* self, unsigned long long steamIDUser, bool bRequireNameOnly) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_RequestUserInformation");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_RequestUserInformation");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, bool bRequireNameOnly);
        return ((F)fn)(self, steamIDUser, bRequireNameOnly);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_RequestClanOfficerList(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_RequestClanOfficerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_RequestClanOfficerList");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetClanOwner(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanOwner");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanOwner");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetClanOfficerCount(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanOfficerCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanOfficerCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetClanOfficerByIndex(void* self, unsigned long long steamIDClan, int iOfficer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanOfficerByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanOfficerByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDClan, int iOfficer);
        return ((F)fn)(self, steamIDClan, iOfficer);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamFriends_GetUserRestrictions(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetUserRestrictions");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetUserRestrictions");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_SetRichPresence(void* self, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_SetRichPresence");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_SetRichPresence");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchKey, const char * pchValue);
        return ((F)fn)(self, pchKey, pchValue);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ClearRichPresence(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ClearRichPresence");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ClearRichPresence");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendRichPresenceKeyCount(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendRichPresenceKeyCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendRichPresenceKeyCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_RequestFriendRichPresence(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_RequestFriendRichPresence");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_RequestFriendRichPresence");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDFriend);
        ((F)fn)(self, steamIDFriend);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_InviteUserToGame(void* self, unsigned long long steamIDFriend, const char * pchConnectString) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_InviteUserToGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_InviteUserToGame");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDFriend, const char * pchConnectString);
        return ((F)fn)(self, steamIDFriend, pchConnectString);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetCoplayFriendCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetCoplayFriendCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetCoplayFriendCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetCoplayFriend(void* self, int iCoplayFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetCoplayFriend");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetCoplayFriend");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iCoplayFriend);
        return ((F)fn)(self, iCoplayFriend);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendCoplayTime(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendCoplayTime");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendCoplayTime");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamFriends_GetFriendCoplayGame(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendCoplayGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendCoplayGame");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_JoinClanChatRoom(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_JoinClanChatRoom");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_JoinClanChatRoom");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_LeaveClanChatRoom(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_LeaveClanChatRoom");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_LeaveClanChatRoom");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetClanChatMemberCount(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanChatMemberCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanChatMemberCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetChatMemberByIndex(void* self, unsigned long long steamIDClan, int iUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetChatMemberByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetChatMemberByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDClan, int iUser);
        return ((F)fn)(self, steamIDClan, iUser);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_SendClanChatMessage(void* self, unsigned long long steamIDClanChat, const char * pchText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_SendClanChatMessage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_SendClanChatMessage");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClanChat, const char * pchText);
        return ((F)fn)(self, steamIDClanChat, pchText);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetClanChatMessage(void* self, unsigned long long steamIDClanChat, int iMessage, void * prgchText, int cchTextMax, int peChatEntryType, void* psteamidChatter) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetClanChatMessage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetClanChatMessage");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDClanChat, int iMessage, void * prgchText, int cchTextMax, int peChatEntryType, void* psteamidChatter);
        return ((F)fn)(self, steamIDClanChat, iMessage, prgchText, cchTextMax, peChatEntryType, psteamidChatter);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_IsClanChatAdmin(void* self, unsigned long long steamIDClanChat, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_IsClanChatAdmin");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_IsClanChatAdmin");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClanChat, unsigned long long steamIDUser);
        return ((F)fn)(self, steamIDClanChat, steamIDUser);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_IsClanChatWindowOpenInSteam(void* self, unsigned long long steamIDClanChat) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_IsClanChatWindowOpenInSteam");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_IsClanChatWindowOpenInSteam");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClanChat);
        return ((F)fn)(self, steamIDClanChat);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_OpenClanChatWindowInSteam(void* self, unsigned long long steamIDClanChat) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_OpenClanChatWindowInSteam");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_OpenClanChatWindowInSteam");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClanChat);
        return ((F)fn)(self, steamIDClanChat);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_CloseClanChatWindowInSteam(void* self, unsigned long long steamIDClanChat) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_CloseClanChatWindowInSteam");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_CloseClanChatWindowInSteam");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClanChat);
        return ((F)fn)(self, steamIDClanChat);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_SetListenForFriendsMessages(void* self, bool bInterceptEnabled) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_SetListenForFriendsMessages");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_SetListenForFriendsMessages");
    if (fn) {
        typedef bool (*F)(void* self, bool bInterceptEnabled);
        return ((F)fn)(self, bInterceptEnabled);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_ReplyToFriendMessage(void* self, unsigned long long steamIDFriend, const char * pchMsgToSend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ReplyToFriendMessage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ReplyToFriendMessage");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDFriend, const char * pchMsgToSend);
        return ((F)fn)(self, steamIDFriend, pchMsgToSend);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetFriendMessage(void* self, unsigned long long steamIDFriend, int iMessageID, void * pvData, int cubData, int peChatEntryType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFriendMessage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFriendMessage");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDFriend, int iMessageID, void * pvData, int cubData, int peChatEntryType);
        return ((F)fn)(self, steamIDFriend, iMessageID, pvData, cubData, peChatEntryType);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_GetFollowerCount(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetFollowerCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetFollowerCount");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamID);
        return ((F)fn)(self, steamID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_IsFollowing(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_IsFollowing");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_IsFollowing");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamID);
        return ((F)fn)(self, steamID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_EnumerateFollowingList(void* self, unsigned int unStartIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_EnumerateFollowingList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_EnumerateFollowingList");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int unStartIndex);
        return ((F)fn)(self, unStartIndex);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_IsClanPublic(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_IsClanPublic");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_IsClanPublic");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_IsClanOfficialGameGroup(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_IsClanOfficialGameGroup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_IsClanOfficialGameGroup");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamFriends_GetNumChatsWithUnreadPriorityMessages(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetNumChatsWithUnreadPriorityMessages");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetNumChatsWithUnreadPriorityMessages");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayRemotePlayTogetherInviteDialog(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlayRemotePlayTogetherInviteDialog");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayRemotePlayTogetherInviteDialog");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDLobby);
        ((F)fn)(self, steamIDLobby);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_RegisterProtocolInOverlayBrowser(void* self, const char * pchProtocol) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_RegisterProtocolInOverlayBrowser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_RegisterProtocolInOverlayBrowser");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchProtocol);
        return ((F)fn)(self, pchProtocol);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialogConnectString(void* self, const char * pchConnectString) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialogConnectString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialogConnectString");
    if (fn) {
        typedef void (*F)(void* self, const char * pchConnectString);
        ((F)fn)(self, pchConnectString);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamFriends_RequestEquippedProfileItems(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_RequestEquippedProfileItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_RequestEquippedProfileItems");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamID);
        return ((F)fn)(self, steamID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_BHasEquippedProfileItem(void* self, unsigned long long steamID, int itemType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_BHasEquippedProfileItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_BHasEquippedProfileItem");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamID, int itemType);
        return ((F)fn)(self, steamID, itemType);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamFriends_GetProfileItemPropertyUint(void* self, unsigned long long steamID, int itemType, int prop) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamFriends_GetProfileItemPropertyUint");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamFriends_GetProfileItemPropertyUint");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long steamID, int itemType, int prop);
        return ((F)fn)(self, steamID, itemType, prop);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetSecondsSinceAppActive(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetSecondsSinceAppActive");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetSecondsSinceAppActive");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetSecondsSinceComputerActive(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetSecondsSinceComputerActive");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetSecondsSinceComputerActive");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUtils_GetConnectedUniverse(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetConnectedUniverse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetConnectedUniverse");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetServerRealTime(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetServerRealTime");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetServerRealTime");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetImageSize(void* self, int iImage, unsigned int * pnWidth, unsigned int * pnHeight) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetImageSize");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetImageSize");
    if (fn) {
        typedef bool (*F)(void* self, int iImage, unsigned int * pnWidth, unsigned int * pnHeight);
        return ((F)fn)(self, iImage, pnWidth, pnHeight);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetImageRGBA(void* self, int iImage, unsigned char * pubDest, int nDestBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetImageRGBA");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetImageRGBA");
    if (fn) {
        typedef bool (*F)(void* self, int iImage, unsigned char * pubDest, int nDestBufferSize);
        return ((F)fn)(self, iImage, pubDest, nDestBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetCSERIPPort(void* self, unsigned int * unIP, unsigned short * usPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetCSERIPPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetCSERIPPort");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int * unIP, unsigned short * usPort);
        return ((F)fn)(self, unIP, usPort);
    }
    return false;
}

__attribute__((dllexport)) unsigned char SteamAPI_ISteamUtils_GetCurrentBatteryPower(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetCurrentBatteryPower");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetCurrentBatteryPower");
    if (fn) {
        typedef unsigned char (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUtils_SetOverlayNotificationPosition(void* self, int eNotificationPosition) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_SetOverlayNotificationPosition");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_SetOverlayNotificationPosition");
    if (fn) {
        typedef void (*F)(void* self, int eNotificationPosition);
        ((F)fn)(self, eNotificationPosition);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsAPICallCompleted(void* self, unsigned long long hSteamAPICall, bool * pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsAPICallCompleted");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsAPICallCompleted");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSteamAPICall, bool * pbFailed);
        return ((F)fn)(self, hSteamAPICall, pbFailed);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamUtils_GetAPICallFailureReason(void* self, unsigned long long hSteamAPICall) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetAPICallFailureReason");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetAPICallFailureReason");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hSteamAPICall);
        return ((F)fn)(self, hSteamAPICall);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetAPICallResult(void* self, unsigned long long hSteamAPICall, void * pCallback, int cubCallback, int iCallbackExpected, bool * pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetAPICallResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetAPICallResult");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSteamAPICall, void * pCallback, int cubCallback, int iCallbackExpected, bool * pbFailed);
        return ((F)fn)(self, hSteamAPICall, pCallback, cubCallback, iCallbackExpected, pbFailed);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetIPCCallCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetIPCCallCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetIPCCallCount");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUtils_SetWarningMessageHook(void* self, void* pFunction) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_SetWarningMessageHook");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_SetWarningMessageHook");
    if (fn) {
        typedef void (*F)(void* self, void* pFunction);
        ((F)fn)(self, pFunction);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsOverlayEnabled(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsOverlayEnabled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsOverlayEnabled");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_BOverlayNeedsPresent(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_BOverlayNeedsPresent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_BOverlayNeedsPresent");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUtils_CheckFileSignature(void* self, const char * szFileName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_CheckFileSignature");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_CheckFileSignature");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * szFileName);
        return ((F)fn)(self, szFileName);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_ShowGamepadTextInput(void* self, int eInputMode, int eLineInputMode, const char * pchDescription, unsigned int unCharMax, const char * pchExistingText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_ShowGamepadTextInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_ShowGamepadTextInput");
    if (fn) {
        typedef bool (*F)(void* self, int eInputMode, int eLineInputMode, const char * pchDescription, unsigned int unCharMax, const char * pchExistingText);
        return ((F)fn)(self, eInputMode, eLineInputMode, pchDescription, unCharMax, pchExistingText);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetEnteredGamepadTextLength(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetEnteredGamepadTextLength");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetEnteredGamepadTextLength");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetEnteredGamepadTextInput(void* self, char * pchText, unsigned int cchText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetEnteredGamepadTextInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetEnteredGamepadTextInput");
    if (fn) {
        typedef bool (*F)(void* self, char * pchText, unsigned int cchText);
        return ((F)fn)(self, pchText, cchText);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsSteamRunningInVR(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsSteamRunningInVR");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsSteamRunningInVR");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUtils_SetOverlayNotificationInset(void* self, int nHorizontalInset, int nVerticalInset) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_SetOverlayNotificationInset");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_SetOverlayNotificationInset");
    if (fn) {
        typedef void (*F)(void* self, int nHorizontalInset, int nVerticalInset);
        ((F)fn)(self, nHorizontalInset, nVerticalInset);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsSteamInBigPictureMode(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsSteamInBigPictureMode");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsSteamInBigPictureMode");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUtils_StartVRDashboard(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_StartVRDashboard");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_StartVRDashboard");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsVRHeadsetStreamingEnabled(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsVRHeadsetStreamingEnabled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsVRHeadsetStreamingEnabled");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUtils_SetVRHeadsetStreamingEnabled(void* self, bool bEnabled) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_SetVRHeadsetStreamingEnabled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_SetVRHeadsetStreamingEnabled");
    if (fn) {
        typedef void (*F)(void* self, bool bEnabled);
        ((F)fn)(self, bEnabled);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsSteamChinaLauncher(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsSteamChinaLauncher");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsSteamChinaLauncher");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_InitFilterText(void* self, unsigned int unFilterOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_InitFilterText");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_InitFilterText");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int unFilterOptions);
        return ((F)fn)(self, unFilterOptions);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamUtils_FilterText(void* self, int eContext, unsigned long long sourceSteamID, const char * pchInputMessage, char * pchOutFilteredText, unsigned int nByteSizeOutFilteredText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_FilterText");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_FilterText");
    if (fn) {
        typedef int (*F)(void* self, int eContext, unsigned long long sourceSteamID, const char * pchInputMessage, char * pchOutFilteredText, unsigned int nByteSizeOutFilteredText);
        return ((F)fn)(self, eContext, sourceSteamID, pchInputMessage, pchOutFilteredText, nByteSizeOutFilteredText);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUtils_GetIPv6ConnectivityState(void* self, int eProtocol) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_GetIPv6ConnectivityState");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_GetIPv6ConnectivityState");
    if (fn) {
        typedef int (*F)(void* self, int eProtocol);
        return ((F)fn)(self, eProtocol);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsSteamRunningOnSteamDeck(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_IsSteamRunningOnSteamDeck");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_IsSteamRunningOnSteamDeck");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_ShowModalGamepadTextInput(void* self, int eLineInputMode) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_ShowModalGamepadTextInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_ShowModalGamepadTextInput");
    if (fn) {
        typedef bool (*F)(void* self, int eLineInputMode);
        return ((F)fn)(self, eLineInputMode);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput(void* self, int eKeyboardMode, int nTextFieldXPosition, int nTextFieldYPosition, int nTextFieldWidth, int nTextFieldHeight) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_ShowFloatingGamepadTextInput");
    if (fn) {
        typedef bool (*F)(void* self, int eKeyboardMode, int nTextFieldXPosition, int nTextFieldYPosition, int nTextFieldWidth, int nTextFieldHeight);
        return ((F)fn)(self, eKeyboardMode, nTextFieldXPosition, nTextFieldYPosition, nTextFieldWidth, nTextFieldHeight);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUtils_SetGameLauncherMode(void* self, bool bLauncherMode) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_SetGameLauncherMode");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_SetGameLauncherMode");
    if (fn) {
        typedef void (*F)(void* self, bool bLauncherMode);
        ((F)fn)(self, bLauncherMode);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_DismissFloatingGamepadTextInput(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_DismissFloatingGamepadTextInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_DismissFloatingGamepadTextInput");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_DismissGamepadTextInput(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUtils_DismissGamepadTextInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUtils_DismissGamepadTextInput");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmaking_GetFavoriteGameCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetFavoriteGameCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetFavoriteGameCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_GetFavoriteGame(void* self, int iGame, unsigned int * pnAppID, unsigned int * pnIP, unsigned short * pnConnPort, unsigned short * pnQueryPort, unsigned int * punFlags, unsigned int * pRTime32LastPlayedOnServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetFavoriteGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetFavoriteGame");
    if (fn) {
        typedef bool (*F)(void* self, int iGame, unsigned int * pnAppID, unsigned int * pnIP, unsigned short * pnConnPort, unsigned short * pnQueryPort, unsigned int * punFlags, unsigned int * pRTime32LastPlayedOnServer);
        return ((F)fn)(self, iGame, pnAppID, pnIP, pnConnPort, pnQueryPort, punFlags, pRTime32LastPlayedOnServer);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmaking_AddFavoriteGame(void* self, unsigned int nAppID, unsigned int nIP, unsigned short nConnPort, unsigned short nQueryPort, unsigned int unFlags, unsigned int rTime32LastPlayedOnServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddFavoriteGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddFavoriteGame");
    if (fn) {
        typedef int (*F)(void* self, unsigned int nAppID, unsigned int nIP, unsigned short nConnPort, unsigned short nQueryPort, unsigned int unFlags, unsigned int rTime32LastPlayedOnServer);
        return ((F)fn)(self, nAppID, nIP, nConnPort, nQueryPort, unFlags, rTime32LastPlayedOnServer);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_RemoveFavoriteGame(void* self, unsigned int nAppID, unsigned int nIP, unsigned short nConnPort, unsigned short nQueryPort, unsigned int unFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_RemoveFavoriteGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_RemoveFavoriteGame");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int nAppID, unsigned int nIP, unsigned short nConnPort, unsigned short nQueryPort, unsigned int unFlags);
        return ((F)fn)(self, nAppID, nIP, nConnPort, nQueryPort, unFlags);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_RequestLobbyList(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_RequestLobbyList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_RequestLobbyList");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter(void* self, const char * pchKeyToMatch, const char * pchValueToMatch, int eComparisonType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListStringFilter");
    if (fn) {
        typedef void (*F)(void* self, const char * pchKeyToMatch, const char * pchValueToMatch, int eComparisonType);
        ((F)fn)(self, pchKeyToMatch, pchValueToMatch, eComparisonType);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter(void* self, const char * pchKeyToMatch, int nValueToMatch, int eComparisonType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListNumericalFilter");
    if (fn) {
        typedef void (*F)(void* self, const char * pchKeyToMatch, int nValueToMatch, int eComparisonType);
        ((F)fn)(self, pchKeyToMatch, nValueToMatch, eComparisonType);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListNearValueFilter(void* self, const char * pchKeyToMatch, int nValueToBeCloseTo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListNearValueFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListNearValueFilter");
    if (fn) {
        typedef void (*F)(void* self, const char * pchKeyToMatch, int nValueToBeCloseTo);
        ((F)fn)(self, pchKeyToMatch, nValueToBeCloseTo);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable(void* self, int nSlotsAvailable) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListFilterSlotsAvailable");
    if (fn) {
        typedef void (*F)(void* self, int nSlotsAvailable);
        ((F)fn)(self, nSlotsAvailable);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter(void* self, int eLobbyDistanceFilter) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListDistanceFilter");
    if (fn) {
        typedef void (*F)(void* self, int eLobbyDistanceFilter);
        ((F)fn)(self, eLobbyDistanceFilter);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter(void* self, int cMaxResults) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListResultCountFilter");
    if (fn) {
        typedef void (*F)(void* self, int cMaxResults);
        ((F)fn)(self, cMaxResults);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_AddRequestLobbyListCompatibleMembersFilter(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_AddRequestLobbyListCompatibleMembersFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_AddRequestLobbyListCompatibleMembersFilter");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDLobby);
        ((F)fn)(self, steamIDLobby);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_GetLobbyByIndex(void* self, int iLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iLobby);
        return ((F)fn)(self, iLobby);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_CreateLobby(void* self, int eLobbyType, int cMaxMembers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_CreateLobby");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_CreateLobby");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int eLobbyType, int cMaxMembers);
        return ((F)fn)(self, eLobbyType, cMaxMembers);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_JoinLobby(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_JoinLobby");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_JoinLobby");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDLobby);
        return ((F)fn)(self, steamIDLobby);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_LeaveLobby(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_LeaveLobby");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_LeaveLobby");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDLobby);
        ((F)fn)(self, steamIDLobby);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_InviteUserToLobby(void* self, unsigned long long steamIDLobby, unsigned long long steamIDInvitee) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_InviteUserToLobby");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_InviteUserToLobby");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, unsigned long long steamIDInvitee);
        return ((F)fn)(self, steamIDLobby, steamIDInvitee);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmaking_GetNumLobbyMembers(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetNumLobbyMembers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetNumLobbyMembers");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDLobby);
        return ((F)fn)(self, steamIDLobby);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex(void* self, unsigned long long steamIDLobby, int iMember) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyMemberByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDLobby, int iMember);
        return ((F)fn)(self, steamIDLobby, iMember);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyData(void* self, unsigned long long steamIDLobby, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, const char * pchKey, const char * pchValue);
        return ((F)fn)(self, steamIDLobby, pchKey, pchValue);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmaking_GetLobbyDataCount(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyDataCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyDataCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDLobby);
        return ((F)fn)(self, steamIDLobby);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_GetLobbyDataByIndex(void* self, unsigned long long steamIDLobby, int iLobbyData, char * pchKey, int cchKeyBufferSize, char * pchValue, int cchValueBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyDataByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyDataByIndex");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, int iLobbyData, char * pchKey, int cchKeyBufferSize, char * pchValue, int cchValueBufferSize);
        return ((F)fn)(self, steamIDLobby, iLobbyData, pchKey, cchKeyBufferSize, pchValue, cchValueBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_DeleteLobbyData(void* self, unsigned long long steamIDLobby, const char * pchKey) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_DeleteLobbyData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_DeleteLobbyData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, const char * pchKey);
        return ((F)fn)(self, steamIDLobby, pchKey);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_SetLobbyMemberData(void* self, unsigned long long steamIDLobby, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyMemberData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyMemberData");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDLobby, const char * pchKey, const char * pchValue);
        ((F)fn)(self, steamIDLobby, pchKey, pchValue);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SendLobbyChatMsg(void* self, unsigned long long steamIDLobby, const void * pvMsgBody, int cubMsgBody) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SendLobbyChatMsg");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SendLobbyChatMsg");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, const void * pvMsgBody, int cubMsgBody);
        return ((F)fn)(self, steamIDLobby, pvMsgBody, cubMsgBody);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmaking_GetLobbyChatEntry(void* self, unsigned long long steamIDLobby, int iChatID, void* pSteamIDUser, void * pvData, int cubData, int peChatEntryType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyChatEntry");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyChatEntry");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDLobby, int iChatID, void* pSteamIDUser, void * pvData, int cubData, int peChatEntryType);
        return ((F)fn)(self, steamIDLobby, iChatID, pSteamIDUser, pvData, cubData, peChatEntryType);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_RequestLobbyData(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_RequestLobbyData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_RequestLobbyData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby);
        return ((F)fn)(self, steamIDLobby);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_SetLobbyGameServer(void* self, unsigned long long steamIDLobby, unsigned int unGameServerIP, unsigned short unGameServerPort, unsigned long long steamIDGameServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyGameServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyGameServer");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDLobby, unsigned int unGameServerIP, unsigned short unGameServerPort, unsigned long long steamIDGameServer);
        ((F)fn)(self, steamIDLobby, unGameServerIP, unGameServerPort, steamIDGameServer);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_GetLobbyGameServer(void* self, unsigned long long steamIDLobby, unsigned int * punGameServerIP, unsigned short * punGameServerPort, void* psteamIDGameServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyGameServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyGameServer");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, unsigned int * punGameServerIP, unsigned short * punGameServerPort, void* psteamIDGameServer);
        return ((F)fn)(self, steamIDLobby, punGameServerIP, punGameServerPort, psteamIDGameServer);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyMemberLimit(void* self, unsigned long long steamIDLobby, int cMaxMembers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyMemberLimit");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyMemberLimit");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, int cMaxMembers);
        return ((F)fn)(self, steamIDLobby, cMaxMembers);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyMemberLimit");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamIDLobby);
        return ((F)fn)(self, steamIDLobby);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyType(void* self, unsigned long long steamIDLobby, int eLobbyType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyType");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, int eLobbyType);
        return ((F)fn)(self, steamIDLobby, eLobbyType);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyJoinable(void* self, unsigned long long steamIDLobby, bool bLobbyJoinable) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyJoinable");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyJoinable");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, bool bLobbyJoinable);
        return ((F)fn)(self, steamIDLobby, bLobbyJoinable);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_GetLobbyOwner(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_GetLobbyOwner");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyOwner");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDLobby);
        return ((F)fn)(self, steamIDLobby);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyOwner(void* self, unsigned long long steamIDLobby, unsigned long long steamIDNewOwner) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLobbyOwner");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyOwner");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, unsigned long long steamIDNewOwner);
        return ((F)fn)(self, steamIDLobby, steamIDNewOwner);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLinkedLobby(void* self, unsigned long long steamIDLobby, unsigned long long steamIDLobbyDependent) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmaking_SetLinkedLobby");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLinkedLobby");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDLobby, unsigned long long steamIDLobbyDependent);
        return ((F)fn)(self, steamIDLobby, steamIDLobbyDependent);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServerListResponse_ServerResponded(void* self, unsigned int hRequest, int iServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServerListResponse_ServerResponded");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServerListResponse_ServerResponded");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hRequest, int iServer);
        ((F)fn)(self, hRequest, iServer);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServerListResponse_ServerFailedToRespond(void* self, unsigned int hRequest, int iServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServerListResponse_ServerFailedToRespond");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServerListResponse_ServerFailedToRespond");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hRequest, int iServer);
        ((F)fn)(self, hRequest, iServer);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServerListResponse_RefreshComplete(void* self, unsigned int hRequest, int response) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServerListResponse_RefreshComplete");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServerListResponse_RefreshComplete");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hRequest, int response);
        ((F)fn)(self, hRequest, response);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingPingResponse_ServerResponded(void* self, void* server) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingPingResponse_ServerResponded");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingPingResponse_ServerResponded");
    if (fn) {
        typedef void (*F)(void* self, void* server);
        ((F)fn)(self, server);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingPingResponse_ServerFailedToRespond(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingPingResponse_ServerFailedToRespond");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingPingResponse_ServerFailedToRespond");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingPlayersResponse_AddPlayerToList(void* self, const char * pchName, int nScore, float flTimePlayed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingPlayersResponse_AddPlayerToList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingPlayersResponse_AddPlayerToList");
    if (fn) {
        typedef void (*F)(void* self, const char * pchName, int nScore, float flTimePlayed);
        ((F)fn)(self, pchName, nScore, flTimePlayed);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingPlayersResponse_PlayersFailedToRespond(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingPlayersResponse_PlayersFailedToRespond");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingPlayersResponse_PlayersFailedToRespond");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingPlayersResponse_PlayersRefreshComplete(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingPlayersResponse_PlayersRefreshComplete");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingPlayersResponse_PlayersRefreshComplete");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingRulesResponse_RulesResponded(void* self, const char * pchRule, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingRulesResponse_RulesResponded");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingRulesResponse_RulesResponded");
    if (fn) {
        typedef void (*F)(void* self, const char * pchRule, const char * pchValue);
        ((F)fn)(self, pchRule, pchValue);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingRulesResponse_RulesFailedToRespond(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingRulesResponse_RulesFailedToRespond");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingRulesResponse_RulesFailedToRespond");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingRulesResponse_RulesRefreshComplete(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingRulesResponse_RulesRefreshComplete");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingRulesResponse_RulesRefreshComplete");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_RequestInternetServerList(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RequestInternetServerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RequestInternetServerList");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse);
        return ((F)fn)(self, iApp, ppchFilters, nFilters, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_RequestLANServerList(void* self, unsigned int iApp, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RequestLANServerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RequestLANServerList");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int iApp, void* pRequestServersResponse);
        return ((F)fn)(self, iApp, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_RequestFriendsServerList(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RequestFriendsServerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RequestFriendsServerList");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse);
        return ((F)fn)(self, iApp, ppchFilters, nFilters, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_RequestFavoritesServerList(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RequestFavoritesServerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RequestFavoritesServerList");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse);
        return ((F)fn)(self, iApp, ppchFilters, nFilters, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_RequestHistoryServerList(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RequestHistoryServerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RequestHistoryServerList");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse);
        return ((F)fn)(self, iApp, ppchFilters, nFilters, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_RequestSpectatorServerList(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RequestSpectatorServerList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RequestSpectatorServerList");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int iApp, void* ppchFilters, unsigned int nFilters, void* pRequestServersResponse);
        return ((F)fn)(self, iApp, ppchFilters, nFilters, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServers_ReleaseRequest(void* self, unsigned int hServerListRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_ReleaseRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_ReleaseRequest");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hServerListRequest);
        ((F)fn)(self, hServerListRequest);
    }
    return;
}

__attribute__((dllexport)) void* SteamAPI_ISteamMatchmakingServers_GetServerDetails(void* self, unsigned int hRequest, int iServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_GetServerDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_GetServerDetails");
    if (fn) {
        typedef void* (*F)(void* self, unsigned int hRequest, int iServer);
        return ((F)fn)(self, hRequest, iServer);
    }
    return nullptr;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServers_CancelQuery(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_CancelQuery");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_CancelQuery");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hRequest);
        ((F)fn)(self, hRequest);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServers_RefreshQuery(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RefreshQuery");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RefreshQuery");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hRequest);
        ((F)fn)(self, hRequest);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmakingServers_IsRefreshing(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_IsRefreshing");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_IsRefreshing");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest);
        return ((F)fn)(self, hRequest);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMatchmakingServers_GetServerCount(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_GetServerCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_GetServerCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hRequest);
        return ((F)fn)(self, hRequest);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServers_RefreshServer(void* self, unsigned int hRequest, int iServer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_RefreshServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_RefreshServer");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hRequest, int iServer);
        ((F)fn)(self, hRequest, iServer);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_PingServer(void* self, unsigned int unIP, unsigned short usPort, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_PingServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_PingServer");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int unIP, unsigned short usPort, void* pRequestServersResponse);
        return ((F)fn)(self, unIP, usPort, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_PlayerDetails(void* self, unsigned int unIP, unsigned short usPort, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_PlayerDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_PlayerDetails");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int unIP, unsigned short usPort, void* pRequestServersResponse);
        return ((F)fn)(self, unIP, usPort, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamMatchmakingServers_ServerRules(void* self, unsigned int unIP, unsigned short usPort, void* pRequestServersResponse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_ServerRules");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_ServerRules");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int unIP, unsigned short usPort, void* pRequestServersResponse);
        return ((F)fn)(self, unIP, usPort, pRequestServersResponse);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmakingServers_CancelServerQuery(void* self, unsigned int hServerQuery) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMatchmakingServers_CancelServerQuery");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMatchmakingServers_CancelServerQuery");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hServerQuery);
        ((F)fn)(self, hServerQuery);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_AddGameSearchParams(void* self, const char * pchKeyToFind, const char * pchValuesToFind) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_AddGameSearchParams");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_AddGameSearchParams");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchKeyToFind, const char * pchValuesToFind);
        return ((F)fn)(self, pchKeyToFind, pchValuesToFind);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_SearchForGameWithLobby(void* self, unsigned long long steamIDLobby, int nPlayerMin, int nPlayerMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_SearchForGameWithLobby");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_SearchForGameWithLobby");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDLobby, int nPlayerMin, int nPlayerMax);
        return ((F)fn)(self, steamIDLobby, nPlayerMin, nPlayerMax);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_SearchForGameSolo(void* self, int nPlayerMin, int nPlayerMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_SearchForGameSolo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_SearchForGameSolo");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nPlayerMin, int nPlayerMax);
        return ((F)fn)(self, nPlayerMin, nPlayerMax);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_AcceptGame(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_AcceptGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_AcceptGame");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_DeclineGame(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_DeclineGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_DeclineGame");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_RetrieveConnectionDetails(void* self, unsigned long long steamIDHost, char * pchConnectionDetails, int cubConnectionDetails) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_RetrieveConnectionDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_RetrieveConnectionDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDHost, char * pchConnectionDetails, int cubConnectionDetails);
        return ((F)fn)(self, steamIDHost, pchConnectionDetails, cubConnectionDetails);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_EndGameSearch(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_EndGameSearch");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_EndGameSearch");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_SetGameHostParams(void* self, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_SetGameHostParams");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_SetGameHostParams");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchKey, const char * pchValue);
        return ((F)fn)(self, pchKey, pchValue);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_SetConnectionDetails(void* self, const char * pchConnectionDetails, int cubConnectionDetails) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_SetConnectionDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_SetConnectionDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchConnectionDetails, int cubConnectionDetails);
        return ((F)fn)(self, pchConnectionDetails, cubConnectionDetails);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_RequestPlayersForGame(void* self, int nPlayerMin, int nPlayerMax, int nMaxTeamSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_RequestPlayersForGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_RequestPlayersForGame");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nPlayerMin, int nPlayerMax, int nMaxTeamSize);
        return ((F)fn)(self, nPlayerMin, nPlayerMax, nMaxTeamSize);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_HostConfirmGameStart(void* self, unsigned long long ullUniqueGameID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_HostConfirmGameStart");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_HostConfirmGameStart");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long ullUniqueGameID);
        return ((F)fn)(self, ullUniqueGameID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_CancelRequestPlayersForGame(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_CancelRequestPlayersForGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_CancelRequestPlayersForGame");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_SubmitPlayerResult(void* self, unsigned long long ullUniqueGameID, unsigned long long steamIDPlayer, unsigned long long EPlayerResult) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_SubmitPlayerResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_SubmitPlayerResult");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long ullUniqueGameID, unsigned long long steamIDPlayer, unsigned long long EPlayerResult);
        return ((F)fn)(self, ullUniqueGameID, steamIDPlayer, EPlayerResult);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameSearch_EndGame(void* self, unsigned long long ullUniqueGameID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameSearch_EndGame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameSearch_EndGame");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long ullUniqueGameID);
        return ((F)fn)(self, ullUniqueGameID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamParties_GetNumActiveBeacons(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_GetNumActiveBeacons");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_GetNumActiveBeacons");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamParties_GetBeaconByIndex(void* self, unsigned int unIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_GetBeaconByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_GetBeaconByIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int unIndex);
        return ((F)fn)(self, unIndex);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParties_GetBeaconDetails(void* self, unsigned long long ulBeaconID, void* pSteamIDBeaconOwner, void* pLocation, char * pchMetadata, int cchMetadata) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_GetBeaconDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_GetBeaconDetails");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long ulBeaconID, void* pSteamIDBeaconOwner, void* pLocation, char * pchMetadata, int cchMetadata);
        return ((F)fn)(self, ulBeaconID, pSteamIDBeaconOwner, pLocation, pchMetadata, cchMetadata);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamParties_JoinParty(void* self, unsigned long long ulBeaconID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_JoinParty");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_JoinParty");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long ulBeaconID);
        return ((F)fn)(self, ulBeaconID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParties_GetNumAvailableBeaconLocations(void* self, unsigned int * puNumLocations) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_GetNumAvailableBeaconLocations");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_GetNumAvailableBeaconLocations");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int * puNumLocations);
        return ((F)fn)(self, puNumLocations);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParties_GetAvailableBeaconLocations(void* self, void* pLocationList, unsigned int uMaxNumLocations) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_GetAvailableBeaconLocations");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_GetAvailableBeaconLocations");
    if (fn) {
        typedef bool (*F)(void* self, void* pLocationList, unsigned int uMaxNumLocations);
        return ((F)fn)(self, pLocationList, uMaxNumLocations);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamParties_CreateBeacon(void* self, unsigned int unOpenSlots, void* pBeaconLocation, const char * pchConnectString, const char * pchMetadata) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_CreateBeacon");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_CreateBeacon");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int unOpenSlots, void* pBeaconLocation, const char * pchConnectString, const char * pchMetadata);
        return ((F)fn)(self, unOpenSlots, pBeaconLocation, pchConnectString, pchMetadata);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamParties_OnReservationCompleted(void* self, unsigned long long ulBeacon, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_OnReservationCompleted");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_OnReservationCompleted");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long ulBeacon, unsigned long long steamIDUser);
        ((F)fn)(self, ulBeacon, steamIDUser);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamParties_CancelReservation(void* self, unsigned long long ulBeacon, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_CancelReservation");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_CancelReservation");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long ulBeacon, unsigned long long steamIDUser);
        ((F)fn)(self, ulBeacon, steamIDUser);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamParties_ChangeNumOpenSlots(void* self, unsigned long long ulBeacon, unsigned int unOpenSlots) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_ChangeNumOpenSlots");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_ChangeNumOpenSlots");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long ulBeacon, unsigned int unOpenSlots);
        return ((F)fn)(self, ulBeacon, unOpenSlots);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParties_DestroyBeacon(void* self, unsigned long long ulBeacon) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_DestroyBeacon");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_DestroyBeacon");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long ulBeacon);
        return ((F)fn)(self, ulBeacon);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParties_GetBeaconLocationData(void* self, unsigned long long BeaconLocation, int eData, char * pchDataStringOut, int cchDataStringOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParties_GetBeaconLocationData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParties_GetBeaconLocationData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long BeaconLocation, int eData, char * pchDataStringOut, int cchDataStringOut);
        return ((F)fn)(self, BeaconLocation, eData, pchDataStringOut, cchDataStringOut);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileWrite(void* self, const char * pchFile, const void * pvData, int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileWrite");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileWrite");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchFile, const void * pvData, int cubData);
        return ((F)fn)(self, pchFile, pvData, cubData);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_FileRead(void* self, const char * pchFile, void * pvData, int cubDataToRead) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileRead");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileRead");
    if (fn) {
        typedef int (*F)(void* self, const char * pchFile, void * pvData, int cubDataToRead);
        return ((F)fn)(self, pchFile, pvData, cubDataToRead);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_FileWriteAsync(void* self, const char * pchFile, const void * pvData, unsigned int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileWriteAsync");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileWriteAsync");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchFile, const void * pvData, unsigned int cubData);
        return ((F)fn)(self, pchFile, pvData, cubData);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_FileReadAsync(void* self, const char * pchFile, unsigned int nOffset, unsigned int cubToRead) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileReadAsync");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileReadAsync");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchFile, unsigned int nOffset, unsigned int cubToRead);
        return ((F)fn)(self, pchFile, nOffset, cubToRead);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileReadAsyncComplete(void* self, unsigned long long hReadCall, void * pvBuffer, unsigned int cubToRead) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileReadAsyncComplete");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileReadAsyncComplete");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hReadCall, void * pvBuffer, unsigned int cubToRead);
        return ((F)fn)(self, hReadCall, pvBuffer, cubToRead);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileForget(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileForget");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileForget");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileDelete(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileDelete");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileDelete");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_FileShare(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileShare");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileShare");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_SetSyncPlatforms(void* self, const char * pchFile, int eRemoteStoragePlatform) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_SetSyncPlatforms");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_SetSyncPlatforms");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchFile, int eRemoteStoragePlatform);
        return ((F)fn)(self, pchFile, eRemoteStoragePlatform);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_FileWriteStreamOpen(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileWriteStreamOpen");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileWriteStreamOpen");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileWriteStreamWriteChunk(void* self, unsigned long long writeHandle, const void * pvData, int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileWriteStreamWriteChunk");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileWriteStreamWriteChunk");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long writeHandle, const void * pvData, int cubData);
        return ((F)fn)(self, writeHandle, pvData, cubData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileWriteStreamClose(void* self, unsigned long long writeHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileWriteStreamClose");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileWriteStreamClose");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long writeHandle);
        return ((F)fn)(self, writeHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileWriteStreamCancel(void* self, unsigned long long writeHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileWriteStreamCancel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileWriteStreamCancel");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long writeHandle);
        return ((F)fn)(self, writeHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FileExists(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FileExists");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FileExists");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_FilePersisted(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_FilePersisted");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_FilePersisted");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_GetFileSize(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetFileSize");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetFileSize");
    if (fn) {
        typedef int (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return 0;
}

__attribute__((dllexport)) long long SteamAPI_ISteamRemoteStorage_GetFileTimestamp(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetFileTimestamp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetFileTimestamp");
    if (fn) {
        typedef long long (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_GetSyncPlatforms(void* self, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetSyncPlatforms");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetSyncPlatforms");
    if (fn) {
        typedef int (*F)(void* self, const char * pchFile);
        return ((F)fn)(self, pchFile);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_GetFileCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetFileCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetFileCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_GetQuota(void* self, unsigned long long * pnTotalBytes, unsigned long long * puAvailableBytes) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetQuota");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetQuota");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long * pnTotalBytes, unsigned long long * puAvailableBytes);
        return ((F)fn)(self, pnTotalBytes, puAvailableBytes);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamRemoteStorage_SetCloudEnabledForApp(void* self, bool bEnabled) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_SetCloudEnabledForApp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_SetCloudEnabledForApp");
    if (fn) {
        typedef void (*F)(void* self, bool bEnabled);
        ((F)fn)(self, bEnabled);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_UGCDownload(void* self, unsigned long long hContent, unsigned int unPriority) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UGCDownload");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UGCDownload");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long hContent, unsigned int unPriority);
        return ((F)fn)(self, hContent, unPriority);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_GetUGCDownloadProgress(void* self, unsigned long long hContent, int * pnBytesDownloaded, int * pnBytesExpected) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetUGCDownloadProgress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetUGCDownloadProgress");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hContent, int * pnBytesDownloaded, int * pnBytesExpected);
        return ((F)fn)(self, hContent, pnBytesDownloaded, pnBytesExpected);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_GetUGCDetails(void* self, unsigned long long hContent, unsigned int * pnAppID, char ** ppchName, int * pnFileSizeInBytes, void* pSteamIDOwner) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetUGCDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetUGCDetails");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hContent, unsigned int * pnAppID, char ** ppchName, int * pnFileSizeInBytes, void* pSteamIDOwner);
        return ((F)fn)(self, hContent, pnAppID, ppchName, pnFileSizeInBytes, pSteamIDOwner);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_UGCRead(void* self, unsigned long long hContent, void * pvData, int cubDataToRead, unsigned int cOffset, int eAction) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UGCRead");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UGCRead");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hContent, void * pvData, int cubDataToRead, unsigned int cOffset, int eAction);
        return ((F)fn)(self, hContent, pvData, cubDataToRead, cOffset, eAction);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_GetCachedUGCCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetCachedUGCCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetCachedUGCCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_GetCachedUGCHandle(void* self, int iCachedContent) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetCachedUGCHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetCachedUGCHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iCachedContent);
        return ((F)fn)(self, iCachedContent);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_PublishWorkshopFile(void* self, const char * pchFile, const char * pchPreviewFile, unsigned int nConsumerAppId, const char * pchTitle, const char * pchDescription, int eVisibility, void* pTags, int eWorkshopFileType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_PublishWorkshopFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_PublishWorkshopFile");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchFile, const char * pchPreviewFile, unsigned int nConsumerAppId, const char * pchTitle, const char * pchDescription, int eVisibility, void* pTags, int eWorkshopFileType);
        return ((F)fn)(self, pchFile, pchPreviewFile, nConsumerAppId, pchTitle, pchDescription, eVisibility, pTags, eWorkshopFileType);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_CreatePublishedFileUpdateRequest(void* self, unsigned long long unPublishedFileId) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_CreatePublishedFileUpdateRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_CreatePublishedFileUpdateRequest");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId);
        return ((F)fn)(self, unPublishedFileId);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFileFile(void* self, unsigned long long updateHandle, const char * pchFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFileFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFileFile");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, const char * pchFile);
        return ((F)fn)(self, updateHandle, pchFile);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFilePreviewFile(void* self, unsigned long long updateHandle, const char * pchPreviewFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFilePreviewFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFilePreviewFile");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, const char * pchPreviewFile);
        return ((F)fn)(self, updateHandle, pchPreviewFile);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFileTitle(void* self, unsigned long long updateHandle, const char * pchTitle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFileTitle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFileTitle");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, const char * pchTitle);
        return ((F)fn)(self, updateHandle, pchTitle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFileDescription(void* self, unsigned long long updateHandle, const char * pchDescription) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFileDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFileDescription");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, const char * pchDescription);
        return ((F)fn)(self, updateHandle, pchDescription);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFileVisibility(void* self, unsigned long long updateHandle, int eVisibility) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFileVisibility");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFileVisibility");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, int eVisibility);
        return ((F)fn)(self, updateHandle, eVisibility);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFileTags(void* self, unsigned long long updateHandle, void* pTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFileTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFileTags");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, void* pTags);
        return ((F)fn)(self, updateHandle, pTags);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_CommitPublishedFileUpdate(void* self, unsigned long long updateHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_CommitPublishedFileUpdate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_CommitPublishedFileUpdate");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long updateHandle);
        return ((F)fn)(self, updateHandle);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_GetPublishedFileDetails(void* self, unsigned long long unPublishedFileId, unsigned int unMaxSecondsOld) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetPublishedFileDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetPublishedFileDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId, unsigned int unMaxSecondsOld);
        return ((F)fn)(self, unPublishedFileId, unMaxSecondsOld);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_DeletePublishedFile(void* self, unsigned long long unPublishedFileId) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_DeletePublishedFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_DeletePublishedFile");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId);
        return ((F)fn)(self, unPublishedFileId);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_EnumerateUserPublishedFiles(void* self, unsigned int unStartIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_EnumerateUserPublishedFiles");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_EnumerateUserPublishedFiles");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int unStartIndex);
        return ((F)fn)(self, unStartIndex);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_SubscribePublishedFile(void* self, unsigned long long unPublishedFileId) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_SubscribePublishedFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_SubscribePublishedFile");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId);
        return ((F)fn)(self, unPublishedFileId);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_EnumerateUserSubscribedFiles(void* self, unsigned int unStartIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_EnumerateUserSubscribedFiles");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_EnumerateUserSubscribedFiles");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int unStartIndex);
        return ((F)fn)(self, unStartIndex);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_UnsubscribePublishedFile(void* self, unsigned long long unPublishedFileId) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UnsubscribePublishedFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UnsubscribePublishedFile");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId);
        return ((F)fn)(self, unPublishedFileId);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_UpdatePublishedFileSetChangeDescription(void* self, unsigned long long updateHandle, const char * pchChangeDescription) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdatePublishedFileSetChangeDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdatePublishedFileSetChangeDescription");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, const char * pchChangeDescription);
        return ((F)fn)(self, updateHandle, pchChangeDescription);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_GetPublishedItemVoteDetails(void* self, unsigned long long unPublishedFileId) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetPublishedItemVoteDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetPublishedItemVoteDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId);
        return ((F)fn)(self, unPublishedFileId);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_UpdateUserPublishedItemVote(void* self, unsigned long long unPublishedFileId, bool bVoteUp) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UpdateUserPublishedItemVote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UpdateUserPublishedItemVote");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId, bool bVoteUp);
        return ((F)fn)(self, unPublishedFileId, bVoteUp);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_GetUserPublishedItemVoteDetails(void* self, unsigned long long unPublishedFileId) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetUserPublishedItemVoteDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetUserPublishedItemVoteDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId);
        return ((F)fn)(self, unPublishedFileId);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_EnumerateUserSharedWorkshopFiles(void* self, unsigned long long steamId, unsigned int unStartIndex, void* pRequiredTags, void* pExcludedTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_EnumerateUserSharedWorkshopFiles");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_EnumerateUserSharedWorkshopFiles");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamId, unsigned int unStartIndex, void* pRequiredTags, void* pExcludedTags);
        return ((F)fn)(self, steamId, unStartIndex, pRequiredTags, pExcludedTags);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_PublishVideo(void* self, int eVideoProvider, const char * pchVideoAccount, const char * pchVideoIdentifier, const char * pchPreviewFile, unsigned int nConsumerAppId, const char * pchTitle, const char * pchDescription, int eVisibility, void* pTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_PublishVideo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_PublishVideo");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int eVideoProvider, const char * pchVideoAccount, const char * pchVideoIdentifier, const char * pchPreviewFile, unsigned int nConsumerAppId, const char * pchTitle, const char * pchDescription, int eVisibility, void* pTags);
        return ((F)fn)(self, eVideoProvider, pchVideoAccount, pchVideoIdentifier, pchPreviewFile, nConsumerAppId, pchTitle, pchDescription, eVisibility, pTags);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_SetUserPublishedFileAction(void* self, unsigned long long unPublishedFileId, int eAction) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_SetUserPublishedFileAction");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_SetUserPublishedFileAction");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unPublishedFileId, int eAction);
        return ((F)fn)(self, unPublishedFileId, eAction);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_EnumeratePublishedFilesByUserAction(void* self, int eAction, unsigned int unStartIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_EnumeratePublishedFilesByUserAction");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_EnumeratePublishedFilesByUserAction");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int eAction, unsigned int unStartIndex);
        return ((F)fn)(self, eAction, unStartIndex);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_EnumeratePublishedWorkshopFiles(void* self, int eEnumerationType, unsigned int unStartIndex, unsigned int unCount, unsigned int unDays, void* pTags, void* pUserTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_EnumeratePublishedWorkshopFiles");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_EnumeratePublishedWorkshopFiles");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int eEnumerationType, unsigned int unStartIndex, unsigned int unCount, unsigned int unDays, void* pTags, void* pUserTags);
        return ((F)fn)(self, eEnumerationType, unStartIndex, unCount, unDays, pTags, pUserTags);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemoteStorage_UGCDownloadToLocation(void* self, unsigned long long hContent, const char * pchLocation, unsigned int unPriority) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_UGCDownloadToLocation");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_UGCDownloadToLocation");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long hContent, const char * pchLocation, unsigned int unPriority);
        return ((F)fn)(self, hContent, pchLocation, unPriority);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemoteStorage_GetLocalFileChangeCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_GetLocalFileChangeCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_GetLocalFileChangeCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_BeginFileWriteBatch(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_BeginFileWriteBatch");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_BeginFileWriteBatch");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemoteStorage_EndFileWriteBatch(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemoteStorage_EndFileWriteBatch");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemoteStorage_EndFileWriteBatch");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_RequestCurrentStats(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_RequestCurrentStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_RequestCurrentStats");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetStat(intptr_t instancePtr, const char * pchName, int * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetStat");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, const char * pchName, int * pData);
        return ((F)fn)(instancePtr, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetStat0(intptr_t instancePtr, const char * pchName, float * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetStat0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetStat0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, const char * pchName, float * pData);
        return ((F)fn)(instancePtr, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetStatInt32(void* self, const char * pchName, int * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetStatInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetStatInt32");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, int * pData);
        return ((F)fn)(self, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetStatFloat(void* self, const char * pchName, float * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetStatFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetStatFloat");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, float * pData);
        return ((F)fn)(self, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_SetStat(intptr_t instancePtr, const char * pchName, int nData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_SetStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_SetStat");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, const char * pchName, int nData);
        return ((F)fn)(instancePtr, pchName, nData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_SetStat0(intptr_t instancePtr, const char * pchName, float fData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_SetStat0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_SetStat0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, const char * pchName, float fData);
        return ((F)fn)(instancePtr, pchName, fData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_SetStatInt32(void* self, const char * pchName, int nData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_SetStatInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_SetStatInt32");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, int nData);
        return ((F)fn)(self, pchName, nData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_SetStatFloat(void* self, const char * pchName, float fData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_SetStatFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_SetStatFloat");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, float fData);
        return ((F)fn)(self, pchName, fData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_UpdateAvgRateStat(void* self, const char * pchName, float flCountThisSession, double dSessionLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_UpdateAvgRateStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_UpdateAvgRateStat");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, float flCountThisSession, double dSessionLength);
        return ((F)fn)(self, pchName, flCountThisSession, dSessionLength);
    }
    return false;
}

// NOTE: SteamAPI_ISteamUserStats_GetAchievement is defined in achievement_notify.cpp

// NOTE: SteamAPI_ISteamUserStats_SetAchievement is defined in achievement_notify.cpp

// NOTE: SteamAPI_ISteamUserStats_ClearAchievement is defined in achievement_notify.cpp

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetAchievementAndUnlockTime(void* self, const char * pchName, bool * pbAchieved, unsigned int * punUnlockTime) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetAchievementAndUnlockTime");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetAchievementAndUnlockTime");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, bool * pbAchieved, unsigned int * punUnlockTime);
        return ((F)fn)(self, pchName, pbAchieved, punUnlockTime);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_StoreStats(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_StoreStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_StoreStats");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetAchievementIcon(void* self, const char * pchName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetAchievementIcon");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetAchievementIcon");
    if (fn) {
        typedef int (*F)(void* self, const char * pchName);
        return ((F)fn)(self, pchName);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_IndicateAchievementProgress(void* self, const char * pchName, unsigned int nCurProgress, unsigned int nMaxProgress) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_IndicateAchievementProgress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_IndicateAchievementProgress");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, unsigned int nCurProgress, unsigned int nMaxProgress);
        return ((F)fn)(self, pchName, nCurProgress, nMaxProgress);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUserStats_GetNumAchievements(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetNumAchievements");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetNumAchievements");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_RequestUserStats(void* self, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_RequestUserStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_RequestUserStats");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDUser);
        return ((F)fn)(self, steamIDUser);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetUserStat(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, int * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetUserStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetUserStat");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, int * pData);
        return ((F)fn)(instancePtr, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetUserStat0(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, float * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetUserStat0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetUserStat0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, float * pData);
        return ((F)fn)(instancePtr, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetUserStatInt32(void* self, unsigned long long steamIDUser, const char * pchName, int * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetUserStatInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetUserStatInt32");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, int * pData);
        return ((F)fn)(self, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetUserStatFloat(void* self, unsigned long long steamIDUser, const char * pchName, float * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetUserStatFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetUserStatFloat");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, float * pData);
        return ((F)fn)(self, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetUserAchievement(void* self, unsigned long long steamIDUser, const char * pchName, bool * pbAchieved) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetUserAchievement");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetUserAchievement");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, bool * pbAchieved);
        return ((F)fn)(self, steamIDUser, pchName, pbAchieved);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetUserAchievementAndUnlockTime(void* self, unsigned long long steamIDUser, const char * pchName, bool * pbAchieved, unsigned int * punUnlockTime) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetUserAchievementAndUnlockTime");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetUserAchievementAndUnlockTime");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, bool * pbAchieved, unsigned int * punUnlockTime);
        return ((F)fn)(self, steamIDUser, pchName, pbAchieved, punUnlockTime);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_ResetAllStats(void* self, bool bAchievementsToo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_ResetAllStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_ResetAllStats");
    if (fn) {
        typedef bool (*F)(void* self, bool bAchievementsToo);
        return ((F)fn)(self, bAchievementsToo);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_FindOrCreateLeaderboard(void* self, const char * pchLeaderboardName, int eLeaderboardSortMethod, int eLeaderboardDisplayType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_FindOrCreateLeaderboard");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_FindOrCreateLeaderboard");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchLeaderboardName, int eLeaderboardSortMethod, int eLeaderboardDisplayType);
        return ((F)fn)(self, pchLeaderboardName, eLeaderboardSortMethod, eLeaderboardDisplayType);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_FindLeaderboard(void* self, const char * pchLeaderboardName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_FindLeaderboard");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_FindLeaderboard");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchLeaderboardName);
        return ((F)fn)(self, pchLeaderboardName);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetLeaderboardEntryCount(void* self, unsigned long long hSteamLeaderboard) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetLeaderboardEntryCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetLeaderboardEntryCount");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hSteamLeaderboard);
        return ((F)fn)(self, hSteamLeaderboard);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetLeaderboardSortMethod(void* self, unsigned long long hSteamLeaderboard) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetLeaderboardSortMethod");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetLeaderboardSortMethod");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hSteamLeaderboard);
        return ((F)fn)(self, hSteamLeaderboard);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetLeaderboardDisplayType(void* self, unsigned long long hSteamLeaderboard) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetLeaderboardDisplayType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetLeaderboardDisplayType");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hSteamLeaderboard);
        return ((F)fn)(self, hSteamLeaderboard);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_DownloadLeaderboardEntries(void* self, unsigned long long hSteamLeaderboard, int eLeaderboardDataRequest, int nRangeStart, int nRangeEnd) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_DownloadLeaderboardEntries");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_DownloadLeaderboardEntries");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long hSteamLeaderboard, int eLeaderboardDataRequest, int nRangeStart, int nRangeEnd);
        return ((F)fn)(self, hSteamLeaderboard, eLeaderboardDataRequest, nRangeStart, nRangeEnd);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers(void* self, unsigned long long hSteamLeaderboard, void* prgUsers, int cUsers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_DownloadLeaderboardEntriesForUsers");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long hSteamLeaderboard, void* prgUsers, int cUsers);
        return ((F)fn)(self, hSteamLeaderboard, prgUsers, cUsers);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry(void* self, unsigned long long hSteamLeaderboardEntries, int index, void* pLeaderboardEntry, int * pDetails, int cDetailsMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetDownloadedLeaderboardEntry");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSteamLeaderboardEntries, int index, void* pLeaderboardEntry, int * pDetails, int cDetailsMax);
        return ((F)fn)(self, hSteamLeaderboardEntries, index, pLeaderboardEntry, pDetails, cDetailsMax);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_UploadLeaderboardScore(void* self, unsigned long long hSteamLeaderboard, int eLeaderboardUploadScoreMethod, int nScore, const int * pScoreDetails, int cScoreDetailsCount) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_UploadLeaderboardScore");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_UploadLeaderboardScore");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long hSteamLeaderboard, int eLeaderboardUploadScoreMethod, int nScore, const int * pScoreDetails, int cScoreDetailsCount);
        return ((F)fn)(self, hSteamLeaderboard, eLeaderboardUploadScoreMethod, nScore, pScoreDetails, cScoreDetailsCount);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_AttachLeaderboardUGC(void* self, unsigned long long hSteamLeaderboard, unsigned long long hUGC) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_AttachLeaderboardUGC");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_AttachLeaderboardUGC");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long hSteamLeaderboard, unsigned long long hUGC);
        return ((F)fn)(self, hSteamLeaderboard, hUGC);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_GetNumberOfCurrentPlayers(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetNumberOfCurrentPlayers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetNumberOfCurrentPlayers");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_RequestGlobalAchievementPercentages(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_RequestGlobalAchievementPercentages");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_RequestGlobalAchievementPercentages");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetMostAchievedAchievementInfo(void* self, char * pchName, unsigned int unNameBufLen, float * pflPercent, bool * pbAchieved) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetMostAchievedAchievementInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetMostAchievedAchievementInfo");
    if (fn) {
        typedef int (*F)(void* self, char * pchName, unsigned int unNameBufLen, float * pflPercent, bool * pbAchieved);
        return ((F)fn)(self, pchName, unNameBufLen, pflPercent, pbAchieved);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetNextMostAchievedAchievementInfo(void* self, int iIteratorPrevious, char * pchName, unsigned int unNameBufLen, float * pflPercent, bool * pbAchieved) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetNextMostAchievedAchievementInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetNextMostAchievedAchievementInfo");
    if (fn) {
        typedef int (*F)(void* self, int iIteratorPrevious, char * pchName, unsigned int unNameBufLen, float * pflPercent, bool * pbAchieved);
        return ((F)fn)(self, iIteratorPrevious, pchName, unNameBufLen, pflPercent, pbAchieved);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetAchievementAchievedPercent(void* self, const char * pchName, float * pflPercent) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetAchievementAchievedPercent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetAchievementAchievedPercent");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, float * pflPercent);
        return ((F)fn)(self, pchName, pflPercent);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUserStats_RequestGlobalStats(void* self, int nHistoryDays) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_RequestGlobalStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_RequestGlobalStats");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nHistoryDays);
        return ((F)fn)(self, nHistoryDays);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetGlobalStat(intptr_t instancePtr, const char * pchStatName, long long * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStat");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, const char * pchStatName, long long * pData);
        return ((F)fn)(instancePtr, pchStatName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetGlobalStat0(intptr_t instancePtr, const char * pchStatName, double * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStat0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStat0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, const char * pchStatName, double * pData);
        return ((F)fn)(instancePtr, pchStatName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetGlobalStatInt64(void* self, const char * pchStatName, long long * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStatInt64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStatInt64");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchStatName, long long * pData);
        return ((F)fn)(self, pchStatName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetGlobalStatDouble(void* self, const char * pchStatName, double * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStatDouble");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStatDouble");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchStatName, double * pData);
        return ((F)fn)(self, pchStatName, pData);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetGlobalStatHistory(intptr_t instancePtr, const char * pchStatName, long long * pData, unsigned int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStatHistory");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStatHistory");
    if (fn) {
        typedef int (*F)(intptr_t instancePtr, const char * pchStatName, long long * pData, unsigned int cubData);
        return ((F)fn)(instancePtr, pchStatName, pData, cubData);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetGlobalStatHistory0(intptr_t instancePtr, const char * pchStatName, double * pData, unsigned int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStatHistory0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStatHistory0");
    if (fn) {
        typedef int (*F)(intptr_t instancePtr, const char * pchStatName, double * pData, unsigned int cubData);
        return ((F)fn)(instancePtr, pchStatName, pData, cubData);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetGlobalStatHistoryInt64(void* self, const char * pchStatName, long long * pData, unsigned int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStatHistoryInt64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStatHistoryInt64");
    if (fn) {
        typedef int (*F)(void* self, const char * pchStatName, long long * pData, unsigned int cubData);
        return ((F)fn)(self, pchStatName, pData, cubData);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUserStats_GetGlobalStatHistoryDouble(void* self, const char * pchStatName, double * pData, unsigned int cubData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetGlobalStatHistoryDouble");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetGlobalStatHistoryDouble");
    if (fn) {
        typedef int (*F)(void* self, const char * pchStatName, double * pData, unsigned int cubData);
        return ((F)fn)(self, pchStatName, pData, cubData);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetAchievementProgressLimitsInt32(void* self, const char * pchName, int * pnMinProgress, int * pnMaxProgress) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetAchievementProgressLimitsInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetAchievementProgressLimitsInt32");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, int * pnMinProgress, int * pnMaxProgress);
        return ((F)fn)(self, pchName, pnMinProgress, pnMaxProgress);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUserStats_GetAchievementProgressLimitsFloat(void* self, const char * pchName, float * pfMinProgress, float * pfMaxProgress) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUserStats_GetAchievementProgressLimitsFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUserStats_GetAchievementProgressLimitsFloat");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName, float * pfMinProgress, float * pfMaxProgress);
        return ((F)fn)(self, pchName, pfMinProgress, pfMaxProgress);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsSubscribed(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsSubscribed");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsSubscribed");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsLowViolence(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsLowViolence");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsLowViolence");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsCybercafe(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsCybercafe");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsCybercafe");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsVACBanned(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsVACBanned");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsVACBanned");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamApps_GetEarliestPurchaseUnixTime(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetEarliestPurchaseUnixTime");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetEarliestPurchaseUnixTime");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int nAppID);
        return ((F)fn)(self, nAppID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsSubscribedFromFreeWeekend(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsSubscribedFromFreeWeekend");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsSubscribedFromFreeWeekend");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamApps_GetDLCCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetDLCCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetDLCCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BGetDLCDataByIndex(void* self, int iDLC, unsigned int * pAppID, bool * pbAvailable, char * pchName, int cchNameBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BGetDLCDataByIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BGetDLCDataByIndex");
    if (fn) {
        typedef bool (*F)(void* self, int iDLC, unsigned int * pAppID, bool * pbAvailable, char * pchName, int cchNameBufferSize);
        return ((F)fn)(self, iDLC, pAppID, pbAvailable, pchName, cchNameBufferSize);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamApps_InstallDLC(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_InstallDLC");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_InstallDLC");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nAppID);
        ((F)fn)(self, nAppID);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamApps_UninstallDLC(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_UninstallDLC");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_UninstallDLC");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nAppID);
        ((F)fn)(self, nAppID);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamApps_RequestAppProofOfPurchaseKey(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_RequestAppProofOfPurchaseKey");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_RequestAppProofOfPurchaseKey");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nAppID);
        ((F)fn)(self, nAppID);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_GetCurrentBetaName(void* self, char * pchName, int cchNameBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetCurrentBetaName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetCurrentBetaName");
    if (fn) {
        typedef bool (*F)(void* self, char * pchName, int cchNameBufferSize);
        return ((F)fn)(self, pchName, cchNameBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_MarkContentCorrupt(void* self, bool bMissingFilesOnly) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_MarkContentCorrupt");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_MarkContentCorrupt");
    if (fn) {
        typedef bool (*F)(void* self, bool bMissingFilesOnly);
        return ((F)fn)(self, bMissingFilesOnly);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamApps_GetInstalledDepots(void* self, unsigned int appID, unsigned int * pvecDepots, unsigned int cMaxDepots) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetInstalledDepots");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetInstalledDepots");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int appID, unsigned int * pvecDepots, unsigned int cMaxDepots);
        return ((F)fn)(self, appID, pvecDepots, cMaxDepots);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamApps_GetAppInstallDir(void* self, unsigned int appID, char * pchFolder, unsigned int cchFolderBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetAppInstallDir");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetAppInstallDir");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int appID, char * pchFolder, unsigned int cchFolderBufferSize);
        return ((F)fn)(self, appID, pchFolder, cchFolderBufferSize);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamApps_GetAppOwner(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetAppOwner");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetAppOwner");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_GetDlcDownloadProgress(void* self, unsigned int nAppID, unsigned long long * punBytesDownloaded, unsigned long long * punBytesTotal) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetDlcDownloadProgress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetDlcDownloadProgress");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int nAppID, unsigned long long * punBytesDownloaded, unsigned long long * punBytesTotal);
        return ((F)fn)(self, nAppID, punBytesDownloaded, punBytesTotal);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamApps_GetAppBuildId(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetAppBuildId");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetAppBuildId");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamApps_RequestAllProofOfPurchaseKeys(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_RequestAllProofOfPurchaseKeys");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_RequestAllProofOfPurchaseKeys");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamApps_GetFileDetails(void* self, const char * pszFileName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetFileDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetFileDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszFileName);
        return ((F)fn)(self, pszFileName);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamApps_GetLaunchCommandLine(void* self, char * pszCommandLine, int cubCommandLine) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetLaunchCommandLine");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetLaunchCommandLine");
    if (fn) {
        typedef int (*F)(void* self, char * pszCommandLine, int cubCommandLine);
        return ((F)fn)(self, pszCommandLine, cubCommandLine);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsSubscribedFromFamilySharing(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsSubscribedFromFamilySharing");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsSubscribedFromFamilySharing");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_BIsTimedTrial(void* self, unsigned int * punSecondsAllowed, unsigned int * punSecondsPlayed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_BIsTimedTrial");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_BIsTimedTrial");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int * punSecondsAllowed, unsigned int * punSecondsPlayed);
        return ((F)fn)(self, punSecondsAllowed, punSecondsPlayed);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_SetDlcContext(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_SetDlcContext");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_SetDlcContext");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int nAppID);
        return ((F)fn)(self, nAppID);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamApps_GetNumBetas(void* self, int* pnAvailable, int* pnPrivate) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetNumBetas");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetNumBetas");
    if (fn) {
        typedef int (*F)(void* self, int* pnAvailable, int* pnPrivate);
        return ((F)fn)(self, pnAvailable, pnPrivate);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_GetBetaInfo(void* self, int iBetaIndex, unsigned int* punFlags, unsigned int* punBuildID, char* pchBetaName, int cchBetaName, char* pchDescription, int cchDescription) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_GetBetaInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_GetBetaInfo");
    if (fn) {
        typedef bool (*F)(void* self, int iBetaIndex, unsigned int* punFlags, unsigned int* punBuildID, char* pchBetaName, int cchBetaName, char* pchDescription, int cchDescription);
        return ((F)fn)(self, iBetaIndex, punFlags, punBuildID, pchBetaName, cchBetaName, pchDescription, cchDescription);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamApps_SetActiveBeta(void* self, const char* pchBetaName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamApps_SetActiveBeta");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamApps_SetActiveBeta");
    if (fn) {
        typedef bool (*F)(void* self, const char* pchBetaName);
        return ((F)fn)(self, pchBetaName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_SendP2PPacket(void* self, unsigned long long steamIDRemote, const void * pubData, unsigned int cubData, int eP2PSendType, int nChannel) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_SendP2PPacket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_SendP2PPacket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDRemote, const void * pubData, unsigned int cubData, int eP2PSendType, int nChannel);
        return ((F)fn)(self, steamIDRemote, pubData, cubData, eP2PSendType, nChannel);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_IsP2PPacketAvailable(void* self, unsigned int * pcubMsgSize, int nChannel) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_IsP2PPacketAvailable");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_IsP2PPacketAvailable");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int * pcubMsgSize, int nChannel);
        return ((F)fn)(self, pcubMsgSize, nChannel);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_ReadP2PPacket(void* self, void * pubDest, unsigned int cubDest, unsigned int * pcubMsgSize, void* psteamIDRemote, int nChannel) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_ReadP2PPacket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_ReadP2PPacket");
    if (fn) {
        typedef bool (*F)(void* self, void * pubDest, unsigned int cubDest, unsigned int * pcubMsgSize, void* psteamIDRemote, int nChannel);
        return ((F)fn)(self, pubDest, cubDest, pcubMsgSize, psteamIDRemote, nChannel);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser(void* self, unsigned long long steamIDRemote) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_AcceptP2PSessionWithUser");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDRemote);
        return ((F)fn)(self, steamIDRemote);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_CloseP2PSessionWithUser(void* self, unsigned long long steamIDRemote) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_CloseP2PSessionWithUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_CloseP2PSessionWithUser");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDRemote);
        return ((F)fn)(self, steamIDRemote);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_CloseP2PChannelWithUser(void* self, unsigned long long steamIDRemote, int nChannel) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_CloseP2PChannelWithUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_CloseP2PChannelWithUser");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDRemote, int nChannel);
        return ((F)fn)(self, steamIDRemote, nChannel);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_GetP2PSessionState(void* self, unsigned long long steamIDRemote, void* pConnectionState) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_GetP2PSessionState");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_GetP2PSessionState");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDRemote, void* pConnectionState);
        return ((F)fn)(self, steamIDRemote, pConnectionState);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_AllowP2PPacketRelay(void* self, bool bAllow) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_AllowP2PPacketRelay");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_AllowP2PPacketRelay");
    if (fn) {
        typedef bool (*F)(void* self, bool bAllow);
        return ((F)fn)(self, bAllow);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamNetworking_CreateListenSocket(void* self, int nVirtualP2PPort, void* nIP, unsigned short nPort, bool bAllowUseOfPacketRelay) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_CreateListenSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_CreateListenSocket");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nVirtualP2PPort, void* nIP, unsigned short nPort, bool bAllowUseOfPacketRelay);
        return ((F)fn)(self, nVirtualP2PPort, nIP, nPort, bAllowUseOfPacketRelay);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamNetworking_CreateP2PConnectionSocket(void* self, unsigned long long steamIDTarget, int nVirtualPort, int nTimeoutSec, bool bAllowUseOfPacketRelay) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_CreateP2PConnectionSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_CreateP2PConnectionSocket");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDTarget, int nVirtualPort, int nTimeoutSec, bool bAllowUseOfPacketRelay);
        return ((F)fn)(self, steamIDTarget, nVirtualPort, nTimeoutSec, bAllowUseOfPacketRelay);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamNetworking_CreateConnectionSocket(void* self, void* nIP, unsigned short nPort, int nTimeoutSec) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_CreateConnectionSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_CreateConnectionSocket");
    if (fn) {
        typedef unsigned long long (*F)(void* self, void* nIP, unsigned short nPort, int nTimeoutSec);
        return ((F)fn)(self, nIP, nPort, nTimeoutSec);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_DestroySocket(void* self, unsigned long long hSocket, bool bNotifyRemoteEnd) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_DestroySocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_DestroySocket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSocket, bool bNotifyRemoteEnd);
        return ((F)fn)(self, hSocket, bNotifyRemoteEnd);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_DestroyListenSocket(void* self, unsigned long long hSocket, bool bNotifyRemoteEnd) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_DestroyListenSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_DestroyListenSocket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSocket, bool bNotifyRemoteEnd);
        return ((F)fn)(self, hSocket, bNotifyRemoteEnd);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_SendDataOnSocket(void* self, unsigned long long hSocket, void * pubData, unsigned int cubData, bool bReliable) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_SendDataOnSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_SendDataOnSocket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSocket, void * pubData, unsigned int cubData, bool bReliable);
        return ((F)fn)(self, hSocket, pubData, cubData, bReliable);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_IsDataAvailableOnSocket(void* self, unsigned long long hSocket, unsigned int * pcubMsgSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_IsDataAvailableOnSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_IsDataAvailableOnSocket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSocket, unsigned int * pcubMsgSize);
        return ((F)fn)(self, hSocket, pcubMsgSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_RetrieveDataFromSocket(void* self, unsigned long long hSocket, void * pubDest, unsigned int cubDest, unsigned int * pcubMsgSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_RetrieveDataFromSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_RetrieveDataFromSocket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSocket, void * pubDest, unsigned int cubDest, unsigned int * pcubMsgSize);
        return ((F)fn)(self, hSocket, pubDest, cubDest, pcubMsgSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_IsDataAvailable(void* self, unsigned long long hListenSocket, unsigned int * pcubMsgSize, void* phSocket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_IsDataAvailable");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_IsDataAvailable");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hListenSocket, unsigned int * pcubMsgSize, void* phSocket);
        return ((F)fn)(self, hListenSocket, pcubMsgSize, phSocket);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_RetrieveData(void* self, unsigned long long hListenSocket, void * pubDest, unsigned int cubDest, unsigned int * pcubMsgSize, void* phSocket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_RetrieveData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_RetrieveData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hListenSocket, void * pubDest, unsigned int cubDest, unsigned int * pcubMsgSize, void* phSocket);
        return ((F)fn)(self, hListenSocket, pubDest, cubDest, pcubMsgSize, phSocket);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_GetSocketInfo(void* self, unsigned long long hSocket, void* pSteamIDRemote, int * peSocketStatus, void * punIPRemote, unsigned short * punPortRemote) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_GetSocketInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_GetSocketInfo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hSocket, void* pSteamIDRemote, int * peSocketStatus, void * punIPRemote, unsigned short * punPortRemote);
        return ((F)fn)(self, hSocket, pSteamIDRemote, peSocketStatus, punIPRemote, punPortRemote);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworking_GetListenSocketInfo(void* self, unsigned long long hListenSocket, void * pnIP, unsigned short * pnPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_GetListenSocketInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_GetListenSocketInfo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long hListenSocket, void * pnIP, unsigned short * pnPort);
        return ((F)fn)(self, hListenSocket, pnIP, pnPort);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworking_GetSocketConnectionType(void* self, unsigned long long hSocket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_GetSocketConnectionType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_GetSocketConnectionType");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hSocket);
        return ((F)fn)(self, hSocket);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworking_GetMaxPacketSize(void* self, unsigned long long hSocket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworking_GetMaxPacketSize");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworking_GetMaxPacketSize");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long hSocket);
        return ((F)fn)(self, hSocket);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamScreenshots_WriteScreenshot(void* self, void * pubRGB, unsigned int cubRGB, int nWidth, int nHeight) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_WriteScreenshot");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_WriteScreenshot");
    if (fn) {
        typedef unsigned int (*F)(void* self, void * pubRGB, unsigned int cubRGB, int nWidth, int nHeight);
        return ((F)fn)(self, pubRGB, cubRGB, nWidth, nHeight);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamScreenshots_AddScreenshotToLibrary(void* self, const char * pchFilename, const char * pchThumbnailFilename, int nWidth, int nHeight) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_AddScreenshotToLibrary");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_AddScreenshotToLibrary");
    if (fn) {
        typedef unsigned int (*F)(void* self, const char * pchFilename, const char * pchThumbnailFilename, int nWidth, int nHeight);
        return ((F)fn)(self, pchFilename, pchThumbnailFilename, nWidth, nHeight);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamScreenshots_TriggerScreenshot(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_TriggerScreenshot");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_TriggerScreenshot");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamScreenshots_HookScreenshots(void* self, bool bHook) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_HookScreenshots");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_HookScreenshots");
    if (fn) {
        typedef void (*F)(void* self, bool bHook);
        ((F)fn)(self, bHook);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamScreenshots_SetLocation(void* self, unsigned int hScreenshot, const char * pchLocation) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_SetLocation");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_SetLocation");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hScreenshot, const char * pchLocation);
        return ((F)fn)(self, hScreenshot, pchLocation);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamScreenshots_TagUser(void* self, unsigned int hScreenshot, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_TagUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_TagUser");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hScreenshot, unsigned long long steamID);
        return ((F)fn)(self, hScreenshot, steamID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamScreenshots_TagPublishedFile(void* self, unsigned int hScreenshot, unsigned long long unPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_TagPublishedFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_TagPublishedFile");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hScreenshot, unsigned long long unPublishedFileID);
        return ((F)fn)(self, hScreenshot, unPublishedFileID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamScreenshots_IsScreenshotsHooked(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_IsScreenshotsHooked");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_IsScreenshotsHooked");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamScreenshots_AddVRScreenshotToLibrary(void* self, int eType, const char * pchFilename, const char * pchVRFilename) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamScreenshots_AddVRScreenshotToLibrary");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamScreenshots_AddVRScreenshotToLibrary");
    if (fn) {
        typedef unsigned int (*F)(void* self, int eType, const char * pchFilename, const char * pchVRFilename);
        return ((F)fn)(self, eType, pchFilename, pchVRFilename);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusic_BIsEnabled(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_BIsEnabled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_BIsEnabled");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusic_BIsPlaying(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_BIsPlaying");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_BIsPlaying");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamMusic_GetPlaybackStatus(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_GetPlaybackStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_GetPlaybackStatus");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMusic_Play(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_Play");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_Play");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMusic_Pause(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_Pause");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_Pause");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMusic_PlayPrevious(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_PlayPrevious");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_PlayPrevious");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMusic_PlayNext(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_PlayNext");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_PlayNext");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamMusic_SetVolume(void* self, float flVolume) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_SetVolume");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_SetVolume");
    if (fn) {
        typedef void (*F)(void* self, float flVolume);
        ((F)fn)(self, flVolume);
    }
    return;
}

__attribute__((dllexport)) float SteamAPI_ISteamMusic_GetVolume(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0.0f; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusic_GetVolume");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusic_GetVolume");
    if (fn) {
        typedef float (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0.0f;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_RegisterSteamMusicRemote(void* self, const char * pchName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_RegisterSteamMusicRemote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_RegisterSteamMusicRemote");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchName);
        return ((F)fn)(self, pchName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_DeregisterSteamMusicRemote(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_DeregisterSteamMusicRemote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_DeregisterSteamMusicRemote");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_BIsCurrentMusicRemote(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_BIsCurrentMusicRemote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_BIsCurrentMusicRemote");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_BActivationSuccess(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_BActivationSuccess");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_BActivationSuccess");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_SetDisplayName(void* self, const char * pchDisplayName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_SetDisplayName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_SetDisplayName");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchDisplayName);
        return ((F)fn)(self, pchDisplayName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_SetPNGIcon_64x64(void* self, void * pvBuffer, unsigned int cbBufferLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_SetPNGIcon_64x64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_SetPNGIcon_64x64");
    if (fn) {
        typedef bool (*F)(void* self, void * pvBuffer, unsigned int cbBufferLength);
        return ((F)fn)(self, pvBuffer, cbBufferLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_EnablePlayPrevious(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_EnablePlayPrevious");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_EnablePlayPrevious");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_EnablePlayNext(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_EnablePlayNext");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_EnablePlayNext");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_EnableShuffled(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_EnableShuffled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_EnableShuffled");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_EnableLooped(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_EnableLooped");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_EnableLooped");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_EnableQueue(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_EnableQueue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_EnableQueue");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_EnablePlaylists(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_EnablePlaylists");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_EnablePlaylists");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdatePlaybackStatus(void* self, int nStatus) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdatePlaybackStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdatePlaybackStatus");
    if (fn) {
        typedef bool (*F)(void* self, int nStatus);
        return ((F)fn)(self, nStatus);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdateShuffled(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdateShuffled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdateShuffled");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdateLooped(void* self, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdateLooped");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdateLooped");
    if (fn) {
        typedef bool (*F)(void* self, bool bValue);
        return ((F)fn)(self, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdateVolume(void* self, float flValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdateVolume");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdateVolume");
    if (fn) {
        typedef bool (*F)(void* self, float flValue);
        return ((F)fn)(self, flValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_CurrentEntryWillChange(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_CurrentEntryWillChange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_CurrentEntryWillChange");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_CurrentEntryIsAvailable(void* self, bool bAvailable) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_CurrentEntryIsAvailable");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_CurrentEntryIsAvailable");
    if (fn) {
        typedef bool (*F)(void* self, bool bAvailable);
        return ((F)fn)(self, bAvailable);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdateCurrentEntryText(void* self, const char * pchText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdateCurrentEntryText");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdateCurrentEntryText");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchText);
        return ((F)fn)(self, pchText);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdateCurrentEntryElapsedSeconds(void* self, int nValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdateCurrentEntryElapsedSeconds");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdateCurrentEntryElapsedSeconds");
    if (fn) {
        typedef bool (*F)(void* self, int nValue);
        return ((F)fn)(self, nValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_UpdateCurrentEntryCoverArt(void* self, void * pvBuffer, unsigned int cbBufferLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_UpdateCurrentEntryCoverArt");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_UpdateCurrentEntryCoverArt");
    if (fn) {
        typedef bool (*F)(void* self, void * pvBuffer, unsigned int cbBufferLength);
        return ((F)fn)(self, pvBuffer, cbBufferLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_CurrentEntryDidChange(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_CurrentEntryDidChange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_CurrentEntryDidChange");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_QueueWillChange(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_QueueWillChange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_QueueWillChange");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_ResetQueueEntries(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_ResetQueueEntries");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_ResetQueueEntries");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_SetQueueEntry(void* self, int nID, int nPosition, const char * pchEntryText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_SetQueueEntry");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_SetQueueEntry");
    if (fn) {
        typedef bool (*F)(void* self, int nID, int nPosition, const char * pchEntryText);
        return ((F)fn)(self, nID, nPosition, pchEntryText);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_SetCurrentQueueEntry(void* self, int nID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_SetCurrentQueueEntry");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_SetCurrentQueueEntry");
    if (fn) {
        typedef bool (*F)(void* self, int nID);
        return ((F)fn)(self, nID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_QueueDidChange(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_QueueDidChange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_QueueDidChange");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_PlaylistWillChange(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_PlaylistWillChange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_PlaylistWillChange");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_ResetPlaylistEntries(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_ResetPlaylistEntries");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_ResetPlaylistEntries");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_SetPlaylistEntry(void* self, int nID, int nPosition, const char * pchEntryText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_SetPlaylistEntry");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_SetPlaylistEntry");
    if (fn) {
        typedef bool (*F)(void* self, int nID, int nPosition, const char * pchEntryText);
        return ((F)fn)(self, nID, nPosition, pchEntryText);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_SetCurrentPlaylistEntry(void* self, int nID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_SetCurrentPlaylistEntry");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_SetCurrentPlaylistEntry");
    if (fn) {
        typedef bool (*F)(void* self, int nID);
        return ((F)fn)(self, nID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMusicRemote_PlaylistDidChange(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamMusicRemote_PlaylistDidChange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamMusicRemote_PlaylistDidChange");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamHTTP_CreateHTTPRequest(void* self, int eHTTPRequestMethod, const char * pchAbsoluteURL) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_CreateHTTPRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_CreateHTTPRequest");
    if (fn) {
        typedef unsigned int (*F)(void* self, int eHTTPRequestMethod, const char * pchAbsoluteURL);
        return ((F)fn)(self, eHTTPRequestMethod, pchAbsoluteURL);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestContextValue(void* self, unsigned int hRequest, unsigned long long ulContextValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestContextValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestContextValue");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned long long ulContextValue);
        return ((F)fn)(self, hRequest, ulContextValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestNetworkActivityTimeout(void* self, unsigned int hRequest, unsigned int unTimeoutSeconds) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestNetworkActivityTimeout");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestNetworkActivityTimeout");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned int unTimeoutSeconds);
        return ((F)fn)(self, hRequest, unTimeoutSeconds);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestHeaderValue(void* self, unsigned int hRequest, const char * pchHeaderName, const char * pchHeaderValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestHeaderValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestHeaderValue");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, const char * pchHeaderName, const char * pchHeaderValue);
        return ((F)fn)(self, hRequest, pchHeaderName, pchHeaderValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestGetOrPostParameter(void* self, unsigned int hRequest, const char * pchParamName, const char * pchParamValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestGetOrPostParameter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestGetOrPostParameter");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, const char * pchParamName, const char * pchParamValue);
        return ((F)fn)(self, hRequest, pchParamName, pchParamValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SendHTTPRequest(void* self, unsigned int hRequest, unsigned long long * pCallHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SendHTTPRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SendHTTPRequest");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned long long * pCallHandle);
        return ((F)fn)(self, hRequest, pCallHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SendHTTPRequestAndStreamResponse(void* self, unsigned int hRequest, unsigned long long * pCallHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SendHTTPRequestAndStreamResponse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SendHTTPRequestAndStreamResponse");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned long long * pCallHandle);
        return ((F)fn)(self, hRequest, pCallHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_DeferHTTPRequest(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_DeferHTTPRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_DeferHTTPRequest");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest);
        return ((F)fn)(self, hRequest);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_PrioritizeHTTPRequest(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_PrioritizeHTTPRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_PrioritizeHTTPRequest");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest);
        return ((F)fn)(self, hRequest);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPResponseHeaderSize(void* self, unsigned int hRequest, const char * pchHeaderName, unsigned int * unResponseHeaderSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPResponseHeaderSize");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPResponseHeaderSize");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, const char * pchHeaderName, unsigned int * unResponseHeaderSize);
        return ((F)fn)(self, hRequest, pchHeaderName, unResponseHeaderSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPResponseHeaderValue(void* self, unsigned int hRequest, const char * pchHeaderName, unsigned char * pHeaderValueBuffer, unsigned int unBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPResponseHeaderValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPResponseHeaderValue");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, const char * pchHeaderName, unsigned char * pHeaderValueBuffer, unsigned int unBufferSize);
        return ((F)fn)(self, hRequest, pchHeaderName, pHeaderValueBuffer, unBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPResponseBodySize(void* self, unsigned int hRequest, unsigned int * unBodySize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPResponseBodySize");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPResponseBodySize");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned int * unBodySize);
        return ((F)fn)(self, hRequest, unBodySize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPResponseBodyData(void* self, unsigned int hRequest, unsigned char * pBodyDataBuffer, unsigned int unBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPResponseBodyData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPResponseBodyData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned char * pBodyDataBuffer, unsigned int unBufferSize);
        return ((F)fn)(self, hRequest, pBodyDataBuffer, unBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPStreamingResponseBodyData(void* self, unsigned int hRequest, unsigned int cOffset, unsigned char * pBodyDataBuffer, unsigned int unBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPStreamingResponseBodyData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPStreamingResponseBodyData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned int cOffset, unsigned char * pBodyDataBuffer, unsigned int unBufferSize);
        return ((F)fn)(self, hRequest, cOffset, pBodyDataBuffer, unBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_ReleaseHTTPRequest(void* self, unsigned int hRequest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_ReleaseHTTPRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_ReleaseHTTPRequest");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest);
        return ((F)fn)(self, hRequest);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPDownloadProgressPct(void* self, unsigned int hRequest, float * pflPercentOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPDownloadProgressPct");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPDownloadProgressPct");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, float * pflPercentOut);
        return ((F)fn)(self, hRequest, pflPercentOut);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestRawPostBody(void* self, unsigned int hRequest, const char * pchContentType, unsigned char * pubBody, unsigned int unBodyLen) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestRawPostBody");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestRawPostBody");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, const char * pchContentType, unsigned char * pubBody, unsigned int unBodyLen);
        return ((F)fn)(self, hRequest, pchContentType, pubBody, unBodyLen);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamHTTP_CreateCookieContainer(void* self, bool bAllowResponsesToModify) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_CreateCookieContainer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_CreateCookieContainer");
    if (fn) {
        typedef unsigned int (*F)(void* self, bool bAllowResponsesToModify);
        return ((F)fn)(self, bAllowResponsesToModify);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_ReleaseCookieContainer(void* self, unsigned int hCookieContainer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_ReleaseCookieContainer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_ReleaseCookieContainer");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hCookieContainer);
        return ((F)fn)(self, hCookieContainer);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetCookie(void* self, unsigned int hCookieContainer, const char * pchHost, const char * pchUrl, const char * pchCookie) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetCookie");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetCookie");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hCookieContainer, const char * pchHost, const char * pchUrl, const char * pchCookie);
        return ((F)fn)(self, hCookieContainer, pchHost, pchUrl, pchCookie);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestCookieContainer(void* self, unsigned int hRequest, unsigned int hCookieContainer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestCookieContainer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestCookieContainer");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned int hCookieContainer);
        return ((F)fn)(self, hRequest, hCookieContainer);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestUserAgentInfo(void* self, unsigned int hRequest, const char * pchUserAgentInfo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestUserAgentInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestUserAgentInfo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, const char * pchUserAgentInfo);
        return ((F)fn)(self, hRequest, pchUserAgentInfo);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestRequiresVerifiedCertificate(void* self, unsigned int hRequest, bool bRequireVerifiedCertificate) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestRequiresVerifiedCertificate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestRequiresVerifiedCertificate");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, bool bRequireVerifiedCertificate);
        return ((F)fn)(self, hRequest, bRequireVerifiedCertificate);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_SetHTTPRequestAbsoluteTimeoutMS(void* self, unsigned int hRequest, unsigned int unMilliseconds) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_SetHTTPRequestAbsoluteTimeoutMS");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_SetHTTPRequestAbsoluteTimeoutMS");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, unsigned int unMilliseconds);
        return ((F)fn)(self, hRequest, unMilliseconds);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTTP_GetHTTPRequestWasTimedOut(void* self, unsigned int hRequest, bool * pbWasTimedOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTTP_GetHTTPRequestWasTimedOut");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTTP_GetHTTPRequestWasTimedOut");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hRequest, bool * pbWasTimedOut);
        return ((F)fn)(self, hRequest, pbWasTimedOut);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_Init(void* self, bool bExplicitlyCallRunFrame) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_Init");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_Init");
    if (fn) {
        typedef bool (*F)(void* self, bool bExplicitlyCallRunFrame);
        return ((F)fn)(self, bExplicitlyCallRunFrame);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_Shutdown(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_Shutdown");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_Shutdown");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_SetInputActionManifestFilePath(void* self, const char * pchInputActionManifestAbsolutePath) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_SetInputActionManifestFilePath");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_SetInputActionManifestFilePath");
    if (fn) {
        typedef bool (*F)(void* self, const char * pchInputActionManifestAbsolutePath);
        return ((F)fn)(self, pchInputActionManifestAbsolutePath);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_RunFrame(void* self, bool bReservedValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_RunFrame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_RunFrame");
    if (fn) {
        typedef void (*F)(void* self, bool bReservedValue);
        ((F)fn)(self, bReservedValue);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_BWaitForData(void* self, bool bWaitForever, unsigned int unTimeout) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_BWaitForData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_BWaitForData");
    if (fn) {
        typedef bool (*F)(void* self, bool bWaitForever, unsigned int unTimeout);
        return ((F)fn)(self, bWaitForever, unTimeout);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_BNewDataAvailable(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_BNewDataAvailable");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_BNewDataAvailable");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetConnectedControllers(void* self, unsigned long long * handlesOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetConnectedControllers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetConnectedControllers");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long * handlesOut);
        return ((F)fn)(self, handlesOut);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_EnableDeviceCallbacks(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_EnableDeviceCallbacks");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_EnableDeviceCallbacks");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_EnableActionEventCallbacks(void* self, int pCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_EnableActionEventCallbacks");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_EnableActionEventCallbacks");
    if (fn) {
        typedef void (*F)(void* self, int pCallback);
        ((F)fn)(self, pCallback);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetActionSetHandle(void* self, const char * pszActionSetName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetActionSetHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetActionSetHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszActionSetName);
        return ((F)fn)(self, pszActionSetName);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_ActivateActionSet(void* self, unsigned long long inputHandle, unsigned long long actionSetHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_ActivateActionSet");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_ActivateActionSet");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned long long actionSetHandle);
        ((F)fn)(self, inputHandle, actionSetHandle);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetCurrentActionSet(void* self, unsigned long long inputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetCurrentActionSet");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetCurrentActionSet");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long inputHandle);
        return ((F)fn)(self, inputHandle);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_ActivateActionSetLayer(void* self, unsigned long long inputHandle, unsigned long long actionSetLayerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_ActivateActionSetLayer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_ActivateActionSetLayer");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned long long actionSetLayerHandle);
        ((F)fn)(self, inputHandle, actionSetLayerHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_DeactivateActionSetLayer(void* self, unsigned long long inputHandle, unsigned long long actionSetLayerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_DeactivateActionSetLayer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_DeactivateActionSetLayer");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned long long actionSetLayerHandle);
        ((F)fn)(self, inputHandle, actionSetLayerHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_DeactivateAllActionSetLayers(void* self, unsigned long long inputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_DeactivateAllActionSetLayers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_DeactivateAllActionSetLayers");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle);
        ((F)fn)(self, inputHandle);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetActiveActionSetLayers(void* self, unsigned long long inputHandle, unsigned long long * handlesOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetActiveActionSetLayers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetActiveActionSetLayers");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long inputHandle, unsigned long long * handlesOut);
        return ((F)fn)(self, inputHandle, handlesOut);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetDigitalActionHandle(void* self, const char * pszActionName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetDigitalActionHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetDigitalActionHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszActionName);
        return ((F)fn)(self, pszActionName);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetDigitalActionData(void* self, unsigned long long inputHandle, unsigned long long digitalActionHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetDigitalActionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetDigitalActionData");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long inputHandle, unsigned long long digitalActionHandle);
        return ((F)fn)(self, inputHandle, digitalActionHandle);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetDigitalActionOrigins(void* self, unsigned long long inputHandle, unsigned long long actionSetHandle, unsigned long long digitalActionHandle, int originsOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetDigitalActionOrigins");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetDigitalActionOrigins");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long inputHandle, unsigned long long actionSetHandle, unsigned long long digitalActionHandle, int originsOut);
        return ((F)fn)(self, inputHandle, actionSetHandle, digitalActionHandle, originsOut);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetAnalogActionHandle(void* self, const char * pszActionName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetAnalogActionHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetAnalogActionHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszActionName);
        return ((F)fn)(self, pszActionName);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetAnalogActionData(void* self, unsigned long long inputHandle, unsigned long long analogActionHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetAnalogActionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetAnalogActionData");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long inputHandle, unsigned long long analogActionHandle);
        return ((F)fn)(self, inputHandle, analogActionHandle);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetAnalogActionOrigins(void* self, unsigned long long inputHandle, unsigned long long actionSetHandle, unsigned long long analogActionHandle, int originsOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetAnalogActionOrigins");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetAnalogActionOrigins");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long inputHandle, unsigned long long actionSetHandle, unsigned long long analogActionHandle, int originsOut);
        return ((F)fn)(self, inputHandle, actionSetHandle, analogActionHandle, originsOut);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_StopAnalogActionMomentum(void* self, unsigned long long inputHandle, unsigned long long eAction) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_StopAnalogActionMomentum");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_StopAnalogActionMomentum");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned long long eAction);
        ((F)fn)(self, inputHandle, eAction);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetMotionData(void* self, unsigned long long inputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetMotionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetMotionData");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long inputHandle);
        return ((F)fn)(self, inputHandle);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_TriggerVibration(void* self, unsigned long long inputHandle, unsigned short usLeftSpeed, unsigned short usRightSpeed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_TriggerVibration");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_TriggerVibration");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned short usLeftSpeed, unsigned short usRightSpeed);
        ((F)fn)(self, inputHandle, usLeftSpeed, usRightSpeed);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_TriggerVibrationExtended(void* self, unsigned long long inputHandle, unsigned short usLeftSpeed, unsigned short usRightSpeed, unsigned short usLeftTriggerSpeed, unsigned short usRightTriggerSpeed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_TriggerVibrationExtended");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_TriggerVibrationExtended");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned short usLeftSpeed, unsigned short usRightSpeed, unsigned short usLeftTriggerSpeed, unsigned short usRightTriggerSpeed);
        ((F)fn)(self, inputHandle, usLeftSpeed, usRightSpeed, usLeftTriggerSpeed, usRightTriggerSpeed);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_TriggerSimpleHapticEvent(void* self, unsigned long long inputHandle, int eHapticLocation, unsigned char nIntensity, char nGainDB, unsigned char nOtherIntensity, char nOtherGainDB) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_TriggerSimpleHapticEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_TriggerSimpleHapticEvent");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, int eHapticLocation, unsigned char nIntensity, char nGainDB, unsigned char nOtherIntensity, char nOtherGainDB);
        ((F)fn)(self, inputHandle, eHapticLocation, nIntensity, nGainDB, nOtherIntensity, nOtherGainDB);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_SetLEDColor(void* self, unsigned long long inputHandle, unsigned char nColorR, unsigned char nColorG, unsigned char nColorB, unsigned int nFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_SetLEDColor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_SetLEDColor");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, unsigned char nColorR, unsigned char nColorG, unsigned char nColorB, unsigned int nFlags);
        ((F)fn)(self, inputHandle, nColorR, nColorG, nColorB, nFlags);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_TriggerHapticPulse(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_TriggerHapticPulse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_TriggerHapticPulse");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec);
        ((F)fn)(self, inputHandle, eTargetPad, usDurationMicroSec);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_TriggerRepeatedHapticPulse(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec, unsigned short usOffMicroSec, unsigned short unRepeat, unsigned int nFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_TriggerRepeatedHapticPulse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_TriggerRepeatedHapticPulse");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec, unsigned short usOffMicroSec, unsigned short unRepeat, unsigned int nFlags);
        ((F)fn)(self, inputHandle, eTargetPad, usDurationMicroSec, usOffMicroSec, unRepeat, nFlags);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_Legacy_TriggerHapticPulse(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_Legacy_TriggerHapticPulse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_Legacy_TriggerHapticPulse");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec);
        ((F)fn)(self, inputHandle, eTargetPad, usDurationMicroSec);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_Legacy_TriggerRepeatedHapticPulse(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec, unsigned short usOffMicroSec, unsigned short unRepeat, unsigned int nFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_Legacy_TriggerRepeatedHapticPulse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_Legacy_TriggerRepeatedHapticPulse");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, int eTargetPad, unsigned short usDurationMicroSec, unsigned short usOffMicroSec, unsigned short unRepeat, unsigned int nFlags);
        ((F)fn)(self, inputHandle, eTargetPad, usDurationMicroSec, usOffMicroSec, unRepeat, nFlags);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_ShowBindingPanel(void* self, unsigned long long inputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_ShowBindingPanel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_ShowBindingPanel");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long inputHandle);
        return ((F)fn)(self, inputHandle);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetInputTypeForHandle(void* self, unsigned long long inputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetInputTypeForHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetInputTypeForHandle");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long inputHandle);
        return ((F)fn)(self, inputHandle);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInput_GetControllerForGamepadIndex(void* self, int nIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetControllerForGamepadIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetControllerForGamepadIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nIndex);
        return ((F)fn)(self, nIndex);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetGamepadIndexForController(void* self, unsigned long long ulinputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetGamepadIndexForController");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetGamepadIndexForController");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long ulinputHandle);
        return ((F)fn)(self, ulinputHandle);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_GetActionOriginFromXboxOrigin(void* self, unsigned long long inputHandle, int eOrigin) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetActionOriginFromXboxOrigin");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetActionOriginFromXboxOrigin");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long inputHandle, int eOrigin);
        return ((F)fn)(self, inputHandle, eOrigin);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamInput_TranslateActionOrigin(void* self, int eDestinationInputType, int eSourceOrigin) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_TranslateActionOrigin");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_TranslateActionOrigin");
    if (fn) {
        typedef int (*F)(void* self, int eDestinationInputType, int eSourceOrigin);
        return ((F)fn)(self, eDestinationInputType, eSourceOrigin);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInput_GetDeviceBindingRevision(void* self, unsigned long long inputHandle, int * pMajor, int * pMinor) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetDeviceBindingRevision");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetDeviceBindingRevision");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long inputHandle, int * pMajor, int * pMinor);
        return ((F)fn)(self, inputHandle, pMajor, pMinor);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamInput_GetRemotePlaySessionID(void* self, unsigned long long inputHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetRemotePlaySessionID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetRemotePlaySessionID");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long inputHandle);
        return ((F)fn)(self, inputHandle);
    }
    return 0;
}

__attribute__((dllexport)) unsigned short SteamAPI_ISteamInput_GetSessionInputConfigurationSettings(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_GetSessionInputConfigurationSettings");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_GetSessionInputConfigurationSettings");
    if (fn) {
        typedef unsigned short (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamInput_SetDualSenseTriggerEffect(void* self, unsigned long long inputHandle, void* pParam) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInput_SetDualSenseTriggerEffect");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInput_SetDualSenseTriggerEffect");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long inputHandle, void* pParam);
        ((F)fn)(self, inputHandle, pParam);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamController_Init(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_Init");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_Init");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamController_Shutdown(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_Shutdown");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_Shutdown");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_RunFrame(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_RunFrame");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_RunFrame");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetConnectedControllers(void* self, unsigned long long * handlesOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetConnectedControllers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetConnectedControllers");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long * handlesOut);
        return ((F)fn)(self, handlesOut);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetActionSetHandle(void* self, const char * pszActionSetName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetActionSetHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetActionSetHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszActionSetName);
        return ((F)fn)(self, pszActionSetName);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_ActivateActionSet(void* self, unsigned long long controllerHandle, unsigned long long actionSetHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_ActivateActionSet");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_ActivateActionSet");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, unsigned long long actionSetHandle);
        ((F)fn)(self, controllerHandle, actionSetHandle);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetCurrentActionSet(void* self, unsigned long long controllerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetCurrentActionSet");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetCurrentActionSet");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long controllerHandle);
        return ((F)fn)(self, controllerHandle);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_ActivateActionSetLayer(void* self, unsigned long long controllerHandle, unsigned long long actionSetLayerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_ActivateActionSetLayer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_ActivateActionSetLayer");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, unsigned long long actionSetLayerHandle);
        ((F)fn)(self, controllerHandle, actionSetLayerHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_DeactivateActionSetLayer(void* self, unsigned long long controllerHandle, unsigned long long actionSetLayerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_DeactivateActionSetLayer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_DeactivateActionSetLayer");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, unsigned long long actionSetLayerHandle);
        ((F)fn)(self, controllerHandle, actionSetLayerHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_DeactivateAllActionSetLayers(void* self, unsigned long long controllerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_DeactivateAllActionSetLayers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_DeactivateAllActionSetLayers");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle);
        ((F)fn)(self, controllerHandle);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetActiveActionSetLayers(void* self, unsigned long long controllerHandle, unsigned long long * handlesOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetActiveActionSetLayers");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetActiveActionSetLayers");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long controllerHandle, unsigned long long * handlesOut);
        return ((F)fn)(self, controllerHandle, handlesOut);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetDigitalActionHandle(void* self, const char * pszActionName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetDigitalActionHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetDigitalActionHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszActionName);
        return ((F)fn)(self, pszActionName);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetDigitalActionData(void* self, unsigned long long controllerHandle, unsigned long long digitalActionHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetDigitalActionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetDigitalActionData");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long controllerHandle, unsigned long long digitalActionHandle);
        return ((F)fn)(self, controllerHandle, digitalActionHandle);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetDigitalActionOrigins(void* self, unsigned long long controllerHandle, unsigned long long actionSetHandle, unsigned long long digitalActionHandle, int originsOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetDigitalActionOrigins");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetDigitalActionOrigins");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long controllerHandle, unsigned long long actionSetHandle, unsigned long long digitalActionHandle, int originsOut);
        return ((F)fn)(self, controllerHandle, actionSetHandle, digitalActionHandle, originsOut);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetAnalogActionHandle(void* self, const char * pszActionName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetAnalogActionHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetAnalogActionHandle");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pszActionName);
        return ((F)fn)(self, pszActionName);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetAnalogActionData(void* self, unsigned long long controllerHandle, unsigned long long analogActionHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetAnalogActionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetAnalogActionData");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long controllerHandle, unsigned long long analogActionHandle);
        return ((F)fn)(self, controllerHandle, analogActionHandle);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetAnalogActionOrigins(void* self, unsigned long long controllerHandle, unsigned long long actionSetHandle, unsigned long long analogActionHandle, int originsOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetAnalogActionOrigins");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetAnalogActionOrigins");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long controllerHandle, unsigned long long actionSetHandle, unsigned long long analogActionHandle, int originsOut);
        return ((F)fn)(self, controllerHandle, actionSetHandle, analogActionHandle, originsOut);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_StopAnalogActionMomentum(void* self, unsigned long long controllerHandle, unsigned long long eAction) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_StopAnalogActionMomentum");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_StopAnalogActionMomentum");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, unsigned long long eAction);
        ((F)fn)(self, controllerHandle, eAction);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetMotionData(void* self, unsigned long long controllerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetMotionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetMotionData");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long controllerHandle);
        return ((F)fn)(self, controllerHandle);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_TriggerHapticPulse(void* self, unsigned long long controllerHandle, int eTargetPad, unsigned short usDurationMicroSec) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_TriggerHapticPulse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_TriggerHapticPulse");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, int eTargetPad, unsigned short usDurationMicroSec);
        ((F)fn)(self, controllerHandle, eTargetPad, usDurationMicroSec);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_TriggerRepeatedHapticPulse(void* self, unsigned long long controllerHandle, int eTargetPad, unsigned short usDurationMicroSec, unsigned short usOffMicroSec, unsigned short unRepeat, unsigned int nFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_TriggerRepeatedHapticPulse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_TriggerRepeatedHapticPulse");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, int eTargetPad, unsigned short usDurationMicroSec, unsigned short usOffMicroSec, unsigned short unRepeat, unsigned int nFlags);
        ((F)fn)(self, controllerHandle, eTargetPad, usDurationMicroSec, usOffMicroSec, unRepeat, nFlags);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_TriggerVibration(void* self, unsigned long long controllerHandle, unsigned short usLeftSpeed, unsigned short usRightSpeed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_TriggerVibration");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_TriggerVibration");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, unsigned short usLeftSpeed, unsigned short usRightSpeed);
        ((F)fn)(self, controllerHandle, usLeftSpeed, usRightSpeed);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamController_SetLEDColor(void* self, unsigned long long controllerHandle, unsigned char nColorR, unsigned char nColorG, unsigned char nColorB, unsigned int nFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_SetLEDColor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_SetLEDColor");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long controllerHandle, unsigned char nColorR, unsigned char nColorG, unsigned char nColorB, unsigned int nFlags);
        ((F)fn)(self, controllerHandle, nColorR, nColorG, nColorB, nFlags);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamController_ShowBindingPanel(void* self, unsigned long long controllerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_ShowBindingPanel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_ShowBindingPanel");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long controllerHandle);
        return ((F)fn)(self, controllerHandle);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetInputTypeForHandle(void* self, unsigned long long controllerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetInputTypeForHandle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetInputTypeForHandle");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long controllerHandle);
        return ((F)fn)(self, controllerHandle);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamController_GetControllerForGamepadIndex(void* self, int nIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetControllerForGamepadIndex");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetControllerForGamepadIndex");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nIndex);
        return ((F)fn)(self, nIndex);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetGamepadIndexForController(void* self, unsigned long long ulControllerHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetGamepadIndexForController");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetGamepadIndexForController");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long ulControllerHandle);
        return ((F)fn)(self, ulControllerHandle);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_GetActionOriginFromXboxOrigin(void* self, unsigned long long controllerHandle, int eOrigin) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetActionOriginFromXboxOrigin");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetActionOriginFromXboxOrigin");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long controllerHandle, int eOrigin);
        return ((F)fn)(self, controllerHandle, eOrigin);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamController_TranslateActionOrigin(void* self, int eDestinationInputType, int eSourceOrigin) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_TranslateActionOrigin");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_TranslateActionOrigin");
    if (fn) {
        typedef int (*F)(void* self, int eDestinationInputType, int eSourceOrigin);
        return ((F)fn)(self, eDestinationInputType, eSourceOrigin);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamController_GetControllerBindingRevision(void* self, unsigned long long controllerHandle, int * pMajor, int * pMinor) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamController_GetControllerBindingRevision");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamController_GetControllerBindingRevision");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long controllerHandle, int * pMajor, int * pMinor);
        return ((F)fn)(self, controllerHandle, pMajor, pMinor);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateQueryUserUGCRequest(void* self, unsigned long long unAccountID, int eListType, int eMatchingUGCType, int eSortOrder, unsigned int nCreatorAppID, unsigned int nConsumerAppID, unsigned int unPage) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateQueryUserUGCRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateQueryUserUGCRequest");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unAccountID, int eListType, int eMatchingUGCType, int eSortOrder, unsigned int nCreatorAppID, unsigned int nConsumerAppID, unsigned int unPage);
        return ((F)fn)(self, unAccountID, eListType, eMatchingUGCType, eSortOrder, nCreatorAppID, nConsumerAppID, unPage);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateQueryAllUGCRequest(intptr_t instancePtr, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, unsigned int unPage) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateQueryAllUGCRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateQueryAllUGCRequest");
    if (fn) {
        typedef unsigned long long (*F)(intptr_t instancePtr, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, unsigned int unPage);
        return ((F)fn)(instancePtr, eQueryType, eMatchingeMatchingUGCTypeFileType, nCreatorAppID, nConsumerAppID, unPage);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateQueryAllUGCRequest0(intptr_t instancePtr, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, const char * pchCursor) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateQueryAllUGCRequest0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateQueryAllUGCRequest0");
    if (fn) {
        typedef unsigned long long (*F)(intptr_t instancePtr, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, const char * pchCursor);
        return ((F)fn)(instancePtr, eQueryType, eMatchingeMatchingUGCTypeFileType, nCreatorAppID, nConsumerAppID, pchCursor);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateQueryAllUGCRequestPage(void* self, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, unsigned int unPage) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateQueryAllUGCRequestPage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateQueryAllUGCRequestPage");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, unsigned int unPage);
        return ((F)fn)(self, eQueryType, eMatchingeMatchingUGCTypeFileType, nCreatorAppID, nConsumerAppID, unPage);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateQueryAllUGCRequestCursor(void* self, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, const char * pchCursor) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateQueryAllUGCRequestCursor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateQueryAllUGCRequestCursor");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int eQueryType, int eMatchingeMatchingUGCTypeFileType, unsigned int nCreatorAppID, unsigned int nConsumerAppID, const char * pchCursor);
        return ((F)fn)(self, eQueryType, eMatchingeMatchingUGCTypeFileType, nCreatorAppID, nConsumerAppID, pchCursor);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateQueryUGCDetailsRequest(void* self, unsigned long long * pvecPublishedFileID, unsigned int unNumPublishedFileIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateQueryUGCDetailsRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateQueryUGCDetailsRequest");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long * pvecPublishedFileID, unsigned int unNumPublishedFileIDs);
        return ((F)fn)(self, pvecPublishedFileID, unNumPublishedFileIDs);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_SendQueryUGCRequest(void* self, unsigned long long handle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SendQueryUGCRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SendQueryUGCRequest");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long handle);
        return ((F)fn)(self, handle);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCResult(void* self, unsigned long long handle, unsigned int index, void* pDetails) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCResult");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, void* pDetails);
        return ((F)fn)(self, handle, index, pDetails);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetQueryUGCNumTags(void* self, unsigned long long handle, unsigned int index) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCNumTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCNumTags");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long handle, unsigned int index);
        return ((F)fn)(self, handle, index);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCTag(void* self, unsigned long long handle, unsigned int index, unsigned int indexTag, char * pchValue, unsigned int cchValueSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, unsigned int indexTag, char * pchValue, unsigned int cchValueSize);
        return ((F)fn)(self, handle, index, indexTag, pchValue, cchValueSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCTagDisplayName(void* self, unsigned long long handle, unsigned int index, unsigned int indexTag, char * pchValue, unsigned int cchValueSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCTagDisplayName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCTagDisplayName");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, unsigned int indexTag, char * pchValue, unsigned int cchValueSize);
        return ((F)fn)(self, handle, index, indexTag, pchValue, cchValueSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCPreviewURL(void* self, unsigned long long handle, unsigned int index, char * pchURL, unsigned int cchURLSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCPreviewURL");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCPreviewURL");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, char * pchURL, unsigned int cchURLSize);
        return ((F)fn)(self, handle, index, pchURL, cchURLSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCMetadata(void* self, unsigned long long handle, unsigned int index, char * pchMetadata, unsigned int cchMetadatasize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCMetadata");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCMetadata");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, char * pchMetadata, unsigned int cchMetadatasize);
        return ((F)fn)(self, handle, index, pchMetadata, cchMetadatasize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCChildren(void* self, unsigned long long handle, unsigned int index, unsigned long long * pvecPublishedFileID, unsigned int cMaxEntries) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCChildren");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCChildren");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, unsigned long long * pvecPublishedFileID, unsigned int cMaxEntries);
        return ((F)fn)(self, handle, index, pvecPublishedFileID, cMaxEntries);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCStatistic(void* self, unsigned long long handle, unsigned int index, int eStatType, unsigned long long * pStatValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCStatistic");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCStatistic");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, int eStatType, unsigned long long * pStatValue);
        return ((F)fn)(self, handle, index, eStatType, pStatValue);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetQueryUGCNumAdditionalPreviews(void* self, unsigned long long handle, unsigned int index) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCNumAdditionalPreviews");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCNumAdditionalPreviews");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long handle, unsigned int index);
        return ((F)fn)(self, handle, index);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCAdditionalPreview(void* self, unsigned long long handle, unsigned int index, unsigned int previewIndex, char * pchURLOrVideoID, unsigned int cchURLSize, char * pchOriginalFileName, unsigned int cchOriginalFileNameSize, int pPreviewType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCAdditionalPreview");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCAdditionalPreview");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, unsigned int previewIndex, char * pchURLOrVideoID, unsigned int cchURLSize, char * pchOriginalFileName, unsigned int cchOriginalFileNameSize, int pPreviewType);
        return ((F)fn)(self, handle, index, previewIndex, pchURLOrVideoID, cchURLSize, pchOriginalFileName, cchOriginalFileNameSize, pPreviewType);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetQueryUGCNumKeyValueTags(void* self, unsigned long long handle, unsigned int index) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCNumKeyValueTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCNumKeyValueTags");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long handle, unsigned int index);
        return ((F)fn)(self, handle, index);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCKeyValueTag(void* self, unsigned long long handle, unsigned int index, unsigned int keyValueTagIndex, char * pchKey, unsigned int cchKeySize, char * pchValue, unsigned int cchValueSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCKeyValueTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCKeyValueTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, unsigned int keyValueTagIndex, char * pchKey, unsigned int cchKeySize, char * pchValue, unsigned int cchValueSize);
        return ((F)fn)(self, handle, index, keyValueTagIndex, pchKey, cchKeySize, pchValue, cchValueSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryUGCKeyValueTag0(intptr_t instancePtr, unsigned long long handle, unsigned int index, const char * pchKey, char * pchValue, unsigned int cchValueSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCKeyValueTag0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCKeyValueTag0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long handle, unsigned int index, const char * pchKey, char * pchValue, unsigned int cchValueSize);
        return ((F)fn)(instancePtr, handle, index, pchKey, pchValue, cchValueSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetQueryFirstUGCKeyValueTag(void* self, unsigned long long handle, unsigned int index, const char * pchKey, char * pchValue, unsigned int cchValueSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryFirstUGCKeyValueTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryFirstUGCKeyValueTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, const char * pchKey, char * pchValue, unsigned int cchValueSize);
        return ((F)fn)(self, handle, index, pchKey, pchValue, cchValueSize);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetNumSupportedGameVersions(void* self, unsigned long long handle, unsigned int index) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetNumSupportedGameVersions");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetNumSupportedGameVersions");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long handle, unsigned int index);
        return ((F)fn)(self, handle, index);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetSupportedGameVersionData(void* self, unsigned long long handle, unsigned int index, unsigned int versionIndex, char * pchGameBranchMin, char * pchGameBranchMax, unsigned int cchGameBranchSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetSupportedGameVersionData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetSupportedGameVersionData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, unsigned int versionIndex, char * pchGameBranchMin, char * pchGameBranchMax, unsigned int cchGameBranchSize);
        return ((F)fn)(self, handle, index, versionIndex, pchGameBranchMin, pchGameBranchMax, cchGameBranchSize);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetQueryUGCContentDescriptors(void* self, unsigned long long handle, unsigned int index, int pvecDescriptors, unsigned int cMaxEntries) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetQueryUGCContentDescriptors");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetQueryUGCContentDescriptors");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long handle, unsigned int index, int pvecDescriptors, unsigned int cMaxEntries);
        return ((F)fn)(self, handle, index, pvecDescriptors, cMaxEntries);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_ReleaseQueryUGCRequest(void* self, unsigned long long handle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_ReleaseQueryUGCRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_ReleaseQueryUGCRequest");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle);
        return ((F)fn)(self, handle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddRequiredTag(void* self, unsigned long long handle, const char * pTagName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddRequiredTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddRequiredTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pTagName);
        return ((F)fn)(self, handle, pTagName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddRequiredTagGroup(void* self, unsigned long long handle, void* pTagGroups) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddRequiredTagGroup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddRequiredTagGroup");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, void* pTagGroups);
        return ((F)fn)(self, handle, pTagGroups);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddExcludedTag(void* self, unsigned long long handle, const char * pTagName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddExcludedTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddExcludedTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pTagName);
        return ((F)fn)(self, handle, pTagName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnOnlyIDs(void* self, unsigned long long handle, bool bReturnOnlyIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnOnlyIDs");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnOnlyIDs");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnOnlyIDs);
        return ((F)fn)(self, handle, bReturnOnlyIDs);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnKeyValueTags(void* self, unsigned long long handle, bool bReturnKeyValueTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnKeyValueTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnKeyValueTags");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnKeyValueTags);
        return ((F)fn)(self, handle, bReturnKeyValueTags);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnLongDescription(void* self, unsigned long long handle, bool bReturnLongDescription) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnLongDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnLongDescription");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnLongDescription);
        return ((F)fn)(self, handle, bReturnLongDescription);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnMetadata(void* self, unsigned long long handle, bool bReturnMetadata) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnMetadata");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnMetadata");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnMetadata);
        return ((F)fn)(self, handle, bReturnMetadata);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnChildren(void* self, unsigned long long handle, bool bReturnChildren) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnChildren");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnChildren");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnChildren);
        return ((F)fn)(self, handle, bReturnChildren);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnAdditionalPreviews(void* self, unsigned long long handle, bool bReturnAdditionalPreviews) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnAdditionalPreviews");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnAdditionalPreviews");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnAdditionalPreviews);
        return ((F)fn)(self, handle, bReturnAdditionalPreviews);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnTotalOnly(void* self, unsigned long long handle, bool bReturnTotalOnly) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnTotalOnly");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnTotalOnly");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bReturnTotalOnly);
        return ((F)fn)(self, handle, bReturnTotalOnly);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetReturnPlaytimeStats(void* self, unsigned long long handle, unsigned int unDays) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetReturnPlaytimeStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetReturnPlaytimeStats");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int unDays);
        return ((F)fn)(self, handle, unDays);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetLanguage(void* self, unsigned long long handle, const char * pchLanguage) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetLanguage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetLanguage");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchLanguage);
        return ((F)fn)(self, handle, pchLanguage);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetAllowCachedResponse(void* self, unsigned long long handle, unsigned int unMaxAgeSeconds) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetAllowCachedResponse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetAllowCachedResponse");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int unMaxAgeSeconds);
        return ((F)fn)(self, handle, unMaxAgeSeconds);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetAdminQuery(void* self, unsigned long long handle, bool bAdminQuery) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetAdminQuery");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetAdminQuery");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bAdminQuery);
        return ((F)fn)(self, handle, bAdminQuery);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetCloudFileNameFilter(void* self, unsigned long long handle, const char * pMatchCloudFileName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetCloudFileNameFilter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetCloudFileNameFilter");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pMatchCloudFileName);
        return ((F)fn)(self, handle, pMatchCloudFileName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetMatchAnyTag(void* self, unsigned long long handle, bool bMatchAnyTag) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetMatchAnyTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetMatchAnyTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bMatchAnyTag);
        return ((F)fn)(self, handle, bMatchAnyTag);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetSearchText(void* self, unsigned long long handle, const char * pSearchText) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetSearchText");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetSearchText");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pSearchText);
        return ((F)fn)(self, handle, pSearchText);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetRankedByTrendDays(void* self, unsigned long long handle, unsigned int unDays) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetRankedByTrendDays");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetRankedByTrendDays");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int unDays);
        return ((F)fn)(self, handle, unDays);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetTimeCreatedDateRange(void* self, unsigned long long handle, unsigned int rtStart, unsigned int rtEnd) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetTimeCreatedDateRange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetTimeCreatedDateRange");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int rtStart, unsigned int rtEnd);
        return ((F)fn)(self, handle, rtStart, rtEnd);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetTimeUpdatedDateRange(void* self, unsigned long long handle, unsigned int rtStart, unsigned int rtEnd) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetTimeUpdatedDateRange");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetTimeUpdatedDateRange");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int rtStart, unsigned int rtEnd);
        return ((F)fn)(self, handle, rtStart, rtEnd);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddRequiredKeyValueTag(void* self, unsigned long long handle, const char * pKey, const char * pValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddRequiredKeyValueTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddRequiredKeyValueTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pKey, const char * pValue);
        return ((F)fn)(self, handle, pKey, pValue);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_RequestUGCDetails(void* self, unsigned long long nPublishedFileID, unsigned int unMaxAgeSeconds) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RequestUGCDetails");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RequestUGCDetails");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID, unsigned int unMaxAgeSeconds);
        return ((F)fn)(self, nPublishedFileID, unMaxAgeSeconds);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_CreateItem(void* self, unsigned int nConsumerAppId, int eFileType) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_CreateItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_CreateItem");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int nConsumerAppId, int eFileType);
        return ((F)fn)(self, nConsumerAppId, eFileType);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_StartItemUpdate(void* self, unsigned int nConsumerAppId, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_StartItemUpdate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_StartItemUpdate");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int nConsumerAppId, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nConsumerAppId, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemTitle(void* self, unsigned long long handle, const char * pchTitle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemTitle");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemTitle");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchTitle);
        return ((F)fn)(self, handle, pchTitle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemDescription(void* self, unsigned long long handle, const char * pchDescription) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemDescription");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchDescription);
        return ((F)fn)(self, handle, pchDescription);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemUpdateLanguage(void* self, unsigned long long handle, const char * pchLanguage) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemUpdateLanguage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemUpdateLanguage");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchLanguage);
        return ((F)fn)(self, handle, pchLanguage);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemMetadata(void* self, unsigned long long handle, const char * pchMetaData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemMetadata");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemMetadata");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchMetaData);
        return ((F)fn)(self, handle, pchMetaData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemVisibility(void* self, unsigned long long handle, int eVisibility) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemVisibility");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemVisibility");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, int eVisibility);
        return ((F)fn)(self, handle, eVisibility);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemTags(void* self, unsigned long long updateHandle, void* pTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemTags");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long updateHandle, void* pTags);
        return ((F)fn)(self, updateHandle, pTags);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemContent(void* self, unsigned long long handle, const char * pszContentFolder) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemContent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemContent");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pszContentFolder);
        return ((F)fn)(self, handle, pszContentFolder);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemPreview(void* self, unsigned long long handle, const char * pszPreviewFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemPreview");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemPreview");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pszPreviewFile);
        return ((F)fn)(self, handle, pszPreviewFile);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetAllowLegacyUpload(void* self, unsigned long long handle, bool bAllowLegacyUpload) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetAllowLegacyUpload");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetAllowLegacyUpload");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, bool bAllowLegacyUpload);
        return ((F)fn)(self, handle, bAllowLegacyUpload);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_RemoveAllItemKeyValueTags(void* self, unsigned long long handle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveAllItemKeyValueTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveAllItemKeyValueTags");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle);
        return ((F)fn)(self, handle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_RemoveItemKeyValueTags(void* self, unsigned long long handle, const char * pchKey) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveItemKeyValueTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveItemKeyValueTags");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchKey);
        return ((F)fn)(self, handle, pchKey);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddItemKeyValueTag(void* self, unsigned long long handle, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddItemKeyValueTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddItemKeyValueTag");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pchKey, const char * pchValue);
        return ((F)fn)(self, handle, pchKey, pchValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddItemPreviewFile(void* self, unsigned long long handle, const char * pszPreviewFile, int type) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddItemPreviewFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddItemPreviewFile");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pszPreviewFile, int type);
        return ((F)fn)(self, handle, pszPreviewFile, type);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddItemPreviewVideo(void* self, unsigned long long handle, const char * pszVideoID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddItemPreviewVideo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddItemPreviewVideo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pszVideoID);
        return ((F)fn)(self, handle, pszVideoID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_UpdateItemPreviewFile(void* self, unsigned long long handle, unsigned int index, const char * pszPreviewFile) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_UpdateItemPreviewFile");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_UpdateItemPreviewFile");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, const char * pszPreviewFile);
        return ((F)fn)(self, handle, index, pszPreviewFile);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_UpdateItemPreviewVideo(void* self, unsigned long long handle, unsigned int index, const char * pszVideoID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_UpdateItemPreviewVideo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_UpdateItemPreviewVideo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index, const char * pszVideoID);
        return ((F)fn)(self, handle, index, pszVideoID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_RemoveItemPreview(void* self, unsigned long long handle, unsigned int index) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveItemPreview");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveItemPreview");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned int index);
        return ((F)fn)(self, handle, index);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_AddContentDescriptor(void* self, unsigned long long handle, int descid) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddContentDescriptor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddContentDescriptor");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, int descid);
        return ((F)fn)(self, handle, descid);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_RemoveContentDescriptor(void* self, unsigned long long handle, int descid) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveContentDescriptor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveContentDescriptor");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, int descid);
        return ((F)fn)(self, handle, descid);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetRequiredGameVersions(void* self, unsigned long long handle, const char * pszGameBranchMin, const char * pszGameBranchMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetRequiredGameVersions");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetRequiredGameVersions");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, const char * pszGameBranchMin, const char * pszGameBranchMax);
        return ((F)fn)(self, handle, pszGameBranchMin, pszGameBranchMax);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_SubmitItemUpdate(void* self, unsigned long long handle, const char * pchChangeNote) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SubmitItemUpdate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SubmitItemUpdate");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long handle, const char * pchChangeNote);
        return ((F)fn)(self, handle, pchChangeNote);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamUGC_GetItemUpdateProgress(void* self, unsigned long long handle, unsigned long long * punBytesProcessed, unsigned long long * punBytesTotal) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetItemUpdateProgress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemUpdateProgress");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long handle, unsigned long long * punBytesProcessed, unsigned long long * punBytesTotal);
        return ((F)fn)(self, handle, punBytesProcessed, punBytesTotal);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_SetUserItemVote(void* self, unsigned long long nPublishedFileID, bool bVoteUp) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetUserItemVote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetUserItemVote");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID, bool bVoteUp);
        return ((F)fn)(self, nPublishedFileID, bVoteUp);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_GetUserItemVote(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetUserItemVote");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetUserItemVote");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_AddItemToFavorites(void* self, unsigned int nAppId, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddItemToFavorites");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddItemToFavorites");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int nAppId, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nAppId, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_RemoveItemFromFavorites(void* self, unsigned int nAppId, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveItemFromFavorites");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveItemFromFavorites");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned int nAppId, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nAppId, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_SubscribeItem(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SubscribeItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SubscribeItem");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_UnsubscribeItem(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_UnsubscribeItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_UnsubscribeItem");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetNumSubscribedItems(void* self, bool bIncludeLocallyDisabled) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetNumSubscribedItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetNumSubscribedItems");
    if (fn) {
        typedef unsigned int (*F)(void* self, bool bIncludeLocallyDisabled);
        return ((F)fn)(self, bIncludeLocallyDisabled);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetSubscribedItems(void* self, unsigned long long * pvecPublishedFileID, unsigned int cMaxEntries, bool bIncludeLocallyDisabled) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetSubscribedItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetSubscribedItems");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long * pvecPublishedFileID, unsigned int cMaxEntries, bool bIncludeLocallyDisabled);
        return ((F)fn)(self, pvecPublishedFileID, cMaxEntries, bIncludeLocallyDisabled);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetItemState(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetItemState");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemState");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetItemInstallInfo(void* self, unsigned long long nPublishedFileID, unsigned long long * punSizeOnDisk, char * pchFolder, unsigned int cchFolderSize, unsigned int * punTimeStamp) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetItemInstallInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemInstallInfo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long nPublishedFileID, unsigned long long * punSizeOnDisk, char * pchFolder, unsigned int cchFolderSize, unsigned int * punTimeStamp);
        return ((F)fn)(self, nPublishedFileID, punSizeOnDisk, pchFolder, cchFolderSize, punTimeStamp);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetItemDownloadInfo(void* self, unsigned long long nPublishedFileID, unsigned long long * punBytesDownloaded, unsigned long long * punBytesTotal) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetItemDownloadInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemDownloadInfo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long nPublishedFileID, unsigned long long * punBytesDownloaded, unsigned long long * punBytesTotal);
        return ((F)fn)(self, nPublishedFileID, punBytesDownloaded, punBytesTotal);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_DownloadItem(void* self, unsigned long long nPublishedFileID, bool bHighPriority) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_DownloadItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_DownloadItem");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long nPublishedFileID, bool bHighPriority);
        return ((F)fn)(self, nPublishedFileID, bHighPriority);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_BInitWorkshopForGameServer(void* self, unsigned int unWorkshopDepotID, const char * pszFolder) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_BInitWorkshopForGameServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_BInitWorkshopForGameServer");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int unWorkshopDepotID, const char * pszFolder);
        return ((F)fn)(self, unWorkshopDepotID, pszFolder);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamUGC_SuspendDownloads(void* self, bool bSuspend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SuspendDownloads");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SuspendDownloads");
    if (fn) {
        typedef void (*F)(void* self, bool bSuspend);
        ((F)fn)(self, bSuspend);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_StartPlaytimeTracking(void* self, unsigned long long * pvecPublishedFileID, unsigned int unNumPublishedFileIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_StartPlaytimeTracking");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_StartPlaytimeTracking");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long * pvecPublishedFileID, unsigned int unNumPublishedFileIDs);
        return ((F)fn)(self, pvecPublishedFileID, unNumPublishedFileIDs);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_StopPlaytimeTracking(void* self, unsigned long long * pvecPublishedFileID, unsigned int unNumPublishedFileIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_StopPlaytimeTracking");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_StopPlaytimeTracking");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long * pvecPublishedFileID, unsigned int unNumPublishedFileIDs);
        return ((F)fn)(self, pvecPublishedFileID, unNumPublishedFileIDs);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_StopPlaytimeTrackingForAllItems(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_StopPlaytimeTrackingForAllItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_StopPlaytimeTrackingForAllItems");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_AddDependency(void* self, unsigned long long nParentPublishedFileID, unsigned long long nChildPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddDependency");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddDependency");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nParentPublishedFileID, unsigned long long nChildPublishedFileID);
        return ((F)fn)(self, nParentPublishedFileID, nChildPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_RemoveDependency(void* self, unsigned long long nParentPublishedFileID, unsigned long long nChildPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveDependency");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveDependency");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nParentPublishedFileID, unsigned long long nChildPublishedFileID);
        return ((F)fn)(self, nParentPublishedFileID, nChildPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_AddAppDependency(void* self, unsigned long long nPublishedFileID, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_AddAppDependency");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_AddAppDependency");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID, unsigned int nAppID);
        return ((F)fn)(self, nPublishedFileID, nAppID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_RemoveAppDependency(void* self, unsigned long long nPublishedFileID, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_RemoveAppDependency");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_RemoveAppDependency");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID, unsigned int nAppID);
        return ((F)fn)(self, nPublishedFileID, nAppID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_GetAppDependencies(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetAppDependencies");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetAppDependencies");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_DeleteItem(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_DeleteItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_DeleteItem");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long nPublishedFileID);
        return ((F)fn)(self, nPublishedFileID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_ShowWorkshopEULA(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_ShowWorkshopEULA");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_ShowWorkshopEULA");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUGC_GetWorkshopEULAStatus(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetWorkshopEULAStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetWorkshopEULAStatus");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetUserContentDescriptorPreferences(void* self, int pvecDescriptors, unsigned int cMaxEntries) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_GetUserContentDescriptorPreferences");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_GetUserContentDescriptorPreferences");
    if (fn) {
        typedef unsigned int (*F)(void* self, int pvecDescriptors, unsigned int cMaxEntries);
        return ((F)fn)(self, pvecDescriptors, cMaxEntries);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetItemsDisabledLocally(void* self, unsigned long long * pvecPublishedFileIDs, unsigned int unNumPublishedFileIDs, bool bDisabledLocally) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetItemsDisabledLocally");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetItemsDisabledLocally");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long * pvecPublishedFileIDs, unsigned int unNumPublishedFileIDs, bool bDisabledLocally);
        return ((F)fn)(self, pvecPublishedFileIDs, unNumPublishedFileIDs, bDisabledLocally);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_SetSubscriptionsLoadOrder(void* self, unsigned long long * pvecPublishedFileIDs, unsigned int unNumPublishedFileIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamUGC_SetSubscriptionsLoadOrder");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamUGC_SetSubscriptionsLoadOrder");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long * pvecPublishedFileIDs, unsigned int unNumPublishedFileIDs);
        return ((F)fn)(self, pvecPublishedFileIDs, unNumPublishedFileIDs);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamAppList_GetNumInstalledApps(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamAppList_GetNumInstalledApps");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamAppList_GetNumInstalledApps");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamAppList_GetInstalledApps(void* self, unsigned int * pvecAppID, unsigned int unMaxAppIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamAppList_GetInstalledApps");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamAppList_GetInstalledApps");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned int * pvecAppID, unsigned int unMaxAppIDs);
        return ((F)fn)(self, pvecAppID, unMaxAppIDs);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamAppList_GetAppName(void* self, unsigned int nAppID, char * pchName, int cchNameMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamAppList_GetAppName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamAppList_GetAppName");
    if (fn) {
        typedef int (*F)(void* self, unsigned int nAppID, char * pchName, int cchNameMax);
        return ((F)fn)(self, nAppID, pchName, cchNameMax);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamAppList_GetAppInstallDir(void* self, unsigned int nAppID, char * pchDirectory, int cchNameMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamAppList_GetAppInstallDir");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamAppList_GetAppInstallDir");
    if (fn) {
        typedef int (*F)(void* self, unsigned int nAppID, char * pchDirectory, int cchNameMax);
        return ((F)fn)(self, nAppID, pchDirectory, cchNameMax);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamAppList_GetAppBuildId(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamAppList_GetAppBuildId");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamAppList_GetAppBuildId");
    if (fn) {
        typedef int (*F)(void* self, unsigned int nAppID);
        return ((F)fn)(self, nAppID);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_DestructISteamHTMLSurface(intptr_t instancePtr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_DestructISteamHTMLSurface");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_DestructISteamHTMLSurface");
    if (fn) {
        typedef void (*F)(intptr_t instancePtr);
        ((F)fn)(instancePtr);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTMLSurface_Init(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_Init");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_Init");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamHTMLSurface_Shutdown(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_Shutdown");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_Shutdown");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamHTMLSurface_CreateBrowser(void* self, const char * pchUserAgent, const char * pchUserCSS) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_CreateBrowser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_CreateBrowser");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char * pchUserAgent, const char * pchUserCSS);
        return ((F)fn)(self, pchUserAgent, pchUserCSS);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_RemoveBrowser(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_RemoveBrowser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_RemoveBrowser");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_LoadURL(void* self, unsigned int unBrowserHandle, const char * pchURL, const char * pchPostData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_LoadURL");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_LoadURL");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, const char * pchURL, const char * pchPostData);
        ((F)fn)(self, unBrowserHandle, pchURL, pchPostData);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetSize(void* self, unsigned int unBrowserHandle, unsigned int unWidth, unsigned int unHeight) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetSize");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetSize");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, unsigned int unWidth, unsigned int unHeight);
        ((F)fn)(self, unBrowserHandle, unWidth, unHeight);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_StopLoad(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_StopLoad");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_StopLoad");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_Reload(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_Reload");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_Reload");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_GoBack(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_GoBack");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_GoBack");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_GoForward(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_GoForward");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_GoForward");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_AddHeader(void* self, unsigned int unBrowserHandle, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_AddHeader");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_AddHeader");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, const char * pchKey, const char * pchValue);
        ((F)fn)(self, unBrowserHandle, pchKey, pchValue);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_ExecuteJavascript(void* self, unsigned int unBrowserHandle, const char * pchScript) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_ExecuteJavascript");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_ExecuteJavascript");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, const char * pchScript);
        ((F)fn)(self, unBrowserHandle, pchScript);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_MouseUp(void* self, unsigned int unBrowserHandle, int eMouseButton) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_MouseUp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_MouseUp");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, int eMouseButton);
        ((F)fn)(self, unBrowserHandle, eMouseButton);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_MouseDown(void* self, unsigned int unBrowserHandle, int eMouseButton) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_MouseDown");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_MouseDown");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, int eMouseButton);
        ((F)fn)(self, unBrowserHandle, eMouseButton);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_MouseDoubleClick(void* self, unsigned int unBrowserHandle, int eMouseButton) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_MouseDoubleClick");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_MouseDoubleClick");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, int eMouseButton);
        ((F)fn)(self, unBrowserHandle, eMouseButton);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_MouseMove(void* self, unsigned int unBrowserHandle, int x, int y) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_MouseMove");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_MouseMove");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, int x, int y);
        ((F)fn)(self, unBrowserHandle, x, y);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_MouseWheel(void* self, unsigned int unBrowserHandle, int nDelta) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_MouseWheel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_MouseWheel");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, int nDelta);
        ((F)fn)(self, unBrowserHandle, nDelta);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_KeyDown(void* self, unsigned int unBrowserHandle, unsigned int nNativeKeyCode, int eHTMLKeyModifiers, bool bIsSystemKey) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_KeyDown");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_KeyDown");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, unsigned int nNativeKeyCode, int eHTMLKeyModifiers, bool bIsSystemKey);
        ((F)fn)(self, unBrowserHandle, nNativeKeyCode, eHTMLKeyModifiers, bIsSystemKey);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_KeyUp(void* self, unsigned int unBrowserHandle, unsigned int nNativeKeyCode, int eHTMLKeyModifiers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_KeyUp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_KeyUp");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, unsigned int nNativeKeyCode, int eHTMLKeyModifiers);
        ((F)fn)(self, unBrowserHandle, nNativeKeyCode, eHTMLKeyModifiers);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_KeyChar(void* self, unsigned int unBrowserHandle, unsigned int cUnicodeChar, int eHTMLKeyModifiers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_KeyChar");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_KeyChar");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, unsigned int cUnicodeChar, int eHTMLKeyModifiers);
        ((F)fn)(self, unBrowserHandle, cUnicodeChar, eHTMLKeyModifiers);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetHorizontalScroll(void* self, unsigned int unBrowserHandle, unsigned int nAbsolutePixelScroll) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetHorizontalScroll");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetHorizontalScroll");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, unsigned int nAbsolutePixelScroll);
        ((F)fn)(self, unBrowserHandle, nAbsolutePixelScroll);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetVerticalScroll(void* self, unsigned int unBrowserHandle, unsigned int nAbsolutePixelScroll) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetVerticalScroll");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetVerticalScroll");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, unsigned int nAbsolutePixelScroll);
        ((F)fn)(self, unBrowserHandle, nAbsolutePixelScroll);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetKeyFocus(void* self, unsigned int unBrowserHandle, bool bHasKeyFocus) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetKeyFocus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetKeyFocus");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, bool bHasKeyFocus);
        ((F)fn)(self, unBrowserHandle, bHasKeyFocus);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_ViewSource(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_ViewSource");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_ViewSource");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_CopyToClipboard(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_CopyToClipboard");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_CopyToClipboard");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_PasteFromClipboard(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_PasteFromClipboard");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_PasteFromClipboard");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_Find(void* self, unsigned int unBrowserHandle, const char * pchSearchStr, bool bCurrentlyInFind, bool bReverse) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_Find");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_Find");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, const char * pchSearchStr, bool bCurrentlyInFind, bool bReverse);
        ((F)fn)(self, unBrowserHandle, pchSearchStr, bCurrentlyInFind, bReverse);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_StopFind(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_StopFind");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_StopFind");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_GetLinkAtPosition(void* self, unsigned int unBrowserHandle, int x, int y) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_GetLinkAtPosition");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_GetLinkAtPosition");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, int x, int y);
        ((F)fn)(self, unBrowserHandle, x, y);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetCookie(void* self, const char * pchHostname, const char * pchKey, const char * pchValue, const char * pchPath, unsigned int nExpires, bool bSecure, bool bHTTPOnly) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetCookie");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetCookie");
    if (fn) {
        typedef void (*F)(void* self, const char * pchHostname, const char * pchKey, const char * pchValue, const char * pchPath, unsigned int nExpires, bool bSecure, bool bHTTPOnly);
        ((F)fn)(self, pchHostname, pchKey, pchValue, pchPath, nExpires, bSecure, bHTTPOnly);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetPageScaleFactor(void* self, unsigned int unBrowserHandle, float flZoom, int nPointX, int nPointY) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetPageScaleFactor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetPageScaleFactor");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, float flZoom, int nPointX, int nPointY);
        ((F)fn)(self, unBrowserHandle, flZoom, nPointX, nPointY);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetBackgroundMode(void* self, unsigned int unBrowserHandle, bool bBackgroundMode) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetBackgroundMode");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetBackgroundMode");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, bool bBackgroundMode);
        ((F)fn)(self, unBrowserHandle, bBackgroundMode);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_SetDPIScalingFactor(void* self, unsigned int unBrowserHandle, float flDPIScaling) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_SetDPIScalingFactor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_SetDPIScalingFactor");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, float flDPIScaling);
        ((F)fn)(self, unBrowserHandle, flDPIScaling);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_OpenDeveloperTools(void* self, unsigned int unBrowserHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_OpenDeveloperTools");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_OpenDeveloperTools");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle);
        ((F)fn)(self, unBrowserHandle);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_AllowStartRequest(void* self, unsigned int unBrowserHandle, bool bAllowed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_AllowStartRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_AllowStartRequest");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, bool bAllowed);
        ((F)fn)(self, unBrowserHandle, bAllowed);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_JSDialogResponse(void* self, unsigned int unBrowserHandle, bool bResult) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_JSDialogResponse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_JSDialogResponse");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, bool bResult);
        ((F)fn)(self, unBrowserHandle, bResult);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamHTMLSurface_FileLoadDialogResponse(void* self, unsigned int unBrowserHandle, const char ** pchSelectedFiles) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamHTMLSurface_FileLoadDialogResponse");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamHTMLSurface_FileLoadDialogResponse");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unBrowserHandle, const char ** pchSelectedFiles);
        ((F)fn)(self, unBrowserHandle, pchSelectedFiles);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamInventory_GetResultStatus(void* self, unsigned long long resultHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetResultStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetResultStatus");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long resultHandle);
        return ((F)fn)(self, resultHandle);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetResultItems(void* self, unsigned long long resultHandle, void* pOutItemsArray, unsigned int * punOutItemsArraySize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetResultItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetResultItems");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long resultHandle, void* pOutItemsArray, unsigned int * punOutItemsArraySize);
        return ((F)fn)(self, resultHandle, pOutItemsArray, punOutItemsArraySize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetResultItemProperty(void* self, unsigned long long resultHandle, unsigned int unItemIndex, const char * pchPropertyName, char * pchValueBuffer, unsigned int * punValueBufferSizeOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetResultItemProperty");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetResultItemProperty");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long resultHandle, unsigned int unItemIndex, const char * pchPropertyName, char * pchValueBuffer, unsigned int * punValueBufferSizeOut);
        return ((F)fn)(self, resultHandle, unItemIndex, pchPropertyName, pchValueBuffer, punValueBufferSizeOut);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamInventory_GetResultTimestamp(void* self, unsigned long long resultHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetResultTimestamp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetResultTimestamp");
    if (fn) {
        typedef unsigned int (*F)(void* self, unsigned long long resultHandle);
        return ((F)fn)(self, resultHandle);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_CheckResultSteamID(void* self, unsigned long long resultHandle, unsigned long long steamIDExpected) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_CheckResultSteamID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_CheckResultSteamID");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long resultHandle, unsigned long long steamIDExpected);
        return ((F)fn)(self, resultHandle, steamIDExpected);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamInventory_DestroyResult(void* self, unsigned long long resultHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_DestroyResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_DestroyResult");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long resultHandle);
        ((F)fn)(self, resultHandle);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetAllItems(void* self, void* pResultHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetAllItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetAllItems");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle);
        return ((F)fn)(self, pResultHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetItemsByID(void* self, void* pResultHandle, void* pInstanceIDs, unsigned int unCountInstanceIDs) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetItemsByID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetItemsByID");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, void* pInstanceIDs, unsigned int unCountInstanceIDs);
        return ((F)fn)(self, pResultHandle, pInstanceIDs, unCountInstanceIDs);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SerializeResult(void* self, unsigned long long resultHandle, void * pOutBuffer, unsigned int * punOutBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SerializeResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SerializeResult");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long resultHandle, void * pOutBuffer, unsigned int * punOutBufferSize);
        return ((F)fn)(self, resultHandle, pOutBuffer, punOutBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_DeserializeResult(void* self, void* pOutResultHandle, const void * pBuffer, unsigned int unBufferSize, bool bRESERVED_MUST_BE_FALSE) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_DeserializeResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_DeserializeResult");
    if (fn) {
        typedef bool (*F)(void* self, void* pOutResultHandle, const void * pBuffer, unsigned int unBufferSize, bool bRESERVED_MUST_BE_FALSE);
        return ((F)fn)(self, pOutResultHandle, pBuffer, unBufferSize, bRESERVED_MUST_BE_FALSE);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GenerateItems(void* self, void* pResultHandle, void* pArrayItemDefs, const unsigned int * punArrayQuantity, unsigned int unArrayLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GenerateItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GenerateItems");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, void* pArrayItemDefs, const unsigned int * punArrayQuantity, unsigned int unArrayLength);
        return ((F)fn)(self, pResultHandle, pArrayItemDefs, punArrayQuantity, unArrayLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GrantPromoItems(void* self, void* pResultHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GrantPromoItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GrantPromoItems");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle);
        return ((F)fn)(self, pResultHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_AddPromoItem(void* self, void* pResultHandle, unsigned long long itemDef) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_AddPromoItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_AddPromoItem");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, unsigned long long itemDef);
        return ((F)fn)(self, pResultHandle, itemDef);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_AddPromoItems(void* self, void* pResultHandle, void* pArrayItemDefs, unsigned int unArrayLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_AddPromoItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_AddPromoItems");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, void* pArrayItemDefs, unsigned int unArrayLength);
        return ((F)fn)(self, pResultHandle, pArrayItemDefs, unArrayLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_ConsumeItem(void* self, void* pResultHandle, unsigned long long itemConsume, unsigned int unQuantity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_ConsumeItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_ConsumeItem");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, unsigned long long itemConsume, unsigned int unQuantity);
        return ((F)fn)(self, pResultHandle, itemConsume, unQuantity);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_ExchangeItems(void* self, void* pResultHandle, void* pArrayGenerate, const unsigned int * punArrayGenerateQuantity, unsigned int unArrayGenerateLength, void* pArrayDestroy, const unsigned int * punArrayDestroyQuantity, unsigned int unArrayDestroyLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_ExchangeItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_ExchangeItems");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, void* pArrayGenerate, const unsigned int * punArrayGenerateQuantity, unsigned int unArrayGenerateLength, void* pArrayDestroy, const unsigned int * punArrayDestroyQuantity, unsigned int unArrayDestroyLength);
        return ((F)fn)(self, pResultHandle, pArrayGenerate, punArrayGenerateQuantity, unArrayGenerateLength, pArrayDestroy, punArrayDestroyQuantity, unArrayDestroyLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_TransferItemQuantity(void* self, void* pResultHandle, unsigned long long itemIdSource, unsigned int unQuantity, unsigned long long itemIdDest) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_TransferItemQuantity");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_TransferItemQuantity");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, unsigned long long itemIdSource, unsigned int unQuantity, unsigned long long itemIdDest);
        return ((F)fn)(self, pResultHandle, itemIdSource, unQuantity, itemIdDest);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamInventory_SendItemDropHeartbeat(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SendItemDropHeartbeat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SendItemDropHeartbeat");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_TriggerItemDrop(void* self, void* pResultHandle, unsigned long long dropListDefinition) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_TriggerItemDrop");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_TriggerItemDrop");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, unsigned long long dropListDefinition);
        return ((F)fn)(self, pResultHandle, dropListDefinition);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_TradeItems(void* self, void* pResultHandle, unsigned long long steamIDTradePartner, void* pArrayGive, const unsigned int * pArrayGiveQuantity, unsigned int nArrayGiveLength, void* pArrayGet, const unsigned int * pArrayGetQuantity, unsigned int nArrayGetLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_TradeItems");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_TradeItems");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, unsigned long long steamIDTradePartner, void* pArrayGive, const unsigned int * pArrayGiveQuantity, unsigned int nArrayGiveLength, void* pArrayGet, const unsigned int * pArrayGetQuantity, unsigned int nArrayGetLength);
        return ((F)fn)(self, pResultHandle, steamIDTradePartner, pArrayGive, pArrayGiveQuantity, nArrayGiveLength, pArrayGet, pArrayGetQuantity, nArrayGetLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_LoadItemDefinitions(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_LoadItemDefinitions");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_LoadItemDefinitions");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetItemDefinitionIDs(void* self, void* pItemDefIDs, unsigned int * punItemDefIDsArraySize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetItemDefinitionIDs");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetItemDefinitionIDs");
    if (fn) {
        typedef bool (*F)(void* self, void* pItemDefIDs, unsigned int * punItemDefIDsArraySize);
        return ((F)fn)(self, pItemDefIDs, punItemDefIDsArraySize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetItemDefinitionProperty(void* self, unsigned long long iDefinition, const char * pchPropertyName, char * pchValueBuffer, unsigned int * punValueBufferSizeOut) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetItemDefinitionProperty");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetItemDefinitionProperty");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long iDefinition, const char * pchPropertyName, char * pchValueBuffer, unsigned int * punValueBufferSizeOut);
        return ((F)fn)(self, iDefinition, pchPropertyName, pchValueBuffer, punValueBufferSizeOut);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInventory_RequestEligiblePromoItemDefinitionsIDs(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_RequestEligiblePromoItemDefinitionsIDs");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_RequestEligiblePromoItemDefinitionsIDs");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamID);
        return ((F)fn)(self, steamID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetEligiblePromoItemDefinitionIDs(void* self, unsigned long long steamID, void* pItemDefIDs, unsigned int * punItemDefIDsArraySize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetEligiblePromoItemDefinitionIDs");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetEligiblePromoItemDefinitionIDs");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamID, void* pItemDefIDs, unsigned int * punItemDefIDsArraySize);
        return ((F)fn)(self, steamID, pItemDefIDs, punItemDefIDsArraySize);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInventory_StartPurchase(void* self, void* pArrayItemDefs, const unsigned int * punArrayQuantity, unsigned int unArrayLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_StartPurchase");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_StartPurchase");
    if (fn) {
        typedef unsigned long long (*F)(void* self, void* pArrayItemDefs, const unsigned int * punArrayQuantity, unsigned int unArrayLength);
        return ((F)fn)(self, pArrayItemDefs, punArrayQuantity, unArrayLength);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInventory_RequestPrices(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_RequestPrices");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_RequestPrices");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamInventory_GetNumItemsWithPrices(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetNumItemsWithPrices");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetNumItemsWithPrices");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetItemsWithPrices(void* self, void* pArrayItemDefs, unsigned long long * pCurrentPrices, unsigned long long * pBasePrices, unsigned int unArrayLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetItemsWithPrices");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetItemsWithPrices");
    if (fn) {
        typedef bool (*F)(void* self, void* pArrayItemDefs, unsigned long long * pCurrentPrices, unsigned long long * pBasePrices, unsigned int unArrayLength);
        return ((F)fn)(self, pArrayItemDefs, pCurrentPrices, pBasePrices, unArrayLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_GetItemPrice(void* self, unsigned long long iDefinition, unsigned long long * pCurrentPrice, unsigned long long * pBasePrice) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_GetItemPrice");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_GetItemPrice");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long iDefinition, unsigned long long * pCurrentPrice, unsigned long long * pBasePrice);
        return ((F)fn)(self, iDefinition, pCurrentPrice, pBasePrice);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamInventory_StartUpdateProperties(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_StartUpdateProperties");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_StartUpdateProperties");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_RemoveProperty(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_RemoveProperty");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_RemoveProperty");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName);
        return ((F)fn)(self, handle, nItemID, pchPropertyName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetProperty(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, const char * pchPropertyValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetProperty");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetProperty");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, const char * pchPropertyValue);
        return ((F)fn)(instancePtr, handle, nItemID, pchPropertyName, pchPropertyValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetProperty0(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetProperty0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetProperty0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, bool bValue);
        return ((F)fn)(instancePtr, handle, nItemID, pchPropertyName, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetProperty1(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, long long nValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetProperty1");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetProperty1");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, long long nValue);
        return ((F)fn)(instancePtr, handle, nItemID, pchPropertyName, nValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetProperty2(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, float flValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetProperty2");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetProperty2");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, float flValue);
        return ((F)fn)(instancePtr, handle, nItemID, pchPropertyName, flValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetPropertyString(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, const char * pchPropertyValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetPropertyString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetPropertyString");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, const char * pchPropertyValue);
        return ((F)fn)(self, handle, nItemID, pchPropertyName, pchPropertyValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetPropertyBool(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, bool bValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetPropertyBool");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetPropertyBool");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, bool bValue);
        return ((F)fn)(self, handle, nItemID, pchPropertyName, bValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetPropertyInt64(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, long long nValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetPropertyInt64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetPropertyInt64");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, long long nValue);
        return ((F)fn)(self, handle, nItemID, pchPropertyName, nValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SetPropertyFloat(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, float flValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SetPropertyFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SetPropertyFloat");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, unsigned long long nItemID, const char * pchPropertyName, float flValue);
        return ((F)fn)(self, handle, nItemID, pchPropertyName, flValue);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_SubmitUpdateProperties(void* self, unsigned long long handle, void* pResultHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_SubmitUpdateProperties");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_SubmitUpdateProperties");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long handle, void* pResultHandle);
        return ((F)fn)(self, handle, pResultHandle);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamInventory_InspectItem(void* self, void* pResultHandle, const char * pchItemToken) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamInventory_InspectItem");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamInventory_InspectItem");
    if (fn) {
        typedef bool (*F)(void* self, void* pResultHandle, const char * pchItemToken);
        return ((F)fn)(self, pResultHandle, pchItemToken);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_SetTimelineStateDescription(void* self, const char * pchDescription, float flTimeDelta) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_SetTimelineStateDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_SetTimelineStateDescription");
    if (fn) {
        typedef void (*F)(void* self, const char * pchDescription, float flTimeDelta);
        ((F)fn)(self, pchDescription, flTimeDelta);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_ClearTimelineStateDescription(void* self, float flTimeDelta) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_ClearTimelineStateDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_ClearTimelineStateDescription");
    if (fn) {
        typedef void (*F)(void* self, float flTimeDelta);
        ((F)fn)(self, flTimeDelta);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_AddTimelineEvent(void* self, const char * pchIcon, const char * pchTitle, const char * pchDescription, unsigned int unPriority, float flStartOffsetSeconds, float flDurationSeconds, int ePossibleClip) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_AddTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_AddTimelineEvent");
    if (fn) {
        typedef void (*F)(void* self, const char * pchIcon, const char * pchTitle, const char * pchDescription, unsigned int unPriority, float flStartOffsetSeconds, float flDurationSeconds, int ePossibleClip);
        ((F)fn)(self, pchIcon, pchTitle, pchDescription, unPriority, flStartOffsetSeconds, flDurationSeconds, ePossibleClip);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_SetTimelineGameMode(void* self, int eMode) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_SetTimelineGameMode");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_SetTimelineGameMode");
    if (fn) {
        typedef void (*F)(void* self, int eMode);
        ((F)fn)(self, eMode);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_SetTimelineTooltip(void* self, const char* pchDescription, float flTimeDelta) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_SetTimelineTooltip");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_SetTimelineTooltip");
    if (fn) {
        typedef void (*F)(void* self, const char* pchDescription, float flTimeDelta);
        ((F)fn)(self, pchDescription, flTimeDelta);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_ClearTimelineTooltip(void* self, float flTimeDelta) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_ClearTimelineTooltip");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_ClearTimelineTooltip");
    if (fn) {
        typedef void (*F)(void* self, float flTimeDelta);
        ((F)fn)(self, flTimeDelta);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamTimeline_AddInstantaneousTimelineEvent(void* self, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unIconPriority, float flStartOffsetSeconds, int ePossibleClip) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_AddInstantaneousTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_AddInstantaneousTimelineEvent");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unIconPriority, float flStartOffsetSeconds, int ePossibleClip);
        return ((F)fn)(self, pchTitle, pchDescription, pchIcon, unIconPriority, flStartOffsetSeconds, ePossibleClip);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamTimeline_AddRangeTimelineEvent(void* self, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unIconPriority, float flStartOffsetSeconds, float flDuration, int ePossibleClip) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_AddRangeTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_AddRangeTimelineEvent");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unIconPriority, float flStartOffsetSeconds, float flDuration, int ePossibleClip);
        return ((F)fn)(self, pchTitle, pchDescription, pchIcon, unIconPriority, flStartOffsetSeconds, flDuration, ePossibleClip);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamTimeline_StartRangeTimelineEvent(void* self, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unPriority, float flStartOffsetSeconds, int ePossibleClip) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_StartRangeTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_StartRangeTimelineEvent");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unPriority, float flStartOffsetSeconds, int ePossibleClip);
        return ((F)fn)(self, pchTitle, pchDescription, pchIcon, unPriority, flStartOffsetSeconds, ePossibleClip);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_UpdateRangeTimelineEvent(void* self, unsigned long long ulEvent, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unPriority, int ePossibleClip) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_UpdateRangeTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_UpdateRangeTimelineEvent");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long ulEvent, const char* pchTitle, const char* pchDescription, const char* pchIcon, unsigned int unPriority, int ePossibleClip);
        ((F)fn)(self, ulEvent, pchTitle, pchDescription, pchIcon, unPriority, ePossibleClip);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_EndRangeTimelineEvent(void* self, unsigned long long ulEvent, float flEndOffsetSeconds) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_EndRangeTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_EndRangeTimelineEvent");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long ulEvent, float flEndOffsetSeconds);
        ((F)fn)(self, ulEvent, flEndOffsetSeconds);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_RemoveTimelineEvent(void* self, unsigned long long ulEvent) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_RemoveTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_RemoveTimelineEvent");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long ulEvent);
        ((F)fn)(self, ulEvent);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamTimeline_DoesEventRecordingExist(void* self, unsigned long long ulEvent) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_DoesEventRecordingExist");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_DoesEventRecordingExist");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long ulEvent);
        return ((F)fn)(self, ulEvent);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_StartGamePhase(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_StartGamePhase");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_StartGamePhase");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_EndGamePhase(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_EndGamePhase");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_EndGamePhase");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_SetGamePhaseID(void* self, const char* pchPhaseID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_SetGamePhaseID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_SetGamePhaseID");
    if (fn) {
        typedef void (*F)(void* self, const char* pchPhaseID);
        ((F)fn)(self, pchPhaseID);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamTimeline_DoesGamePhaseRecordingExist(void* self, const char* pchPhaseID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_DoesGamePhaseRecordingExist");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_DoesGamePhaseRecordingExist");
    if (fn) {
        typedef unsigned long long (*F)(void* self, const char* pchPhaseID);
        return ((F)fn)(self, pchPhaseID);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_AddGamePhaseTag(void* self, const char* pchTagName, const char* pchTagIcon, const char* pchTagGroup, unsigned int unPriority) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_AddGamePhaseTag");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_AddGamePhaseTag");
    if (fn) {
        typedef void (*F)(void* self, const char* pchTagName, const char* pchTagIcon, const char* pchTagGroup, unsigned int unPriority);
        ((F)fn)(self, pchTagName, pchTagIcon, pchTagGroup, unPriority);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_SetGamePhaseAttribute(void* self, const char* pchAttributeGroup, const char* pchAttributeValue, unsigned int unPriority) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_SetGamePhaseAttribute");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_SetGamePhaseAttribute");
    if (fn) {
        typedef void (*F)(void* self, const char* pchAttributeGroup, const char* pchAttributeValue, unsigned int unPriority);
        ((F)fn)(self, pchAttributeGroup, pchAttributeValue, unPriority);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_OpenOverlayToGamePhase(void* self, const char* pchPhaseID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_OpenOverlayToGamePhase");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_OpenOverlayToGamePhase");
    if (fn) {
        typedef void (*F)(void* self, const char* pchPhaseID);
        ((F)fn)(self, pchPhaseID);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTimeline_OpenOverlayToTimelineEvent(void* self, unsigned long long ulEvent) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTimeline_OpenOverlayToTimelineEvent");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTimeline_OpenOverlayToTimelineEvent");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long ulEvent);
        ((F)fn)(self, ulEvent);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamVideo_GetVideoURL(void* self, unsigned int unVideoAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamVideo_GetVideoURL");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamVideo_GetVideoURL");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unVideoAppID);
        ((F)fn)(self, unVideoAppID);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamVideo_IsBroadcasting(void* self, int * pnNumViewers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamVideo_IsBroadcasting");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamVideo_IsBroadcasting");
    if (fn) {
        typedef bool (*F)(void* self, int * pnNumViewers);
        return ((F)fn)(self, pnNumViewers);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamVideo_GetOPFSettings(void* self, unsigned int unVideoAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamVideo_GetOPFSettings");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamVideo_GetOPFSettings");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unVideoAppID);
        ((F)fn)(self, unVideoAppID);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamVideo_GetOPFStringForApp(void* self, unsigned int unVideoAppID, char * pchBuffer, int * pnBufferSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamVideo_GetOPFStringForApp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamVideo_GetOPFStringForApp");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int unVideoAppID, char * pchBuffer, int * pnBufferSize);
        return ((F)fn)(self, unVideoAppID, pchBuffer, pnBufferSize);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamTV_IsBroadcasting(void* self, int * pnNumViewers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_IsBroadcasting");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_IsBroadcasting");
    if (fn) {
        typedef bool (*F)(void* self, int * pnNumViewers);
        return ((F)fn)(self, pnNumViewers);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamTV_AddBroadcastGameData(void* self, const char * pchKey, const char * pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_AddBroadcastGameData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_AddBroadcastGameData");
    if (fn) {
        typedef void (*F)(void* self, const char * pchKey, const char * pchValue);
        ((F)fn)(self, pchKey, pchValue);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTV_RemoveBroadcastGameData(void* self, const char * pchKey) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_RemoveBroadcastGameData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_RemoveBroadcastGameData");
    if (fn) {
        typedef void (*F)(void* self, const char * pchKey);
        ((F)fn)(self, pchKey);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTV_AddTimelineMarker(void* self, const char * pchTemplateName, bool bPersistent, unsigned char nColorR, unsigned char nColorG, unsigned char nColorB) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_AddTimelineMarker");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_AddTimelineMarker");
    if (fn) {
        typedef void (*F)(void* self, const char * pchTemplateName, bool bPersistent, unsigned char nColorR, unsigned char nColorG, unsigned char nColorB);
        ((F)fn)(self, pchTemplateName, bPersistent, nColorR, nColorG, nColorB);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamTV_RemoveTimelineMarker(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_RemoveTimelineMarker");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_RemoveTimelineMarker");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamTV_AddRegion(void* self, const char * pchElementName, const char * pchTimelineDataSection, void* pSteamTVRegion, int eSteamTVRegionBehavior) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_AddRegion");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_AddRegion");
    if (fn) {
        typedef unsigned int (*F)(void* self, const char * pchElementName, const char * pchTimelineDataSection, void* pSteamTVRegion, int eSteamTVRegionBehavior);
        return ((F)fn)(self, pchElementName, pchTimelineDataSection, pSteamTVRegion, eSteamTVRegionBehavior);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamTV_RemoveRegion(void* self, unsigned int unRegionHandle) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamTV_RemoveRegion");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamTV_RemoveRegion");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unRegionHandle);
        ((F)fn)(self, unRegionHandle);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParentalSettings_BIsParentalLockEnabled(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParentalSettings_BIsParentalLockEnabled");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParentalSettings_BIsParentalLockEnabled");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParentalSettings_BIsParentalLockLocked(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParentalSettings_BIsParentalLockLocked");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParentalSettings_BIsParentalLockLocked");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParentalSettings_BIsAppBlocked(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParentalSettings_BIsAppBlocked");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParentalSettings_BIsAppBlocked");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int nAppID);
        return ((F)fn)(self, nAppID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParentalSettings_BIsAppInBlockList(void* self, unsigned int nAppID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParentalSettings_BIsAppInBlockList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParentalSettings_BIsAppInBlockList");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int nAppID);
        return ((F)fn)(self, nAppID);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParentalSettings_BIsFeatureBlocked(void* self, int eFeature) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParentalSettings_BIsFeatureBlocked");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParentalSettings_BIsFeatureBlocked");
    if (fn) {
        typedef bool (*F)(void* self, int eFeature);
        return ((F)fn)(self, eFeature);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamParentalSettings_BIsFeatureInBlockList(void* self, int eFeature) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamParentalSettings_BIsFeatureInBlockList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamParentalSettings_BIsFeatureInBlockList");
    if (fn) {
        typedef bool (*F)(void* self, int eFeature);
        return ((F)fn)(self, eFeature);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamRemotePlay_GetSessionCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_GetSessionCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_GetSessionCount");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemotePlay_GetSessionID(void* self, int iSessionIndex) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_GetSessionID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_GetSessionID");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int iSessionIndex);
        return ((F)fn)(self, iSessionIndex);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemotePlay_GetSessionSteamID(void* self, unsigned long long unSessionID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_GetSessionSteamID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_GetSessionSteamID");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long unSessionID);
        return ((F)fn)(self, unSessionID);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamRemotePlay_GetSessionClientFormFactor(void* self, unsigned long long unSessionID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_GetSessionClientFormFactor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_GetSessionClientFormFactor");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long unSessionID);
        return ((F)fn)(self, unSessionID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemotePlay_BGetSessionClientResolution(void* self, unsigned long long unSessionID, int * pnResolutionX, int * pnResolutionY) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_BGetSessionClientResolution");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_BGetSessionClientResolution");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long unSessionID, int * pnResolutionX, int * pnResolutionY);
        return ((F)fn)(self, unSessionID, pnResolutionX, pnResolutionY);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemotePlay_BStartRemotePlayTogether(void* self, bool bShowOverlay) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_BStartRemotePlayTogether");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_BStartRemotePlayTogether");
    if (fn) {
        typedef bool (*F)(void* self, bool bShowOverlay);
        return ((F)fn)(self, bShowOverlay);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemotePlay_ShowRemotePlayTogetherUI(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_ShowRemotePlayTogetherUI");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_ShowRemotePlayTogetherUI");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemotePlay_BSendRemotePlayTogetherInvite(void* self, unsigned long long steamIDFriend) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_BSendRemotePlayTogetherInvite");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_BSendRemotePlayTogetherInvite");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDFriend);
        return ((F)fn)(self, steamIDFriend);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamRemotePlay_BEnableRemotePlayTogetherDirectInput(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_BEnableRemotePlayTogetherDirectInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_BEnableRemotePlayTogetherDirectInput");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamRemotePlay_DisableRemotePlayTogetherDirectInput(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_DisableRemotePlayTogetherDirectInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_DisableRemotePlayTogetherDirectInput");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamRemotePlay_GetInput(void* self, void* pInput, unsigned int unMaxEvents) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_GetInput");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_GetInput");
    if (fn) {
        typedef unsigned int (*F)(void* self, void* pInput, unsigned int unMaxEvents);
        return ((F)fn)(self, pInput, unMaxEvents);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamRemotePlay_SetMouseVisibility(void* self, unsigned long long unSessionID, bool bVisible) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_SetMouseVisibility");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_SetMouseVisibility");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long unSessionID, bool bVisible);
        ((F)fn)(self, unSessionID, bVisible);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamRemotePlay_SetMousePosition(void* self, unsigned long long unSessionID, float flNormalizedX, float flNormalizedY) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_SetMousePosition");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_SetMousePosition");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long unSessionID, float flNormalizedX, float flNormalizedY);
        ((F)fn)(self, unSessionID, flNormalizedX, flNormalizedY);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamRemotePlay_CreateMouseCursor(void* self, int nWidth, int nHeight, int nHotX, int nHotY, const void * pBGRA, int nPitch) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_CreateMouseCursor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_CreateMouseCursor");
    if (fn) {
        typedef unsigned long long (*F)(void* self, int nWidth, int nHeight, int nHotX, int nHotY, const void * pBGRA, int nPitch);
        return ((F)fn)(self, nWidth, nHeight, nHotX, nHotY, pBGRA, nPitch);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamRemotePlay_SetMouseCursor(void* self, unsigned long long unSessionID, unsigned long long unCursorID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamRemotePlay_SetMouseCursor");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamRemotePlay_SetMouseCursor");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long unSessionID, unsigned long long unCursorID);
        ((F)fn)(self, unSessionID, unCursorID);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingMessages_SendMessageToUser(void* self, const void * identityRemote, const void * pubData, unsigned int cubData, int nSendFlags, int nRemoteChannel) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingMessages_SendMessageToUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingMessages_SendMessageToUser");
    if (fn) {
        typedef int (*F)(void* self, const void * identityRemote, const void * pubData, unsigned int cubData, int nSendFlags, int nRemoteChannel);
        return ((F)fn)(self, identityRemote, pubData, cubData, nSendFlags, nRemoteChannel);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel(void* self, int nLocalChannel, void* ppOutMessages, int nMaxMessages) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingMessages_ReceiveMessagesOnChannel");
    if (fn) {
        typedef int (*F)(void* self, int nLocalChannel, void* ppOutMessages, int nMaxMessages);
        return ((F)fn)(self, nLocalChannel, ppOutMessages, nMaxMessages);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser(void* self, const void * identityRemote) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingMessages_AcceptSessionWithUser");
    if (fn) {
        typedef bool (*F)(void* self, const void * identityRemote);
        return ((F)fn)(self, identityRemote);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser(void* self, const void * identityRemote) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingMessages_CloseSessionWithUser");
    if (fn) {
        typedef bool (*F)(void* self, const void * identityRemote);
        return ((F)fn)(self, identityRemote);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingMessages_CloseChannelWithUser(void* self, const void * identityRemote, int nLocalChannel) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingMessages_CloseChannelWithUser");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingMessages_CloseChannelWithUser");
    if (fn) {
        typedef bool (*F)(void* self, const void * identityRemote, int nLocalChannel);
        return ((F)fn)(self, identityRemote, nLocalChannel);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingMessages_GetSessionConnectionInfo(void* self, const void * identityRemote, void* pConnectionInfo, void* pQuickStatus) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingMessages_GetSessionConnectionInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingMessages_GetSessionConnectionInfo");
    if (fn) {
        typedef int (*F)(void* self, const void * identityRemote, void* pConnectionInfo, void* pQuickStatus);
        return ((F)fn)(self, identityRemote, pConnectionInfo, pQuickStatus);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_CreateListenSocketIP(void* self, void* localAddress, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreateListenSocketIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreateListenSocketIP");
    if (fn) {
        typedef unsigned int (*F)(void* self, void* localAddress, int nOptions, void* pOptions);
        return ((F)fn)(self, localAddress, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_ConnectByIPAddress(void* self, void* address, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ConnectByIPAddress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ConnectByIPAddress");
    if (fn) {
        typedef unsigned int (*F)(void* self, void* address, int nOptions, void* pOptions);
        return ((F)fn)(self, address, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P(void* self, int nLocalVirtualPort, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2P");
    if (fn) {
        typedef unsigned int (*F)(void* self, int nLocalVirtualPort, int nOptions, void* pOptions);
        return ((F)fn)(self, nLocalVirtualPort, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_ConnectP2P(void* self, const void * identityRemote, int nRemoteVirtualPort, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ConnectP2P");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ConnectP2P");
    if (fn) {
        typedef unsigned int (*F)(void* self, const void * identityRemote, int nRemoteVirtualPort, int nOptions, void* pOptions);
        return ((F)fn)(self, identityRemote, nRemoteVirtualPort, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_AcceptConnection(void* self, unsigned int hConn) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_AcceptConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_AcceptConnection");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn);
        return ((F)fn)(self, hConn);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_CloseConnection(void* self, unsigned int hPeer, int nReason, const char * pszDebug, bool bEnableLinger) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CloseConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CloseConnection");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hPeer, int nReason, const char * pszDebug, bool bEnableLinger);
        return ((F)fn)(self, hPeer, nReason, pszDebug, bEnableLinger);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_CloseListenSocket(void* self, unsigned int hSocket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CloseListenSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CloseListenSocket");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hSocket);
        return ((F)fn)(self, hSocket);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_SetConnectionUserData(void* self, unsigned int hPeer, long long nUserData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_SetConnectionUserData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_SetConnectionUserData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hPeer, long long nUserData);
        return ((F)fn)(self, hPeer, nUserData);
    }
    return false;
}

__attribute__((dllexport)) long long SteamAPI_ISteamNetworkingSockets_GetConnectionUserData(void* self, unsigned int hPeer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetConnectionUserData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetConnectionUserData");
    if (fn) {
        typedef long long (*F)(void* self, unsigned int hPeer);
        return ((F)fn)(self, hPeer);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingSockets_SetConnectionName(void* self, unsigned int hPeer, const char * pszName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_SetConnectionName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_SetConnectionName");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hPeer, const char * pszName);
        ((F)fn)(self, hPeer, pszName);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_GetConnectionName(void* self, unsigned int hPeer, char * pszName, int nMaxLen) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetConnectionName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetConnectionName");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hPeer, char * pszName, int nMaxLen);
        return ((F)fn)(self, hPeer, pszName, nMaxLen);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_SendMessageToConnection(void* self, unsigned int hConn, const void * pData, unsigned int cbData, int nSendFlags, long long * pOutMessageNumber) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_SendMessageToConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_SendMessageToConnection");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn, const void * pData, unsigned int cbData, int nSendFlags, long long * pOutMessageNumber);
        return ((F)fn)(self, hConn, pData, cbData, nSendFlags, pOutMessageNumber);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingSockets_SendMessages(void* self, int nMessages, void* pMessages, long long * pOutMessageNumberOrResult) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_SendMessages");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_SendMessages");
    if (fn) {
        typedef void (*F)(void* self, int nMessages, void* pMessages, long long * pOutMessageNumberOrResult);
        ((F)fn)(self, nMessages, pMessages, pOutMessageNumberOrResult);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_FlushMessagesOnConnection(void* self, unsigned int hConn) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_FlushMessagesOnConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_FlushMessagesOnConnection");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn);
        return ((F)fn)(self, hConn);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection(void* self, unsigned int hConn, void* ppOutMessages, int nMaxMessages) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnConnection");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn, void* ppOutMessages, int nMaxMessages);
        return ((F)fn)(self, hConn, ppOutMessages, nMaxMessages);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_GetConnectionInfo(void* self, unsigned int hConn, void* pInfo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetConnectionInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetConnectionInfo");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, void* pInfo);
        return ((F)fn)(self, hConn, pInfo);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_GetQuickConnectionStatus(void* self, unsigned int hConn, void* pStats) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetQuickConnectionStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetQuickConnectionStatus");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, void* pStats);
        return ((F)fn)(self, hConn, pStats);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus(void* self, unsigned int hConn, void* pStatus, int nLanes, void* pLanes) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetConnectionRealTimeStatus");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn, void* pStatus, int nLanes, void* pLanes);
        return ((F)fn)(self, hConn, pStatus, nLanes, pLanes);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetDetailedConnectionStatus(void* self, unsigned int hConn, char * pszBuf, int cbBuf) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetDetailedConnectionStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetDetailedConnectionStatus");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn, char * pszBuf, int cbBuf);
        return ((F)fn)(self, hConn, pszBuf, cbBuf);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_GetListenSocketAddress(void* self, unsigned int hSocket, void* address) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetListenSocketAddress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetListenSocketAddress");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hSocket, void* address);
        return ((F)fn)(self, hSocket, address);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_CreateSocketPair(void* self, unsigned int pOutConnection1, unsigned int pOutConnection2, bool bUseNetworkLoopback, const void * pIdentity1, const void * pIdentity2) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreateSocketPair");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreateSocketPair");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int pOutConnection1, unsigned int pOutConnection2, bool bUseNetworkLoopback, const void * pIdentity1, const void * pIdentity2);
        return ((F)fn)(self, pOutConnection1, pOutConnection2, bUseNetworkLoopback, pIdentity1, pIdentity2);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_ConfigureConnectionLanes(void* self, unsigned int hConn, int nNumLanes, const int * pLanePriorities, const unsigned short * pLaneWeights) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ConfigureConnectionLanes");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ConfigureConnectionLanes");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn, int nNumLanes, const int * pLanePriorities, const unsigned short * pLaneWeights);
        return ((F)fn)(self, hConn, nNumLanes, pLanePriorities, pLaneWeights);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_GetIdentity(void* self, void * pIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetIdentity");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetIdentity");
    if (fn) {
        typedef bool (*F)(void* self, void * pIdentity);
        return ((F)fn)(self, pIdentity);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_InitAuthentication(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_InitAuthentication");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_InitAuthentication");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetAuthenticationStatus(void* self, void* pDetails) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetAuthenticationStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetAuthenticationStatus");
    if (fn) {
        typedef int (*F)(void* self, void* pDetails);
        return ((F)fn)(self, pDetails);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_CreatePollGroup(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreatePollGroup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreatePollGroup");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_DestroyPollGroup(void* self, unsigned int hPollGroup) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_DestroyPollGroup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_DestroyPollGroup");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hPollGroup);
        return ((F)fn)(self, hPollGroup);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_SetConnectionPollGroup(void* self, unsigned int hConn, unsigned int hPollGroup) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_SetConnectionPollGroup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_SetConnectionPollGroup");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, unsigned int hPollGroup);
        return ((F)fn)(self, hConn, hPollGroup);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnPollGroup(void* self, unsigned int hPollGroup, void* ppOutMessages, int nMaxMessages) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnPollGroup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ReceiveMessagesOnPollGroup");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hPollGroup, void* ppOutMessages, int nMaxMessages);
        return ((F)fn)(self, hPollGroup, ppOutMessages, nMaxMessages);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_ReceivedRelayAuthTicket(void* self, const void * pvTicket, int cbTicket, void* pOutParsedTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ReceivedRelayAuthTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ReceivedRelayAuthTicket");
    if (fn) {
        typedef bool (*F)(void* self, const void * pvTicket, int cbTicket, void* pOutParsedTicket);
        return ((F)fn)(self, pvTicket, cbTicket, pOutParsedTicket);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_FindRelayAuthTicketForServer(void* self, const void * identityGameServer, int nRemoteVirtualPort, void* pOutParsedTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_FindRelayAuthTicketForServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_FindRelayAuthTicketForServer");
    if (fn) {
        typedef int (*F)(void* self, const void * identityGameServer, int nRemoteVirtualPort, void* pOutParsedTicket);
        return ((F)fn)(self, identityGameServer, nRemoteVirtualPort, pOutParsedTicket);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_ConnectToHostedDedicatedServer(void* self, const void * identityTarget, int nRemoteVirtualPort, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ConnectToHostedDedicatedServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ConnectToHostedDedicatedServer");
    if (fn) {
        typedef unsigned int (*F)(void* self, const void * identityTarget, int nRemoteVirtualPort, int nOptions, void* pOptions);
        return ((F)fn)(self, identityTarget, nRemoteVirtualPort, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) unsigned short SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerPort(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerPort");
    if (fn) {
        typedef unsigned short (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerPOPID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerPOPID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerPOPID");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerAddress(void* self, void* pRouting) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerAddress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetHostedDedicatedServerAddress");
    if (fn) {
        typedef int (*F)(void* self, void* pRouting);
        return ((F)fn)(self, pRouting);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_CreateHostedDedicatedServerListenSocket(void* self, int nLocalVirtualPort, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreateHostedDedicatedServerListenSocket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreateHostedDedicatedServerListenSocket");
    if (fn) {
        typedef unsigned int (*F)(void* self, int nLocalVirtualPort, int nOptions, void* pOptions);
        return ((F)fn)(self, nLocalVirtualPort, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetGameCoordinatorServerLogin(void* self, void* pLoginInfo, int * pcbSignedBlob, void * pBlob) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetGameCoordinatorServerLogin");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetGameCoordinatorServerLogin");
    if (fn) {
        typedef int (*F)(void* self, void* pLoginInfo, int * pcbSignedBlob, void * pBlob);
        return ((F)fn)(self, pLoginInfo, pcbSignedBlob, pBlob);
    }
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_ConnectP2PCustomSignaling(void* self, void* pSignaling, const void * pPeerIdentity, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ConnectP2PCustomSignaling");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ConnectP2PCustomSignaling");
    if (fn) {
        typedef unsigned int (*F)(void* self, void* pSignaling, const void * pPeerIdentity, int nOptions, void* pOptions);
        return ((F)fn)(self, pSignaling, pPeerIdentity, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_ReceivedP2PCustomSignal(void* self, const void * pMsg, int cbMsg, void* pContext) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ReceivedP2PCustomSignal");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ReceivedP2PCustomSignal");
    if (fn) {
        typedef bool (*F)(void* self, const void * pMsg, int cbMsg, void* pContext);
        return ((F)fn)(self, pMsg, cbMsg, pContext);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_GetCertificateRequest(void* self, int * pcbBlob, void * pBlob, void* errMsg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetCertificateRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetCertificateRequest");
    if (fn) {
        typedef bool (*F)(void* self, int * pcbBlob, void * pBlob, void* errMsg);
        return ((F)fn)(self, pcbBlob, pBlob, errMsg);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_SetCertificate(void* self, const void * pCertificate, int cbCertificate, void* errMsg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_SetCertificate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_SetCertificate");
    if (fn) {
        typedef bool (*F)(void* self, const void * pCertificate, int cbCertificate, void* errMsg);
        return ((F)fn)(self, pCertificate, cbCertificate, errMsg);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingSockets_ResetIdentity(void* self, const void * pIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_ResetIdentity");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_ResetIdentity");
    if (fn) {
        typedef void (*F)(void* self, const void * pIdentity);
        ((F)fn)(self, pIdentity);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingSockets_RunCallbacks(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_RunCallbacks");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_RunCallbacks");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingSockets_BeginAsyncRequestFakeIP(void* self, int nNumPorts) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_BeginAsyncRequestFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_BeginAsyncRequestFakeIP");
    if (fn) {
        typedef bool (*F)(void* self, int nNumPorts);
        return ((F)fn)(self, nNumPorts);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingSockets_GetFakeIP(void* self, int idxFirstPort, void* pInfo) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetFakeIP");
    if (fn) {
        typedef void (*F)(void* self, int idxFirstPort, void* pInfo);
        ((F)fn)(self, idxFirstPort, pInfo);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2PFakeIP(void* self, int idxFakePort, int nOptions, void* pOptions) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2PFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreateListenSocketP2PFakeIP");
    if (fn) {
        typedef unsigned int (*F)(void* self, int idxFakePort, int nOptions, void* pOptions);
        return ((F)fn)(self, idxFakePort, nOptions, pOptions);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingSockets_GetRemoteFakeIPForConnection(void* self, unsigned int hConn, void* pOutAddr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_GetRemoteFakeIPForConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_GetRemoteFakeIPForConnection");
    if (fn) {
        typedef int (*F)(void* self, unsigned int hConn, void* pOutAddr);
        return ((F)fn)(self, hConn, pOutAddr);
    }
    return 0;
}

__attribute__((dllexport)) void* SteamAPI_ISteamNetworkingSockets_CreateFakeUDPPort(void* self, int idxFakeServerPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingSockets_CreateFakeUDPPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingSockets_CreateFakeUDPPort");
    if (fn) {
        typedef void* (*F)(void* self, int idxFakeServerPort);
        return ((F)fn)(self, idxFakeServerPort);
    }
    return nullptr;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingConnectionCustomSignaling_SendSignal(void* self, unsigned int hConn, void* info, const void * pMsg, int cbMsg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingConnectionCustomSignaling_SendSignal");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingConnectionCustomSignaling_SendSignal");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, void* info, const void * pMsg, int cbMsg);
        return ((F)fn)(self, hConn, info, pMsg, cbMsg);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingConnectionCustomSignaling_Release(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingConnectionCustomSignaling_Release");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingConnectionCustomSignaling_Release");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void* SteamAPI_ISteamNetworkingCustomSignalingRecvContext_OnConnectRequest(void* self, unsigned int hConn, const void * identityPeer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingCustomSignalingRecvContext_OnConnectRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingCustomSignalingRecvContext_OnConnectRequest");
    if (fn) {
        typedef void* (*F)(void* self, unsigned int hConn, const void * identityPeer);
        return ((F)fn)(self, hConn, identityPeer);
    }
    return nullptr;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingCustomSignalingRecvContext_SendRejectionSignal(void* self, const void * identityPeer, const void * pMsg, int cbMsg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingCustomSignalingRecvContext_SendRejectionSignal");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingCustomSignalingRecvContext_SendRejectionSignal");
    if (fn) {
        typedef void (*F)(void* self, const void * identityPeer, const void * pMsg, int cbMsg);
        ((F)fn)(self, identityPeer, pMsg, cbMsg);
    }
    return;
}

__attribute__((dllexport)) void* SteamAPI_ISteamNetworkingUtils_AllocateMessage(void* self, int cbAllocateBuffer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return nullptr; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_AllocateMessage");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_AllocateMessage");
    if (fn) {
        typedef void* (*F)(void* self, int cbAllocateBuffer);
        return ((F)fn)(self, cbAllocateBuffer);
    }
    return nullptr;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_InitRelayNetworkAccess");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetRelayNetworkStatus(void* self, void* pDetails) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetRelayNetworkStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetRelayNetworkStatus");
    if (fn) {
        typedef int (*F)(void* self, void* pDetails);
        return ((F)fn)(self, pDetails);
    }
    return 0;
}

__attribute__((dllexport)) float SteamAPI_ISteamNetworkingUtils_GetLocalPingLocation(void* self, void* result) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0.0f; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetLocalPingLocation");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetLocalPingLocation");
    if (fn) {
        typedef float (*F)(void* self, void* result);
        return ((F)fn)(self, result);
    }
    return 0.0f;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_EstimatePingTimeBetweenTwoLocations(void* self, void* location1, void* location2) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_EstimatePingTimeBetweenTwoLocations");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_EstimatePingTimeBetweenTwoLocations");
    if (fn) {
        typedef int (*F)(void* self, void* location1, void* location2);
        return ((F)fn)(self, location1, location2);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_EstimatePingTimeFromLocalHost(void* self, void* remoteLocation) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_EstimatePingTimeFromLocalHost");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_EstimatePingTimeFromLocalHost");
    if (fn) {
        typedef int (*F)(void* self, void* remoteLocation);
        return ((F)fn)(self, remoteLocation);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingUtils_ConvertPingLocationToString(void* self, void* location, char * pszBuf, int cchBufSize) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_ConvertPingLocationToString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_ConvertPingLocationToString");
    if (fn) {
        typedef void (*F)(void* self, void* location, char * pszBuf, int cchBufSize);
        ((F)fn)(self, location, pszBuf, cchBufSize);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_ParsePingLocationString(void* self, const char * pszString, void* result) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_ParsePingLocationString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_ParsePingLocationString");
    if (fn) {
        typedef bool (*F)(void* self, const char * pszString, void* result);
        return ((F)fn)(self, pszString, result);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_CheckPingDataUpToDate(void* self, float flMaxAgeSeconds) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_CheckPingDataUpToDate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_CheckPingDataUpToDate");
    if (fn) {
        typedef bool (*F)(void* self, float flMaxAgeSeconds);
        return ((F)fn)(self, flMaxAgeSeconds);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetPingToDataCenter(void* self, int popID, void* pViaRelayPoP) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetPingToDataCenter");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetPingToDataCenter");
    if (fn) {
        typedef int (*F)(void* self, int popID, void* pViaRelayPoP);
        return ((F)fn)(self, popID, pViaRelayPoP);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetDirectPingToPOP(void* self, int popID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetDirectPingToPOP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetDirectPingToPOP");
    if (fn) {
        typedef int (*F)(void* self, int popID);
        return ((F)fn)(self, popID);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetPOPCount(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetPOPCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetPOPCount");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetPOPList(void* self, void* list, int nListSz) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetPOPList");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetPOPList");
    if (fn) {
        typedef int (*F)(void* self, void* list, int nListSz);
        return ((F)fn)(self, list, nListSz);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetLocalTimestamp(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetLocalTimestamp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetLocalTimestamp");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingUtils_SetDebugOutputFunction(void* self, int eDetailLevel, void* pfnFunc) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetDebugOutputFunction");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetDebugOutputFunction");
    if (fn) {
        typedef void (*F)(void* self, int eDetailLevel, void* pfnFunc);
        ((F)fn)(self, eDetailLevel, pfnFunc);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_IsFakeIPv4(void* self, unsigned int nIPv4) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_IsFakeIPv4");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_IsFakeIPv4");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int nIPv4);
        return ((F)fn)(self, nIPv4);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetIPv4FakeIPType(void* self, unsigned int nIPv4) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetIPv4FakeIPType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetIPv4FakeIPType");
    if (fn) {
        typedef int (*F)(void* self, unsigned int nIPv4);
        return ((F)fn)(self, nIPv4);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetRealIdentityForFakeIP(void* self, void* fakeIP, void * pOutRealIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetRealIdentityForFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetRealIdentityForFakeIP");
    if (fn) {
        typedef int (*F)(void* self, void* fakeIP, void * pOutRealIdentity);
        return ((F)fn)(self, fakeIP, pOutRealIdentity);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32(void* self, int eValue, int val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueInt32");
    if (fn) {
        typedef bool (*F)(void* self, int eValue, int val);
        return ((F)fn)(self, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueFloat(void* self, int eValue, float val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueFloat");
    if (fn) {
        typedef bool (*F)(void* self, int eValue, float val);
        return ((F)fn)(self, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueString(void* self, int eValue, const char * val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValueString");
    if (fn) {
        typedef bool (*F)(void* self, int eValue, const char * val);
        return ((F)fn)(self, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValuePtr(void* self, int eValue, void * val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValuePtr");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalConfigValuePtr");
    if (fn) {
        typedef bool (*F)(void* self, int eValue, void * val);
        return ((F)fn)(self, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueInt32(void* self, unsigned int hConn, int eValue, int val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueInt32");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, int eValue, int val);
        return ((F)fn)(self, hConn, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueFloat(void* self, unsigned int hConn, int eValue, float val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueFloat");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, int eValue, float val);
        return ((F)fn)(self, hConn, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueString(void* self, unsigned int hConn, int eValue, const char * val) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetConnectionConfigValueString");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int hConn, int eValue, const char * val);
        return ((F)fn)(self, hConn, eValue, val);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetConnectionStatusChanged(void* self, int fnCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetConnectionStatusChanged");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetConnectionStatusChanged");
    if (fn) {
        typedef bool (*F)(void* self, int fnCallback);
        return ((F)fn)(self, fnCallback);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetAuthenticationStatusChanged(void* self, int fnCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetAuthenticationStatusChanged");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamNetAuthenticationStatusChanged");
    if (fn) {
        typedef bool (*F)(void* self, int fnCallback);
        return ((F)fn)(self, fnCallback);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamRelayNetworkStatusChanged(void* self, int fnCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamRelayNetworkStatusChanged");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_SteamRelayNetworkStatusChanged");
    if (fn) {
        typedef bool (*F)(void* self, int fnCallback);
        return ((F)fn)(self, fnCallback);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_FakeIPResult(void* self, int fnCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_FakeIPResult");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_FakeIPResult");
    if (fn) {
        typedef bool (*F)(void* self, int fnCallback);
        return ((F)fn)(self, fnCallback);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_MessagesSessionRequest(void* self, int fnCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_MessagesSessionRequest");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_MessagesSessionRequest");
    if (fn) {
        typedef bool (*F)(void* self, int fnCallback);
        return ((F)fn)(self, fnCallback);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_MessagesSessionFailed(void* self, int fnCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_MessagesSessionFailed");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetGlobalCallback_MessagesSessionFailed");
    if (fn) {
        typedef bool (*F)(void* self, int fnCallback);
        return ((F)fn)(self, fnCallback);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetConfigValue(void* self, int eValue, int eScopeType, intptr_t scopeObj, int eDataType, const void * pArg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetConfigValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetConfigValue");
    if (fn) {
        typedef bool (*F)(void* self, int eValue, int eScopeType, intptr_t scopeObj, int eDataType, const void * pArg);
        return ((F)fn)(self, eValue, eScopeType, scopeObj, eDataType, pArg);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SetConfigValueStruct(void* self, void* opt, int eScopeType, intptr_t scopeObj) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SetConfigValueStruct");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SetConfigValueStruct");
    if (fn) {
        typedef bool (*F)(void* self, void* opt, int eScopeType, intptr_t scopeObj);
        return ((F)fn)(self, opt, eScopeType, scopeObj);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetConfigValue(void* self, int eValue, int eScopeType, intptr_t scopeObj, int pOutDataType, void * pResult, void* cbResult) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetConfigValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetConfigValue");
    if (fn) {
        typedef int (*F)(void* self, int eValue, int eScopeType, intptr_t scopeObj, int pOutDataType, void * pResult, void* cbResult);
        return ((F)fn)(self, eValue, eScopeType, scopeObj, pOutDataType, pResult, cbResult);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_GetConfigValueInfo(void* self, int eValue, const char ** pOutName, int pOutDataType, int pOutScope, int pOutNextValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetConfigValueInfo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetConfigValueInfo");
    if (fn) {
        typedef bool (*F)(void* self, int eValue, const char ** pOutName, int pOutDataType, int pOutScope, int pOutNextValue);
        return ((F)fn)(self, eValue, pOutName, pOutDataType, pOutScope, pOutNextValue);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_GetFirstConfigValue(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_GetFirstConfigValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_GetFirstConfigValue");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_IterateGenericEditableConfigValues(void* self, int eCurrent, bool bEnumerateDevVars) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_IterateGenericEditableConfigValues");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_IterateGenericEditableConfigValues");
    if (fn) {
        typedef int (*F)(void* self, int eCurrent, bool bEnumerateDevVars);
        return ((F)fn)(self, eCurrent, bEnumerateDevVars);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_ToString(void* self, void* addr, char * buf, unsigned int cbBuf, bool bWithPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_ToString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_ToString");
    if (fn) {
        typedef void (*F)(void* self, void* addr, char * buf, unsigned int cbBuf, bool bWithPort);
        ((F)fn)(self, addr, buf, cbBuf, bWithPort);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_ParseString(void* self, void* pAddr, const char * pszStr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_ParseString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_ParseString");
    if (fn) {
        typedef bool (*F)(void* self, void* pAddr, const char * pszStr);
        return ((F)fn)(self, pAddr, pszStr);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_GetFakeIPType(void* self, void* addr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_GetFakeIPType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SteamNetworkingIPAddr_GetFakeIPType");
    if (fn) {
        typedef int (*F)(void* self, void* addr);
        return ((F)fn)(self, addr);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingUtils_SteamNetworkingIdentity_ToString(void* self, const void * identity, char * buf, unsigned int cbBuf) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SteamNetworkingIdentity_ToString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SteamNetworkingIdentity_ToString");
    if (fn) {
        typedef void (*F)(void* self, const void * identity, char * buf, unsigned int cbBuf);
        ((F)fn)(self, identity, buf, cbBuf);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamNetworkingUtils_SteamNetworkingIdentity_ParseString(void* self, void * pIdentity, const char * pszStr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingUtils_SteamNetworkingIdentity_ParseString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingUtils_SteamNetworkingIdentity_ParseString");
    if (fn) {
        typedef bool (*F)(void* self, void * pIdentity, const char * pszStr);
        return ((F)fn)(self, pIdentity, pszStr);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_InitGameServer(intptr_t instancePtr, unsigned int unIP, unsigned short usGamePort, unsigned short usQueryPort, unsigned int unFlags, unsigned int nGameAppId, const char * pchVersionString) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_InitGameServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_InitGameServer");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned int unIP, unsigned short usGamePort, unsigned short usQueryPort, unsigned int unFlags, unsigned int nGameAppId, const char * pchVersionString);
        return ((F)fn)(instancePtr, unIP, usGamePort, usQueryPort, unFlags, nGameAppId, pchVersionString);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetProduct(void* self, const char * pszProduct) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetProduct");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetProduct");
    if (fn) {
        typedef void (*F)(void* self, const char * pszProduct);
        ((F)fn)(self, pszProduct);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetGameDescription(void* self, const char * pszGameDescription) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetGameDescription");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetGameDescription");
    if (fn) {
        typedef void (*F)(void* self, const char * pszGameDescription);
        ((F)fn)(self, pszGameDescription);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetModDir(void* self, const char * pszModDir) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetModDir");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetModDir");
    if (fn) {
        typedef void (*F)(void* self, const char * pszModDir);
        ((F)fn)(self, pszModDir);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetDedicatedServer(void* self, bool bDedicated) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetDedicatedServer");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetDedicatedServer");
    if (fn) {
        typedef void (*F)(void* self, bool bDedicated);
        ((F)fn)(self, bDedicated);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_LogOn(void* self, const char * pszToken) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_LogOn");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_LogOn");
    if (fn) {
        typedef void (*F)(void* self, const char * pszToken);
        ((F)fn)(self, pszToken);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_LogOnAnonymous(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_LogOnAnonymous");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_LogOnAnonymous");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_LogOff(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_LogOff");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_LogOff");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_BLoggedOn(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_BLoggedOn");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_BLoggedOn");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_BSecure(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_BSecure");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_BSecure");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServer_GetSteamID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_GetSteamID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_GetSteamID");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_WasRestartRequested(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_WasRestartRequested");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_WasRestartRequested");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetMaxPlayerCount(void* self, int cPlayersMax) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetMaxPlayerCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetMaxPlayerCount");
    if (fn) {
        typedef void (*F)(void* self, int cPlayersMax);
        ((F)fn)(self, cPlayersMax);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetBotPlayerCount(void* self, int cBotplayers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetBotPlayerCount");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetBotPlayerCount");
    if (fn) {
        typedef void (*F)(void* self, int cBotplayers);
        ((F)fn)(self, cBotplayers);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetServerName(void* self, const char * pszServerName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetServerName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetServerName");
    if (fn) {
        typedef void (*F)(void* self, const char * pszServerName);
        ((F)fn)(self, pszServerName);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetMapName(void* self, const char * pszMapName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetMapName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetMapName");
    if (fn) {
        typedef void (*F)(void* self, const char * pszMapName);
        ((F)fn)(self, pszMapName);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetPasswordProtected(void* self, bool bPasswordProtected) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetPasswordProtected");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetPasswordProtected");
    if (fn) {
        typedef void (*F)(void* self, bool bPasswordProtected);
        ((F)fn)(self, bPasswordProtected);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetSpectatorPort(void* self, unsigned short unSpectatorPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetSpectatorPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetSpectatorPort");
    if (fn) {
        typedef void (*F)(void* self, unsigned short unSpectatorPort);
        ((F)fn)(self, unSpectatorPort);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetSpectatorServerName(void* self, const char * pszSpectatorServerName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetSpectatorServerName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetSpectatorServerName");
    if (fn) {
        typedef void (*F)(void* self, const char * pszSpectatorServerName);
        ((F)fn)(self, pszSpectatorServerName);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_ClearAllKeyValues(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_ClearAllKeyValues");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_ClearAllKeyValues");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetKeyValue(void* self, const char * pKey, const char * pValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetKeyValue");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetKeyValue");
    if (fn) {
        typedef void (*F)(void* self, const char * pKey, const char * pValue);
        ((F)fn)(self, pKey, pValue);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetGameTags(void* self, const char * pchGameTags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetGameTags");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetGameTags");
    if (fn) {
        typedef void (*F)(void* self, const char * pchGameTags);
        ((F)fn)(self, pchGameTags);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetGameData(void* self, const char * pchGameData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetGameData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetGameData");
    if (fn) {
        typedef void (*F)(void* self, const char * pchGameData);
        ((F)fn)(self, pchGameData);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetRegion(void* self, const char * pszRegion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetRegion");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetRegion");
    if (fn) {
        typedef void (*F)(void* self, const char * pszRegion);
        ((F)fn)(self, pszRegion);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_SendUserConnectAndAuthenticate(void* self, unsigned int unIPClient, const void * pvAuthBlob, unsigned int cubAuthBlobSize, void* pSteamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SendUserConnectAndAuthenticate");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SendUserConnectAndAuthenticate");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int unIPClient, const void * pvAuthBlob, unsigned int cubAuthBlobSize, void* pSteamIDUser);
        return ((F)fn)(self, unIPClient, pvAuthBlob, cubAuthBlobSize, pSteamIDUser);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_SendUserConnectAndAuthenticate_DEPRECATED(void* self, unsigned int unIPClient, const void * pvAuthBlob, unsigned int cubAuthBlobSize, void* pSteamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SendUserConnectAndAuthenticate_DEPRECATED");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SendUserConnectAndAuthenticate_DEPRECATED");
    if (fn) {
        typedef bool (*F)(void* self, unsigned int unIPClient, const void * pvAuthBlob, unsigned int cubAuthBlobSize, void* pSteamIDUser);
        return ((F)fn)(self, unIPClient, pvAuthBlob, cubAuthBlobSize, pSteamIDUser);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServer_CreateUnauthenticatedUserConnection(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_CreateUnauthenticatedUserConnection");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_CreateUnauthenticatedUserConnection");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SendUserDisconnect(void* self, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SendUserDisconnect");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SendUserDisconnect");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDUser);
        ((F)fn)(self, steamIDUser);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SendUserDisconnect_DEPRECATED(void* self, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SendUserDisconnect_DEPRECATED");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SendUserDisconnect_DEPRECATED");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamIDUser);
        ((F)fn)(self, steamIDUser);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_BUpdateUserData(void* self, unsigned long long steamIDUser, const char * pchPlayerName, unsigned int uScore) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_BUpdateUserData");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_BUpdateUserData");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchPlayerName, unsigned int uScore);
        return ((F)fn)(self, steamIDUser, pchPlayerName, uScore);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetAdvertiseServerActive(void* self, bool bActive) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetAdvertiseServerActive");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetAdvertiseServerActive");
    if (fn) {
        typedef void (*F)(void* self, bool bActive);
        ((F)fn)(self, bActive);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamGameServer_GetAuthSessionTicket(void* self, void * pTicket, int cbMaxTicket, unsigned int * pcbTicket, const void * pSnid) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_GetAuthSessionTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_GetAuthSessionTicket");
    if (fn) {
        typedef unsigned int (*F)(void* self, void * pTicket, int cbMaxTicket, unsigned int * pcbTicket, const void * pSnid);
        return ((F)fn)(self, pTicket, cbMaxTicket, pcbTicket, pSnid);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamGameServer_BeginAuthSession(void* self, const void * pAuthTicket, int cbAuthTicket, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_BeginAuthSession");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_BeginAuthSession");
    if (fn) {
        typedef int (*F)(void* self, const void * pAuthTicket, int cbAuthTicket, unsigned long long steamID);
        return ((F)fn)(self, pAuthTicket, cbAuthTicket, steamID);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_EndAuthSession(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_EndAuthSession");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_EndAuthSession");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamID);
        ((F)fn)(self, steamID);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_CancelAuthTicket(void* self, unsigned int hAuthTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_CancelAuthTicket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_CancelAuthTicket");
    if (fn) {
        typedef void (*F)(void* self, unsigned int hAuthTicket);
        ((F)fn)(self, hAuthTicket);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamGameServer_UserHasLicenseForApp(void* self, unsigned long long steamID, unsigned int appID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_UserHasLicenseForApp");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_UserHasLicenseForApp");
    if (fn) {
        typedef int (*F)(void* self, unsigned long long steamID, unsigned int appID);
        return ((F)fn)(self, steamID, appID);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_RequestUserGroupStatus(void* self, unsigned long long steamIDUser, unsigned long long steamIDGroup) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_RequestUserGroupStatus");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_RequestUserGroupStatus");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, unsigned long long steamIDGroup);
        return ((F)fn)(self, steamIDUser, steamIDGroup);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_GetGameplayStats(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_GetGameplayStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_GetGameplayStats");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServer_GetServerReputation(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_GetServerReputation");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_GetServerReputation");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServer_HandleIncomingPacket(void* self, const void * pData, int cbData, unsigned int srcIP, unsigned short srcPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_HandleIncomingPacket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_HandleIncomingPacket");
    if (fn) {
        typedef bool (*F)(void* self, const void * pData, int cbData, unsigned int srcIP, unsigned short srcPort);
        return ((F)fn)(self, pData, cbData, srcIP, srcPort);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_ISteamGameServer_GetNextOutgoingPacket(void* self, void * pOut, int cbMaxOut, unsigned int * pNetAdr, unsigned short * pPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_GetNextOutgoingPacket");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_GetNextOutgoingPacket");
    if (fn) {
        typedef int (*F)(void* self, void * pOut, int cbMaxOut, unsigned int * pNetAdr, unsigned short * pPort);
        return ((F)fn)(self, pOut, cbMaxOut, pNetAdr, pPort);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_EnableHeartbeats(void* self, bool bActive) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_EnableHeartbeats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_EnableHeartbeats");
    if (fn) {
        typedef void (*F)(void* self, bool bActive);
        ((F)fn)(self, bActive);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_SetHeartbeatInterval(void* self, int iHeartbeatInterval) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_SetHeartbeatInterval");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_SetHeartbeatInterval");
    if (fn) {
        typedef void (*F)(void* self, int iHeartbeatInterval);
        ((F)fn)(self, iHeartbeatInterval);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_ISteamGameServer_ForceHeartbeat(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_ForceHeartbeat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_ForceHeartbeat");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServer_AssociateWithClan(void* self, unsigned long long steamIDClan) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_AssociateWithClan");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_AssociateWithClan");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDClan);
        return ((F)fn)(self, steamIDClan);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServer_ComputeNewPlayerCompatibility(void* self, unsigned long long steamIDNewPlayer) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServer_ComputeNewPlayerCompatibility");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServer_ComputeNewPlayerCompatibility");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDNewPlayer);
        return ((F)fn)(self, steamIDNewPlayer);
    }
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServerStats_RequestUserStats(void* self, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_RequestUserStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_RequestUserStats");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDUser);
        return ((F)fn)(self, steamIDUser);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_GetUserStat(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, int * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_GetUserStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_GetUserStat");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, int * pData);
        return ((F)fn)(instancePtr, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_GetUserStat0(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, float * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_GetUserStat0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_GetUserStat0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, float * pData);
        return ((F)fn)(instancePtr, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_GetUserStatInt32(void* self, unsigned long long steamIDUser, const char * pchName, int * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_GetUserStatInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_GetUserStatInt32");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, int * pData);
        return ((F)fn)(self, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_GetUserStatFloat(void* self, unsigned long long steamIDUser, const char * pchName, float * pData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_GetUserStatFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_GetUserStatFloat");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, float * pData);
        return ((F)fn)(self, steamIDUser, pchName, pData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_GetUserAchievement(void* self, unsigned long long steamIDUser, const char * pchName, bool * pbAchieved) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_GetUserAchievement");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_GetUserAchievement");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, bool * pbAchieved);
        return ((F)fn)(self, steamIDUser, pchName, pbAchieved);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_SetUserStat(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, int nData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_SetUserStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_SetUserStat");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, int nData);
        return ((F)fn)(instancePtr, steamIDUser, pchName, nData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_SetUserStat0(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, float fData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_SetUserStat0");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_SetUserStat0");
    if (fn) {
        typedef bool (*F)(intptr_t instancePtr, unsigned long long steamIDUser, const char * pchName, float fData);
        return ((F)fn)(instancePtr, steamIDUser, pchName, fData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_SetUserStatInt32(void* self, unsigned long long steamIDUser, const char * pchName, int nData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_SetUserStatInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_SetUserStatInt32");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, int nData);
        return ((F)fn)(self, steamIDUser, pchName, nData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_SetUserStatFloat(void* self, unsigned long long steamIDUser, const char * pchName, float fData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_SetUserStatFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_SetUserStatFloat");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, float fData);
        return ((F)fn)(self, steamIDUser, pchName, fData);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_UpdateUserAvgRateStat(void* self, unsigned long long steamIDUser, const char * pchName, float flCountThisSession, double dSessionLength) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_UpdateUserAvgRateStat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_UpdateUserAvgRateStat");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName, float flCountThisSession, double dSessionLength);
        return ((F)fn)(self, steamIDUser, pchName, flCountThisSession, dSessionLength);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_SetUserAchievement(void* self, unsigned long long steamIDUser, const char * pchName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_SetUserAchievement");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_SetUserAchievement");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName);
        return ((F)fn)(self, steamIDUser, pchName);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamGameServerStats_ClearUserAchievement(void* self, unsigned long long steamIDUser, const char * pchName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_ClearUserAchievement");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_ClearUserAchievement");
    if (fn) {
        typedef bool (*F)(void* self, unsigned long long steamIDUser, const char * pchName);
        return ((F)fn)(self, steamIDUser, pchName);
    }
    return false;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamGameServerStats_StoreUserStats(void* self, unsigned long long steamIDUser) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamGameServerStats_StoreUserStats");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamGameServerStats_StoreUserStats");
    if (fn) {
        typedef unsigned long long (*F)(void* self, unsigned long long steamIDUser);
        return ((F)fn)(self, steamIDUser);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingFakeUDPPort_DestroyFakeUDPPort(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingFakeUDPPort_DestroyFakeUDPPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingFakeUDPPort_DestroyFakeUDPPort");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingFakeUDPPort_SendMessageToFakeIP(void* self, void* remoteAddress, const void * pData, unsigned int cbData, int nSendFlags) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingFakeUDPPort_SendMessageToFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingFakeUDPPort_SendMessageToFakeIP");
    if (fn) {
        typedef int (*F)(void* self, void* remoteAddress, const void * pData, unsigned int cbData, int nSendFlags);
        return ((F)fn)(self, remoteAddress, pData, cbData, nSendFlags);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_ISteamNetworkingFakeUDPPort_ReceiveMessages(void* self, void* ppOutMessages, int nMaxMessages) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingFakeUDPPort_ReceiveMessages");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingFakeUDPPort_ReceiveMessages");
    if (fn) {
        typedef int (*F)(void* self, void* ppOutMessages, int nMaxMessages);
        return ((F)fn)(self, ppOutMessages, nMaxMessages);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamNetworkingFakeUDPPort_ScheduleCleanup(void* self, void* remoteAddress) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_ISteamNetworkingFakeUDPPort_ScheduleCleanup");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_ISteamNetworkingFakeUDPPort_ScheduleCleanup");
    if (fn) {
        typedef void (*F)(void* self, void* remoteAddress);
        ((F)fn)(self, remoteAddress);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamIPAddress_t_IsSet(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamIPAddress_t_IsSet");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamIPAddress_t_IsSet");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_MatchMakingKeyValuePair_t_Construct(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_MatchMakingKeyValuePair_t_Construct");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_MatchMakingKeyValuePair_t_Construct");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_servernetadr_t_Construct(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_Construct");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_Construct");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_servernetadr_t_Init(void* self, unsigned int ip, unsigned short usQueryPort, unsigned short usConnectionPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_Init");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_Init");
    if (fn) {
        typedef void (*F)(void* self, unsigned int ip, unsigned short usQueryPort, unsigned short usConnectionPort);
        ((F)fn)(self, ip, usQueryPort, usConnectionPort);
    }
    return;
}

__attribute__((dllexport)) unsigned short SteamAPI_servernetadr_t_GetQueryPort(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_GetQueryPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_GetQueryPort");
    if (fn) {
        typedef unsigned short (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_servernetadr_t_SetQueryPort(void* self, unsigned short usPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_SetQueryPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_SetQueryPort");
    if (fn) {
        typedef void (*F)(void* self, unsigned short usPort);
        ((F)fn)(self, usPort);
    }
    return;
}

__attribute__((dllexport)) unsigned short SteamAPI_servernetadr_t_GetConnectionPort(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_GetConnectionPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_GetConnectionPort");
    if (fn) {
        typedef unsigned short (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_servernetadr_t_SetConnectionPort(void* self, unsigned short usPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_SetConnectionPort");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_SetConnectionPort");
    if (fn) {
        typedef void (*F)(void* self, unsigned short usPort);
        ((F)fn)(self, usPort);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_servernetadr_t_GetIP(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_GetIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_GetIP");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_servernetadr_t_SetIP(void* self, unsigned int unIP) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_SetIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_SetIP");
    if (fn) {
        typedef void (*F)(void* self, unsigned int unIP);
        ((F)fn)(self, unIP);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_servernetadr_t_IsLessThan(void* self, void* netadr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_IsLessThan");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_IsLessThan");
    if (fn) {
        typedef bool (*F)(void* self, void* netadr);
        return ((F)fn)(self, netadr);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_servernetadr_t_Assign(void* self, void* that) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_servernetadr_t_Assign");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_servernetadr_t_Assign");
    if (fn) {
        typedef void (*F)(void* self, void* that);
        ((F)fn)(self, that);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_gameserveritem_t_Construct(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_gameserveritem_t_Construct");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_gameserveritem_t_Construct");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_gameserveritem_t_SetName(void* self, const char * pName) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_gameserveritem_t_SetName");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_gameserveritem_t_SetName");
    if (fn) {
        typedef void (*F)(void* self, const char * pName);
        ((F)fn)(self, pName);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIPAddr_Clear(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_Clear");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_Clear");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIPAddr_IsIPv6AllZeros(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_IsIPv6AllZeros");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_IsIPv6AllZeros");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIPAddr_SetIPv6(void* self, const unsigned char * ipv6, unsigned short nPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_SetIPv6");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_SetIPv6");
    if (fn) {
        typedef void (*F)(void* self, const unsigned char * ipv6, unsigned short nPort);
        ((F)fn)(self, ipv6, nPort);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIPAddr_SetIPv4(void* self, unsigned int nIP, unsigned short nPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_SetIPv4");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_SetIPv4");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nIP, unsigned short nPort);
        ((F)fn)(self, nIP, nPort);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIPAddr_IsIPv4(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_IsIPv4");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_IsIPv4");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_SteamNetworkingIPAddr_GetIPv4(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_GetIPv4");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_GetIPv4");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIPAddr_SetIPv6LocalHost(void* self, unsigned short nPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_SetIPv6LocalHost");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_SetIPv6LocalHost");
    if (fn) {
        typedef void (*F)(void* self, unsigned short nPort);
        ((F)fn)(self, nPort);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIPAddr_IsLocalHost(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_IsLocalHost");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_IsLocalHost");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIPAddr_ToString(void* self, char * buf, unsigned int cbBuf, bool bWithPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_ToString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_ToString");
    if (fn) {
        typedef void (*F)(void* self, char * buf, unsigned int cbBuf, bool bWithPort);
        ((F)fn)(self, buf, cbBuf, bWithPort);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIPAddr_ParseString(void* self, const char * pszStr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_ParseString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_ParseString");
    if (fn) {
        typedef bool (*F)(void* self, const char * pszStr);
        return ((F)fn)(self, pszStr);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIPAddr_IsEqualTo(void* self, void* x) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_IsEqualTo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_IsEqualTo");
    if (fn) {
        typedef bool (*F)(void* self, void* x);
        return ((F)fn)(self, x);
    }
    return false;
}

__attribute__((dllexport)) int SteamAPI_SteamNetworkingIPAddr_GetFakeIPType(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_GetFakeIPType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_GetFakeIPType");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIPAddr_IsFakeIP(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIPAddr_IsFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIPAddr_IsFakeIP");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_Clear(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_Clear");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_Clear");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_IsInvalid(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_IsInvalid");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_IsInvalid");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetSteamID(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetSteamID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetSteamID");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamID);
        ((F)fn)(self, steamID);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_SteamNetworkingIdentity_GetSteamID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_GetSteamID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_GetSteamID");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetSteamID64(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetSteamID64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetSteamID64");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long steamID);
        ((F)fn)(self, steamID);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_SteamNetworkingIdentity_GetSteamID64(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_GetSteamID64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_GetSteamID64");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_SetXboxPairwiseID(void* self, const char * pszString) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetXboxPairwiseID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetXboxPairwiseID");
    if (fn) {
        typedef bool (*F)(void* self, const char * pszString);
        return ((F)fn)(self, pszString);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetPSNID(void* self, unsigned long long id) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetPSNID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetPSNID");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long id);
        ((F)fn)(self, id);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_SteamNetworkingIdentity_GetPSNID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_GetPSNID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_GetPSNID");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetStadiaID(void* self, unsigned long long id) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetStadiaID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetStadiaID");
    if (fn) {
        typedef void (*F)(void* self, unsigned long long id);
        ((F)fn)(self, id);
    }
    return;
}

__attribute__((dllexport)) unsigned long long SteamAPI_SteamNetworkingIdentity_GetStadiaID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_GetStadiaID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_GetStadiaID");
    if (fn) {
        typedef unsigned long long (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetIPAddr(void* self, void* addr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetIPAddr");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetIPAddr");
    if (fn) {
        typedef void (*F)(void* self, void* addr);
        ((F)fn)(self, addr);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetIPv4Addr(void* self, unsigned int nIPv4, unsigned short nPort) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetIPv4Addr");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetIPv4Addr");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nIPv4, unsigned short nPort);
        ((F)fn)(self, nIPv4, nPort);
    }
    return;
}

__attribute__((dllexport)) unsigned int SteamAPI_SteamNetworkingIdentity_GetIPv4(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_GetIPv4");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_GetIPv4");
    if (fn) {
        typedef unsigned int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_SteamNetworkingIdentity_GetFakeIPType(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_GetFakeIPType");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_GetFakeIPType");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_IsFakeIP(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_IsFakeIP");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_IsFakeIP");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetLocalHost(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetLocalHost");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetLocalHost");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_IsLocalHost(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_IsLocalHost");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_IsLocalHost");
    if (fn) {
        typedef bool (*F)(void* self);
        return ((F)fn)(self);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_SetGenericString(void* self, const char * pszString) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetGenericString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetGenericString");
    if (fn) {
        typedef bool (*F)(void* self, const char * pszString);
        return ((F)fn)(self, pszString);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_SetGenericBytes(void* self, const void * data, unsigned int cbLen) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_SetGenericBytes");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetGenericBytes");
    if (fn) {
        typedef bool (*F)(void* self, const void * data, unsigned int cbLen);
        return ((F)fn)(self, data, cbLen);
    }
    return false;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_IsEqualTo(void* self, const void * x) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_IsEqualTo");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_IsEqualTo");
    if (fn) {
        typedef bool (*F)(void* self, const void * x);
        return ((F)fn)(self, x);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_ToString(void* self, char * buf, unsigned int cbBuf) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_ToString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_ToString");
    if (fn) {
        typedef void (*F)(void* self, char * buf, unsigned int cbBuf);
        ((F)fn)(self, buf, cbBuf);
    }
    return;
}

__attribute__((dllexport)) bool SteamAPI_SteamNetworkingIdentity_ParseString(void* self, const char * pszStr) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return false; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingIdentity_ParseString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_ParseString");
    if (fn) {
        typedef bool (*F)(void* self, const char * pszStr);
        return ((F)fn)(self, pszStr);
    }
    return false;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingMessage_t_Release(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingMessage_t_Release");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingMessage_t_Release");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingConfigValue_t_SetInt32(void* self, int eVal, unsigned long long data) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingConfigValue_t_SetInt32");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingConfigValue_t_SetInt32");
    if (fn) {
        typedef void (*F)(void* self, int eVal, unsigned long long data);
        ((F)fn)(self, eVal, data);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingConfigValue_t_SetInt64(void* self, int eVal, unsigned long long data) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingConfigValue_t_SetInt64");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingConfigValue_t_SetInt64");
    if (fn) {
        typedef void (*F)(void* self, int eVal, unsigned long long data);
        ((F)fn)(self, eVal, data);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingConfigValue_t_SetFloat(void* self, int eVal, float data) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingConfigValue_t_SetFloat");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingConfigValue_t_SetFloat");
    if (fn) {
        typedef void (*F)(void* self, int eVal, float data);
        ((F)fn)(self, eVal, data);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingConfigValue_t_SetPtr(void* self, int eVal, void * data) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingConfigValue_t_SetPtr");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingConfigValue_t_SetPtr");
    if (fn) {
        typedef void (*F)(void* self, int eVal, void * data);
        ((F)fn)(self, eVal, data);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamNetworkingConfigValue_t_SetString(void* self, int eVal, const char * data) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamNetworkingConfigValue_t_SetString");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamNetworkingConfigValue_t_SetString");
    if (fn) {
        typedef void (*F)(void* self, int eVal, const char * data);
        ((F)fn)(self, eVal, data);
    }
    return;
}

__attribute__((dllexport)) void SteamAPI_SteamDatagramHostedAddress_Clear(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamDatagramHostedAddress_Clear");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamDatagramHostedAddress_Clear");
    if (fn) {
        typedef void (*F)(void* self);
        ((F)fn)(self);
    }
    return;
}

__attribute__((dllexport)) int SteamAPI_SteamDatagramHostedAddress_GetPopID(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return 0; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamDatagramHostedAddress_GetPopID");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamDatagramHostedAddress_GetPopID");
    if (fn) {
        typedef int (*F)(void* self);
        return ((F)fn)(self);
    }
    return 0;
}

__attribute__((dllexport)) void SteamAPI_SteamDatagramHostedAddress_SetDevAddress(void* self, unsigned int nIP, unsigned short nPort, int popid) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) { return; }
    
    // Debug Log
    Log("[SpacewarWrapper] Forward: SteamAPI_SteamDatagramHostedAddress_SetDevAddress");

    static void* fn = nullptr;
    if (!fn) fn = (void*)GetProcAddress(real, "SteamAPI_SteamDatagramHostedAddress_SetDevAddress");
    if (fn) {
        typedef void (*F)(void* self, unsigned int nIP, unsigned short nPort, int popid);
        ((F)fn)(self, nIP, nPort, popid);
    }
    return;
}

// =====================================================
// CALLBACK INTERCEPTION FOR STEAM LOBBY JOIN
// (Must be before extern "C" block)
// =====================================================

// Forward declaration - defined later in DllMain section
static HMODULE g_hThisDll;

// Callback IDs
#define k_iGameLobbyJoinRequested 333
#define k_iLobbyEnter 504
#define k_iGameRichPresenceJoinRequested 337

// GameLobbyJoinRequested_t structure
#pragma pack(push, 8)
struct GameLobbyJoinRequested_t {
    unsigned long long m_steamIDLobby;
    unsigned long long m_steamIDFriend;
};
#pragma pack(pop)

// GameRichPresenceJoinRequested_t structure
#pragma pack(push, 8)
struct GameRichPresenceJoinRequested_t {
    unsigned long long m_steamIDFriend;
    char m_rgchConnect[256];
};
#pragma pack(pop)

// CallbackMsg_t for manual dispatch
#pragma pack(push, 8)
struct CallbackMsg_t {
    int m_hSteamUser;
    int m_iCallback;
    unsigned char* m_pubParam;
    int m_cubParam;
};
#pragma pack(pop)

// CCallbackBase structure for registering callbacks
#pragma pack(push, 8)
struct CCallbackBase {
    unsigned char m_nCallbackFlags;
    int m_iCallback;
};
#pragma pack(pop)

#define k_ECallbackFlagsRegistered 0x01

// File path for callback data (relative to DLL location)
static char g_CallbackFilePath[MAX_PATH] = {0};
static bool g_CallbackFilePathInit = false;

static void InitCallbackFilePath() {
    if (g_CallbackFilePathInit) return;
    
    char dllPath[MAX_PATH];
    if (GetModuleFileNameA(g_hThisDll, dllPath, MAX_PATH)) {
        // Get directory of DLL
        char* lastSlash = strrchr(dllPath, '\\');
        if (lastSlash) {
            *lastSlash = '\0';
            snprintf(g_CallbackFilePath, MAX_PATH, "%s\\steam_lobby_callback.txt", dllPath);
            g_CallbackFilePathInit = true;
            Log("[SpacewarWrapper] Callback file path: %s", g_CallbackFilePath);
        }
    }
}

void WriteJoinRequestCallback(unsigned long long lobbyId, unsigned long long friendId) {
    InitCallbackFilePath();
    if (!g_CallbackFilePathInit) return;
    
    FILE* f = fopen(g_CallbackFilePath, "w");
    if (f) {
        fprintf(f, "%llu\n%llu\n", lobbyId, friendId);
        fclose(f);
        Log("[SpacewarWrapper] Wrote join request: LobbyID=%llu, FriendID=%llu", lobbyId, friendId);
    }
}

// Write rich presence join request (room code from connect string)
void WriteRichPresenceJoinCallback(const char* connectString, unsigned long long friendId) {
    InitCallbackFilePath();
    if (!g_CallbackFilePathInit) return;
    
    // Parse connect string to extract room code
    // Format: +connect_room <roomCode>
    const char* roomCode = connectString;
    if (strncmp(connectString, "+connect_room ", 14) == 0) {
        roomCode = connectString + 14;
    }
    
    // Write to callback file with RICHPRESENCE marker
    FILE* f = fopen(g_CallbackFilePath, "w");
    if (f) {
        fprintf(f, "RICHPRESENCE\n%s\n%llu\n", roomCode, friendId);
        fclose(f);
        Log("[SpacewarWrapper] Wrote rich presence join: RoomCode=%s, FriendID=%llu", roomCode, friendId);
    }
}

// Our callback class for GameLobbyJoinRequested_t
class CGameLobbyJoinRequestedCallback {
public:
    CCallbackBase m_base;
    
    void Run(GameLobbyJoinRequested_t* pParam) {
        Log("[SpacewarWrapper] !!! CGameLobbyJoinRequestedCallback::Run() !!!");
        Log("[SpacewarWrapper] LobbyID: %llu, FriendID: %llu", pParam->m_steamIDLobby, pParam->m_steamIDFriend);
        WriteJoinRequestCallback(pParam->m_steamIDLobby, pParam->m_steamIDFriend);
    }
};

static CGameLobbyJoinRequestedCallback g_LobbyJoinCallback;
static bool g_CallbackRegistered = false;

// Register our callback after Steam init
void RegisterLobbyJoinCallback() {
    if (g_CallbackRegistered) return;
    
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    typedef void (*RegisterCallbackF)(CCallbackBase*, int);
    RegisterCallbackF registerFunc = (RegisterCallbackF)GetProcAddress(real, "SteamAPI_RegisterCallback");
    
    if (registerFunc) {
        g_LobbyJoinCallback.m_base.m_nCallbackFlags = 0;
        g_LobbyJoinCallback.m_base.m_iCallback = k_iGameLobbyJoinRequested;
        
        registerFunc(&g_LobbyJoinCallback.m_base, k_iGameLobbyJoinRequested);
        g_CallbackRegistered = true;
        Log("[SpacewarWrapper] Registered GameLobbyJoinRequested callback (ID=%d)", k_iGameLobbyJoinRequested);
    } else {
        Log("[SpacewarWrapper] Failed to get SteamAPI_RegisterCallback");
    }
}

// Flag to track if we've initialized manual dispatch
static bool g_ManualDispatchInit = false;
static int g_SteamPipe = 0;

// =====================================================
// BACKGROUND CALLBACK POLLING THREAD
// Since game doesn't call RunCallbacks, we poll ourselves
// =====================================================
static HANDLE g_CallbackThread = NULL;
static bool g_CallbackThreadRunning = false;

static void PollCallbacksOnce() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    // Initialize manual dispatch if not done
    if (!g_ManualDispatchInit) {
        typedef void (*InitF)();
        InitF initFunc = (InitF)GetProcAddress(real, "SteamAPI_ManualDispatch_Init");
        if (initFunc) {
            initFunc();
            g_ManualDispatchInit = true;
            Log("[CallbackThread] Manual dispatch initialized");
        }
    }
    
    // Get steam pipe if not cached
    if (g_SteamPipe == 0) {
        typedef int (*GetPipeF)();
        GetPipeF getPipe = (GetPipeF)GetProcAddress(real, "SteamAPI_GetHSteamPipe");
        if (getPipe) {
            g_SteamPipe = getPipe();
            if (g_SteamPipe != 0) {
                Log("[CallbackThread] Got SteamPipe: %d", g_SteamPipe);
            }
        }
    }
    
    if (g_SteamPipe == 0) return;
    
    // Run frame to process callbacks
    typedef void (*RunFrameF)(int);
    RunFrameF runFrame = (RunFrameF)GetProcAddress(real, "SteamAPI_ManualDispatch_RunFrame");
    if (runFrame) {
        runFrame(g_SteamPipe);
    }
    
    // Get callbacks and intercept GameLobbyJoinRequested_t
    typedef bool (*GetNextF)(int, CallbackMsg_t*);
    typedef void (*FreeLastF)(int);
    GetNextF getNext = (GetNextF)GetProcAddress(real, "SteamAPI_ManualDispatch_GetNextCallback");
    FreeLastF freeLast = (FreeLastF)GetProcAddress(real, "SteamAPI_ManualDispatch_FreeLastCallback");
    
    if (getNext && freeLast) {
        CallbackMsg_t callback;
        while (getNext(g_SteamPipe, &callback)) {
            // Log ALL callbacks for debugging
            Log("[CallbackThread] Callback received: ID=%d, size=%d", callback.m_iCallback, callback.m_cubParam);
            
            // Check for GameLobbyJoinRequested_t
            if (callback.m_iCallback == k_iGameLobbyJoinRequested) {
                if (callback.m_pubParam && callback.m_cubParam >= (int)sizeof(GameLobbyJoinRequested_t)) {
                    GameLobbyJoinRequested_t* joinReq = (GameLobbyJoinRequested_t*)callback.m_pubParam;
                    Log("[CallbackThread] !!! GameLobbyJoinRequested_t received !!!");
                    Log("[CallbackThread] LobbyID: %llu, FriendID: %llu", joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                    
                    // Write to file for plugin to read
                    WriteJoinRequestCallback(joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                }
            }
            // Check for GameRichPresenceJoinRequested_t
            else if (callback.m_iCallback == k_iGameRichPresenceJoinRequested) {
                if (callback.m_pubParam && callback.m_cubParam >= (int)sizeof(GameRichPresenceJoinRequested_t)) {
                    GameRichPresenceJoinRequested_t* joinReq = (GameRichPresenceJoinRequested_t*)callback.m_pubParam;
                    Log("[CallbackThread] !!! GameRichPresenceJoinRequested_t received !!!");
                    Log("[CallbackThread] FriendID: %llu, Connect: %s", joinReq->m_steamIDFriend, joinReq->m_rgchConnect);
                    
                    // Write to file for plugin to read
                    WriteRichPresenceJoinCallback(joinReq->m_rgchConnect, joinReq->m_steamIDFriend);
                }
            }
            // Log other interesting callbacks (first time only)
            else if (callback.m_iCallback == k_iLobbyEnter) {
                Log("[CallbackThread] LobbyEnter callback received");
            }
            
            freeLast(g_SteamPipe);
        }
    }
}

static DWORD WINAPI CallbackPollingThread(LPVOID lpParam) {
    Log("[CallbackThread] Started - polling every 100ms");
    
    // Wait a bit for Steam to fully initialize
    Sleep(2000);
    
    int pollCount = 0;
    while (g_CallbackThreadRunning) {
        PollCallbacksOnce();
        pollCount++;
        
        // Log every 100 polls (10 seconds)
        if (pollCount % 100 == 0) {
            Log("[CallbackThread] Still running... (polls=%d, pipe=%d)", pollCount, g_SteamPipe);
        }
        
        Sleep(100); // Poll every 100ms
    }
    
    Log("[CallbackThread] Stopped");
    return 0;
}

void StartCallbackPollingThread() {
    if (g_CallbackThread != NULL) return;
    
    g_CallbackThreadRunning = true;
    g_CallbackThread = CreateThread(NULL, 0, CallbackPollingThread, NULL, 0, NULL);
    if (g_CallbackThread) {
        Log("[SpacewarWrapper] Callback polling thread started");
    } else {
        Log("[SpacewarWrapper] Failed to start callback polling thread");
    }
}

static void StopCallbackPollingThread() {
    if (g_CallbackThread == NULL) return;
    
    g_CallbackThreadRunning = false;
    WaitForSingleObject(g_CallbackThread, 2000);
    CloseHandle(g_CallbackThread);
    g_CallbackThread = NULL;
    Log("[SpacewarWrapper] Callback polling thread stopped");
}

// =====================================================
// CRITICAL ACCESSOR FUNCTIONS
// These are called directly by games, not through interfaces
// =====================================================

extern "C" {

// HSteamUser/HSteamPipe accessors
__attribute__((dllexport)) int SteamAPI_GetHSteamUser() {
    Log("[SpacewarWrapper] GetHSteamUser()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_GetHSteamUser");
    if (f) {
        int res = f();
        Log("[SpacewarWrapper] GetHSteamUser() -> %d", res);
        return res;
    }
    return 0;
}

__attribute__((dllexport)) int SteamAPI_GetHSteamPipe() {
    Log("[SpacewarWrapper] GetHSteamPipe()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_GetHSteamPipe");
    if (f) {
        int res = f();
        Log("[SpacewarWrapper] GetHSteamPipe() -> %d", res);
        return res;
    }
    return 0;
}

__attribute__((dllexport)) int GetHSteamUser() {
    return SteamAPI_GetHSteamUser();
}

__attribute__((dllexport)) int GetHSteamPipe() {
    return SteamAPI_GetHSteamPipe();
}

// Callbacks - INTERCEPT GameLobbyJoinRequested_t (333)
static int g_RunCallbacksCount = 0;

__attribute__((dllexport)) void SteamAPI_RunCallbacks() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    // Log first few calls
    g_RunCallbacksCount++;
    if (g_RunCallbacksCount <= 5 || g_RunCallbacksCount % 1000 == 0) {
        Log("[SpacewarWrapper] SteamAPI_RunCallbacks() called (count=%d)", g_RunCallbacksCount);
    }
    
    // Initialize manual dispatch if not done
    if (!g_ManualDispatchInit) {
        typedef void (*InitF)();
        InitF initFunc = (InitF)GetProcAddress(real, "SteamAPI_ManualDispatch_Init");
        if (initFunc) {
            initFunc();
            g_ManualDispatchInit = true;
            Log("[SpacewarWrapper] Manual dispatch initialized for callback interception");
        }
    }
    
    // Get steam pipe if not cached
    if (g_SteamPipe == 0) {
        typedef int (*GetPipeF)();
        GetPipeF getPipe = (GetPipeF)GetProcAddress(real, "SteamAPI_GetHSteamPipe");
        if (getPipe) {
            g_SteamPipe = getPipe();
        }
    }
    
    // Run frame to process callbacks
    typedef void (*RunFrameF)(int);
    RunFrameF runFrame = (RunFrameF)GetProcAddress(real, "SteamAPI_ManualDispatch_RunFrame");
    if (runFrame && g_SteamPipe != 0) {
        runFrame(g_SteamPipe);
    }
    
    // Get callbacks and intercept GameLobbyJoinRequested_t
    typedef bool (*GetNextF)(int, CallbackMsg_t*);
    typedef void (*FreeLastF)(int);
    GetNextF getNext = (GetNextF)GetProcAddress(real, "SteamAPI_ManualDispatch_GetNextCallback");
    FreeLastF freeLast = (FreeLastF)GetProcAddress(real, "SteamAPI_ManualDispatch_FreeLastCallback");
    
    if (getNext && freeLast && g_SteamPipe != 0) {
        CallbackMsg_t callback;
        while (getNext(g_SteamPipe, &callback)) {
            // Check for GameLobbyJoinRequested_t
            if (callback.m_iCallback == k_iGameLobbyJoinRequested) {
                if (callback.m_pubParam && callback.m_cubParam >= sizeof(GameLobbyJoinRequested_t)) {
                    GameLobbyJoinRequested_t* joinReq = (GameLobbyJoinRequested_t*)callback.m_pubParam;
                    Log("[SpacewarWrapper] !!! GameLobbyJoinRequested_t received !!!");
                    Log("[SpacewarWrapper] LobbyID: %llu, FriendID: %llu", joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                    
                    // Write to file for plugin to read
                    WriteJoinRequestCallback(joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
                }
            }
            // Log other interesting callbacks
            else if (callback.m_iCallback == k_iLobbyEnter) {
                Log("[SpacewarWrapper] LobbyEnter callback received");
            }
            
            freeLast(g_SteamPipe);
        }
    }
    
    // Also call original RunCallbacks for any other processing
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_RunCallbacks");
    if (f) f();
}

// =====================================================
// MANUAL DISPATCH FUNCTIONS (Critical for REPO game)
// =====================================================

static int g_ManualDispatchRunFrameCount = 0;

__attribute__((dllexport)) void SteamAPI_ManualDispatch_Init() {
    Log("[SpacewarWrapper] SteamAPI_ManualDispatch_Init()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_Init");
    if (f) f();
}

__attribute__((dllexport)) void SteamAPI_ManualDispatch_RunFrame(int hSteamPipe) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    
    g_ManualDispatchRunFrameCount++;
    if (g_ManualDispatchRunFrameCount <= 5 || g_ManualDispatchRunFrameCount % 1000 == 0) {
        Log("[SpacewarWrapper] SteamAPI_ManualDispatch_RunFrame(pipe=%d) count=%d", hSteamPipe, g_ManualDispatchRunFrameCount);
    }
    
    typedef void (*F)(int);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_RunFrame");
    if (f) f(hSteamPipe);
}

__attribute__((dllexport)) bool SteamAPI_ManualDispatch_GetNextCallback(int hSteamPipe, void* pCallbackMsg) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(int, void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_GetNextCallback");
    bool result = f ? f(hSteamPipe, pCallbackMsg) : false;
    
    // Log and intercept callbacks
    if (result && pCallbackMsg) {
        CallbackMsg_t* cb = (CallbackMsg_t*)pCallbackMsg;
        Log("[SpacewarWrapper] GetNextCallback: iCallback=%d", cb->m_iCallback);
        
        // Intercept GameLobbyJoinRequested_t
        if (cb->m_iCallback == k_iGameLobbyJoinRequested && cb->m_pubParam) {
            GameLobbyJoinRequested_t* joinReq = (GameLobbyJoinRequested_t*)cb->m_pubParam;
            Log("[SpacewarWrapper] !!! GameLobbyJoinRequested_t !!!");
            Log("[SpacewarWrapper] LobbyID: %llu, FriendID: %llu", joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
            WriteJoinRequestCallback(joinReq->m_steamIDLobby, joinReq->m_steamIDFriend);
        }
    }
    
    return result;
}

__attribute__((dllexport)) void SteamAPI_ManualDispatch_FreeLastCallback(int hSteamPipe) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(int);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_FreeLastCallback");
    if (f) f(hSteamPipe);
}

__attribute__((dllexport)) bool SteamAPI_ManualDispatch_GetAPICallResult(int hSteamPipe, unsigned long long hSteamAPICall, void* pCallback, int cubCallback, int iCallbackExpected, bool* pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(int, unsigned long long, void*, int, int, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ManualDispatch_GetAPICallResult");
    if (f) return f(hSteamPipe, hSteamAPICall, pCallback, cubCallback, iCallbackExpected, pbFailed);
    return false;
}

__attribute__((dllexport)) void SteamAPI_RegisterCallback(void* pCallback, int iCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, int);
    F f = (F)GetProcAddress(real, "SteamAPI_RegisterCallback");
    if (f) f(pCallback, iCallback);
}

__attribute__((dllexport)) void SteamAPI_UnregisterCallback(void* pCallback) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_UnregisterCallback");
    if (f) f(pCallback);
}

__attribute__((dllexport)) void SteamAPI_RegisterCallResult(void* pCallback, unsigned long long hAPICall) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_RegisterCallResult");
    if (f) f(pCallback, hAPICall);
}

__attribute__((dllexport)) void SteamAPI_UnregisterCallResult(void* pCallback, unsigned long long hAPICall) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_UnregisterCallResult");
    if (f) f(pCallback, hAPICall);
}

// Shutdown
__attribute__((dllexport)) void SteamAPI_Shutdown() {
    Log("[SpacewarWrapper] SteamAPI_Shutdown()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_Shutdown");
    if (f) f();
}

// IsSteamRunning
__attribute__((dllexport)) bool SteamAPI_IsSteamRunning() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_IsSteamRunning");
    if (f) return f();
    return true;
}

// SteamInternal functions
__attribute__((dllexport)) void* SteamInternal_CreateInterface(const char* version) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(const char*);
    F f = (F)GetProcAddress(real, "SteamInternal_CreateInterface");
    if (f) {
        void* res = f(version);
        Log("[SpacewarWrapper] SteamInternal_CreateInterface(%s) -> %p", version, res);
        if (res) ApplyInterfaceHooks(res, version);
        return res;
    }
    return nullptr;
}

__attribute__((dllexport)) void* SteamInternal_ContextInit(void* pContextInitData) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamInternal_ContextInit");
    if (f) return f(pContextInitData);
    return nullptr;
}

__attribute__((dllexport)) void* SteamInternal_FindOrCreateUserInterface(int hSteamUser, const char* pszVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(int, const char*);
    F f = (F)GetProcAddress(real, "SteamInternal_FindOrCreateUserInterface");
    if (f) return f(hSteamUser, pszVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamInternal_FindOrCreateGameServerInterface(int hSteamUser, const char* pszVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(int, const char*);
    F f = (F)GetProcAddress(real, "SteamInternal_FindOrCreateGameServerInterface");
    if (f) return f(hSteamUser, pszVersion);
    return nullptr;
}


// =====================================================
// VERSIONED ACCESSOR FUNCTIONS (SteamAPI_SteamXxx_vXXX)
// These return interface pointers for specific versions
// =====================================================

__attribute__((dllexport)) void* SteamAPI_SteamApps_v008() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamApps_v008");
    void* result = f ? f() : nullptr;
    Log("[SpacewarWrapper] SteamAPI_SteamApps_v008() -> %p", result);
    if (result) ApplyInterfaceHooks(result, "STEAMAPPS");
    return result;
}

__attribute__((dllexport)) void* SteamAPI_SteamUser_v023() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUser_v023");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamFriends_v017() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamFriends_v017");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamUtils_v010() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUtils_v010");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamMatchmaking_v009() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamMatchmaking_v009");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamMatchmakingServers_v002() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamMatchmakingServers_v002");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamUserStats_v013() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUserStats_v013");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamNetworking_v006() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworking_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamRemoteStorage_v016() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamRemoteStorage_v016");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamScreenshots_v003() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamScreenshots_v003");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v006() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

// Additional SteamInput versions for compatibility
__attribute__((dllexport)) void* SteamAPI_SteamInput_v001() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v001");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006"); // Fallback
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v001A() {
    return SteamAPI_SteamInput_v001();
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v002() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v002");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v003() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v003");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v004() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v004");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v005() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v005");
    if (!f) f = (F)GetProcAddress(real, "SteamAPI_SteamInput_v006");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInput_v006A() {
    return SteamAPI_SteamInput_v006();
}

__attribute__((dllexport)) void* SteamAPI_SteamUGC_v020() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamUGC_v020");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamMusic_v001() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamMusic_v001");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamInventory_v003() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamInventory_v003");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamParentalSettings_v001() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamParentalSettings_v001");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamParties_v002() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamParties_v002");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamNetworkingSockets_SteamAPI_v012() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworkingSockets_SteamAPI_v012");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamNetworkingUtils_SteamAPI_v004() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworkingUtils_SteamAPI_v004");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamVideo_v007() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_SteamVideo_v007");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAPI_SteamVideo_v007A() {
    return SteamAPI_SteamVideo_v007();
}

// =====================================================
// OLD STYLE ACCESSORS (SteamXxx() functions)
// =====================================================

__attribute__((dllexport)) void* SteamClient() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamClient");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUser() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUser");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamFriends() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamFriends");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUtils");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMatchmaking() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMatchmaking");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUserStats() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUserStats");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamApps() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamApps");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworking() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworking");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMatchmakingServers() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMatchmakingServers");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamRemoteStorage() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamRemoteStorage");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamScreenshots() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamScreenshots");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamHTTP() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamHTTP");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamController() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamController");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamUGC() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamUGC");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamAppList() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamAppList");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMusic() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMusic");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamMusicRemote() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamMusicRemote");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamHTMLSurface() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamHTMLSurface");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamInventory() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamInventory");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamVideo() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamVideo");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamParentalSettings() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamParentalSettings");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamInput() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamInput");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamRemotePlay() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamRemotePlay");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworkingMessages() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworkingMessages");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworkingSockets() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworkingSockets");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamNetworkingUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamNetworkingUtils");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamGameSearch() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameSearch");
    return f ? f() : nullptr;
}

__attribute__((dllexport)) void* SteamParties() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamParties");
    return f ? f() : nullptr;
}


// =====================================================
// GAME SERVER FUNCTIONS (Required for Outlast, etc.)
// =====================================================

__attribute__((dllexport)) bool SteamGameServer_Init(unsigned int unIP, unsigned short usSteamPort, unsigned short usGamePort, unsigned short usQueryPort, int eServerMode, const char* pchVersionString) {
    Log("[SpacewarWrapper] SteamGameServer_Init(IP=%u, SteamPort=%u, GamePort=%u, QueryPort=%u, Mode=%d, Version=%s)", 
        unIP, usSteamPort, usGamePort, usQueryPort, eServerMode, pchVersionString ? pchVersionString : "NULL");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(unsigned int, unsigned short, unsigned short, unsigned short, int, const char*);
    F f = (F)GetProcAddress(real, "SteamGameServer_Init");
    if (f) return f(unIP, usSteamPort, usGamePort, usQueryPort, eServerMode, pchVersionString);
    return false;
}

__attribute__((dllexport)) bool SteamGameServer_InitSafe(unsigned int unIP, unsigned short usSteamPort, unsigned short usGamePort, unsigned short usQueryPort, int eServerMode, const char* pchVersionString) {
    Log("[SpacewarWrapper] SteamGameServer_InitSafe()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(unsigned int, unsigned short, unsigned short, unsigned short, int, const char*);
    F f = (F)GetProcAddress(real, "SteamGameServer_InitSafe");
    if (f) return f(unIP, usSteamPort, usGamePort, usQueryPort, eServerMode, pchVersionString);
    return false;
}

__attribute__((dllexport)) void SteamGameServer_Shutdown() {
    Log("[SpacewarWrapper] SteamGameServer_Shutdown()");
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_Shutdown");
    if (f) f();
}

__attribute__((dllexport)) void SteamGameServer_RunCallbacks() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_RunCallbacks");
    if (f) f();
}

__attribute__((dllexport)) bool SteamGameServer_BSecure() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_BSecure");
    if (f) return f();
    return false;
}

__attribute__((dllexport)) unsigned long long SteamGameServer_GetSteamID() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_GetSteamID");
    if (f) return f();
    return 0;
}

__attribute__((dllexport)) int SteamGameServer_GetHSteamPipe() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_GetHSteamPipe");
    if (f) return f();
    return 0;
}

__attribute__((dllexport)) int SteamGameServer_GetHSteamUser() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef int (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer_GetHSteamUser");
    if (f) return f();
    return 0;
}

__attribute__((dllexport)) void* SteamGameServer() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServer");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) void* SteamGameServerStats() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServerStats");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) void* SteamGameServerNetworking() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServerNetworking");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) void* SteamGameServerUtils() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)();
    F f = (F)GetProcAddress(real, "SteamGameServerUtils");
    if (f) return f();
    return nullptr;
}

// =====================================================
// MISC FUNCTIONS
// =====================================================

__attribute__((dllexport)) void SteamAPI_ReleaseCurrentThreadMemory() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_ReleaseCurrentThreadMemory");
    if (f) f();
}

__attribute__((dllexport)) bool SteamAPI_InitSafe() {
    Log("[SpacewarWrapper] SteamAPI_InitSafe()");
    SetupAppID();
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_InitSafe");
    if (f) return f();
    return false;
}

__attribute__((dllexport)) const char* SteamAPI_GetSteamInstallPath() {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef const char* (*F)();
    F f = (F)GetProcAddress(real, "SteamAPI_GetSteamInstallPath");
    if (f) return f();
    return nullptr;
}

__attribute__((dllexport)) int SteamAPI_InitFlat(void* pOutErrMsg) {
    Log("[SpacewarWrapper] SteamAPI_InitFlat()");
    SetupAppID();
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 1;
    typedef int (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_InitFlat");
    if (f) return f(pOutErrMsg);
    return 1;
}

// =====================================================
// FLAT API FUNCTIONS NOT IN generated_forwards.cpp
// =====================================================

__attribute__((dllexport)) const char* SteamAPI_ISteamFriends_GetPersonaName(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return "";
    typedef const char* (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_GetPersonaName");
    if (f) return f(self);
    return "";
}

// =====================================================
// "A" VARIANT ALIASES (Critical for games using flat API)
// These forward to real DLL with the non-A name
// =====================================================

// ISteamUser "A" variants
__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetVoiceOptimalSampleRateA(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_GetVoiceOptimalSampleRate");
    if (f) return f(self);
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamUser_GetSteamIDA(void* self) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_GetSteamID");
    if (f) return f(self);
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUser_GetAuthSessionTicketA(void* self, void* pTicket, int cbMaxTicket, unsigned int* pcbTicket, void* pSteamNetworkingIdentity) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*F)(void*, void*, int, unsigned int*, void*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_GetAuthSessionTicket");
    if (f) return f(self, pTicket, cbMaxTicket, pcbTicket, pSteamNetworkingIdentity);
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamUser_CancelAuthTicketA(void* self, unsigned int hAuthTicket) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned int);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUser_CancelAuthTicket");
    if (f) f(self, hAuthTicket);
}

// ISteamFriends "A" variants
__attribute__((dllexport)) const char* SteamAPI_ISteamFriends_GetPersonaNameA(void* self) {
    return SteamAPI_ISteamFriends_GetPersonaName(self);
}

__attribute__((dllexport)) bool SteamAPI_ISteamFriends_SetRichPresenceA(void* self, const char* pchKey, const char* pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, const char*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_SetRichPresence");
    if (f) return f(self, pchKey, pchValue);
    return false;
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayA(void* self, const char* pchDialog) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlay");
    if (f) f(self, pchDialog);
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayToUserA(void* self, const char* pchDialog, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, const char*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayToUser");
    if (f) f(self, pchDialog, steamID);
}

__attribute__((dllexport)) void SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialogA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamFriends_ActivateGameOverlayInviteDialog");
    if (f) f(self, steamIDLobby);
}

// ISteamMatchmaking "A" variants
__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_GetLobbyOwnerA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyOwner");
    if (f) return f(self, steamIDLobby);
    return 0;
}

__attribute__((dllexport)) void SteamAPI_ISteamMatchmaking_LeaveLobbyA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_LeaveLobby");
    if (f) f(self, steamIDLobby);
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_CreateLobbyA(void* self, int eLobbyType, int cMaxMembers) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*, int, int);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_CreateLobby");
    if (f) return f(self, eLobbyType, cMaxMembers);
    return 0;
}

__attribute__((dllexport)) unsigned long long SteamAPI_ISteamMatchmaking_JoinLobbyA(void* self, unsigned long long steamIDLobby) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned long long (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_JoinLobby");
    if (f) return f(self, steamIDLobby);
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyJoinableA(void* self, unsigned long long steamIDLobby, bool bLobbyJoinable) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, bool);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyJoinable");
    if (f) return f(self, steamIDLobby, bLobbyJoinable);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamMatchmaking_SetLobbyDataA(void* self, unsigned long long steamIDLobby, const char* pchKey, const char* pchValue) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, const char*, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_SetLobbyData");
    if (f) return f(self, steamIDLobby, pchKey, pchValue);
    return false;
}

__attribute__((dllexport)) const char* SteamAPI_ISteamMatchmaking_GetLobbyDataA(void* self, unsigned long long steamIDLobby, const char* pchKey) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return "";
    typedef const char* (*F)(void*, unsigned long long, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamMatchmaking_GetLobbyData");
    if (f) return f(self, steamIDLobby, pchKey);
    return "";
}

// ISteamClient "A" variants only (base functions exist in generated_forwards.cpp)
__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUserA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUser");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamFriendsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamFriends");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMatchmakingA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMatchmaking");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMatchmakingServersA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMatchmakingServers");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUserStatsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUserStats");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamAppsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamApps");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamNetworkingA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamNetworking");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamRemoteStorageA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamRemoteStorage");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamScreenshotsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamScreenshots");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameSearchA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameSearch");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamHTTPA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamHTTP");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUGCA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUGC");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMusicA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMusic");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamUtilsA(void* self, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamUtils");
    if (f) return f(self, hSteamPipe, pchVersion);
    return nullptr;
}

// SteamNetworkingIdentity "A" variant
__attribute__((dllexport)) void SteamAPI_SteamNetworkingIdentity_SetSteamIDA(void* self, unsigned long long steamID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return;
    typedef void (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_SteamNetworkingIdentity_SetSteamID");
    if (f) f(self, steamID);
}

// ISteamClient "A" variants - Additional interfaces
__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamAppListA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamAppList");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamControllerA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamController");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamMusicRemoteA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamMusicRemote");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamHTMLSurfaceA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamHTMLSurface");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamInventoryA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamInventory");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamVideoA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamVideo");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamParentalSettingsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamParentalSettings");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamInputA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamInput");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamPartiesA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamParties");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamRemotePlayA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamRemotePlay");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameServerStatsA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameServerStats");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

__attribute__((dllexport)) void* SteamAPI_ISteamClient_GetISteamGameServerA(void* self, int hSteamUser, int hSteamPipe, const char* pchVersion) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return nullptr;
    typedef void* (*F)(void*, int, int, const char*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamClient_GetISteamGameServer");
    if (f) return f(self, hSteamUser, hSteamPipe, pchVersion);
    return nullptr;
}

// ISteamUGC "A" variants - Critical for Workshop support
__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetNumSubscribedItemsA(void* self) {
    // Old SDK signature without bIncludeLocallyDisabled parameter
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    // Try new signature first
    typedef unsigned int (*FNew)(void*, bool);
    FNew fNew = (FNew)GetProcAddress(real, "SteamAPI_ISteamUGC_GetNumSubscribedItems");
    if (fNew) return fNew(self, false);
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetSubscribedItemsA(void* self, unsigned long long* pvecPublishedFileID, unsigned int cMaxEntries) {
    // Old SDK signature without bIncludeLocallyDisabled parameter
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*FNew)(void*, unsigned long long*, unsigned int, bool);
    FNew fNew = (FNew)GetProcAddress(real, "SteamAPI_ISteamUGC_GetSubscribedItems");
    if (fNew) return fNew(self, pvecPublishedFileID, cMaxEntries, false);
    return 0;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUGC_GetItemStateA(void* self, unsigned long long nPublishedFileID) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return 0;
    typedef unsigned int (*F)(void*, unsigned long long);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemState");
    if (f) return f(self, nPublishedFileID);
    return 0;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetItemInstallInfoA(void* self, unsigned long long nPublishedFileID, unsigned long long* punSizeOnDisk, char* pchFolder, unsigned int cchFolderSize, unsigned int* punTimeStamp) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, unsigned long long*, char*, unsigned int, unsigned int*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemInstallInfo");
    if (f) return f(self, nPublishedFileID, punSizeOnDisk, pchFolder, cchFolderSize, punTimeStamp);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUGC_GetItemDownloadInfoA(void* self, unsigned long long nPublishedFileID, unsigned long long* punBytesDownloaded, unsigned long long* punBytesTotal) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, unsigned long long*, unsigned long long*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUGC_GetItemDownloadInfo");
    if (f) return f(self, nPublishedFileID, punBytesDownloaded, punBytesTotal);
    return false;
}

// ISteamUtils "A" variants
__attribute__((dllexport)) bool SteamAPI_ISteamUtils_IsAPICallCompletedA(void* self, unsigned long long hSteamAPICall, bool* pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUtils_IsAPICallCompleted");
    if (f) return f(self, hSteamAPICall, pbFailed);
    return false;
}

__attribute__((dllexport)) bool SteamAPI_ISteamUtils_GetAPICallResultA(void* self, unsigned long long hSteamAPICall, void* pCallback, int cubCallback, int iCallbackExpected, bool* pbFailed) {
    HMODULE real = LoadRealSteamAPI();
    if (!real) return false;
    typedef bool (*F)(void*, unsigned long long, void*, int, int, bool*);
    F f = (F)GetProcAddress(real, "SteamAPI_ISteamUtils_GetAPICallResult");
    if (f) return f(self, hSteamAPICall, pCallback, cubCallback, iCallbackExpected, pbFailed);
    return false;
}

__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetAppIDA(void* self) {
    // Return RealAppID to game instead of forwarding to real Steam
    unsigned int realAppID = GetRealAppID();
    Log("[SpacewarWrapper] SteamAPI_ISteamUtils_GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

// Non-A variant
__attribute__((dllexport)) unsigned int SteamAPI_ISteamUtils_GetAppID(void* self) {
    unsigned int realAppID = GetRealAppID();
    Log("[SpacewarWrapper] SteamAPI_ISteamUtils_GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

// ISteamApps::GetAppID flat API
__attribute__((dllexport)) unsigned int SteamAPI_ISteamApps_GetAppID(void* self) {
    unsigned int realAppID = GetRealAppID();
    Log("[SpacewarWrapper] SteamAPI_ISteamApps_GetAppID() -> %u (RealAppID)", realAppID);
    return realAppID;
}

} // extern "C"


// =====================================================
// GetProcAddress Hook - Smart fallback for SDK compatibility
// =====================================================

// g_hThisDll is declared earlier in the file (forward declaration)
typedef FARPROC (WINAPI *GetProcAddress_t)(HMODULE, LPCSTR);
static GetProcAddress_t g_OrigGetProcAddress = nullptr;

// Cache for logged missing functions (avoid spam)
static char g_LoggedMissing[256][64] = {0};
static int g_LoggedMissingCount = 0;

static bool IsAlreadyLogged(const char* name) {
    for (int i = 0; i < g_LoggedMissingCount && i < 256; i++) {
        if (strcmp(g_LoggedMissing[i], name) == 0) return true;
    }
    return false;
}

static void AddToLogged(const char* name) {
    if (g_LoggedMissingCount < 256) {
        strncpy(g_LoggedMissing[g_LoggedMissingCount], name, 63);
        g_LoggedMissing[g_LoggedMissingCount][63] = '\0';
        g_LoggedMissingCount++;
    }
}

FARPROC WINAPI Hooked_GetProcAddress(HMODULE hModule, LPCSTR lpProcName) {
    // Only intercept calls to our wrapper DLL
    if (hModule == g_hThisDll && lpProcName && ((uintptr_t)lpProcName > 0xFFFF)) {
        // Skip Unity plugin functions (not Steam related)
        if (strncmp(lpProcName, "Unity", 5) == 0) {
            return nullptr;
        }
        
        // 1. Try to find in wrapper first
        FARPROC result = g_OrigGetProcAddress(hModule, lpProcName);
        if (result) {
            return result;
        }
        
        // 2. If function ends with 'A', try without 'A'
        size_t len = strlen(lpProcName);
        if (len > 1 && lpProcName[len-1] == 'A') {
            char baseName[256];
            strncpy(baseName, lpProcName, len - 1);
            baseName[len - 1] = '\0';
            result = g_OrigGetProcAddress(hModule, baseName);
            if (result) {
                return result;
            }
        }
        
        // 3. If function doesn't end with 'A', try with 'A'
        if (len > 0 && lpProcName[len-1] != 'A') {
            char aName[256];
            snprintf(aName, sizeof(aName), "%sA", lpProcName);
            result = g_OrigGetProcAddress(hModule, aName);
            if (result) {
                return result;
            }
        }
        
        // 4. Try to find in real Steam DLL as fallback
        HMODULE real = LoadRealSteamAPI();
        if (real) {
            result = g_OrigGetProcAddress(real, lpProcName);
            if (result) {
                return result;
            }
            // Also try without 'A' suffix in real DLL
            if (len > 1 && lpProcName[len-1] == 'A') {
                char baseName[256];
                strncpy(baseName, lpProcName, len - 1);
                baseName[len - 1] = '\0';
                result = g_OrigGetProcAddress(real, baseName);
                if (result) {
                    return result;
                }
            }
        }
        
        // Log missing only once per function name
        if (!IsAlreadyLogged(lpProcName)) {
            Log("[GetProcAddress] MISSING: %s -> NULL!", lpProcName);
            AddToLogged(lpProcName);
        }
        return nullptr;
    }
    return g_OrigGetProcAddress(hModule, lpProcName);
}

// =====================================================
// DLL MAIN
// =====================================================

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID reserved) {
    switch (reason) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        g_hThisDll = hModule;
        SetupAppID();
        Log("[SpacewarWrapper] === DLL Loaded ===");
        if (MH_Initialize() == MH_OK) {
            Log("[SpacewarWrapper] MinHook Initialized");
            // Hook GetProcAddress for debugging
            if (MH_CreateHookApi(L"kernel32", "GetProcAddress", (void*)Hooked_GetProcAddress, (void**)&g_OrigGetProcAddress) == MH_OK) {
                MH_EnableHook(MH_ALL_HOOKS);
                Log("[SpacewarWrapper] GetProcAddress hooked for debugging");
            }
        }
        else Log("[SpacewarWrapper] MinHook Failed");
        break;
    case DLL_PROCESS_DETACH:
        MH_Uninitialize();
        Log("[SpacewarWrapper] === DLL Unloaded ===");
        break;
    }
    return TRUE;
}
