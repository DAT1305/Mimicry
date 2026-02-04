// SpacewarWrapper - Steam API Proxy DLL
// Forwards all Steam API calls to real Steam, but uses AppID 480 (Spacewar)
//
// How it works:
// 1. Game loads this DLL as steam_api64.dll
// 2. We load the REAL steam_api64.dll (renamed to steam_api64_original.dll)
// 3. Forward all calls to real DLL
// 4. Override AppID functions to use 480

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstdlib>

// Real Steam DLL handle
static HMODULE g_RealSteamAPI = nullptr;
static bool g_Initialized = false;

// Function pointer types for key functions
typedef bool (*SteamAPI_Init_t)();
typedef void (*SteamAPI_Shutdown_t)();
typedef bool (*SteamAPI_RestartAppIfNecessary_t)(unsigned int unOwnAppID);
typedef void (*SteamAPI_RunCallbacks_t)();
typedef bool (*SteamAPI_IsSteamRunning_t)();

// Real function pointers
static SteamAPI_Init_t Real_SteamAPI_Init = nullptr;
static SteamAPI_Shutdown_t Real_SteamAPI_Shutdown = nullptr;
static SteamAPI_RestartAppIfNecessary_t Real_SteamAPI_RestartAppIfNecessary = nullptr;
static SteamAPI_RunCallbacks_t Real_SteamAPI_RunCallbacks = nullptr;
static SteamAPI_IsSteamRunning_t Real_SteamAPI_IsSteamRunning = nullptr;

// Debug logging
static FILE* g_LogFile = nullptr;

void Log(const char* fmt, ...) {
    if (!g_LogFile) {
        g_LogFile = fopen("spacewar_wrapper.log", "a");
    }
    if (g_LogFile) {
        va_list args;
        va_start(args, fmt);
        vfprintf(g_LogFile, fmt, args);
        fprintf(g_LogFile, "\n");
        fflush(g_LogFile);
        va_end(args);
    }
}

// Load real Steam API DLL
bool LoadRealSteamAPI() {
    if (g_RealSteamAPI) return true;
    
    Log("SpacewarWrapper: Loading real Steam API...");
    
    // Try to find original DLL
    // Priority: 
    // 1. steam_api64_original.dll (renamed original)
    // 2. Steam installation path
    
    g_RealSteamAPI = LoadLibraryA("steam_api64_original.dll");
    
    if (!g_RealSteamAPI) {
        // Try Steam installation
        char steamPath[MAX_PATH];
        DWORD size = sizeof(steamPath);
        HKEY hKey;
        
        if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\Valve\\Steam", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
            if (RegQueryValueExA(hKey, "SteamPath", NULL, NULL, (LPBYTE)steamPath, &size) == ERROR_SUCCESS) {
                char dllPath[MAX_PATH];
                snprintf(dllPath, sizeof(dllPath), "%s\\steam_api64.dll", steamPath);
                g_RealSteamAPI = LoadLibraryA(dllPath);
                Log("SpacewarWrapper: Trying Steam path: %s", dllPath);
            }
            RegCloseKey(hKey);
        }
    }
    
    if (!g_RealSteamAPI) {
        Log("SpacewarWrapper: ERROR - Could not load real Steam API!");
        return false;
    }
    
    Log("SpacewarWrapper: Real Steam API loaded successfully!");
    
    // Get function pointers
    Real_SteamAPI_Init = (SteamAPI_Init_t)GetProcAddress(g_RealSteamAPI, "SteamAPI_Init");
    Real_SteamAPI_Shutdown = (SteamAPI_Shutdown_t)GetProcAddress(g_RealSteamAPI, "SteamAPI_Shutdown");
    Real_SteamAPI_RestartAppIfNecessary = (SteamAPI_RestartAppIfNecessary_t)GetProcAddress(g_RealSteamAPI, "SteamAPI_RestartAppIfNecessary");
    Real_SteamAPI_RunCallbacks = (SteamAPI_RunCallbacks_t)GetProcAddress(g_RealSteamAPI, "SteamAPI_RunCallbacks");
    Real_SteamAPI_IsSteamRunning = (SteamAPI_IsSteamRunning_t)GetProcAddress(g_RealSteamAPI, "SteamAPI_IsSteamRunning");
    
    return true;
}

// ==========================================
// EXPORTED FUNCTIONS - Override AppID
// ==========================================

extern "C" {

// Override: Always use AppID 480 (Spacewar)
__declspec(dllexport) bool SteamAPI_RestartAppIfNecessary(unsigned int unOwnAppID) {
    Log("SpacewarWrapper: SteamAPI_RestartAppIfNecessary(%u) -> Using 480", unOwnAppID);
    
    // Set environment variable to force AppID 480
    SetEnvironmentVariableA("SteamAppId", "480");
    SetEnvironmentVariableA("SteamGameId", "480");
    
    // IMPORTANT: Return false so game doesn't restart
    return false;
}

// Override: Initialize with AppID 480
__declspec(dllexport) bool SteamAPI_Init() {
    Log("SpacewarWrapper: SteamAPI_Init()");
    
    // Ensure AppID 480
    SetEnvironmentVariableA("SteamAppId", "480");
    SetEnvironmentVariableA("SteamGameId", "480");
    
    if (!LoadRealSteamAPI()) {
        Log("SpacewarWrapper: Failed to load real Steam API!");
        return false;
    }
    
    if (Real_SteamAPI_Init) {
        bool result = Real_SteamAPI_Init();
        Log("SpacewarWrapper: Real SteamAPI_Init returned: %d", result);
        g_Initialized = result;
        return result;
    }
    
    return false;
}

__declspec(dllexport) void SteamAPI_Shutdown() {
    Log("SpacewarWrapper: SteamAPI_Shutdown()");
    if (Real_SteamAPI_Shutdown) {
        Real_SteamAPI_Shutdown();
    }
    g_Initialized = false;
}

__declspec(dllexport) void SteamAPI_RunCallbacks() {
    if (Real_SteamAPI_RunCallbacks) {
        Real_SteamAPI_RunCallbacks();
    }
}

__declspec(dllexport) bool SteamAPI_IsSteamRunning() {
    if (Real_SteamAPI_IsSteamRunning) {
        return Real_SteamAPI_IsSteamRunning();
    }
    return true; // Always say Steam is running
}

} // extern "C"

// ==========================================
// DLL Entry Point
// ==========================================

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID lpReserved) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        Log("SpacewarWrapper: DLL_PROCESS_ATTACH");
        // Set AppID early
        SetEnvironmentVariableA("SteamAppId", "480");
        SetEnvironmentVariableA("SteamGameId", "480");
        break;
    case DLL_PROCESS_DETACH:
        Log("SpacewarWrapper: DLL_PROCESS_DETACH");
        if (g_LogFile) {
            fclose(g_LogFile);
            g_LogFile = nullptr;
        }
        if (g_RealSteamAPI) {
            FreeLibrary(g_RealSteamAPI);
            g_RealSteamAPI = nullptr;
        }
        break;
    }
    return TRUE;
}
