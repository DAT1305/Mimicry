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
        // Create default config file
        f = fopen("spacewar_wrapper.ini", "w");
        if (f) {
            fprintf(f, "; SpacewarWrapper Configuration\n");
            fprintf(f, ";\n");
            fprintf(f, "; AppID: AppID that Steam client sees (default 480 = Spacewar)\n");
            fprintf(f, ";        This is used for RestartAppIfNecessary and SteamAppId env var\n");
            fprintf(f, ";\n");
            fprintf(f, "; RealAppID: AppID that the game sees when calling GetAppID()\n");
            fprintf(f, ";            Set this to the actual game AppID for games that verify it\n");
            fprintf(f, ";            If not set, defaults to AppID value\n");
            fprintf(f, ";\n");
            fprintf(f, "; Example for Sekiro (FromSoftware protection):\n");
            fprintf(f, ";   AppID=480\n");
            fprintf(f, ";   RealAppID=814380\n");
            fprintf(f, ";   Steam sees 480 (Spacewar, free), Game sees 814380 (Sekiro)\n");
            fprintf(f, ";\n");
            fprintf(f, "AppID=480\n");
            fprintf(f, "; RealAppID=0\n");
            fclose(f);
            Log("[Config] Created default spacewar_wrapper.ini");
        }
        g_ConfigRealAppID = g_ConfigAppID;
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
        // Don't set SteamAppId environment variable - let game use its own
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
